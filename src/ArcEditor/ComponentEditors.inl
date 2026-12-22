#include <Arc/Editor/LevelEditing.h>
#include <Arc/Assets/ScriptComponentAssets.h>
#include <Arc/Scripting/ScriptComponents.h>
#include <nlohmann/json.hpp>
#include <QCompleter>
#include <Arc/Project/ProjectContext.h>

void InspectorPanel::addExtensionEditors(Arc::Scene::Entity entity)
{
    using namespace Arc;
    std::vector<std::string> definitionDiagnostics;
    const auto componentCatalog=Scripting::loadScriptComponentCatalog(assetRoot_,assets_,definitionDiagnostics,moduleProvider_);
    const auto mutate=[this,entity](std::string label, auto action) {
        std::string error;
        return Editor::executeLevelEdit(services_,std::move(label),[entity,action](Scene::Scene& scene,auto&,std::string& error) {
            return scene.isAlive(entity)&&action(scene,entity,error);
        },error);
    };
    if(services_.editScene().hasComponent<Scene::ScriptComponent>(entity)) {
        const auto scripts=services_.editScene().getComponent<Scene::ScriptComponent>(entity);
        const auto instances=scripts.instances();
        for(std::size_t index=0;index<instances.size();++index) {
            const auto& value=*instances[index];const auto id=value.instanceId;
            const auto* asset=assets_.find(value.scriptAsset);
            Scripting::ScriptParameterSchemaResult metadata;
            if(asset){std::ifstream input(assetRoot_/asset->relativePath);const std::string source(std::istreambuf_iterator<char>{input},{});metadata=Scripting::parseScriptParameterSchema(source,asset->relativePath.generic_string(),moduleProvider_);}
            Scene::DataComponentCatalog fields;std::string diagnostic;
            const bool declared=metadata&&!metadata.componentJson.empty()&&fields.add(value.scriptAsset,metadata.componentJson,diagnostic);
            const auto* definition=declared?&fields.schemas().begin()->second:nullptr;
            const auto title=definition?QString::fromStdString(definition->name):asset?QString::fromStdString(asset->relativePath.stem().string()):Arc::Editor::I18n::translate("Missing component");
            const std::string extKey = "ext:" + id.toString();
            if (reuseCard(extKey)) {
                for (auto* b : cards_.at(extKey).widget->findChildren<QPushButton*>()) {
                    const int offset = b->property("scriptOffset").toInt();
                    if (offset) b->setEnabled(services_.isEditing() && (offset<0 ? index>0 : index+1<instances.size()));
                }
                continue;
            }
            auto* group=new CollapsibleGroupBox(
                title,
                collapsedSections_.contains(extKey),
                [this, extKey](bool collapsed) {
                    if (collapsed) collapsedSections_.insert(extKey);
                    else collapsedSections_.erase(extKey);
                },
                content_);
            group->setObjectName(QString::fromStdString("Component_"+id.toString()));
            group->setToolTip(QString::fromStdString(id.toString()));
            auto* body = group->bodyWidget();
            auto* layout=group->bodyLayout();

            auto* form=new QFormLayout();
            configureInspectorForm(form);
            auto* enabled=new QCheckBox(body);
            enabled->setChecked(value.enabled);
            enabled->setEnabled(services_.isEditing());
            connect(enabled,&QCheckBox::toggled,this,[mutate,id](bool on){mutate("Enable Script Instance",[id,on](auto& scene,auto e,auto&){auto* s=scene.template getComponent<Scene::ScriptComponent>(e).find(id);if(!s)return false;s->enabled=on;return true;});});
            form->addRow(new ElidedPropertyLabel(Arc::Editor::I18n::translate("Enabled"), body), enabled);

            if(!declared&&!value.fields) {
                auto* source=new QComboBox(body);
                Arc::Editor::Theme::configureComboBox(source);
                source->setMaximumWidth(168);
                source->addItem(Arc::Editor::I18n::translate("None"),QString());
                for(const auto* record:assets_.findByType(Assets::AssetType::Script))
                {
                    if(!isUsableScriptRecord(record,assetRoot_))
                        continue;
                    source->addItem(QString::fromStdString(record->relativePath.generic_string()),QString::fromStdString(record->id.toString()));
                }
                const QString currentScriptId = QString::fromStdString(value.scriptAsset.toString());
                int selectedScriptIndex = value.scriptAsset.isValid() ? source->findData(currentScriptId) : 0;
                if(value.scriptAsset.isValid() && selectedScriptIndex < 0)
                {
                    source->addItem(
                        QString(Arc::Editor::I18n::translate("Missing (%1)")).arg(currentScriptId),
                        currentScriptId);
                    selectedScriptIndex = source->count() - 1;
                }
                source->setCurrentIndex(std::max(0,selectedScriptIndex));source->setEnabled(services_.isEditing());
                connect(source,&QComboBox::currentIndexChanged,this,[mutate,source,id](int){auto asset=Core::Uuid::parse(source->currentData().toString().toStdString()).value_or(Core::Uuid{});mutate("Change Script Component",[asset,id](auto& scene,auto e,auto&){auto* value=scene.template getComponent<Scene::ScriptComponent>(e).find(id);if(!value)return false;value->scriptAsset=asset;value->fields.reset();return true;});});
                form->addRow(new ElidedPropertyLabel(Arc::Editor::I18n::translate("Script"), body), source);
                addScriptParameterEditors(entity,*form,id);
            } else {
                auto candidate=value;
                const bool ready=declared&&Scripting::prepareScriptComponent(candidate,metadata,diagnostic);
                if(!ready) {auto* label=new QLabel(QString::fromStdString(diagnostic.empty()?"Component source is missing or invalid; instance fields are preserved.":diagnostic),body);label->setWordWrap(true);layout->addWidget(label);}
                else for(const auto& field:definition->fields) {
                    const auto json=fields.get(*candidate.fields,field.id).value();
                    const auto write=[mutate,fields,metadata,id,fieldId=field.id](std::string json){return mutate("Edit Component Field",[fields,metadata,id,fieldId,json](auto& scene,auto e,std::string& error){auto* value=scene.template getComponent<Scene::ScriptComponent>(e).find(id);if(!value)return false;auto candidate=*value;if(!Scripting::prepareScriptComponent(candidate,metadata,error)||!fields.set(*candidate.fields,fieldId,json,error))return false;*value=std::move(candidate);return true;});};
                    auto* row=new QWidget(body);auto* rowLayout=new QHBoxLayout(row);rowLayout->setContentsMargins(0,0,0,0);rowLayout->setSpacing(3);QWidget* control=nullptr;
                    if(field.type=="bool"){auto* check=new QCheckBox(row);check->setChecked(json=="true");connect(check,&QCheckBox::toggled,this,[write](bool on){write(on?"true":"false");});control=check;}
                    else if(field.type=="number"){auto* spin=new CompactDoubleSpinBox(row);spin->setProperty("noButtons",true);spin->setMaximumWidth(112);spin->setDecimals(3);spin->setRange(std::max(field.minimum,-1e12),std::min(field.maximum,1e12));spin->setValue(nlohmann::json::parse(json).get<double>());connect(spin,&QDoubleSpinBox::editingFinished,this,[spin,write]{write(nlohmann::json(spin->value()).dump());});control=spin;}
                    else {auto* edit=new QLineEdit(row);const bool string=field.type=="string"||field.type=="asset";edit->setText(QString::fromStdString(string?nlohmann::json::parse(json).get<std::string>():json));connect(edit,&QLineEdit::editingFinished,this,[edit,write,string,json]{const auto value=edit->text().toStdString();if(!write(string?nlohmann::json(value).dump():value))edit->setText(QString::fromStdString(string?nlohmann::json::parse(json).get<std::string>():json));});control=edit;}
                    control->setObjectName(QString::fromStdString("ComponentField_"+field.id));control->setEnabled(services_.isEditing());rowLayout->addWidget(control, 1);
                    auto* reset=new QPushButton(Arc::Editor::I18n::translate("Reset"),row);reset->setProperty("variant","ghost");reset->setFixedHeight(22);reset->setEnabled(services_.isEditing());rowLayout->addWidget(reset);connect(reset,&QPushButton::clicked,this,[write,initial=field.defaultJson]{write(initial);});
                    form->addRow(new ElidedPropertyLabel(QString::fromStdString(field.name), body), row);
                }
            }
            layout->addLayout(form);

            auto* actionRow = new QHBoxLayout();
            actionRow->setContentsMargins(0, 2, 0, 0);
            actionRow->setSpacing(2);
            const QColor iconColor = Arc::Editor::Theme::color(Arc::Editor::Theme::Colors::textSecondary);
            const auto makeIconAction = [body, iconColor](Arc::Editor::Icons::Id iconId, const QString& tip) {
                auto* btn = new QPushButton(body);
                btn->setIcon(Arc::Editor::Icons::icon(iconId, 12, iconColor));
                btn->setToolTip(tip);
                btn->setProperty("variant", "ghost");
                btn->setFixedSize(24, 24);
                btn->setAutoDefault(false);
                btn->setDefault(false);
                btn->setProperty("scriptAction",true);
                return btn;
            };
            for(const int offset:{-1,1}) {
                auto* button = makeIconAction(
                    offset < 0 ? Arc::Editor::Icons::Id::ChevronUp : Arc::Editor::Icons::Id::ChevronDown,
                    offset < 0 ? Arc::Editor::I18n::translate("Move Up") : Arc::Editor::I18n::translate("Move Down"));
                button->setProperty("scriptOffset",offset);
                button->setEnabled(services_.isEditing()&&(offset<0?index>0:index+1<instances.size()));
                actionRow->addWidget(button);
                connect(button,&QPushButton::clicked,this,[mutate,id,offset]{mutate("Reorder Script Instance",[id,offset](auto& scene,auto e,auto&){
                    auto& scripts=scene.template getComponent<Scene::ScriptComponent>(e);auto all=scripts.instances();
                    for(std::size_t i=0;i<all.size();++i)if(all[i]->instanceId==id){const int next=int(i)+offset;if(next<0||next>=int(all.size()))return false;std::swap(*all[i],*all[next]);return true;}return false;
                });});
            }
            auto* reload = makeIconAction(Arc::Editor::Icons::Id::Refresh, Arc::Editor::I18n::translate("Reload Instance"));
            reload->setEnabled(services_.isRunning()&&services_.projectContext());
            actionRow->addWidget(reload);
            connect(reload,&QPushButton::clicked,this,[this,id]{if(const auto* project=services_.projectContext())static_cast<void>(services_.reloadProjectScript(id,project->sessionId()));});
            actionRow->addStretch(1);

            group->setRemove(services_, entity, [mutate,id,componentCatalog]{mutate("Remove Component",[id,componentCatalog](auto& scene,auto e,std::string& error){
                auto& scripts=scene.template getComponent<Scene::ScriptComponent>(e);
                if(const auto* value=scripts.find(id);value&&value->fields)return componentCatalog.remove(scene,e,value->fields->type,error,id);
                if(scripts.instanceId==id){if(scripts.additional.empty())return scene.template removeComponent<Scene::ScriptComponent>(e);static_cast<Scene::ScriptInstance&>(scripts)=scripts.additional.front();scripts.additional.erase(scripts.additional.begin());return true;}
                return std::erase_if(scripts.additional,[&](auto& item){return item.instanceId==id;})!=0;
            });});
            layout->addLayout(actionRow);
            finishCard(extKey, group);
        }
    }
}

