#pragma once

#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Model.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/ModelCollision.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scene/Components.h>

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Arc::Editor
{
// Application-owned single-concurrency preview executor for model collision generation.
// - At most 1 preview runs at a time across the application.
// - Pending requests are coalesced to the latest request.
// - Closing a dialog cancels its request in O(1) without blocking UI or detaching threads.
// - Worker only computes previewModelCollision on an owner-thread-captured value snapshot
//   and never touches EditorServices, shared AssetRegistry, QObject, or GPU.
// - Results always marshal back to Qt main thread via QCoreApplication::instance() before
//   checking dialog/project validity.
// - Deterministically joined via shutdown() before QCoreApplication exits.
class ModelCollisionPreviewExecutor final
{
public:
    struct SourceSubmeshSummary final
    {
        std::size_t triangleCount = 0;
    };

    struct SourceMeshSummary final
    {
        Core::Uuid id;
        std::string nodeName;
        std::size_t vertexCount = 0;
        std::size_t triangleCount = 0;
        std::vector<SourceSubmeshSummary> submeshes;
    };

    struct SourceModelSummary final
    {
        bool loaded = false;
        std::vector<SourceMeshSummary> meshes;
    };

    struct SourceSummaryRequest final
    {
        std::uint64_t id = 0;
        std::filesystem::path assetsRoot;
        std::filesystem::path cacheRoot;
        Assets::AssetRecord recordSnapshot;
        std::shared_ptr<std::atomic<bool>> cancelled;
        std::function<void(SourceModelSummary)> onMainThread;
    };

    struct Request final
    {
        std::uint64_t id = 0;
        ModelCollisionContext context;
        ModelCollisionRequest request;
        std::shared_ptr<std::atomic<bool>> cancelled;
        std::function<void(ModelCollisionPreview)> onMainThread;
    };

    static ModelCollisionPreviewExecutor& instance()
    {
        static ModelCollisionPreviewExecutor executor;
        return executor;
    }

    ~ModelCollisionPreviewExecutor()
    {
        shutdown();
    }

    [[nodiscard]] std::uint64_t submit(Request request)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (shuttingDown_)
            return 0;

        if (!worker_.joinable())
            worker_ = std::thread([this]() { runLoop(); });

        const std::uint64_t id = ++nextId_;
        request.id = id;
        if (!request.cancelled)
            request.cancelled = std::make_shared<std::atomic<bool>>(false);

        if (pending_.has_value() && pending_->cancelled)
            pending_->cancelled->store(true, std::memory_order_release);
        pending_ = std::move(request);
        cv_.notify_one();
        return id;
    }

    [[nodiscard]] std::uint64_t submitSummary(SourceSummaryRequest request)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (shuttingDown_)
            return 0;

        if (!worker_.joinable())
            worker_ = std::thread([this]() { runLoop(); });

        const std::uint64_t id = ++nextId_;
        request.id = id;
        if (!request.cancelled)
            request.cancelled = std::make_shared<std::atomic<bool>>(false);

        if (pendingSummary_.has_value() && pendingSummary_->cancelled)
            pendingSummary_->cancelled->store(true, std::memory_order_release);
        pendingSummary_ = std::move(request);
        cv_.notify_one();
        return id;
    }

    void cancelSummary(const std::uint64_t requestId)
    {
        if (requestId == 0)
            return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (pendingSummary_.has_value() && pendingSummary_->id == requestId)
        {
            if (pendingSummary_->cancelled)
                pendingSummary_->cancelled->store(true, std::memory_order_release);
            pendingSummary_.reset();
        }
        if (activeId_ == requestId && activeCancelled_)
            activeCancelled_->store(true, std::memory_order_release);
    }

    void cancel(const std::uint64_t requestId)
    {
        if (requestId == 0)
            return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (pending_.has_value() && pending_->id == requestId)
        {
            if (pending_->cancelled)
                pending_->cancelled->store(true, std::memory_order_release);
            pending_.reset();
        }
        if (activeId_ == requestId && activeCancelled_)
            activeCancelled_->store(true, std::memory_order_release);
    }

    void shutdown()
    {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            shuttingDown_ = true;
            if (pendingSummary_.has_value())
            {
                if (pendingSummary_->cancelled)
                    pendingSummary_->cancelled->store(true, std::memory_order_release);
                pendingSummary_.reset();
            }
            if (pending_.has_value())
            {
                if (pending_->cancelled)
                    pending_->cancelled->store(true, std::memory_order_release);
                pending_.reset();
            }
            if (activeCancelled_)
                activeCancelled_->store(true, std::memory_order_release);
            toJoin = std::move(worker_);
        }
        cv_.notify_all();
        if (toJoin.joinable())
            toJoin.join();
    }

