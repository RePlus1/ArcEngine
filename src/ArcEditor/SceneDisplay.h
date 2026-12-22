#pragma once

#include "EditorLanguage.h"
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/ViewportPreferences.h>
#include <QAction>
#include <QMenu>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <functional>
#include <set>
#include <algorithm>
#include <map>
#include <memory>
#include <vector>
#include <QStringList>

namespace Arc::Editor
{
// One per project window. Only immutable snapshots leave the UI controller.
class SceneDisplay final : public QObject
{
    using H = Scene::ViewportHelper;
    using Entity = Scene::Entity;
    using Field = ViewportField;
    using Scope = ViewportScope;
    using Filter = std::shared_ptr<const Scene::ViewportFilter>;
    using Member = bool Scene::ViewportFlags::*;
    static constexpr Member fields[] = {&Scene::ViewportFlags::visible, &Scene::ViewportFlags::pickable,
                                        &Scene::ViewportFlags::helpers};
    static constexpr const char* positive[] = {"Show in Scene", "Allow Picking", "Show Helpers"};
    static constexpr const char* negative[] = {"Hide in Scene", "Lock Picking", "Hide Helpers"};
    static constexpr H batch[] = {H::CameraIcon,H::CameraFrustum,H::LightIcon,H::LightRange};
    EditorServices& services_;
    QTreeWidget& tree_;
    std::function<Core::Uuid()> asset_;
    std::function<void()> invalidate_;
    std::function<void(QString)> notify_;
    std::unique_ptr<ViewportPreferences> prefs_;
    Filter cached_;
    std::size_t epoch_ = 0, generation_ = 0;
    std::size_t revision_ = 0;
    QString filterIssue_;
    Core::Uuid sceneId_;
    std::map<H,QAction*> actions_;
    QAction* icons_ = nullptr;
    QAction* retry_ = nullptr;
    QString issue_;

    void sync()
    {
        using I18n::translate;
        for (auto [type,action] : actions_)
        {
            QSignalBlocker guard(action);
            action->setChecked(!prefs_ || prefs_->enabled(type));
            action->setEnabled(bool(prefs_));
        }
        int count = 0;
        for (auto type : batch) count += actions_.at(type)->isChecked();
        const QSignalBlocker guard(icons_);
        icons_->setChecked(count == 4);
        icons_->setEnabled(bool(prefs_));
        icons_->setText(translate("Camera and Light Icons") +
                        (count && count != 4 ? translate(" (Partly On)") : QString{}));
        retry_->setVisible(!issue_.isEmpty());
        retry_->setEnabled(bool(prefs_));
        retry_->setText(prefs_ ? translate("Unsaved changes — Retry Save") : translate("Viewport settings unavailable"));
        retry_->setToolTip(issue_);
    }

    void save()
    {
        std::string error;
        bool saved = false;
        try { saved = prefs_->save(&error); }
        catch (const std::exception& ex) { error = ex.what(); }
        issue_ = saved ? QString{} : I18n::translate("Viewport settings not saved. Retry in Scene Helpers. %1")
                                            .arg(QString::fromStdString(error));
        sync();
        if (!saved) notify_(issue_);
    }

    void changed()
    {
        cached_.reset();
        invalidate_();
        tree_.viewport()->update();
        save();
    }

    std::vector<Entity> ancestors(Entity e) const
    {
        std::vector<Entity> chain;
        const auto& scene = services_.editScene();
        while (scene.isAlive(e) && chain.size() < scene.entityCount())
        {
            auto id = scene.getComponent<Scene::TransformComponent>(e).parent;
            if (!id || !scene.isAlive({*id})) break;
            e = {*id};
            chain.push_back(e);
        }
        return chain;
    }

    QString path(Entity e) const
    {
        const auto name = [this](Entity item) {
            return QString::fromStdString(std::string(services_.editScene().entityName(item)));
        };
        QString result = name(e);
        for (auto p : ancestors(e)) result.prepend(name(p) + " / ");
        return result + " [" + QString::fromStdString(e.id.toString()).right(8) + "]";
    }