void InspectorPanel::addScriptComponent(Arc::Scene::Entity entity,Arc::Core::Uuid asset)
{
    using namespace Arc;const auto* record=assets_.find(asset);
    if(!record||record->type!=Assets::AssetType::Script||record->status==Assets::AssetImportStatus::Missing||record->status==Assets::AssetImportStatus::Failed)return;
    std::ifstream input(assetRoot_/record->relativePath);const std::string source(std::istreambuf_iterator<char>{input},{});
    const auto metadata=Scripting::parseScriptParameterSchema(source,record->relativePath.generic_string(),moduleProvider_);if(!metadata)return;
    std::vector<std::string> diagnostics;const auto catalog=Scripting::loadScriptComponentCatalog(assetRoot_,assets_,diagnostics,moduleProvider_);std::string error;
    static_cast<void>(Editor::executeLevelEdit(services_,"Add Component",[entity,asset,metadata,catalog](Scene::Scene& scene,auto&,std::string& error){
        if(!metadata.componentJson.empty()) {
            const auto type=nlohmann::json::parse(metadata.componentJson).at("id").get<std::string>();return catalog.attach(scene,entity,type,error);
        }
        Scene::ScriptInstance instance;instance.scriptAsset=asset;
        if(!scene.hasComponent<Scene::ScriptComponent>(entity))static_cast<Scene::ScriptInstance&>(scene.addComponent<Scene::ScriptComponent>(entity))=instance;
        else {auto& scripts=scene.getComponent<Scene::ScriptComponent>(entity);if(scripts.additional.size()>=63)return false;scripts.additional.push_back(instance);}
        return true;
    },error));
}