private:
    ModelCollisionPreviewExecutor() = default;
    ModelCollisionPreviewExecutor(const ModelCollisionPreviewExecutor&) = delete;
    ModelCollisionPreviewExecutor& operator=(const ModelCollisionPreviewExecutor&) = delete;

    static SourceModelSummary buildSummaryOnWorker(const SourceSummaryRequest& req)
    {
        SourceModelSummary summary;
        if (req.recordSnapshot.cachePath.empty())
            return summary;
        std::string loadError;
        auto loaded = Assets::loadModel(req.cacheRoot / req.recordSnapshot.cachePath, loadError);
        if (!loaded.has_value())
        {
            loadError.clear();
            loaded = Assets::loadCurrentModel(req.assetsRoot, req.cacheRoot, req.recordSnapshot, loadError);
        }
        if (!loaded.has_value())
            return summary;

        summary.loaded = true;
        summary.meshes.reserve(loaded->meshes.size());
        for (std::size_t i = 0; i < loaded->meshes.size(); ++i)
        {
            const auto& mesh = loaded->meshes[i];
            SourceMeshSummary entry;
            entry.id = mesh.id;
            entry.vertexCount = mesh.vertices.size();
            entry.triangleCount = mesh.indices.size() / 3;
            for (const auto& node : loaded->nodes)
            {
                if (node.mesh == static_cast<int>(i) && !node.name.empty())
                {
                    entry.nodeName = node.name;
                    break;
                }
            }
            entry.submeshes.reserve(mesh.submeshes.size());
            for (const auto& sub : mesh.submeshes)
                entry.submeshes.push_back({sub.indexCount / 3});
            summary.meshes.push_back(std::move(entry));
        }
        return summary;
    }

    void runLoop()
    {
        for (;;)
        {
            std::optional<SourceSummaryRequest> summaryReq;
            std::optional<Request> req;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() {
                    return shuttingDown_ || pendingSummary_.has_value() || pending_.has_value();
                });
                if (shuttingDown_)
                    return;
                if (pendingSummary_.has_value())
                {
                    summaryReq = std::move(pendingSummary_);
                    pendingSummary_.reset();
                    activeId_ = summaryReq->id;
                    activeCancelled_ = summaryReq->cancelled;
                }
                else
                {
                    req = std::move(pending_);
                    pending_.reset();
                    activeId_ = req->id;
                    activeCancelled_ = req->cancelled;
                }
            }

            if (summaryReq && (!summaryReq->cancelled || !summaryReq->cancelled->load(std::memory_order_acquire)))
            {
                SourceModelSummary summary = buildSummaryOnWorker(*summaryReq);
                if (!summaryReq->cancelled || !summaryReq->cancelled->load(std::memory_order_acquire))
                {
                    if (QCoreApplication* app = QCoreApplication::instance(); app != nullptr && summaryReq->onMainThread)
                    {
                        auto callback = std::move(summaryReq->onMainThread);
                        QMetaObject::invokeMethod(
                            app,
                            [cb = std::move(callback), res = std::move(summary)]() mutable {
                                cb(std::move(res));
                            },
                            Qt::QueuedConnection);
                    }
                }
            }
            else if (req && (!req->cancelled || !req->cancelled->load(std::memory_order_acquire)))
            {
                ModelCollisionPreview preview = previewModelCollision(req->context, req->request);
                if (!req->cancelled || !req->cancelled->load(std::memory_order_acquire))
                {
                    if (QCoreApplication* app = QCoreApplication::instance(); app != nullptr && req->onMainThread)
                    {
                        auto callback = std::move(req->onMainThread);
                        QMetaObject::invokeMethod(
                            app,
                            [cb = std::move(callback), res = std::move(preview)]() mutable {
                                cb(std::move(res));
                            },
                            Qt::QueuedConnection);
                    }
                }
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                activeId_ = 0;
                activeCancelled_.reset();
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::thread worker_;
    bool shuttingDown_ = false;
    std::uint64_t nextId_ = 0;
    std::uint64_t activeId_ = 0;
    std::shared_ptr<std::atomic<bool>> activeCancelled_;
    std::optional<SourceSummaryRequest> pendingSummary_;
    std::optional<Request> pending_;
};

class ModelCollisionDialog final : public QDialog
{
public:
    using WireframePreviewCallback = std::function<void(std::vector<Arc::Physics::DebugLine>)>;