    void apply(const std::vector<Entity>& ids, Scope scope, int index, bool value, std::size_t expected)
    {
        using I18n::translate;
        if (!writable() || expected != revision_ || ids.empty() ||
            std::ranges::any_of(ids,[this](Entity e){ return !services_.editScene().isAlive(e); }))
        {
            tree_.viewport()->update();
            notify_(translate("Scene changed. Reopen the viewport menu."));
            return;
        }
        try { prefs_->set(sceneId_,services_.editScene(),ids,scope,static_cast<Field>(index),value); }
        catch (const std::exception& ex) { notify_(translate("Cannot apply changes") + " " + QString::fromUtf8(ex.what())); return; }
        changed();
        if (issue_.isEmpty())
        {
            const auto after = snapshot();
            for (auto e : ids)
                if (services_.editScene().isAlive(e) && !(after->state(e.id).effective.*fields[index]) &&
                    (value || !(after->state(e.id).inherited.*fields[index])))
                {
                    notify_(translate("Still restricted. Check the hierarchy tooltip for the source."));
                    break;
                }
        }
    }

public:
    SceneDisplay(EditorServices& services, QTreeWidget& tree, QMenu& menu, const std::filesystem::path& settings,
                 bool legacy, std::function<Core::Uuid()> asset, std::function<void()> invalidate,
                 std::function<void(QString)> notify)
        : QObject(&tree), services_(services), tree_(tree), asset_(std::move(asset)),
          invalidate_(std::move(invalidate)), notify_(std::move(notify))
    {
        using I18n::translate;
        try { prefs_ = std::make_unique<ViewportPreferences>(settings,legacy); }
        catch (const std::exception& ex)
        {
            issue_ = translate("Viewport settings unavailable") + " " + QString::fromUtf8(ex.what());
            notify_(issue_);
        }
        menu.setToolTipsVisible(true);
        icons_ = menu.addAction(translate("Camera and Light Icons"));
        icons_->setObjectName("showCameraLightIconsAction");
        icons_->setCheckable(true);
        connect(icons_,&QAction::triggered,this,[this](bool enabled) {
            if (!prefs_) return;
            for (auto type : batch) prefs_->setEnabled(type,enabled);
            changed();
        });
        auto add = [&](H type, const char* key, const char* title) {
            auto* a = menu.addAction(translate(title));
            actions_[type] = a;
            a->setObjectName(QStringLiteral("SceneHelper") + QString::fromLatin1(key));
            a->setCheckable(true);
            connect(a,&QAction::triggered,this,[this,type](bool enabled) {
                if (!prefs_) return;
                prefs_->setEnabled(type,enabled);
                changed();
            });
        };
        menu.addSeparator();
        add(H::CameraIcon,"CameraIcon","Camera Icons");
        add(H::CameraFrustum,"CameraFrustum","Camera Frustums and 2D Frames");
        add(H::LightIcon,"LightIcon","Light Icons");
        add(H::LightRange,"LightRange","Light Ranges");
        add(H::Origin,"Origin","Empty Entity Origins");
        menu.addSeparator();
        add(H::MeshBounds,"MeshBounds","Mesh Bounds");
        add(H::SpriteBorder,"SpriteBorder","Sprite Borders");
        add(H::Collider,"Collider","Collider Outlines");
        add(H::Skeleton,"Skeleton","Skeletons");
        menu.addSeparator();
        add(H::Guides,"Guides","Guides");
        add(H::TransformGizmo,"TransformGizmo","Transform Gizmos");
        retry_ = menu.addAction(QString{});
        retry_->setObjectName("RetryViewportPreferences");
        connect(retry_,&QAction::triggered,this,[this]{ if (prefs_) save(); });
        connect(&menu,&QMenu::aboutToShow,this,[this]{ sync(); });
        sync();
    }

    Filter snapshot()
    {
        const auto id = asset_();
        if (!cached_ || sceneId_ != id || epoch_ != services_.editEpoch() ||
            generation_ != services_.documentGeneration())
        {
            sceneId_ = id;
            epoch_ = services_.editEpoch();
            generation_ = services_.documentGeneration();
            ++revision_;
            filterIssue_.clear();
            try
            {
                cached_ = prefs_ ? prefs_->resolve(id,services_.editScene()) : std::make_shared<Scene::ViewportFilter>();
            }
            catch (const std::exception& ex)
            {
                cached_ = prefs_->resolve({},services_.editScene());
                filterIssue_ = I18n::translate("Scene filter unavailable. %1").arg(QString::fromUtf8(ex.what()));
                notify_(filterIssue_);
            }
        }
        return cached_;
    }

