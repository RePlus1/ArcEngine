#pragma once
#include "AssetDestination.h"

#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <Arc/Assets/AssetFileOperations.h>
#include <Arc/Assets/AssetRegistry.h>

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMetaObject>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace Arc::Editor
{
// Application-owned single-concurrency preview executor.
// - At most 1 preview task executes at a time across the whole application.
// - Pending requests are coalesced to the latest request.
// - Closing a dialog cancels its request in O(1) without blocking the UI thread or detaching threads.
// - Results are always marshalled back to the Qt main thread (via QCoreApplication) before
//   checking dialog/project validity.
// - All background preview work is deterministically joined on application shutdown.
class AssetImportPreviewExecutor final
{
public:
    struct Request final
    {
        std::uint64_t id = 0;
        std::filesystem::path assetRoot;
        Arc::Assets::AssetRegistry registrySnapshot;
        std::vector<std::filesystem::path> sources;
        std::filesystem::path destinationRel;
        Arc::Assets::AssetImportConflictPolicy policy = Arc::Assets::AssetImportConflictPolicy::Reject;
        std::shared_ptr<std::atomic<bool>> cancelled;
        std::function<void(Arc::Assets::AssetSourceImportResult)> onMainThread;
    };

    static AssetImportPreviewExecutor& instance()
    {
        static AssetImportPreviewExecutor executor;
        return executor;
    }

    ~AssetImportPreviewExecutor()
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

        // Coalesce any queued-but-not-started preview request.
        if (pending_.has_value() && pending_->cancelled)
            pending_->cancelled->store(true, std::memory_order_release);
        pending_ = std::move(request);
        cv_.notify_one();
        return id;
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
    AssetImportPreviewExecutor() = default;
    AssetImportPreviewExecutor(const AssetImportPreviewExecutor&) = delete;
    AssetImportPreviewExecutor& operator=(const AssetImportPreviewExecutor&) = delete;

    void runLoop()
    {
        for (;;)
        {
            std::optional<Request> req;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() {
                    return shuttingDown_ || pending_.has_value();
                });
                if (shuttingDown_)
                    return;
                req = std::move(pending_);
                pending_.reset();
                activeId_ = req->id;
                activeCancelled_ = req->cancelled;
            }

            if (req.has_value() && (!req->cancelled || !req->cancelled->load(std::memory_order_acquire)))
            {
                Arc::Assets::AssetFileOperations ops(req->assetRoot, req->registrySnapshot);
                auto preview = ops.importFiles(
                    req->sources,
                    req->destinationRel,
                    req->policy,
                    true);

                // Always marshal back to the main thread via QCoreApplication before checking
                // window or project validity; never dereference QPointer from the worker thread.
                QCoreApplication* app = QCoreApplication::instance();
                if (app != nullptr && req->onMainThread)
                {
                    QMetaObject::invokeMethod(
                        app,
                        [cb = std::move(req->onMainThread),
                         cancelled = req->cancelled,
                         result = std::move(preview)]() mutable {
                            if (cancelled && cancelled->load(std::memory_order_acquire))
                                return;
                            cb(std::move(result));
                        },
                        Qt::QueuedConnection);
                }
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                activeId_ = 0;
                activeCancelled_.reset();
                if (shuttingDown_)
                    return;
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::thread worker_;
    std::optional<Request> pending_;
    std::uint64_t nextId_ = 0;
    std::uint64_t activeId_ = 0;
    std::shared_ptr<std::atomic<bool>> activeCancelled_;
    bool shuttingDown_ = false;
};

class AssetImportDialog final : public QDialog
{
public:
    AssetImportDialog(
        std::filesystem::path assetRoot,
        Arc::Assets::AssetRegistry& registry,
        std::vector<std::filesystem::path> sources,
        std::filesystem::path destinationRel,
        std::function<void()> onCopied,
        std::function<bool()> isSessionValid = {},
        std::function<void(bool)> onScanPause = {},
        QWidget* parent = nullptr)
        : QDialog(parent)
        , assetRoot_(std::move(assetRoot))
        , registry_(registry)
        , sources_(std::move(sources))
        , destinationRel_(std::move(destinationRel))
        , onCopied_(std::move(onCopied))
        , isSessionValid_(std::move(isSessionValid))
        , onScanPause_(std::move(onScanPause))
    {
        setWindowTitle(I18n::translate("Import External Assets"));
        resize(820, 580);

        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(12, 12, 12, 12);
        root->setSpacing(8);

        location_=new Destinations::Location(assetRoot_,destinationRel_.empty()?assetRoot_:assetRoot_/destinationRel_,true,this);
        root->addWidget(location_);
        auto* headerRow = new QHBoxLayout();
        auto* policyLabel = new QLabel(I18n::translate("Conflict Policy:"), this);
        headerRow->addWidget(policyLabel);

        conflictPolicyCombo_ = new QComboBox(this);
        conflictPolicyCombo_->setObjectName("AssetsImportConflictPolicy");
        Theme::configureComboBox(conflictPolicyCombo_);
        conflictPolicyCombo_->addItem(
            I18n::translate("Reject conflicts (default)"),
            static_cast<int>(Arc::Assets::AssetImportConflictPolicy::Reject));
        conflictPolicyCombo_->addItem(
            I18n::translate("Skip existing primary files"),
            static_cast<int>(Arc::Assets::AssetImportConflictPolicy::SkipExisting));
        conflictPolicyCombo_->setCurrentIndex(0);
        headerRow->addWidget(conflictPolicyCombo_);
        root->addLayout(headerRow);

        // Preview scope hint
        auto* scopeHint = new QLabel(
            I18n::translate("Preview validates file copying only. Background asset conversion status is tracked by the import queue."),
            this);
        scopeHint->setProperty("muted", true);
        scopeHint->setWordWrap(true);
        root->addWidget(scopeHint);

        // Preview section
        auto* previewTitle = new QLabel(I18n::translate("Import Preview"), this);
        root->addWidget(previewTitle);

        previewTable_ = new QTableWidget(0, 5, this);
        previewTable_->setObjectName("AssetsImportPreview");
        previewTable_->setHorizontalHeaderLabels({
            I18n::translate("Source"),
            I18n::translate("Target Path"),
            I18n::translate("Kind / Size"),
            I18n::translate("Status"),
            I18n::translate("Details"),
        });
        previewTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        previewTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        previewTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        previewTable_->verticalHeader()->setVisible(false);
        previewTable_->horizontalHeader()->setStretchLastSection(false);
        previewTable_->horizontalHeader()->setSectionResizeMode(4,QHeaderView::Interactive);
        previewTable_->setColumnWidth(4,126);
        previewTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
        previewTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        previewTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        previewTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        previewTable_->setColumnWidth(0, 200);
        previewTable_->setColumnWidth(1, 175);
        root->addWidget(previewTable_, 1);

        previewStatusLabel_ = new QLabel(this);
        previewStatusLabel_->setWordWrap(true);
        root->addWidget(previewStatusLabel_);

        // Results section
        auto* resultsTitle = new QLabel(I18n::translate("Import Results"), this);
        root->addWidget(resultsTitle);

        resultsTable_ = new QTableWidget(0, 5, this);
        resultsTable_->setObjectName("AssetsImportResults");
        resultsTable_->setHorizontalHeaderLabels({
            I18n::translate("Source"),
            I18n::translate("Target Path"),
            I18n::translate("Kind / Size"),
            I18n::translate("Result"),
            I18n::translate("Details"),
        });
        resultsTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        resultsTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        resultsTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        resultsTable_->verticalHeader()->setVisible(false);
        resultsTable_->horizontalHeader()->setStretchLastSection(false);
        resultsTable_->horizontalHeader()->setSectionResizeMode(4,QHeaderView::Interactive);
        resultsTable_->setColumnWidth(4,126);
        resultsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
        resultsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        resultsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        resultsTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        resultsTable_->setColumnWidth(0, 200);
        resultsTable_->setColumnWidth(1, 175);
        root->addWidget(resultsTable_, 1);

        resultStatusLabel_ = new QLabel(this);
        resultStatusLabel_->setProperty("muted", true);
        resultStatusLabel_->setWordWrap(true);
        root->addWidget(resultStatusLabel_);

        // Bottom buttons (never exposes a fake scene Undo button)
        auto* buttonRow = new QHBoxLayout();
        buttonRow->setContentsMargins(0, 0, 0, 0);
        buttonRow->setSpacing(6);
        buttonRow->addStretch(1);

        confirmButton_ = new QPushButton(I18n::translate("Import"), this);
        confirmButton_->setObjectName("AssetsImportConfirm");
        confirmButton_->setProperty("variant", "primary");
        confirmButton_->setEnabled(false);
        buttonRow->addWidget(confirmButton_);

        closeButton_ = new QPushButton(I18n::translate("Close"), this);
        buttonRow->addWidget(closeButton_);
        root->addLayout(buttonRow);

        for (QPushButton* btn : findChildren<QPushButton*>())
        {
            btn->setAutoDefault(false);
            btn->setDefault(false);
        }

        location_->changed=[this]{
            if(running_)return;
            refreshPreviewAsync();
        };
        connect(resultsTable_,&QTableWidget::cellDoubleClicked,this,[this](int row,int){
            auto* item=resultsTable_->item(row,1);
            if(!running_ && item && item->data(Qt::UserRole).toBool() && locate && (!isSessionValid_ || isSessionValid_()))
                locate(item->text().toStdWString());
        });
        resultsTable_->setToolTip(I18n::translate("Double-click a copied item to locate it"));
        connect(conflictPolicyCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            if (!running_)
                refreshPreviewAsync();
        });
        connect(confirmButton_, &QPushButton::clicked, this, [this]() {
            executeImport();
        });
        connect(closeButton_, &QPushButton::clicked, this, [this]() {
            if (!running_)
                reject();
        });

        refreshPreviewAsync();
    }

    std::function<void(std::filesystem::path)> locate;
    ~AssetImportDialog() override
    {
        cancelActivePreview();
        if (copyWorker_.joinable())
            copyWorker_.join();
        if (scanPausedByDialog_)
        {
            scanPausedByDialog_ = false;
            if (onScanPause_)
                onScanPause_(false);
        }
    }

    [[nodiscard]] bool copiedAnyFiles() const noexcept { return copiedAny_; }
    [[nodiscard]] bool isBusy() const noexcept { return running_ || previewPending_; }
    [[nodiscard]] std::uint64_t previewGeneration() const noexcept { return previewGeneration_; }
    [[nodiscard]] std::uint64_t completedPreviewGeneration() const noexcept { return completedPreviewGeneration_; }
    [[nodiscard]] bool lastExecutionSucceeded() const noexcept { return lastExecutionSucceeded_; }

    void reject() override
    {
        if (running_)
            return;
        cancelActivePreview();
        QDialog::reject();
    }

private:
    void cancelActivePreview()
    {
        ++previewGeneration_;
        previewPending_ = false;
        if (activePreviewCancelled_)
            activePreviewCancelled_->store(true, std::memory_order_release);
        if (activePreviewRequestId_ != 0)
        {
            AssetImportPreviewExecutor::instance().cancel(activePreviewRequestId_);
            activePreviewRequestId_ = 0;
        }
        activePreviewCancelled_.reset();
    }

    [[nodiscard]] Arc::Assets::AssetImportConflictPolicy selectedPolicy() const
    {
        if (conflictPolicyCombo_ != nullptr
            && conflictPolicyCombo_->currentData().toInt()
                == static_cast<int>(Arc::Assets::AssetImportConflictPolicy::SkipExisting))
        {
            return Arc::Assets::AssetImportConflictPolicy::SkipExisting;
        }
        return Arc::Assets::AssetImportConflictPolicy::Reject;
    }

    [[nodiscard]] static QString formatBytes(const std::uintmax_t bytes)
    {
        if (bytes < 1024ULL)
            return QString::number(static_cast<qulonglong>(bytes)) + QStringLiteral(" B");
        if (bytes < 1024ULL * 1024ULL)
            return QString::number(static_cast<double>(bytes) / 1024.0, 'f', 1) + QStringLiteral(" KiB");
        return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 2) + QStringLiteral(" MiB");
    }

    [[nodiscard]] static QString localizedError(const Arc::Assets::AssetSourceImportError error)
    {
        using E = Arc::Assets::AssetSourceImportError;
        switch (error)
        {
        case E::None: return QString{};
        case E::InvalidPath: return I18n::translate("Invalid path");
        case E::UnsupportedType: return I18n::translate("Unsupported type");
        case E::InvalidModel: return I18n::translate("Invalid model package");
        case E::DestinationExists: return I18n::translate("Destination exists");
        case E::BatchAborted: return I18n::translate("Batch aborted");
        case E::IoError: return I18n::translate("I/O error");
        case E::SourceChanged: return I18n::translate("Source file changed");
        }
        return I18n::translate("Unknown error");
    }

    static void populateTable(
        QTableWidget* table,
        const Arc::Assets::AssetSourceImportResult& result,
        const bool isPreview)
    {
        if (table == nullptr)
            return;
        table->setRowCount(0);
        for (const auto& entry : result.files)
        {
            const int row = table->rowCount();
            table->insertRow(row);

            const QString srcText = QString::fromStdWString(entry.source.wstring());
            const QString dstText = entry.relativePath.empty()
                ? QString{}
                : QString::fromStdWString(entry.relativePath.generic_wstring());

            const QString kindText = entry.directory
                ? I18n::translate("Directory")
                : I18n::translate("File (%1)").arg(formatBytes(entry.bytes));

            QString statusText;
            if (entry.error != Arc::Assets::AssetSourceImportError::None)
                statusText = localizedError(entry.error);
            else if (entry.skipped)
                statusText = I18n::translate("Skipped / Excluded");
            else if (isPreview)
                statusText = entry.directory
                    ? I18n::translate("Ready to create")
                    : I18n::translate("Ready to copy");
            else if (entry.copied)
                statusText = entry.directory
                    ? I18n::translate("Directory created")
                    : I18n::translate("Copied");
            else
                statusText = I18n::translate("Pending");

            const QString detailText = QString::fromStdString(entry.message);

            auto* srcItem = new QTableWidgetItem(QString::fromStdWString(entry.source.filename().wstring()));
            srcItem->setToolTip(srcText);
            auto* dstItem = new QTableWidgetItem(dstText);
            dstItem->setToolTip(dstText);
            dstItem->setData(Qt::UserRole, entry.copied);
            auto* kindItem = new QTableWidgetItem(kindText);
            auto* statusItem = new QTableWidgetItem(statusText);
            auto* detailItem = new QTableWidgetItem(detailText);
            detailItem->setToolTip(detailText);

            table->setItem(row, 0, srcItem);
            table->setItem(row, 1, dstItem);
            table->setItem(row, 2, kindItem);
            table->setItem(row, 3, statusItem);
            table->setItem(row, 4, detailItem);
        }
    }

    void onPreviewCompleted(
        const std::uint64_t generation,
        const Arc::Assets::AssetSourceImportResult& preview)
    {
        if (generation != previewGeneration_ || running_)
            return;
        previewPending_ = false;
        completedPreviewGeneration_ = generation;
        activePreviewRequestId_ = 0;
        activePreviewCancelled_.reset();

        if (isSessionValid_ && !isSessionValid_())
        {
            previewTable_->setRowCount(0);
            previewStatusLabel_->setText(I18n::translate("No active project or editor is not in Edit mode."));
            confirmButton_->setEnabled(false);
            return;
        }

        populateTable(previewTable_, preview, true);

        int skippedCount = 0;
        for (const auto& entry : preview.files)
        {
            if (entry.skipped)
                ++skippedCount;
        }

        const bool hasPlannedWork = preview.fileCount > 0 || preview.directoryCount > 0;
        if (!preview.succeeded)
        {
            const QString batchMsg = preview.message.empty()
                ? I18n::translate("Import preflight failed. No files will be copied.")
                : QString::fromStdString(preview.message);
            previewStatusLabel_->setText(batchMsg);
            confirmButton_->setEnabled(false);
        }
        else if (!hasPlannedWork)
        {
            previewStatusLabel_->setText(
                I18n::translate("No files or folders to import (%1 skipped/excluded).").arg(skippedCount));
            confirmButton_->setEnabled(false);
        }
        else
        {
            previewStatusLabel_->setText(
                I18n::translate("Preflight passed: %1 file(s), %2 folder(s), %3 total (%4 skipped/excluded).")
                    .arg(static_cast<qulonglong>(preview.fileCount))
                    .arg(static_cast<qulonglong>(preview.directoryCount))
                    .arg(formatBytes(preview.totalBytes))
                    .arg(skippedCount));
            approved_ = generation;
            confirmButton_->setEnabled(location_->valid() && destinationRel_==submitted_ && selectedPolicy()==submittedPolicy_ && sources_==submittedSources_);
        }
    }

    void refreshPreviewAsync()
    {
        cancelActivePreview();
        const std::uint64_t generation = ++previewGeneration_;
        previewPending_ = true;
        approved_=0;
        confirmButton_->setEnabled(false);
        previewTable_->setRowCount(0);
        if(!location_->valid()){
            previewPending_=false;
            completedPreviewGeneration_=generation;
            previewStatusLabel_->setText(I18n::translate("Invalid asset destination"));
            return;
        }
        destinationRel_=location_->path().lexically_relative(assetRoot_).lexically_normal();
        if(destinationRel_==".")destinationRel_.clear();
        submitted_=destinationRel_;
        submittedSources_=sources_;
        submittedPolicy_=selectedPolicy();

        if (isSessionValid_ && !isSessionValid_())
        {
            previewPending_ = false;
            completedPreviewGeneration_ = generation;
            previewTable_->setRowCount(0);
            previewStatusLabel_->setText(I18n::translate("No active project or editor is not in Edit mode."));
            return;
        }

        previewStatusLabel_->setText(I18n::translate("Checking files..."));

        auto cancelled = std::make_shared<std::atomic<bool>>(false);
        activePreviewCancelled_ = cancelled;
        QPointer<QDialog> guard(this);

        AssetImportPreviewExecutor::Request req;
        req.assetRoot = assetRoot_;
        req.registrySnapshot = registry_; // Independent by-value snapshot on main thread
        req.sources = sources_;
        req.destinationRel = destinationRel_;
        req.policy = selectedPolicy();
        req.cancelled = cancelled;
        req.onMainThread = [guard, generation](Arc::Assets::AssetSourceImportResult preview) {
            if (!guard)
                return;
            auto* self = static_cast<AssetImportDialog*>(guard.data());
            self->onPreviewCompleted(generation, preview);
        };
        activePreviewRequestId_ = AssetImportPreviewExecutor::instance().submit(std::move(req));
        if (activePreviewRequestId_ == 0)
        {
            previewPending_ = false;
            activePreviewCancelled_.reset();
        }
    }

    void executeImport()
    {
        if (running_ || previewPending_ || !approved_ || approved_!=previewGeneration_ ||
            !confirmButton_->isEnabled() || selectedPolicy()!=submittedPolicy_ || destinationRel_!=submitted_ ||
            sources_!=submittedSources_)return;
        if(!location_->valid()){
            refreshPreviewAsync();
            return;
        }
        if (isSessionValid_ && !isSessionValid_())
        {
            resultStatusLabel_->setText(I18n::translate("Import aborted: project changed or editor left Edit mode."));
            return;
        }
        if (copyWorker_.joinable())
            copyWorker_.join();

        cancelActivePreview();
        running_ = true;
        location_->setEnabled(false);
        lastExecutionSucceeded_ = false;
        conflictPolicyCombo_->setEnabled(false);
        confirmButton_->setEnabled(false);
        closeButton_->setEnabled(false);
        resultStatusLabel_->setText(I18n::translate("Copying files..."));

        // Pause MainWindow background rescan while copying so partial model packages are not scanned mid-copy.
        if (onScanPause_)
        {
            scanPausedByDialog_ = true;
            onScanPause_(true);
        }

        // Snapshot AssetRegistry by value on main thread so worker never touches shared registry_.
        Arc::Assets::AssetRegistry registrySnapshot = registry_;
        const auto assetRoot = assetRoot_;
        const auto sources = sources_;
        const auto destinationRel = destinationRel_;
        const auto policy = selectedPolicy();
        QPointer<QDialog> guard(this);

        copyWorker_ = std::thread([guard, assetRoot, snapshot = std::move(registrySnapshot), sources, destinationRel, policy]() mutable {
            Arc::Assets::AssetFileOperations ops(assetRoot, snapshot);
            auto result = ops.importFiles(sources, destinationRel, policy, false);
            QCoreApplication* app = QCoreApplication::instance();
            if (app == nullptr)
                return;
            QMetaObject::invokeMethod(
                app,
                [guard, result = std::move(result)]() mutable {
                    if (!guard)
                        return;
                    auto* self = static_cast<AssetImportDialog*>(guard.data());
                    self->onCopyCompleted(std::move(result));
                },
                Qt::QueuedConnection);
        });
    }

    void onCopyCompleted(Arc::Assets::AssetSourceImportResult result)
    {
        running_ = false;
        closeButton_->setEnabled(true);
        location_->setEnabled(true);
        conflictPolicyCombo_->setEnabled(true);
        if (scanPausedByDialog_)
        {
            scanPausedByDialog_ = false;
            if (onScanPause_)
                onScanPause_(false);
        }

        if (isSessionValid_ && !isSessionValid_())
        {
            resultStatusLabel_->setText(
                I18n::translate("Project changed while copying; result was not committed to the current project."));
            return;
        }

        populateTable(resultsTable_, result, false);

        int copiedFiles = 0;
        int createdDirs = 0;
        int skippedCount = 0;
        int errorCount = 0;
        for (const auto& entry : result.files)
        {
            if (entry.copied && entry.directory)
                ++createdDirs;
            else if (entry.copied && !entry.directory)
                ++copiedFiles;
            if (entry.skipped)
                ++skippedCount;
            if (entry.error != Arc::Assets::AssetSourceImportError::None)
                ++errorCount;
        }

        // Strict failure semantics: if result.succeeded == false, NEVER report batch success
        // even when created directories or rollback remnants have copied == true.
        if (!result.succeeded)
        {
            lastExecutionSucceeded_ = false;
            if (copiedFiles > 0 || createdDirs > 0)
            {
                if (onCopied_)
                    onCopied_();
            }
            const QString batchMsg = result.message.empty()
                ? I18n::translate("Import failed (%1 error(s)). Check retained folders or residual files.").arg(errorCount)
                : I18n::translate("Import failed: %1").arg(QString::fromStdString(result.message));
            resultStatusLabel_->setText(batchMsg);
            conflictPolicyCombo_->setEnabled(true);
            refreshPreviewAsync();
            return;
        }

        lastExecutionSucceeded_ = true;
        if (copiedFiles > 0 || createdDirs > 0)
        {
            copiedAny_ = true;
            if (onCopied_)
                onCopied_();
            resultStatusLabel_->setText(
                I18n::translate("Copied %1 file(s), created %2 folder(s) (%3), skipped %4. Submitted to the background import queue (not Ready until background import completes; file imports do not enter scene Undo history).")
                    .arg(copiedFiles)
                    .arg(createdDirs)
                    .arg(formatBytes(result.totalBytes))
                    .arg(skippedCount));
        }
        else
        {
            resultStatusLabel_->setText(
                I18n::translate("No files or folders were created (%1 skipped/excluded).").arg(skippedCount));
            conflictPolicyCombo_->setEnabled(true);
        }
    }

    std::filesystem::path assetRoot_;
    Arc::Assets::AssetRegistry& registry_;
    std::vector<std::filesystem::path> sources_;
    Destinations::Location* location_{};
    std::uint64_t approved_{};
    std::filesystem::path submitted_;
    std::vector<std::filesystem::path> submittedSources_;
    Arc::Assets::AssetImportConflictPolicy submittedPolicy_{};
    std::filesystem::path destinationRel_;
    std::function<void()> onCopied_;
    std::function<bool()> isSessionValid_;
    std::function<void(bool)> onScanPause_;

    QComboBox* conflictPolicyCombo_ = nullptr;
    QTableWidget* previewTable_ = nullptr;
    QLabel* previewStatusLabel_ = nullptr;
    QTableWidget* resultsTable_ = nullptr;
    QLabel* resultStatusLabel_ = nullptr;
    QPushButton* confirmButton_ = nullptr;
    QPushButton* closeButton_ = nullptr;

    std::thread copyWorker_;
    std::uint64_t previewGeneration_ = 0;
    std::uint64_t completedPreviewGeneration_ = 0;
    std::uint64_t activePreviewRequestId_ = 0;
    std::shared_ptr<std::atomic<bool>> activePreviewCancelled_;
    bool previewPending_ = false;
    bool running_ = false;
    bool scanPausedByDialog_ = false;
    bool copiedAny_ = false;
    bool lastExecutionSucceeded_ = false;
};
} // namespace Arc::Editor