    ModelCollisionDialog(
        EditorServices& services,
        const Project::ProjectContext& project,
        Assets::AssetRegistry& assets,
        Scene::Entity entity,
        std::function<bool()> isSessionValid,
        std::function<void(bool)> onScanPause,
        WireframePreviewCallback onWireframePreview,
        std::function<void()> onCommitted,
        QWidget* parent = nullptr)
        : QDialog(parent)
        , services_(services)
        , project_(project)
        , assets_(assets)
        , entity_(entity)
        , isSessionValid_(std::move(isSessionValid))
        , onScanPause_(std::move(onScanPause))
        , onWireframePreview_(std::move(onWireframePreview))
        , onCommitted_(std::move(onCommitted))
    {
        setWindowTitle(I18n::translate("Generate 3D Collision from Model"));
        setModal(true);
        resize(700, 620);

        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(12, 12, 12, 12);
        root->setSpacing(8);

        // Target entity header
        const QString entityName = services_.editScene().isAlive(entity_)
            ? QString::fromStdString(std::string(services_.editScene().entityName(entity_)))
            : I18n::translate("Invalid Entity");
        auto* targetLabel = new QLabel(
            QString(I18n::translate("Target Entity: %1")).arg(entityName),
            this);
        root->addWidget(targetLabel);

        // Source / Mesh / Submesh / Shape / Parameters form
        auto* form = new QFormLayout();
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(6);

        sourceCombo_ = new QComboBox(this);
        sourceCombo_->setObjectName("ModelCollisionSource");
        Theme::configureComboBox(sourceCombo_);
        form->addRow(new QLabel(I18n::translate("Source Model"), this), sourceCombo_);

        meshCombo_ = new QComboBox(this);
        meshCombo_->setObjectName("ModelCollisionMesh");
        Theme::configureComboBox(meshCombo_);
        form->addRow(new QLabel(I18n::translate("Mesh"), this), meshCombo_);

        submeshCombo_ = new QComboBox(this);
        submeshCombo_->setObjectName("ModelCollisionSubmesh");
        Theme::configureComboBox(submeshCombo_);
        form->addRow(new QLabel(I18n::translate("Submesh / Primitive"), this), submeshCombo_);

        shapeCombo_ = new QComboBox(this);
        shapeCombo_->setObjectName("ModelCollisionShape");
        Theme::configureComboBox(shapeCombo_);
        shapeCombo_->addItem(
            I18n::translate("Box"),
            static_cast<int>(ModelCollisionShape::NativeBox));
        shapeCombo_->addItem(
            I18n::translate("Sphere"),
            static_cast<int>(ModelCollisionShape::Sphere));
        shapeCombo_->addItem(
            I18n::translate("Capsule"),
            static_cast<int>(ModelCollisionShape::Capsule));
        shapeCombo_->addItem(
            I18n::translate("Convex Hull"),
            static_cast<int>(ModelCollisionShape::ConvexHull));
        shapeCombo_->addItem(
            I18n::translate("Static Mesh"),
            static_cast<int>(ModelCollisionShape::StaticMesh));
        form->addRow(new QLabel(I18n::translate("Collision Shape"), this), shapeCombo_);

        thicknessSpin_ = new QDoubleSpinBox(this);
        thicknessSpin_->setProperty("noButtons", true);
        thicknessSpin_->setDecimals(3);
        thicknessSpin_->setRange(0.01, 10000.0);
        thicknessSpin_->setSingleStep(0.01);
        thicknessSpin_->setValue(0.02);
        thicknessSpin_->setMaximumWidth(112);
        form->addRow(new QLabel(I18n::translate("Min Box Thickness"), this), thicknessSpin_);

        root->addLayout(form);

        // Read-only Preview section
        auto* previewTitle = new QLabel(I18n::translate("Collision Preview"), this);
        root->addWidget(previewTitle);

        previewText_ = new QPlainTextEdit(this);
        previewText_->setObjectName("ModelCollisionPreview");
        previewText_->setReadOnly(true);
        previewText_->setMinimumHeight(130);
        root->addWidget(previewText_, 1);

        // Read-only Results section
        auto* resultsTitle = new QLabel(I18n::translate("Generation Results"), this);
        root->addWidget(resultsTitle);

        resultsText_ = new QPlainTextEdit(this);
        resultsText_->setObjectName("ModelCollisionResults");
        resultsText_->setReadOnly(true);
        resultsText_->setMinimumHeight(90);
        resultsText_->setPlainText(I18n::translate("Not committed yet. Review the preview before generating."));
        root->addWidget(resultsText_, 1);

        // Bottom action bar
        auto* buttonRow = new QHBoxLayout();
        buttonRow->setContentsMargins(0, 0, 0, 0);
        buttonRow->setSpacing(8);
        buttonRow->addStretch(1);

        closeButton_ = new QPushButton(I18n::translate("Close"), this);
        confirmButton_ = new QPushButton(I18n::translate("Generate Collision"), this);
        confirmButton_->setObjectName("ModelCollisionConfirm");
        confirmButton_->setProperty("variant", "primary");
        confirmButton_->setEnabled(false);

        buttonRow->addWidget(closeButton_);
        buttonRow->addWidget(confirmButton_);
        root->addLayout(buttonRow);

        for (QPushButton* btn : findChildren<QPushButton*>())
        {
            btn->setAutoDefault(false);
            btn->setDefault(false);
        }

        populateSources();
        updateThicknessEnabled();

        connect(sourceCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            loadMeshesForCurrentSourceAsync();
        });
        connect(meshCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            populateSubmeshesForCurrentMesh();
            scheduleAsyncPreview();
        });
        connect(submeshCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            scheduleAsyncPreview();
        });
        connect(shapeCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            updateThicknessEnabled();
            scheduleAsyncPreview();
        });
        connect(thicknessSpin_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
            scheduleAsyncPreview();
        });
        connect(confirmButton_, &QPushButton::clicked, this, [this]() { executeCommit(); });
        connect(closeButton_, &QPushButton::clicked, this, [this]() { reject(); });

        loadMeshesForCurrentSourceAsync();
    }

    ~ModelCollisionDialog() override
    {
        cancelPendingSummary();
        cancelPendingPreview();
        clearWireframePreview();
    }

    void reject() override
    {
        if (committing_)
            return;
        closed_ = true;
        cancelPendingSummary();
        cancelPendingPreview();
        clearWireframePreview();
        QDialog::reject();
    }

    [[nodiscard]] bool isBusy() const noexcept { return sourceLoading_ || previewBusy_ || committing_; }
    [[nodiscard]] std::uint64_t previewGeneration() const noexcept { return previewGeneration_; }
    [[nodiscard]] std::uint64_t completedPreviewGeneration() const noexcept { return completedPreviewGeneration_; }
    [[nodiscard]] bool hasValidPreview() const noexcept { return latestPreview_.has_value() && static_cast<bool>(*latestPreview_); }
    [[nodiscard]] bool committed() const noexcept { return committed_; }
    [[nodiscard]] ModelCollisionError lastCommandError() const noexcept { return lastCommandError_; }
    [[nodiscard]] const std::filesystem::path& lastResourceRelativePath() const noexcept { return lastResourceRelativePath_; }

    static QString localizedErrorLabel(const ModelCollisionError error)
    {
        switch (error)
        {
        case ModelCollisionError::None: return I18n::translate("None");
        case ModelCollisionError::InvalidContext: return I18n::translate("Invalid Context");
        case ModelCollisionError::InvalidSource: return I18n::translate("Invalid Source");
        case ModelCollisionError::InvalidGeometry: return I18n::translate("Invalid Geometry");
        case ModelCollisionError::UnsupportedPhysics: return I18n::translate("Unsupported Physics");
        case ModelCollisionError::Stale: return I18n::translate("Stale Preview");
        case ModelCollisionError::IoError: return I18n::translate("I/O Error");
        }
        return I18n::translate("Unknown Error");
    }

    static QString formatByteSize(const std::size_t bytes)
    {
        if (bytes < 1024ULL)
            return QStringLiteral("%1 B").arg(static_cast<qulonglong>(bytes));
        if (bytes < 1024ULL * 1024ULL)
            return QStringLiteral("%1 KiB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
        return QStringLiteral("%1 MiB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 2);
    }

private:
    void cancelPendingSummary()
    {
        ++sourceGeneration_;
        sourceLoading_ = false;
        if (activeSummaryRequestId_ != 0)
        {
            ModelCollisionPreviewExecutor::instance().cancelSummary(activeSummaryRequestId_);
            activeSummaryRequestId_ = 0;
        }
    }

    void cancelPendingPreview()
    {
        ++previewGeneration_;
        previewBusy_ = false;
        if (activePreviewRequestId_ != 0)
        {
            ModelCollisionPreviewExecutor::instance().cancel(activePreviewRequestId_);
            activePreviewRequestId_ = 0;
        }
    }

    void clearWireframePreview()
    {
        if (onWireframePreview_)
            onWireframePreview_({});
    }

    [[nodiscard]] static bool shapeUsesThickness(const ModelCollisionShape shape) noexcept
    {
        return shape == ModelCollisionShape::BoundingBox
            || shape == ModelCollisionShape::NativeBox;
    }

    [[nodiscard]] static bool isNativeColliderShape(const Scene::Collider3DComponent& col) noexcept
    {
        return col.shape == 0 || col.shape == 1 || col.shape == 2;
    }

    [[nodiscard]] static QString formatPrimitiveStorageLine(const Scene::Collider3DComponent& col)
    {
        if (col.shape == 0)
        {
            return QString(I18n::translate("Storage: Box Collider3D (%1 × %2 × %3 m)"))
                .arg(static_cast<double>(col.size.x), 0, 'f', 3)
                .arg(static_cast<double>(col.size.y), 0, 'f', 3)
                .arg(static_cast<double>(col.size.z), 0, 'f', 3);
        }
        if (col.shape == 1)
        {
            return QString(I18n::translate("Storage: Sphere Collider3D (radius %1 m)"))
                .arg(static_cast<double>(col.radius), 0, 'f', 3);
        }
        return QString(I18n::translate("Storage: Capsule Collider3D (radius %1 m, half-height %2 m)"))
            .arg(static_cast<double>(col.radius), 0, 'f', 3)
            .arg(static_cast<double>(col.halfHeight), 0, 'f', 3);
    }

    [[nodiscard]] static QString formatPrimitiveResultLine(const Scene::Collider3DComponent& col)
    {
        if (col.shape == 0)
        {
            return QString(I18n::translate("Box: %1 × %2 × %3 m, Offset (%4, %5, %6)"))
                .arg(static_cast<double>(col.size.x), 0, 'f', 3)
                .arg(static_cast<double>(col.size.y), 0, 'f', 3)
                .arg(static_cast<double>(col.size.z), 0, 'f', 3)
                .arg(static_cast<double>(col.offset.x), 0, 'f', 3)
                .arg(static_cast<double>(col.offset.y), 0, 'f', 3)
                .arg(static_cast<double>(col.offset.z), 0, 'f', 3);
        }
        if (col.shape == 1)
        {
            return QString(I18n::translate("Sphere: radius %1 m, Offset (%2, %3, %4)"))
                .arg(static_cast<double>(col.radius), 0, 'f', 3)
                .arg(static_cast<double>(col.offset.x), 0, 'f', 3)
                .arg(static_cast<double>(col.offset.y), 0, 'f', 3)
                .arg(static_cast<double>(col.offset.z), 0, 'f', 3);
        }
        return QString(I18n::translate("Capsule: radius %1 m, half-height %2 m, Offset (%3, %4, %5)"))
            .arg(static_cast<double>(col.radius), 0, 'f', 3)
            .arg(static_cast<double>(col.halfHeight), 0, 'f', 3)
            .arg(static_cast<double>(col.offset.x), 0, 'f', 3)
            .arg(static_cast<double>(col.offset.y), 0, 'f', 3)
            .arg(static_cast<double>(col.offset.z), 0, 'f', 3);
    }

    void updateThicknessEnabled()
    {
        if (thicknessSpin_ != nullptr)
            thicknessSpin_->setEnabled(shapeUsesThickness(currentShape()) && !committing_);
    }

    [[nodiscard]] ModelCollisionShape currentShape() const
    {
        const int raw = shapeCombo_ != nullptr ? shapeCombo_->currentData().toInt() : 0;
        return static_cast<ModelCollisionShape>(raw);
    }

    void populateSources()
    {
        const QSignalBlocker blocker(sourceCombo_);
        sourceCombo_->clear();
        sourceCombo_->addItem(I18n::translate("Current MeshRenderer"), QString{});

        std::vector<const Assets::AssetRecord*> models = assets_.findByType(Assets::AssetType::Model);
        std::sort(models.begin(), models.end(), [](const Assets::AssetRecord* a, const Assets::AssetRecord* b) {
            return a->relativePath.generic_string() < b->relativePath.generic_string();
        });
        for (const Assets::AssetRecord* record : models)
        {
            if (record == nullptr || record->status != Assets::AssetImportStatus::Ready)
                continue;
            sourceCombo_->addItem(
                QString::fromStdWString(record->relativePath.wstring()),
                QString::fromStdString(record->id.toString()));
        }
        Theme::formatAssetComboLabels(sourceCombo_, 1);
    }

    [[nodiscard]] const Assets::AssetRecord* resolveSelectedModelRecord(Core::Uuid* outPreferredMesh = nullptr) const
    {
        if (outPreferredMesh != nullptr)
            *outPreferredMesh = {};
        if (sourceCombo_ == nullptr)
            return nullptr;

        const QString sourceUuidStr = sourceCombo_->currentData().toString();
        if (sourceUuidStr.isEmpty())
        {
            if (services_.editScene().isAlive(entity_)
                && services_.editScene().hasComponent<Scene::MeshRendererComponent>(entity_))
            {
                const auto& mr = services_.editScene().getComponent<Scene::MeshRendererComponent>(entity_);
                if (mr.meshAsset.isValid())
                {
                    if (outPreferredMesh != nullptr)
                        *outPreferredMesh = mr.meshAsset;
                    return Assets::modelResourceOwner(assets_, mr.meshAsset);
                }
            }
            return nullptr;
        }

        const auto parsed = Core::Uuid::parse(sourceUuidStr.toStdString());
        if (!parsed.has_value())
            return nullptr;
        return assets_.find(*parsed);
    }

    void loadMeshesForCurrentSourceAsync()
    {
        if (closed_ || committing_)
            return;

        cancelPendingSummary();
        cancelPendingPreview();
        const std::uint64_t generation = sourceGeneration_;
        loadedSummary_ = {};
        latestPreview_.reset();
        clearWireframePreview();

        Core::Uuid preferredMesh{};
        const Assets::AssetRecord* record = resolveSelectedModelRecord(&preferredMesh);
        if (record == nullptr || record->cachePath.empty())
        {
            applyLoadedSourceSummary({}, preferredMesh);
            scheduleAsyncPreview();
            return;
        }

        if (isSessionValid_ && !isSessionValid_())
        {
            applyLoadedSourceSummary({}, preferredMesh);
            previewText_->setPlainText(I18n::translate("Project session changed or editor is not in Edit mode."));
            return;
        }

        sourceLoading_ = true;
        meshCombo_->setEnabled(false);
        submeshCombo_->setEnabled(false);
        confirmButton_->setEnabled(false);
        previewText_->setPlainText(I18n::translate("Loading model meshes..."));

        QPointer<QDialog> guard(this);
        ModelCollisionPreviewExecutor::SourceSummaryRequest req;
        req.assetsRoot = project_.assetsPath();
        req.cacheRoot = project_.cachePath();
        req.recordSnapshot = *record;
        req.onMainThread = [this, guard, generation, preferredMesh](ModelCollisionPreviewExecutor::SourceModelSummary summary) {
            if (!guard || closed_)
                return;
            if (generation != sourceGeneration_)
                return;
            sourceLoading_ = false;
            activeSummaryRequestId_ = 0;
            if (isSessionValid_ && !isSessionValid_())
            {
                loadedSummary_ = {};
                confirmButton_->setEnabled(false);
                clearWireframePreview();
                previewText_->setPlainText(I18n::translate("Project session changed; preview discarded."));
                return;
            }
            applyLoadedSourceSummary(std::move(summary), preferredMesh);
            scheduleAsyncPreview();
        };

        activeSummaryRequestId_ = ModelCollisionPreviewExecutor::instance().submitSummary(std::move(req));
        if (activeSummaryRequestId_ == 0)
        {
            sourceLoading_ = false;
            applyLoadedSourceSummary({}, preferredMesh);
            previewText_->setPlainText(I18n::translate("Preview executor is shutting down."));
        }
    }

    void applyLoadedSourceSummary(
        ModelCollisionPreviewExecutor::SourceModelSummary summary,
        const Core::Uuid preferredMesh)
    {
        const QSignalBlocker blocker(meshCombo_);
        meshCombo_->clear();
        loadedSummary_ = std::move(summary);

        if (!loadedSummary_.loaded || loadedSummary_.meshes.empty())
        {
            meshCombo_->addItem(I18n::translate("None"), QString{});
            meshCombo_->setEnabled(false);
            submeshCombo_->setEnabled(!committing_);
            populateSubmeshesForCurrentMesh();
            return;
        }

        const bool usingCurrentMeshRenderer = sourceCombo_->currentData().toString().isEmpty();
        int preferredIndex = 0;
        for (std::size_t i = 0; i < loadedSummary_.meshes.size(); ++i)
        {
            const auto& mesh = loadedSummary_.meshes[i];
            const QString label = mesh.nodeName.empty()
                ? QStringLiteral("Mesh #%1 (%2v / %3t)")
                      .arg(i)
                      .arg(mesh.vertexCount)
                      .arg(mesh.triangleCount)
                : QStringLiteral("%1 (#%2, %3v / %4t)")
                      .arg(QString::fromStdString(mesh.nodeName))
                      .arg(i)
                      .arg(mesh.vertexCount)
                      .arg(mesh.triangleCount);
            meshCombo_->addItem(label, QString::fromStdString(mesh.id.toString()));
            if (preferredMesh.isValid() && mesh.id == preferredMesh)
                preferredIndex = static_cast<int>(i);
        }
        meshCombo_->setCurrentIndex(preferredIndex);
        meshCombo_->setEnabled(!usingCurrentMeshRenderer && !committing_);
        submeshCombo_->setEnabled(!committing_);
        populateSubmeshesForCurrentMesh();
    }

    void populateSubmeshesForCurrentMesh()
    {
        const QSignalBlocker blocker(submeshCombo_);
        submeshCombo_->clear();
        submeshCombo_->addItem(I18n::translate("All Primitives"), -1);

        if (!loadedSummary_.loaded)
            return;

        const QString meshUuidStr = meshCombo_->currentData().toString();
        const auto parsedMesh = Core::Uuid::parse(meshUuidStr.toStdString());
        if (!parsedMesh.has_value())
            return;

        for (const auto& mesh : loadedSummary_.meshes)
        {
            if (mesh.id != *parsedMesh)
                continue;
            for (std::size_t i = 0; i < mesh.submeshes.size(); ++i)
            {
                const auto& sub = mesh.submeshes[i];
                const QString label = QString(I18n::translate("Primitive #%1 (%2 tris)"))
                    .arg(i)
                    .arg(sub.triangleCount);
                submeshCombo_->addItem(label, static_cast<int>(i));
            }
            break;
        }
        submeshCombo_->setCurrentIndex(0);
    }

    [[nodiscard]] ModelCollisionRequest buildCurrentRequest() const
    {
        ModelCollisionRequest req;
        req.entity = entity_;
        req.shape = currentShape();
        req.submesh = submeshCombo_ != nullptr ? submeshCombo_->currentData().toInt() : -1;
        req.minimumBoxThickness = static_cast<float>(thicknessSpin_ != nullptr ? thicknessSpin_->value() : 0.02);
        req.sourceToCollider = glm::mat4(1.0F);

        const QString sourceUuidStr = sourceCombo_ != nullptr ? sourceCombo_->currentData().toString() : QString{};
        if (!sourceUuidStr.isEmpty())
        {
            if (const auto modelId = Core::Uuid::parse(sourceUuidStr.toStdString()))
                req.model = *modelId;
            const QString meshUuidStr = meshCombo_ != nullptr ? meshCombo_->currentData().toString() : QString{};
            if (!meshUuidStr.isEmpty())
            {
                if (const auto meshId = Core::Uuid::parse(meshUuidStr.toStdString()))
                    req.mesh = *meshId;
            }
        }
        return req;
    }

    void scheduleAsyncPreview()
    {
        if (closed_ || committing_ || sourceLoading_)
            return;

        cancelPendingPreview();
        const std::uint64_t generation = previewGeneration_;
        previewBusy_ = true;
        latestPreview_.reset();
        confirmButton_->setEnabled(false);
        clearWireframePreview();
        previewText_->setPlainText(I18n::translate("Generating collision preview..."));

        if (isSessionValid_ && !isSessionValid_())
        {
            previewBusy_ = false;
            completedPreviewGeneration_ = generation;
            previewText_->setPlainText(I18n::translate("Project session changed or editor is not in Edit mode."));
            return;
        }

        // Capture full value snapshot strictly on the owner (Qt main) thread.
        ModelCollisionContext contextSnapshot = captureModelCollisionContext(services_, project_, assets_);
        ModelCollisionRequest request = buildCurrentRequest();

        QPointer<QDialog> guard(this);
        ModelCollisionPreviewExecutor::Request execReq;
        execReq.context = std::move(contextSnapshot);
        execReq.request = std::move(request);
        execReq.onMainThread = [this, guard, generation](ModelCollisionPreview preview) {
            if (!guard || closed_)
                return;
            if (generation != previewGeneration_)
                return;
            if (isSessionValid_ && !isSessionValid_())
            {
                previewBusy_ = false;
                completedPreviewGeneration_ = generation;
                latestPreview_.reset();
                confirmButton_->setEnabled(false);
                clearWireframePreview();
                previewText_->setPlainText(I18n::translate("Project session changed; preview discarded."));
                return;
            }
            applyPreviewResult(std::move(preview), generation);
        };

        activePreviewRequestId_ = ModelCollisionPreviewExecutor::instance().submit(std::move(execReq));
        if (activePreviewRequestId_ == 0)
        {
            previewBusy_ = false;
            completedPreviewGeneration_ = generation;
            previewText_->setPlainText(I18n::translate("Preview executor is shutting down."));
        }
    }

    void applyPreviewResult(ModelCollisionPreview preview, const std::uint64_t generation)
    {
        previewBusy_ = false;
        completedPreviewGeneration_ = generation;
        activePreviewRequestId_ = 0;

        QStringList lines;
        if (static_cast<bool>(preview))
        {
            lines << QString(I18n::translate("Status: Ready (%1)"))
                         .arg(I18n::translate("Preview Valid"));
            if (!preview.message.empty())
            {
                lines << QString(I18n::translate("Detail: %1"))
                             .arg(QString::fromStdString(preview.message));
            }
        }
        else
        {
            lines << QString(I18n::translate("Status: Error [%1]"))
                         .arg(localizedErrorLabel(preview.error));
            if (!preview.message.empty())
            {
                lines << QString(I18n::translate("Detail: %1"))
                             .arg(QString::fromStdString(preview.message));
            }
        }

        lines << QString(I18n::translate("Input Geometry: %1 vertices, %2 triangles (%3 zero-area discarded)"))
                     .arg(static_cast<qulonglong>(preview.inputVertices))
                     .arg(static_cast<qulonglong>(preview.inputTriangles))
                     .arg(static_cast<qulonglong>(preview.discardedTriangles));
        lines << QString(I18n::translate("Timings: generation %1 ms, physics preflight %2 ms"))
                     .arg(preview.generationMilliseconds, 0, 'f', 2)
                     .arg(preview.preflightMilliseconds, 0, 'f', 2);

        if (preview.hullReport.outputVertices > 0)
        {
            if (preview.hullReport.vertexLimitReached)
            {
                lines << QString(I18n::translate(
                             "Convex Hull Budget: Simplified to vertex budget (%1 unique input -> %2 final vertices, max outside error %3 m; approximation may sit slightly inside the source mesh)"))
                             .arg(static_cast<qulonglong>(preview.hullReport.inputVertices))
                             .arg(static_cast<qulonglong>(preview.hullReport.outputVertices))
                             .arg(static_cast<double>(preview.hullReport.maxError), 0, 'f', 4);
            }
            else if (static_cast<bool>(preview))
            {
                lines << QString(I18n::translate(
                             "Convex Hull: %1 final vertices (from %2 unique input vertices)"))
                             .arg(static_cast<qulonglong>(preview.hullReport.outputVertices))
                             .arg(static_cast<qulonglong>(preview.hullReport.inputVertices));
            }
        }

        const bool nativeFitPreview = preview.resourceRelativePath.empty()
            && static_cast<bool>(preview)
            && isNativeColliderShape(preview.collider);
        if (!preview.resourceRelativePath.empty())
        {
            lines << QString(I18n::translate("Target Resource: %1 (%2, excludes .meta sidecar)"))
                         .arg(QString::fromStdWString(preview.resourceRelativePath.wstring()))
                         .arg(formatByteSize(preview.resourceBytes));
        }
        else if (nativeFitPreview)
        {
            lines << formatPrimitiveStorageLine(preview.collider);
            lines << QString(I18n::translate("Offset: (%1, %2, %3)"))
                         .arg(static_cast<double>(preview.collider.offset.x), 0, 'f', 3)
                         .arg(static_cast<double>(preview.collider.offset.y), 0, 'f', 3)
                         .arg(static_cast<double>(preview.collider.offset.z), 0, 'f', 3);
        }
        else if (static_cast<bool>(preview))
        {
            lines << QString(I18n::translate("Storage: Embedded in Collider3D (%1 hull points)"))
                         .arg(static_cast<qulonglong>(preview.collider.points.size()));
        }

        lines << (nativeFitPreview
            ? I18n::translate("Note: Undo restores the previous Collider3D component directly; no external .arccollision file is created.")
            : I18n::translate("Note: Undo only restores the Collider3D component; generated .arccollision resource files are retained."));
        previewText_->setPlainText(lines.join('\n'));

        latestPreview_ = std::move(preview);
        const bool canConfirm = !committing_
            && latestPreview_.has_value()
            && static_cast<bool>(*latestPreview_)
            && (!isSessionValid_ || isSessionValid_());
        confirmButton_->setEnabled(canConfirm);

        if (canConfirm && latestPreview_->geometry)
            emitWireframePreview(*latestPreview_->geometry);
        else
            clearWireframePreview();
    }

    void emitWireframePreview(const Physics::TriangleMesh& mesh)
    {
        if (!onWireframePreview_ || !services_.editScene().isAlive(entity_))
            return;

        const glm::mat4 world = services_.editScene().worldTransform(entity_);
        std::vector<Physics::DebugLine> lines;
        const std::size_t triCount = mesh.indices.size() / 3;
        constexpr std::size_t kMaxPreviewEdges = 12000;
        const std::size_t triStep = triCount > (kMaxPreviewEdges / 3)
            ? std::max<std::size_t>(1, triCount / (kMaxPreviewEdges / 3))
            : 1;

        std::unordered_set<std::uint64_t> seenEdges;
        seenEdges.reserve(std::min<std::size_t>(triCount * 3, kMaxPreviewEdges));
        const glm::vec4 wireColor{0.25F, 0.92F, 0.65F, 1.0F};

        auto addEdge = [&](std::uint32_t a, std::uint32_t b) {
            if (a >= mesh.vertices.size() || b >= mesh.vertices.size() || a == b)
                return;
            const std::uint32_t lo = std::min(a, b);
            const std::uint32_t hi = std::max(a, b);
            const std::uint64_t key = (static_cast<std::uint64_t>(lo) << 32) | static_cast<std::uint64_t>(hi);
            if (!seenEdges.insert(key).second)
                return;
            const glm::vec3 wa = glm::vec3(world * glm::vec4(mesh.vertices[lo], 1.0F));
            const glm::vec3 wb = glm::vec3(world * glm::vec4(mesh.vertices[hi], 1.0F));
            lines.push_back({wa, wb, wireColor, Scene::PhysicsBackend::Jolt});
        };

        for (std::size_t t = 0; t < triCount && lines.size() < kMaxPreviewEdges; t += triStep)
        {
            const std::uint32_t i0 = mesh.indices[t * 3 + 0];
            const std::uint32_t i1 = mesh.indices[t * 3 + 1];
            const std::uint32_t i2 = mesh.indices[t * 3 + 2];
            addEdge(i0, i1);
            addEdge(i1, i2);
            addEdge(i2, i0);
        }

        onWireframePreview_(std::move(lines));
    }

    void setControlsEnabled(const bool enabled)
    {
        sourceCombo_->setEnabled(enabled);
        const bool usingCurrentMeshRenderer = sourceCombo_->currentData().toString().isEmpty();
        meshCombo_->setEnabled(enabled && !sourceLoading_ && !usingCurrentMeshRenderer && loadedSummary_.loaded && !loadedSummary_.meshes.empty());
        submeshCombo_->setEnabled(enabled && !sourceLoading_);
        shapeCombo_->setEnabled(enabled);
        thicknessSpin_->setEnabled(enabled && shapeUsesThickness(currentShape()));
        closeButton_->setEnabled(enabled);
    }

    void executeCommit()
    {
        if (committing_ || previewBusy_ || !latestPreview_.has_value() || !static_cast<bool>(*latestPreview_))
            return;
        if (isSessionValid_ && !isSessionValid_())
        {
            lastCommandError_ = ModelCollisionError::InvalidContext;
            resultsText_->setPlainText(
                QString(I18n::translate("Generation failed [%1]: %2"))
                    .arg(localizedErrorLabel(ModelCollisionError::InvalidContext))
                    .arg(I18n::translate("Project session changed or editor is not in Edit mode.")));
            return;
        }

        committing_ = true;
        setControlsEnabled(false);
        confirmButton_->setEnabled(false);
        resultsText_->setPlainText(I18n::translate("Generating and applying collision..."));

        if (onScanPause_)
            onScanPause_(true);

        auto status = std::make_shared<ModelCollisionCommandStatus>();
        const ModelCollisionPreview committedPreview = *latestPreview_;
        const bool applied = services_.executeCommand(
            std::make_unique<GenerateModelCollisionCommand>(project_, assets_, committedPreview, status));

        if (onScanPause_)
            onScanPause_(false);

        committing_ = false;
        setControlsEnabled(true);

        if (applied)
        {
            committed_ = true;
            lastCommandError_ = ModelCollisionError::None;
            lastResourceRelativePath_ = committedPreview.resourceRelativePath;
            clearWireframePreview();

            QStringList resultLines;
            resultLines << I18n::translate("Collision generated and applied to Collider3D.");
            const bool nativeFitCommit = committedPreview.resourceRelativePath.empty()
                && isNativeColliderShape(committedPreview.collider);
            if (!committedPreview.resourceRelativePath.empty())
            {
                resultLines << QString(I18n::translate("Resource: %1 (%2)"))
                                   .arg(QString::fromStdWString(committedPreview.resourceRelativePath.wstring()))
                                   .arg(formatByteSize(committedPreview.resourceBytes));
            }
            else if (nativeFitCommit)
            {
                resultLines << formatPrimitiveResultLine(committedPreview.collider);
            }
            else
            {
                resultLines << QString(I18n::translate("Embedded Points: %1"))
                                   .arg(static_cast<qulonglong>(committedPreview.collider.points.size()));
            }
            if (committedPreview.hullReport.vertexLimitReached)
            {
                resultLines << QString(I18n::translate("Hull Simplified to Budget: %1 final vertices (max error %2 m)"))
                                   .arg(static_cast<qulonglong>(committedPreview.hullReport.outputVertices))
                                   .arg(static_cast<double>(committedPreview.hullReport.maxError), 0, 'f', 4);
            }
            resultLines << (nativeFitCommit
                ? I18n::translate("Undo restores the previous Collider3D component directly; no external .arccollision file was created.")
                : I18n::translate("Undo restores the previous Collider3D component while keeping generated resource files."));
            resultsText_->setPlainText(resultLines.join('\n'));

            if (onCommitted_)
                onCommitted_();
            // Refresh preview state after applying so Confirm reflects fresh state
            scheduleAsyncPreview();
        }
        else
        {
            lastCommandError_ = status ? status->error : ModelCollisionError::InvalidContext;
            const QString detail = (status && !status->message.empty())
                ? QString::fromStdString(status->message)
                : I18n::translate("Collision command could not be applied.");
            resultsText_->setPlainText(
                QString(I18n::translate("Generation failed [%1]\nDetail: %2"))
                    .arg(localizedErrorLabel(lastCommandError_))
                    .arg(detail));
            confirmButton_->setEnabled(false);
        }
    }

    EditorServices& services_;
    const Project::ProjectContext& project_;
    Assets::AssetRegistry& assets_;
    Scene::Entity entity_;
    std::function<bool()> isSessionValid_;
    std::function<void(bool)> onScanPause_;
    WireframePreviewCallback onWireframePreview_;
    std::function<void()> onCommitted_;

    ModelCollisionPreviewExecutor::SourceModelSummary loadedSummary_;
    std::optional<ModelCollisionPreview> latestPreview_;
    std::uint64_t sourceGeneration_ = 0;
    std::uint64_t activeSummaryRequestId_ = 0;
    bool sourceLoading_ = false;
    std::uint64_t previewGeneration_ = 0;
    std::uint64_t completedPreviewGeneration_ = 0;
    std::uint64_t activePreviewRequestId_ = 0;
    bool previewBusy_ = false;
    bool committing_ = false;
    bool committed_ = false;
    bool closed_ = false;
    ModelCollisionError lastCommandError_ = ModelCollisionError::None;
    std::filesystem::path lastResourceRelativePath_;

    QComboBox* sourceCombo_ = nullptr;
    QComboBox* meshCombo_ = nullptr;
    QComboBox* submeshCombo_ = nullptr;
    QComboBox* shapeCombo_ = nullptr;
    QDoubleSpinBox* thicknessSpin_ = nullptr;
    QPlainTextEdit* previewText_ = nullptr;
    QPlainTextEdit* resultsText_ = nullptr;
    QPushButton* confirmButton_ = nullptr;
    QPushButton* closeButton_ = nullptr;
};
} // namespace Arc::Editor