    void invalidateSnapshot() { cached_.reset(); }
    void refresh() { sync(); tree_.viewport()->update(); }
    bool writable()
    {
        (void)snapshot();
        return prefs_ && filterIssue_.isEmpty() && sceneId_.isValid() && services_.isEditing();
    }

    void toggle(Entity e,int index)
    {
        auto f = snapshot();
        if (!writable()) { notify_(reason()); return; }
        apply({e},Scope::Self,index,!(f->state(e.id).self.*fields[index]),revision_);
    }

    QString reason() const
    {
        if (!prefs_) return issue_;
        if (!filterIssue_.isEmpty()) return filterIssue_;
        return I18n::translate(services_.isEditing() ? "Save a scene asset to edit entity viewport settings."
                                                    : "Viewport settings are read-only during Play.");
    }

    QString describe(Entity e)
    {
        using I18n::translate;
        if (!services_.editScene().isAlive(e)) return {};
        const auto f = snapshot();
        const auto state = f->state(e.id);
        QStringList lines{path(e)};
        if (!writable()) lines << reason();
        for (int i = 0; i < 3; ++i)
        {
            const auto m = fields[i];
            const auto label = [i](bool allowed) { return I18n::translate(allowed ? positive[i] : negative[i]); };
            lines << translate("Self: %1   Subtree: %2   Effective: %3")
                         .arg(label(state.self.*m),label(state.subtree.*m),label(state.effective.*m));
            if (!(state.inherited.*m))
            {
                QStringList sources;
                for (auto p : ancestors(e))
                    if (!(f->state(p.id).subtree.*m)) sources << path(p);
                lines << (sources.isEmpty() ? translate("Restricted by an ancestor")
                         : translate("Restore %1 in the subtree of %2").arg(label(true),sources.join(", ")));
            }
        }
        if (!state.effective.visible) lines << translate("Hidden entities cannot be picked or show helpers.");
        if (state.effective!=Scene::ViewportFlags{})
            lines << translate("Edit the entity or subtree in Scene Viewport.");
        return lines.join('\n');
    }

    void populate(QMenu& menu,const std::vector<Entity>& ids,bool selection)
    {
        using I18n::translate;
        if (ids.empty()) return;
        const auto f = snapshot();
        if (!writable()) menu.addAction(reason())->setEnabled(false);
        std::set<Core::Uuid> selected;
        for (auto e : ids) selected.insert(e.id);
        std::vector<Entity> roots;
        for (auto e : ids)
        {
            if (!services_.editScene().isAlive(e)) return;
            if (!std::ranges::any_of(ancestors(e),[&](Entity p){return selected.contains(p.id);}))
                roots.push_back(e);
        }
        for (auto scope : {Scope::Self,Scope::Subtree})
        {
            const bool self = scope==Scope::Self;
            const auto& batchIds = self ? ids : roots;
            auto* sub = menu.addMenu(selection
                ? translate(self ? "Selected Entities (%1)" : "Selected Subtrees (%1 roots)").arg(qulonglong(batchIds.size()))
                : translate(self ? "This Entity" : "This Subtree"));
            sub->setEnabled(writable());
            sub->setToolTipsVisible(true);
            sub->setObjectName(self ? "SceneViewportSelf" : "SceneViewportSubtree");
            for (int i = 0; i < 3; ++i)
            {
                const auto count = std::ranges::count_if(batchIds,[&](Entity e) {
                    auto s = f->state(e.id);
                    return (self ? s.self : s.subtree).*fields[i];
                });
                const bool mixed = count && size_t(count) != batchIds.size();
                if (i) sub->addSeparator();
                for (bool value : {true,false})
                {
                    auto* a = sub->addAction(translate(value ? positive[i] : negative[i]) +
                                             (mixed ? translate(" (Mixed)") : QString{}));
                    a->setCheckable(true);
                    a->setChecked(!mixed && value == (count != 0));
                    if (batchIds.size()==1) a->setToolTip(describe(batchIds.front()));
                    connect(a,&QAction::triggered,this,[this,scope,i,value,batchIds,ids,selection,revision=revision_] {
                        if (selection && services_.selectedEntities()!=ids)
                        {
                            notify_(I18n::translate("Scene changed. Reopen the viewport menu."));
                            return;
                        }
                        apply(batchIds,scope,i,value,revision);
                    });
                }
            }
        }
    }
};
} // namespace Arc::Editor
