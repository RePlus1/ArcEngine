#include "AssistantPanel.h"
#include "SmokeScreenshots.h"
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"
#include <Arc/Editor/AssistantSession.h>
#include <Arc/AI/MockProvider.h>
#include <Arc/AI/CompatibleProvider.h>
#include <Arc/AI/ModelSettings.h>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStyle>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <string>

// Qt host only. No Q_OBJECT or new compilation target is needed.
class AssistantPanelCore final : public QWidget
{
public:
    AssistantPanelCore(const Arc::Project::ProjectContext& project, Arc::Editor::EditorServices& services,
        Arc::Assets::AssetRegistry& assets, QWidget* parent = nullptr, std::function<void()> filesChanged = {})
        : QWidget(parent), project_(project), services_(services), assets_(assets), filesChanged_(std::move(filesChanged))
    {
        using namespace Arc::Editor;

        setObjectName("EditorAssistantPanelCore");
        setMinimumSize(0, 0);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);

        auto* scroll = new QScrollArea(this);
        scroll->setObjectName("AssistantScrollArea");
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setMinimumSize(0, 0);
        scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        outer->addWidget(scroll);

        auto* body = new QWidget(scroll);
        scroll->setWidget(body);
        auto* layout = new QVBoxLayout(body);
        layout->setContentsMargins(6, 6, 6, 6);
        layout->setSpacing(6);

        // Settings dialog (unified VS Code Dark Modern form layout)
        settingsDialog_ = new QDialog(this);
        settingsDialog_->setObjectName("AssistantSettingsDialog");
        settingsDialog_->setWindowTitle(I18n::translate("Assistant settings"));
        settingsDialog_->resize(620, 620);
        auto* settingsOuter = new QVBoxLayout(settingsDialog_);
        settingsOuter->setContentsMargins(8, 8, 8, 8);
        settingsOuter->setSpacing(6);
        settingsTabs_ = new QTabWidget(settingsDialog_);
        settingsOuter->addWidget(settingsTabs_);

        auto* modelPage = new QWidget;
        auto* modelLayout = new QVBoxLayout(modelPage);
        modelLayout->setSpacing(6);
        settingsTabs_->addTab(modelPage, I18n::translate("Model"));

        auto* sharingPage = new QWidget;
        auto* sharingLayout = new QVBoxLayout(sharingPage);
        sharingLayout->setSpacing(6);
        settingsTabs_->addTab(sharingPage, I18n::translate("Shared context"));

        auto* advancedPage = new QWidget;
        auto* advancedLayout = new QVBoxLayout(advancedPage);
        advancedLayout->setSpacing(6);
        settingsTabs_->addTab(advancedPage, I18n::translate("Advanced"));

        auto* closeSettings = new QDialogButtonBox(QDialogButtonBox::Close, settingsDialog_);
        settingsOuter->addWidget(closeSettings);
        connect(closeSettings, &QDialogButtonBox::rejected, settingsDialog_, &QDialog::reject);

        route_ = new QLabel(modelPage);
        route_->setWordWrap(true);
        route_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        route_->setProperty("badge", "muted");
        modelLayout->addWidget(route_);

        auto* settings = new QPushButton(I18n::translate("Model and API Key settings..."), modelPage);
        settings->setObjectName("AssistantModelSettings");
        settings->setProperty("variant", "primary");
        modelLayout->addWidget(settings);

        auto* config = new QPushButton(I18n::translate("Load provider config..."), modelPage);
        auto* offline = new QPushButton(I18n::translate("Offline demo"), modelPage);
        auto* configurationRow = new QHBoxLayout;
        configurationRow->setSpacing(4);
        configurationRow->addWidget(config);
        configurationRow->addWidget(offline);
        modelLayout->addLayout(configurationRow);

        // Top Copilot Chat header row: #00E5CC sparkle + session picker + compact icon buttons
        auto* conversationRow = new QHBoxLayout;
        conversationRow->setContentsMargins(0, 0, 0, 0);
        conversationRow->setSpacing(4);

        auto* aiBrandIcon = new QLabel(body);
        aiBrandIcon->setFixedSize(18, 18);
        aiBrandIcon->setAlignment(Qt::AlignCenter);
        aiBrandIcon->setPixmap(Icons::pixmap(Icons::Id::AiSparkle, 15, Theme::color(Theme::Colors::accentAI)));
        conversationRow->addWidget(aiBrandIcon);

        conversations_ = new QComboBox(body);
        conversations_->setObjectName("AssistantConversations");
        Theme::configureComboBox(conversations_);
        conversations_->setProperty("compact", true);
        conversations_->setFixedHeight(22);
        conversationRow->addWidget(conversations_, 1);

        auto* newConversation = new QPushButton(body);
        newConversation->setObjectName("AssistantNewConversation");
        newConversation->setIcon(Icons::icon(Icons::Id::Plus, 13, Theme::color(Theme::Colors::accentAI)));
        newConversation->setToolTip(I18n::translate("New conversation"));
        newConversation->setProperty("variant", "ghost");
        newConversation->setFixedSize(26, 22);

        auto* assistantSettings = new QPushButton(body);
        assistantSettings->setObjectName("AssistantSettings");
        assistantSettings->setIcon(Icons::icon(Icons::Id::Settings, 13, Theme::color(Theme::Colors::textSecondary)));
        assistantSettings->setToolTip(I18n::translate("Settings..."));
        assistantSettings->setProperty("variant", "ghost");
        assistantSettings->setFixedSize(26, 22);

        auto* more = new QPushButton(body);
        more->setIcon(Icons::icon(Icons::Id::MoreDots, 13, Theme::color(Theme::Colors::textSecondary)));
        more->setToolTip(I18n::translate("More"));
        more->setProperty("variant", "ghost");
        more->setFixedSize(26, 22);
        auto* menu = new QMenu(more);
        more->setMenu(menu);
        auto* renameConversation = menu->addAction(I18n::translate("Rename conversation"));
        auto* clearConversation = menu->addAction(I18n::translate("Clear conversation"));
        responseAction_ = menu->addAction(I18n::translate("View model response..."));

        conversationRow->addWidget(newConversation);
        conversationRow->addWidget(assistantSettings);
        conversationRow->addWidget(more);
        layout->addLayout(conversationRow);

        // Compact single-line protocol & context capsule bar (details in Tooltip)
        auto* summaryCard = new QFrame(body);
        summaryCard->setProperty("inspectorCard", true);
        auto* summaryLayout = new QHBoxLayout(summaryCard);
        summaryLayout->setContentsMargins(6, 3, 6, 3);
        summaryLayout->setSpacing(6);

        sharedSummary_ = new QLabel(summaryCard);
        sharedSummary_->setProperty("muted", true);
        sharedSummary_->setWordWrap(false);
        sharedSummary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        summaryLayout->addWidget(sharedSummary_, 1);

        correctionCount_ = new QLabel(summaryCard);
        correctionCount_->setObjectName("AssistantCorrectionRequestCount");
        correctionCount_->setProperty("badge", "muted");
        correctionCount_->setWordWrap(false);
        correctionCount_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        summaryLayout->addWidget(correctionCount_);
        layout->addWidget(summaryCard);

        // Flat Conversation / Changes tabs
        tabs_ = new QTabWidget(body);
        layout->addWidget(tabs_, 1);

        auto* requestPage = new QWidget(tabs_);
        auto* requestLayout = new QVBoxLayout(requestPage);
        requestLayout->setContentsMargins(4, 4, 4, 4);
        requestLayout->setSpacing(6);
        tabs_->addTab(requestPage, I18n::translate("Conversation"));

        scenario_ = new QComboBox(modelPage);
        scenario_->setObjectName("AssistantScenario");
        Theme::configureComboBox(scenario_);
        scenario_->addItems({
            I18n::translate("Create scene contents"),
            I18n::translate("Rename selected entity"),
            I18n::translate("Generate script"),
            I18n::translate("Repair selected script"),
            I18n::translate("Explain selected errors"),
            I18n::translate("Duplicate ten to the right"),
            I18n::translate("Rotate the recent copies"),
            I18n::translate("Malformed plan error demo")});
        modelLayout->addWidget(scenario_);
        modelLayout->addStretch();

        sharingLayout->addWidget(new QLabel(I18n::translate("Share only the checked context:"), sharingPage));
        selected_ = new QCheckBox(I18n::translate("Selected entities and subtrees"), sharingPage);
        reflection_ = new QCheckBox(I18n::translate("Builtin fields"), sharingPage);
        reflection_->setChecked(true);
        auto* entityRow = new QHBoxLayout;
        entityRow->addWidget(selected_);
        entityRow->addWidget(reflection_);
        sharingLayout->addLayout(entityRow);

        historyShared_ = new QCheckBox(I18n::translate("Recent conversation and current state of recent entities"), sharingPage);
        historyShared_->setChecked(true);
        sharingLayout->addWidget(historyShared_);

        notesShared_ = new QCheckBox(I18n::translate("Saved project preferences"), sharingPage);
        sharingLayout->addWidget(notesShared_);

        sources_ = new QCheckBox(I18n::translate("Checked script source"), sharingPage);
        sources_->setToolTip(I18n::translate("Full source of up to 4 checked scripts, each at most 32 KiB"));
        errors_ = new QCheckBox(I18n::translate("Script errors"), sharingPage);
        errors_->setToolTip(I18n::translate("Up to 16 current project diagnostics"));
        auto* sourceRow = new QHBoxLayout;
        sourceRow->addWidget(sources_);
        sourceRow->addWidget(errors_);
        sharingLayout->addLayout(sourceRow);

        auto* refresh = new QPushButton(I18n::translate("Refresh resource choices"), sharingPage);
        sharingLayout->addWidget(refresh);
        resources_ = new QListWidget(sharingPage);
        resources_->setMinimumHeight(50);
        sharingLayout->addWidget(resources_, 1);

        auto* splitter = new QSplitter(Qt::Vertical, requestPage);
        splitter->setObjectName("AssistantInputSplitter");
        splitter->setChildrenCollapsible(false);

        history_ = new QPlainTextEdit(splitter);
        history_->setReadOnly(true);
        history_->setFrameShape(QFrame::NoFrame);
        history_->setObjectName("AssistantConversationHistory");
        history_->setPlaceholderText(I18n::translate("Describe an edit below. Replies, previews and real errors appear in this conversation."));

        // Bottom Copilot-style prompt card
        auto* promptCard = new QFrame(splitter);
        promptCard->setProperty("inspectorCard", true);
        auto* promptCardLayout = new QVBoxLayout(promptCard);
        promptCardLayout->setContentsMargins(6, 6, 6, 6);
        promptCardLayout->setSpacing(6);

        prompt_ = new QPlainTextEdit(promptCard);
        prompt_->setObjectName("AssistantPrompt");
        prompt_->setFrameShape(QFrame::NoFrame);
        prompt_->setMinimumHeight(56);
        prompt_->setPlaceholderText(I18n::translate("Describe the change or error to explain"));
        promptCardLayout->addWidget(prompt_, 1);

        auto* sendRow = new QHBoxLayout;
        sendRow->setContentsMargins(0, 0, 0, 0);
        sendRow->setSpacing(4);

        // Phase 9 Step 2: Request intent selector (Auto / Chat / Edit)
        requestIntent_ = new QComboBox(promptCard);
        requestIntent_->setObjectName("AssistantRequestIntent");
        Theme::configureComboBox(requestIntent_);
        requestIntent_->setProperty("compact", true);
        requestIntent_->setFixedHeight(22);
        requestIntent_->addItem(I18n::translate("Auto (model chooses)"), static_cast<int>(Arc::Editor::Assistant::RequestIntent::Automatic));
        requestIntent_->addItem(I18n::translate("Chat (read-only)"), static_cast<int>(Arc::Editor::Assistant::RequestIntent::Chat));
        requestIntent_->addItem(I18n::translate("Edit (plan & preview)"), static_cast<int>(Arc::Editor::Assistant::RequestIntent::Edit));
        requestIntent_->setCurrentIndex(0);
        connect(requestIntent_, &QComboBox::currentIndexChanged, this, [this](int) { invalidate(); });
        sendRow->addWidget(requestIntent_);

        sendRow->addStretch(1);

        cancel_ = new QPushButton(I18n::translate("Cancel / discard preview"), promptCard);
        cancel_->setObjectName("AssistantCancel");
        cancel_->setProperty("variant", "ghost");
        sendRow->addWidget(cancel_);

        send_ = new QPushButton(I18n::translate("Send..."), promptCard);
        send_->setObjectName("AssistantSend");
        send_->setIcon(Icons::icon(Icons::Id::Send, 13, Theme::color(Theme::Colors::textOnAccent)));
        send_->setProperty("variant", "primary");
        sendRow->addWidget(send_);

        promptCardLayout->addLayout(sendRow);

        requestLayout->addWidget(splitter, 1);
        splitter->setSizes({340, 120});

        // Advanced settings tab
        tokens_ = new QSpinBox(advancedPage);
        tokens_->setObjectName("AssistantOutputLength");
        tokens_->setRange(32, 1048576);
        tokens_->setValue(1024);
        tokens_->setPrefix(I18n::translate("Output length: "));

        providerDefault_ = new QCheckBox(I18n::translate("Use service default output length (omit assistant token cap)"), advancedPage);
        providerDefault_->setObjectName("AssistantProviderDefaultOutput");
        advancedLayout->addWidget(providerDefault_);

        auto* lengthNote = new QLabel(I18n::translate("Service default still has model limits and may cost more. Configured project token/cost quotas require a manual output limit."), advancedPage);
        lengthNote->setProperty("muted", true);
        lengthNote->setWordWrap(true);
        advancedLayout->addWidget(lengthNote);
        connect(providerDefault_, &QCheckBox::toggled, tokens_, [this](bool value) { tokens_->setEnabled(!value); });

        inputBudget_ = new QSpinBox(advancedPage);
        inputBudget_->setRange(256, 1048576);
        inputBudget_->setPrefix(I18n::translate("Input reservation: "));
        inputBudget_->setToolTip(I18n::translate("More shared context needs a larger input reservation. This also increases the amount reserved against configured project budgets; it is not actual token usage."));
        advancedLayout->addWidget(inputBudget_);

        timeout_ = new QSpinBox(advancedPage);
        timeout_->setRange(1, 120);
        timeout_->setValue(30);
        timeout_->setPrefix(I18n::translate("Seconds: "));
        auto* limitsRow = new QHBoxLayout;
        limitsRow->addWidget(tokens_);
        limitsRow->addWidget(timeout_);
        advancedLayout->addLayout(limitsRow);

        // Phase 9 Step 3: Bounded format correction toggle (default off = 0, checked = 1)
        maxFormatCorrections_ = new QCheckBox(
            I18n::translate("Allow 1 structural format correction per failed edit"),
            advancedPage);
        maxFormatCorrections_->setObjectName("AssistantMaxFormatCorrections");
        maxFormatCorrections_->setChecked(false);
        maxFormatCorrections_->setToolTip(I18n::translate("Allows at most 1 separately reviewed structural format repair request per failed edit turn, charged to the same project budget."));
        connect(maxFormatCorrections_, &QCheckBox::toggled, this, [this](bool) { invalidate(); });
        advancedLayout->addWidget(maxFormatCorrections_);

        auto* saveOutput = new QPushButton(I18n::translate("Save output settings"), advancedPage);
        saveOutput->setObjectName("AssistantSaveOutputSettings");
        advancedLayout->addWidget(saveOutput);
        preferencesStatus_ = new QLabel(advancedPage);
        preferencesStatus_->setProperty("muted", true);
        preferencesStatus_->setWordWrap(true);
        advancedLayout->addWidget(preferencesStatus_);
        auto onClick = [this](QAbstractButton* btn, std::function<void()> fn) {
            connect(btn, &QAbstractButton::clicked, this, [f = std::move(fn)] { f(); });
        };
        auto onTrigger = [this](QAction* act, std::function<void()> fn) {
            connect(act, &QAction::triggered, this, [f = std::move(fn)] { f(); });
        };

        onClick(saveOutput, [this] { persistPreferences(); });
        connect(settingsDialog_, &QDialog::finished, this, [this](int) {
            if (currentPreferences() != savedPreferences_) persistPreferences();
        });

        diagnosticsText_ = new QPlainTextEdit(advancedPage);
        diagnosticsText_->setReadOnly(true);
        diagnosticsText_->setFont(Theme::monoFont(11));
        advancedLayout->addWidget(diagnosticsText_, 1);

        // Changes tab
        auto* changesPage = new QWidget(tabs_);
        auto* changesLayout = new QVBoxLayout(changesPage);
        changesLayout->setContentsMargins(4, 4, 4, 4);
        changesLayout->setSpacing(6);
        preview_ = new QPlainTextEdit(changesPage);
        preview_->setObjectName("AssistantChanges");
        preview_->setFont(Theme::monoFont(11));
        preview_->setReadOnly(true);
        changesLayout->addWidget(preview_, 1);
        apply_ = new QPushButton(I18n::translate("Apply reviewed changes..."), changesPage);
        apply_->setObjectName("AssistantApply");
        apply_->setIcon(Icons::icon(Icons::Id::Check, 13, Theme::color(Theme::Colors::textOnAccent)));
        apply_->setProperty("variant", "primary");
        changesLayout->addWidget(apply_);
        tabs_->addTab(changesPage, I18n::translate("Changes"));

        // Project memory tab inside Settings dialog
        auto* memoryPage = new QWidget(settingsDialog_);
        auto* memoryLayout = new QVBoxLayout(memoryPage);
        auto* memoryNote = new QLabel(I18n::translate("Conversation history lasts for this editor session. Project preferences are saved explicitly; never enter credentials or transient transforms."), memoryPage);
        memoryNote->setProperty("muted", true);
        memoryNote->setWordWrap(true);
        memoryLayout->addWidget(memoryNote);
        notes_ = new QPlainTextEdit(memoryPage);
        notes_->setObjectName("AssistantProjectMemory");
        memoryLayout->addWidget(notes_);
        auto* saveNotes = new QPushButton(I18n::translate("Save project preferences"), memoryPage);
        saveNotes->setObjectName("AssistantSaveProjectMemory");
        saveNotes->setProperty("variant", "primary");
        auto* clearNotes = new QPushButton(I18n::translate("Clear saved project preferences"), memoryPage);
        memoryLayout->addWidget(saveNotes);
        memoryLayout->addWidget(clearNotes);
        memoryStatus_ = new QLabel(memoryPage);
        memoryStatus_->setProperty("muted", true);
        memoryStatus_->setWordWrap(true);
        memoryLayout->addWidget(memoryStatus_);
        settingsTabs_->addTab(memoryPage, I18n::translate("Project memory"));

        // Bottom review/recovery actions & status
        reviewChanges_ = new QPushButton(I18n::translate("Review proposed changes"), body);
        reviewChanges_->setProperty("variant", "ai");
        layout->addWidget(reviewChanges_);

        auto* recoveryRow = new QHBoxLayout;
        recoveryRow->setContentsMargins(0, 0, 0, 0);
        recoveryRow->setSpacing(4);
        reviewCorrection_ = new QPushButton(I18n::translate("Review format correction (1 extra request)..."), body);
        reviewCorrection_->setObjectName("AssistantReviewCorrection");
        reviewCorrection_->setProperty("variant", "ai");
        reviewCorrection_->hide();
        explain_ = new QPushButton(I18n::translate("Explain the last error..."), body);
        explain_->setObjectName("AssistantExplainFailure");
        explain_->setProperty("variant", "ghost");
        recoveryRow->addWidget(reviewCorrection_);
        recoveryRow->addWidget(explain_);
        layout->addLayout(recoveryRow);

        status_ = new QLabel(body);
        status_->setProperty("muted", true);
        status_->setWordWrap(true);
        status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        layout->addWidget(status_);

        connect(conversations_, &QComboBox::currentIndexChanged, this, [this](int index) {
            if (!session_ || index < 0) return;
            const auto id = Arc::Core::Uuid::parse(conversations_->itemData(index).toString().toStdString());
            if (id && *id != session_->conversations().activeId())
            {
                session_->switchConversation(*id);
                preview_->clear();
                shownPlan_ = nullptr;
                updateUi();
            }
        });
        onClick(newConversation, [this] {
            if (!session_->newConversation("Conversation " + std::to_string(session_->conversations().conversations().size() + 1)))
            {
                QMessageBox::information(this, I18n::translate("Conversation history"), I18n::translate("At most 16 conversations can be kept in this editor session."));
                return;
            }
            preview_->clear();
            shownPlan_ = nullptr;
            updateUi();
            tabs_->setCurrentIndex(0);
        });
        onClick(assistantSettings, [this] {
            settingsDialog_->exec();
            updateUi();
        });
        onClick(reviewChanges_, [this] { tabs_->setCurrentIndex(1); });
        onClick(reviewCorrection_, [this] { reviewAndSendCorrection(); });
        onClick(explain_, [this] { reviewAndSend(true); });
        onTrigger(responseAction_, [this] {
            QDialog dialog(this);
            dialog.setObjectName("AssistantResponseDialog");
            dialog.setWindowTitle(I18n::translate("Model response (read only)"));
            dialog.resize(680, 500);
            auto* dlgBody = new QVBoxLayout(&dialog);
            auto* text = new QPlainTextEdit;
            text->setFont(Theme::monoFont(11));
            text->setReadOnly(true);
            text->setPlainText(QString::fromStdString(session_->responseText()));
            dlgBody->addWidget(text);
            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
            dlgBody->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            dialog.exec();
        });
        onTrigger(renameConversation, [this] {
            const auto* current = session_->conversations().active();
            if (!current) return;
            bool ok = false;
            const auto name = QInputDialog::getText(this, I18n::translate("Rename conversation"),
                I18n::translate("Name"), QLineEdit::Normal, QString::fromStdString(current->name), &ok);
            if (ok) session_->conversations().rename(name.toStdString());
            updateUi();
        });
        onTrigger(clearConversation, [this] {
            if (QMessageBox::question(this, I18n::translate("Clear conversation"),
                I18n::translate("Clear this conversation's records? Applied scene edits remain available in Undo."),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
            session_->clearConversation();
            preview_->clear();
            shownPlan_ = nullptr;
            updateUi();
        });
        const auto writeNotes = [this](const std::string& notes) {
            session_->cancel();
            preview_->clear();
            shownPlan_ = nullptr;
            if (Arc::Editor::Assistant::saveProjectMemory(project_, notes))
            {
                savedNotes_ = notes;
                notes_->setPlainText(QString::fromStdString(notes));
                memoryStatus_->setText(I18n::translate("Project preferences saved"));
            }
            else
                memoryStatus_->setText(I18n::translate("Save failed: check the 8 KiB limit, credentials and project path"));
            updateUi();
        };
        onClick(saveNotes, [this, writeNotes] { writeNotes(notes_->toPlainText().toStdString()); });
        onClick(clearNotes, [this, writeNotes] {
            if (QMessageBox::question(this, I18n::translate("Project memory"), I18n::translate("Clear saved project preferences?"),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes) writeNotes("");
        });
        if (const auto notes = Arc::Editor::Assistant::loadProjectMemory(project_))
        {
            savedNotes_ = *notes;
            notes_->setPlainText(QString::fromStdString(*notes));
        }
        else
            memoryStatus_->setText(I18n::translate("Project preferences could not be loaded"));

        onClick(offline, [this] { resetOffline(); });
        onClick(settings, [this] {
            session_->cancel();
            preview_->clear();
            shownPlan_ = nullptr;
            auto config = configuration_;
            Arc::AI::AIError error;
            if (Arc::AI::editModelSettings(reinterpret_cast<void*>(settingsDialog_->winId()), config, "editor.plan", project_.settingsPath() / "EditorAI.json", error))
                reset(config);
            else
                updateUi();
        });
        onClick(config, [this] {
            QFile file(QString::fromStdWString((project_.settingsPath() / "EditorAI.json").wstring()));
            if (!file.open(QIODevice::ReadOnly) || file.size() > 65536)
            {
                status_->setText(I18n::translate("Provider config unavailable or too large"));
                return;
            }
            Arc::AI::AIConfiguration parsed;
            Arc::AI::AIError error;
            const auto data = file.readAll();
            if (!Arc::AI::parseConfiguration(std::string_view(data.constData(), static_cast<std::size_t>(data.size())), parsed, error)
                || !parsed.capabilities.contains("editor.plan"))
            {
                status_->setText(I18n::translate("Invalid editor.plan configuration"));
                return;
            }
            reset(parsed);
        });
        onClick(refresh, [this] { refreshResources(); });
        onClick(send_, [this] { reviewAndSend(); });
        onClick(cancel_, [this] {
            session_->cancel();
            preview_->clear();
            shownPlan_ = nullptr;
            updateUi();
        });
        onClick(apply_, [this] {
            auto message = I18n::translate("Apply exactly the displayed scene and script changes? Undo will restore them.");
            int deleted = 0;
            if (const auto* plan = session_->plan())
                for (const auto& change : plan->changes())
                    if (change.command == "entity.delete" && change.after == "null") ++deleted;
            if (deleted)
                message += "\n" + I18n::translate("This plan deletes %1 entities, including descendants.").arg(deleted);
            QMessageBox box(QMessageBox::Question, I18n::translate("Apply AI changes"), message, QMessageBox::Yes | QMessageBox::Cancel, this);
            box.setObjectName("AssistantApplyConfirmation");
            box.setDefaultButton(QMessageBox::Cancel);
            if (box.exec() != QMessageBox::Yes) return;
            applying_ = true;
            const auto result = session_->apply(project_, services_, true);
            applying_ = false;
            if (result.code == Arc::Editor::Assistant::PlanError::None && filesInPreview_)
            {
                if (filesChanged_) filesChanged_();
                // Existing project watcher will import/reload the file; no model code executes here.
                status_->setText(I18n::translate("Applied; resource watcher will refresh the script"));
            }
            updateUi();
            if (result.code == Arc::Editor::Assistant::PlanError::None)
                tabs_->setCurrentIndex(0);
        });

        modeListener_ = services_.onModeChanged([this](auto) { invalidate(); });
        documentListener_ = services_.onDocumentChanged([this] { invalidate(); });
        sceneListener_ = services_.onEditSceneChanged([this](const auto&) { if (!applying_) invalidate(); });

        timer_ = new QTimer(this);
        timer_->setInterval(25);
        connect(timer_, &QTimer::timeout, this, [this] {
            if (session_)
            {
                session_->tick(project_, services_, assets_);
                updateUi();
            }
        });
        timer_->start();
        resetOffline();
        if (const auto value = Arc::Editor::Assistant::loadAssistantPreferences(project_))
        {
            savedPreferences_ = *value;
            tokens_->setValue(static_cast<int>(value->outputTokens));
            timeout_->setValue(static_cast<int>(value->timeoutSeconds));
            providerDefault_->setChecked(value->providerDefaultOutput);
        }
        else
            preferencesStatus_->setText(I18n::translate("Output settings could not be loaded"));
        refreshResources();
        updateUi();
    }

    ~AssistantPanelCore() override
    {
        services_.removeListener(modeListener_);
        services_.removeListener(documentListener_);
        services_.removeListener(sceneListener_);
        shutdown();
    }

    void openSettings()
    {
        if (settingsDialog_)
        {
            settingsDialog_->exec();
            updateUi();
        }
    }

    const Arc::Editor::Assistant::FailureDetail* currentFailure() const
    {
        if (!session_ || session_->state() != Arc::Editor::Assistant::SessionState::Failed)
            return nullptr;
        return session_->latestFailure();
    }

    void shutdown()
    {
        if (timer_) timer_->stop();
        session_.reset();
        mock_.reset();
    }

    static void runSoon(std::function<void()> fn)
    {
        QTimer::singleShot(0, [f = std::move(fn)] { f(); });
    }

    bool beginPendingCloseSmoke()
    {
        requestIntent_->setCurrentIndex(requestIntent_->findData(static_cast<int>(Arc::Editor::Assistant::RequestIntent::Edit)));
        runSoon([] {
            for (auto* widget : QApplication::topLevelWidgets())
                if (auto* dialog = qobject_cast<QDialog*>(widget); dialog && dialog->objectName() == "AssistantInputReview")
                    dialog->accept();
        });
        scenario_->setCurrentIndex(0);
        prompt_->setPlainText("Offline acceptance sample");
        send_->click();
        return session_->state() == Arc::Editor::Assistant::SessionState::Waiting;
    }

    // Native smoke drives the same real controls/dialogs; it always resets to Mock.
    bool smoke()
    {
        using Intent = Arc::Editor::Assistant::RequestIntent;
        using State = Arc::Editor::Assistant::SessionState;
        resetOffline();

        QString lastReviewedIntentText;
        const auto approveReview = [&lastReviewedIntentText] {
            lastReviewedIntentText.clear();
            runSoon([&lastReviewedIntentText] {
                for (auto* widget : QApplication::topLevelWidgets())
                    if (auto* dialog = qobject_cast<QDialog*>(widget); dialog && dialog->objectName() == "AssistantInputReview")
                    {
                        if (auto* label = dialog->findChild<QLabel*>("AssistantReviewedIntent"))
                            lastReviewedIntentText = label->text();
                        dialog->accept();
                    }
            });
        };
        const auto setIntent = [this](Intent intent) {
            requestIntent_->setCurrentIndex(requestIntent_->findData(static_cast<int>(intent)));
        };
        const auto send = [&](int scenario, const QString& text = QStringLiteral("Offline acceptance sample")) {
            scenario_->setCurrentIndex(scenario);
            prompt_->setPlainText(text);
            approveReview();
            send_->click();
        };
        const auto waitForTerminal = [&] {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < 3000 && session_->state() == State::Waiting)
                QApplication::processEvents(QEventLoop::AllEvents, 25);
            updateUi();
            return session_->state();
        };
        const auto wait = [&] { return waitForTerminal() == State::Preview; };
        const auto apply = [&] {
            reviewChanges_->click();
            runSoon([] {
                for (auto* widget : QApplication::topLevelWidgets())
                    if (auto* box = qobject_cast<QMessageBox*>(widget); box && box->objectName() == "AssistantApplyConfirmation")
                        box->done(QMessageBox::Yes);
            });
            apply_->click();
            return session_->state() == State::Applied;
        };

        const auto count = services_.editScene().entityCount();
        const auto undo = services_.commandHistory().undoCount();

        // Phase 9 Model Decision (Automatic): (a) scenario 4 -> chat decision -> Explained, plan==nullptr, zero scene edits
        setIntent(Intent::Automatic);
        send(4, QStringLiteral("Offline acceptance sample"));
        const auto* activeConv = conversationBook_->active();
        if (waitForTerminal() != State::Explained
            || lastReviewedIntentText.isEmpty()
            || !activeConv || activeConv->turns.empty()
            || !activeConv->turns.back()->modelDecision.has_value()
            || *activeConv->turns.back()->modelDecision != Intent::Chat
            || session_->plan() != nullptr
            || apply_->isEnabled()
            || services_.editScene().entityCount() != count
            || services_.commandHistory().undoCount() != undo)
        {
            return false;
        }

        // Phase 9 Model Decision (Automatic): (b) scenario 0 -> edit decision -> Preview -> confirm apply -> undo baseline
        send(0, QStringLiteral("Offline acceptance sample"));
        activeConv = conversationBook_->active();
        if (waitForTerminal() != State::Preview
            || !activeConv || activeConv->turns.empty()
            || !activeConv->turns.back()->modelDecision.has_value()
            || *activeConv->turns.back()->modelDecision != Intent::Edit
            || services_.editScene().entityCount() != count
            || !apply()
            || services_.editScene().entityCount() != count + 2
            || !services_.undo()
            || services_.editScene().entityCount() != count)
        {
            return false;
        }
        const auto undoAfterAuto = services_.commandHistory().undoCount();

        // Explicitly select Edit mode for offline editing acceptance samples
        setIntent(Intent::Edit);
        send(0);
        if (!wait() || services_.editScene().entityCount() != count || preview_->toPlainText().isEmpty() || !apply()) return false;
        if (services_.editScene().entityCount() != count + 2 || services_.commandHistory().undoCount() != undoAfterAuto + 1) return false;
        if (!services_.undo() || services_.editScene().entityCount() != count || !services_.redo()) return false;
        send(0);
        cancel_->click();
        for (int i = 0; i < 10; ++i) QApplication::processEvents(QEventLoop::AllEvents, 10);
        if (session_->state() != State::Cancelled || services_.editScene().entityCount() != count + 2) return false;
        send(2);
        if (!wait() || !apply()) return false;
        const auto file = project_.scriptsPath() / "AIGenerated.lua";
        if (!std::filesystem::exists(file) || !services_.undo() || std::filesystem::exists(file)
            || !services_.redo() || !std::filesystem::exists(file)) return false;
        for (auto entity : services_.editScene().entities())
            if (services_.editScene().entityName(entity) == "AI Marker")
            {
                if (!services_.selectEntity(entity)) return false;
                break;
            }
        selected_->setChecked(true);
        inputBudget_->setValue(65536);
        send(5);
        if (!wait() || !apply()) return false;
        if (services_.editScene().entityCount() != count + 12 || services_.selectedEntities().size() != 10) return false;
        const auto copies = services_.selectedEntities();
        const auto conversation = conversationBook_->activeId();
        if (!services_.undo() || services_.editScene().entityCount() != count + 2 || !services_.redo()) return false;

        // Follow-up read-only question in Automatic mode after duplicating ten copies (zero extra edits)
        setIntent(Intent::Automatic);
        send(4, QStringLiteral("How were those ten copies created?"));
        if (waitForTerminal() != State::Explained
            || session_->plan() != nullptr
            || apply_->isEnabled()
            || services_.editScene().entityCount() != count + 12)
        {
            return false;
        }

        setIntent(Intent::Edit);
        selected_->setChecked(false);
        send(6);
        if (!wait() || !apply()) return false;
        send(6);
        if (!wait() || !apply()) return false;
        for (auto entity : copies)
            if (std::abs(services_.editScene().getComponent<Arc::Scene::TransformComponent>(entity).rotation.w - .70710678F) > 1e-4F) return false;
        send(0);
        findChild<QPushButton*>("AssistantNewConversation")->click();
        if (session_->state() != State::Cancelled || !conversationBook_->active()->turns.empty()) return false;
        conversations_->setCurrentIndex(conversations_->findData(QString::fromStdString(conversation.toString())));
        if (conversationBook_->activeId() != conversation || history_->toPlainText().isEmpty()) return false;
        bool settingsVisible = false;
        runSoon([&] {
            settingsVisible = settingsDialog_->isVisible() && notes_->window() == settingsDialog_ && resources_->window() == settingsDialog_;
            settingsTabs_->setCurrentIndex(1);
            QApplication::processEvents();
            settingsVisible = settingsVisible && Arc::Editor::SmokeScreenshots{}.save(
                "assistant-settings",settingsDialog_->grab().toImage());
            settingsTabs_->setCurrentWidget(notes_->parentWidget());
            notes_->setPlainText("Default spacing 1.2");
            findChild<QPushButton*>("AssistantSaveProjectMemory")->click();
            settingsDialog_->accept();
        });
        findChild<QPushButton*>("AssistantSettings")->click();
        if (!settingsVisible) return false;
        const auto notes = Arc::Editor::Assistant::loadProjectMemory(project_);
        if (!notes || *notes != "Default spacing 1.2") return false;
        runSoon([&] {
            settingsTabs_->setCurrentIndex(2);
            tokens_->setValue(8192);
            providerDefault_->setChecked(true);
            findChild<QPushButton*>("AssistantSaveOutputSettings")->click();
            settingsDialog_->accept();
        });
        findChild<QPushButton*>("AssistantSettings")->click();
        const auto saved = Arc::Editor::Assistant::loadAssistantPreferences(project_);
        if (!saved || saved->outputTokens != 8192 || !saved->providerDefaultOutput) return false;
        {
            AssistantPanelCore restored(project_, services_, assets_);
            const bool loaded = restored.tokens_->value() == 8192 && restored.providerDefault_->isChecked();
            restored.shutdown();
            if (!loaded) return false;
        }

        // Scenario 7 (missing localId): first with default maxFormatCorrections_ == false (0)
        selected_->setChecked(true);
        maxFormatCorrections_->setChecked(false);
        const auto countBeforeFailure = services_.editScene().entityCount();
        const auto undoBeforeFailure = services_.commandHistory().undoCount();
        setIntent(Intent::Edit);
        send(7);
        if (waitForTerminal() != State::Failed
            || !session_->latestFailure()
            || session_->latestFailure()->message.find("localId") == std::string::npos
            || !responseAction_->isEnabled()
            || reviewCorrection_->isVisible())
        {
            return false;
        }
        approveReview();
        explain_->click();
        if (waitForTerminal() != State::Explained
            || session_->plan() != nullptr
            || services_.editScene().entityCount() != countBeforeFailure
            || services_.commandHistory().undoCount() != undoBeforeFailure
            || history_->toPlainText().indexOf("localId") < 0
            || tabs_->currentIndex() != 0)
        {
            return false;
        }
        bool rawReadOnly = false;
        runSoon([&] {
            for (auto* widget : QApplication::topLevelWidgets())
                if (auto* dialog = qobject_cast<QDialog*>(widget); dialog && dialog->objectName() == "AssistantResponseDialog")
                {
                    auto* text = dialog->findChild<QPlainTextEdit*>();
                    rawReadOnly = text && text->isReadOnly() && text->toPlainText().contains("localId");
                    dialog->reject();
                }
        });
        responseAction_->trigger();
        if (!rawReadOnly) return false;

        // Phase 9 Step 3: Scenario 7 with maxFormatCorrections_ == true (1) -> separate review -> Preview -> separate Apply + Undo/Redo
        maxFormatCorrections_->setChecked(true);
        setIntent(Intent::Edit);
        send(7);
        if (waitForTerminal() != State::Failed
            || !reviewCorrection_->isVisible()
            || services_.editScene().entityCount() != countBeforeFailure)
        {
            maxFormatCorrections_->setChecked(false);
            return false;
        }
        approveReview();
        reviewCorrection_->click();
        if (waitForTerminal() != State::Preview
            || session_->correctionAttempts() != 1
            || !correctionCount_->text().contains("1")
            || services_.editScene().entityCount() != countBeforeFailure
            || !apply())
        {
            maxFormatCorrections_->setChecked(false);
            return false;
        }
        const auto countAfterRepair = services_.editScene().entityCount();
        if (countAfterRepair <= countBeforeFailure
            || !services_.undo() || services_.editScene().entityCount() != countBeforeFailure
            || !services_.redo() || services_.editScene().entityCount() != countAfterRepair)
        {
            maxFormatCorrections_->setChecked(false);
            return false;
        }
        maxFormatCorrections_->setChecked(false);
        return true;
    }

protected:
    void hideEvent(QHideEvent* event) override
    {
        if (session_) session_->cancel();
        QWidget::hideEvent(event);
    }

private:
    using Json = nlohmann::json;

    static QString failureCategoryLabel(const Arc::Editor::Assistant::FailureDetail& error)
    {
        using namespace Arc::Editor;
        using PlanError = Arc::Editor::Assistant::PlanError;
        using AIErrorCode = Arc::AI::ErrorCode;

        if (error.phase == "plan" || error.phase == "apply" || error.phase == "context" || error.phase == "reply")
        {
            switch (static_cast<PlanError>(error.code))
            {
            case PlanError::IncompleteResponse: return I18n::translate("Output truncated / incomplete");
            case PlanError::InvalidJson: return I18n::translate("Invalid JSON format");
            case PlanError::Schema: return I18n::translate("Schema / protocol validation failed");
            case PlanError::ResourceLimit: return I18n::translate("Resource or size limit exceeded");
            case PlanError::Forbidden: return I18n::translate("Forbidden operation or out-of-scope edit");
            case PlanError::InvalidReference: return I18n::translate("Invalid entity or asset reference");
            case PlanError::InvalidValue: return I18n::translate("Invalid property value");
            case PlanError::Stale: return I18n::translate("Context changed (stale); create a new request");
            case PlanError::Busy: return I18n::translate("Editor busy; preview preserved");
            case PlanError::ConfirmationRequired: return I18n::translate("Confirmation required");
            case PlanError::FileChangesPending: return I18n::translate("File changes pending");
            case PlanError::InvalidState: return I18n::translate("Invalid session state");
            case PlanError::ApplyFailed: return I18n::translate("Apply failed");
            case PlanError::None: break;
            }
        }
        else if (error.phase == "provider" || error.phase == "submit" || error.phase == "admission")
        {
            switch (static_cast<AIErrorCode>(error.code))
            {
            case AIErrorCode::InvalidRequest: return I18n::translate("Invalid request");
            case AIErrorCode::UnsupportedCapability: return I18n::translate("Unsupported capability");
            case AIErrorCode::Configuration: return I18n::translate("Provider configuration rejected");
            case AIErrorCode::Authentication: return I18n::translate("Authentication failed");
            case AIErrorCode::RateLimited: return I18n::translate("Rate limit reached");
            case AIErrorCode::Timeout: return I18n::translate("Request timed out");
            case AIErrorCode::Cancelled: return I18n::translate("Request cancelled");
            case AIErrorCode::Network: return I18n::translate("Network error");
            case AIErrorCode::Protocol: return I18n::translate("Provider protocol error");
            case AIErrorCode::ResourceLimit: return I18n::translate("Budget or resource limit exceeded");
            case AIErrorCode::ProviderClosed: return I18n::translate("Provider closed");
            }
        }
        return I18n::translate("Host error");
    }

    static QString formatFailureLine(const Arc::Editor::Assistant::FailureDetail& error)
    {
        using namespace Arc::Editor;
        const auto phase = error.phase == "plan" ? "Plan validation"
            : error.phase == "provider" ? "Provider request"
            : error.phase == "apply" ? "Apply changes"
            : error.phase == "context" ? "Context check"
            : error.phase == "reply" ? "Response / reply protocol"
            : "Request admission";
        QString line = I18n::translate("Host error [%1], code %2")
                           .arg(I18n::translate(phase))
                           .arg(error.code)
            + QStringLiteral(" · ") + failureCategoryLabel(error);
        if (error.command)
            line += QStringLiteral(" · ") + I18n::translate("Command %1").arg(*error.command + 1);
        return line;
    }

    Arc::Editor::Assistant::AssistantPreferences currentPreferences() const
    {
        return {static_cast<unsigned>(tokens_->value()), static_cast<unsigned>(timeout_->value()), providerDefault_->isChecked()};
    }

    void persistPreferences()
    {
        const auto value = currentPreferences();
        if (Arc::Editor::Assistant::saveAssistantPreferences(project_, value))
        {
            savedPreferences_ = value;
            preferencesStatus_->setText(Arc::Editor::I18n::translate("Output settings saved; restored after restart"));
        }
        else
            preferencesStatus_->setText(Arc::Editor::I18n::translate("Unable to save output settings in this project"));
    }

    void resetOffline()
    {
        Arc::AI::AIConfiguration config;
        Arc::AI::ProviderDefinition definition;
        definition.id = "offline";
        definition.kind = Arc::AI::ProviderKind::Mock;
        definition.model = "editor-demo-v1";
        config.providers["offline"] = definition;
        config.capabilities["editor.plan"] = "offline";
        config.policy.inputTokenAllowance = 65536;
        reset(config);
    }

    void reset(const Arc::AI::AIConfiguration& config)
    {
        session_.reset();
        mock_ = std::make_shared<Arc::AI::MockProvider>();
        session_ = std::make_unique<Arc::Editor::Assistant::AssistantSession>([mock = mock_](const auto& definition) -> std::shared_ptr<Arc::AI::IAIProvider> {
            if (definition.kind == Arc::AI::ProviderKind::Mock) return mock;
            return std::make_shared<Arc::AI::CompatibleProvider>(definition);
        }, [] { return std::chrono::steady_clock::now(); }, conversationBook_);
        const bool firstConversation = conversationBook_->conversations().empty();
        session_->bindConversations(project_, services_);
        if (firstConversation) conversationBook_->rename(Arc::Editor::I18n::translate("Conversation").toStdString());
        if (!session_->configure(config))
        {
            updateUi();
            return;
        }
        configuration_ = config;
        inputBudget_->setValue(static_cast<int>(config.policy.inputTokenAllowance));
        const auto& definition = config.providers.at(config.capabilities.at("editor.plan"));
        offline_ = definition.kind == Arc::AI::ProviderKind::Mock;
        scenario_->setEnabled(offline_);

        QString displayId = QString::fromStdString(definition.id);
        if (!offline_)
        {
            std::vector<Arc::AI::ModelProfile> profiles;
            Arc::AI::AIError profileError;
            Arc::AI::ModelProfileStore store(Arc::AI::modelProfileDirectory());
            if (store.load(profiles, profileError))
            {
                for (const auto& profile : profiles)
                {
                    if (profile.id == definition.id && !profile.name.empty())
                    {
                        displayId = QString::fromStdString(profile.name);
                        break;
                    }
                }
            }
            if (!displayId.contains(QLatin1Char(' ')) && displayId.size() > 20)
                displayId = displayId.left(12) + QStringLiteral("…");
        }
        const QString fullIdText = QString::fromStdString(definition.id + " / " + definition.model);
        route_->setToolTip(fullIdText);
        const auto legacyFmt = session_->configuredEditFormat();
        route_->setText((offline_ ? Arc::Editor::I18n::translate("Offline demo: ") : Arc::Editor::I18n::translate("Configured provider: "))
            + displayId + QStringLiteral(" / ") + QString::fromStdString(definition.model)
            + " · " + Arc::Editor::I18n::translate("Saved legacy format: ")
            + Arc::Editor::I18n::translate(legacyFmt == Arc::AI::OutputFormat::JsonSchema
                ? "Strict JSON Schema"
                : legacyFmt == Arc::AI::OutputFormat::JsonObject
                    ? "JSON object (host validates fields)"
                    : "Text (host validates JSON)"));
        preview_->clear();
        shownPlan_ = nullptr;
        tabs_->setCurrentIndex(0);
        updateUi();
    }

    void invalidate()
    {
        if (!session_ || applying_) return;
        const auto state = session_->state();
        if (state == Arc::Editor::Assistant::SessionState::Waiting
            || state == Arc::Editor::Assistant::SessionState::Preview
            || state == Arc::Editor::Assistant::SessionState::Reviewed)
        {
            session_->cancel();
            preview_->clear();
            shownPlan_ = nullptr;
        }
        updateUi();
    }

    void refreshResources()
    {
        resources_->clear();
        for (const auto id : assets_.assetIds())
        {
            const auto* asset = assets_.find(id);
            auto* item = new QListWidgetItem(QString::fromStdString(asset->relativePath.generic_string()), resources_);
            item->setData(Qt::UserRole, QString::fromStdString(id.toString()));
            item->setCheckState(Qt::Unchecked);
        }
    }

    Json demo(const Arc::Editor::Assistant::ContextScope& scope)
    {
        Json commands = Json::array();
        std::string explanation = "Offline demo uses fixed sample plans; no model request was made.";
        switch (scenario_->currentIndex())
        {
        case 0:
            commands = {
                {{"id", "entity.create"}, {"localId", "camera"}, {"name", "AI Camera"}},
                {{"id", "component.add"}, {"entity", "camera"}, {"component", "Camera"}},
                {{"id", "entity.set_property"}, {"entity", "camera"}, {"component", "Camera"}, {"property", "primary"}, {"value", true}},
                {{"id", "entity.create"}, {"localId", "marker"}, {"name", "AI Marker"}},
                {{"id", "component.add"}, {"entity", "marker"}, {"component", "Sprite"}}};
            break;
        case 1:
            if (!scope.entities.empty())
                commands.push_back({{"id", "entity.rename"}, {"entity", scope.entities.front().id.toString()}, {"name", "AI Renamed"}});
            break;
        case 2:
            commands.push_back({{"id", "script.propose"},
                {"path", (project_.scriptsPath() / "AIGenerated.lua").lexically_relative(project_.root()).generic_string()},
                {"text", "return { update = function(self, dt)\n    -- Add deterministic gameplay here.\nend }\n"}});
            break;
        case 3:
            if (!scope.scripts.empty())
                commands.push_back({{"id", "script.propose"}, {"script", scope.scripts.front().asset.toString()}, {"text", "return { update = function(self, dt) end }\n"}});
            break;
        case 5:
            if (!scope.entities.empty())
                commands.push_back({{"id", "entity.duplicate"}, {"entities", Json::array({scope.entities.front().id.toString()})},
                    {"count", 10}, {"step", {1.2, 0, 0}}, {"localId", "copies"}});
            break;
        case 6:
        {
            Json references = Json::array();
            if (const auto* conversation = conversationBook_->active())
                for (auto it = conversation->turns.rbegin(); it != conversation->turns.rend(); ++it)
                    if ((*it)->result && Arc::Editor::Assistant::turnStatus(**it) == "applied" && !(*it)->result->createdRoots.empty())
                    {
                        for (auto uuid : (*it)->result->createdRoots)
                            if (services_.editScene().isAlive({uuid})) references.push_back(uuid.toString());
                        break;
                    }
            if (!references.empty())
                commands.push_back({{"id", "entity.transform"}, {"entities", references}, {"translation", {0, 0, 0}},
                    {"rotationDegrees", {45, 0, 0}}, {"scale", {1, 1, 1}}, {"space", "world"}, {"pivot", "individual"}});
            break;
        }
        case 7:
            if (!scope.entities.empty())
                commands.push_back({{"id", "entity.duplicate"}, {"entities", Json::array({scope.entities.front().id.toString()})},
                    {"count", 10}, {"step", {1, 0, 0}}});
            break;
        default:
            explanation = "Selected diagnostics are data. Review the script resource and line; the offline demo does not infer a diagnosis or run code.";
            break;
        }
        return {{"version", 1}, {"commands", commands}, {"explanation", explanation}};
    }

    bool showInputReviewDialog(const bool isCorrection)
    {
        using namespace Arc::Editor;
        using Intent = Arc::Editor::Assistant::RequestIntent;

        QDialog dialog(this);
        dialog.setObjectName("AssistantInputReview");
        dialog.setWindowTitle(I18n::translate(isCorrection ? "Review format correction request" : "Review shared input"));
        dialog.resize(680, 560);
        auto* dlgLayout = new QVBoxLayout(&dialog);

        auto* reviewedIntent = new QLabel(&dialog);
        reviewedIntent->setObjectName("AssistantReviewedIntent");
        reviewedIntent->setWordWrap(true);
        const bool nativeTools = session_->usesNativeTools();
        if (isCorrection)
        {
            reviewedIntent->setProperty("badge", "ai");
            reviewedIntent->setText(I18n::translate(nativeTools
                ? "Format correction (additional request 1/1, native tool propose_editor_plan, tool_choice=required, strict=true): structural repair only; corrected plan still requires separate preview confirmation."
                : "Format correction (additional request 1/1, charged to the same project budget): structural repair only; corrected plan still requires separate preview confirmation."));
        }
        else if (session_->intent() == Intent::Automatic)
        {
            reviewedIntent->setProperty("badge", "ai");
            reviewedIntent->setText(I18n::translate(nativeTools
                ? "Automatic mode (native tool_choice=auto): model replies directly in natural language or calls propose_editor_plan to propose edits; any edit still requires host validation and separate preview confirmation."
                : "Automatic mode (pending model decision): model chooses chat, clarification, or edit plan in one response; any edit still requires host validation and separate preview confirmation."));
        }
        else if (session_->intent() == Intent::Edit)
        {
            reviewedIntent->setProperty("badge", "edit");
            reviewedIntent->setText(I18n::translate(nativeTools
                ? "Edit mode (native tool_choice=required): model must call propose_editor_plan with strict Schema; plain text alone cannot satisfy an edit request."
                : "Edit mode: structured plan validated by host and requires separate preview confirmation before applying."));
        }
        else if (session_->intent() == Intent::Chat)
        {
            reviewedIntent->setProperty("badge", "ai");
            reviewedIntent->setText(I18n::translate("Read-only chat mode (Text protocol, no tools): plain-text reply only; no editing commands or tool calls will be generated or executed."));
        }
        else
        {
            reviewedIntent->setProperty("warningBanner", true);
            reviewedIntent->setText(I18n::translate("Intent needs clarification (read-only reply). Specify the target action or switch to Edit mode to modify the scene."));
        }
        dlgLayout->addWidget(reviewedIntent);

        auto* note = new QLabel(I18n::translate("Selected entities include their directly referenced resources below. Review before sending."), &dialog);
        note->setProperty("muted", true);
        note->setWordWrap(true);
        dlgLayout->addWidget(note);

        auto* text = new QPlainTextEdit(&dialog);
        text->setFont(Theme::monoFont(11));
        text->setReadOnly(true);
        text->setPlainText(QString::fromStdString(session_->reviewedInput()));
        dlgLayout->addWidget(text, 1);

        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        buttons->button(QDialogButtonBox::Ok)->setProperty("variant", "primary");
        buttons->button(QDialogButtonBox::Ok)->setText(offline_ ? I18n::translate("Send to offline demo") : I18n::translate("Send to configured provider"));
        dlgLayout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        return dialog.exec() == QDialog::Accepted;
    }

    void reviewAndSend(bool explainFailure = false)
    {
        using Intent = Arc::Editor::Assistant::RequestIntent;
        if (static_cast<unsigned>(inputBudget_->value()) != configuration_.policy.inputTokenAllowance)
        {
            auto config = configuration_;
            config.policy.inputTokenAllowance = static_cast<unsigned>(inputBudget_->value());
            reset(config);
        }
        Arc::Editor::Assistant::ContextScope scope;
        scope.includeReflection = reflection_->isChecked();
        if (!explainFailure)
        {
            if (selected_->isChecked()) scope.entities = services_.selectedEntities();
            scope.includeSubtrees = selected_->isChecked() || historyShared_->isChecked();
            for (int index = 0; index < resources_->count(); ++index)
            {
                const auto* item = resources_->item(index);
                if (item->checkState() != Qt::Checked) continue;
                const auto id = Arc::Core::Uuid::parse(item->data(Qt::UserRole).toString().toStdString());
                if (!id) continue;
                scope.assets.push_back(*id);
                const auto* record = assets_.find(*id);
                if (!record)
                {
                    status_->setText(Arc::Editor::I18n::translate("Resource choices changed; refresh the list"));
                    return;
                }
                if (sources_->isChecked() && record->type == Arc::Assets::AssetType::Script)
                {
                    const auto text = Arc::Editor::Assistant::readAssistantScript(project_, assets_, *id);
                    if (!text)
                    {
                        status_->setText(Arc::Editor::I18n::translate("Selected script cannot be safely read (32 KiB limit)"));
                        return;
                    }
                    scope.scripts.push_back({*id, 1, *text});
                }
            }
            if (errors_->isChecked())
                for (std::size_t i = 0; i < std::min<std::size_t>(16, services_.scriptDiagnostics().size()); ++i)
                    scope.diagnosticIndices.push_back(i);
        }

        const auto selectedIntent = static_cast<Intent>(requestIntent_->currentData().toInt());
        const std::uint32_t maxCorrections = maxFormatCorrections_->isChecked() ? 1u : 0u;
        const bool reviewed = explainFailure
            ? session_->reviewFailure(project_, services_, assets_, static_cast<unsigned>(tokens_->value()),
                  Arc::AI::Milliseconds{timeout_->value() * 1000}, providerDefault_->isChecked())
            : session_->review(project_, services_, assets_, scope, prompt_->toPlainText().toStdString(),
                  static_cast<unsigned>(tokens_->value()), Arc::AI::Milliseconds{timeout_->value() * 1000},
                  historyShared_->isChecked(), notesShared_->isChecked() ? savedNotes_ : std::string{},
                  providerDefault_->isChecked(), selectedIntent, maxCorrections);
        if (!reviewed)
        {
            updateUi();
            return;
        }
        if (!showInputReviewDialog(false))
        {
            session_->cancel();
            updateUi();
            return;
        }
        if (offline_)
        {
            bool enqueued = false;
            if (explainFailure)
            {
                const auto* failure = session_->latestFailure();
                const std::string reply = std::string("编辑器报告的实际错误：")
                    + (failure ? failure->message : "错误详情不可用")
                    + "。该失败请求未应用任何修改。离线演示仅复述诊断，不推测未报告的原因。";
                enqueued = mock_->enqueueScript({{{Arc::AI::Milliseconds{100}, Arc::AI::TextDelta{reply}},
                    {Arc::AI::Milliseconds{200}, Arc::AI::MockCompletion{Arc::AI::FinishReason::Stop}}}});
            }
            else if (session_->usesNativeTools())
            {
                const Json d = demo(scope);
                if (session_->intent() == Intent::Automatic
                    && (scenario_->currentIndex() == 4 || d["commands"].empty()))
                {
                    const std::string reply = scenario_->currentIndex() == 4
                        ? d.value("explanation", std::string("离线只读演示回复：未生成或执行任何编辑提案。"))
                        : std::string("离线澄清演示回复：请先在共享上下文中勾选目标实体或脚本，或选择创建类样板。");
                    enqueued = mock_->enqueueScript({{{Arc::AI::Milliseconds{100}, Arc::AI::TextDelta{reply}},
                        {Arc::AI::Milliseconds{200}, Arc::AI::MockCompletion{Arc::AI::FinishReason::Stop}}}});
                }
                else
                {
                    Arc::AI::ToolCall call{"offline_call_1", "propose_editor_plan", d.dump()};
                    enqueued = mock_->enqueueScript({{{Arc::AI::Milliseconds{150},
                        Arc::AI::MockCompletion{Arc::AI::FinishReason::ToolCalls, {}, {std::move(call)}}}}});
                }
            }
            else if (session_->intent() == Intent::Edit)
            {
                const std::string response = demo(scope).dump();
                enqueued = mock_->enqueueScript({{{Arc::AI::Milliseconds{100}, Arc::AI::TextDelta{response}},
                    {Arc::AI::Milliseconds{200}, Arc::AI::MockCompletion{Arc::AI::FinishReason::Stop}}}});
            }
            else if (session_->intent() == Intent::Chat)
            {
                const std::string reply = "离线只读演示回复：当前处于只读聊天模式，不会生成或执行任何编辑命令。如需修改场景，请切换到“编辑”模式。";
                enqueued = mock_->enqueueScript({{{Arc::AI::Milliseconds{100}, Arc::AI::TextDelta{reply}},
                    {Arc::AI::Milliseconds{200}, Arc::AI::MockCompletion{Arc::AI::FinishReason::Stop}}}});
            }
            else
            {
                const std::string reply = "离线澄清演示回复：当前请求意图尚不明确，未生成或执行任何编辑命令。请明确说明要执行的操作与目标，或切换到“编辑”模式。";
                enqueued = mock_->enqueueScript({{{Arc::AI::Milliseconds{100}, Arc::AI::TextDelta{reply}},
                    {Arc::AI::Milliseconds{200}, Arc::AI::MockCompletion{Arc::AI::FinishReason::Stop}}}});
            }
            if (!enqueued)
            {
                status_->setText(Arc::Editor::I18n::translate("Offline demo unavailable"));
                return;
            }
        }
        session_->sendReviewed(project_, services_, assets_);
        preview_->clear();
        shownPlan_ = nullptr;
        updateUi();
    }

    void reviewAndSendCorrection()
    {
        if (!session_ || !session_->canReviewCorrection())
            return;
        if (!session_->reviewCorrection(project_, services_, assets_))
        {
            updateUi();
            return;
        }
        if (!showInputReviewDialog(true))
        {
            session_->cancel();
            updateUi();
            return;
        }
        if (offline_)
        {
            const std::string reviewed = session_->reviewedInput();
            constexpr std::string_view marker = "ALLOWED STRUCTURAL REPAIR DATA (commands must match exactly):\n";
            const std::size_t pos = reviewed.rfind(marker);
            Json allowed = Json::array();
            if (pos != std::string::npos)
            {
                std::string tail = reviewed.substr(pos + marker.size());
                if (const std::size_t nl = tail.find('\n'); nl != std::string::npos)
                    tail.resize(nl);
                try
                {
                    const Json parsed = Json::parse(tail);
                    if (parsed.is_object() && parsed.contains("commands") && parsed["commands"].is_array())
                        allowed = parsed["commands"];
                    else if (parsed.is_array())
                        allowed = parsed;
                }
                catch (...)
                {
                    allowed = Json::array();
                }
            }
            bool enqueued = false;
            if (session_->usesNativeTools())
            {
                const std::string args = Json{
                    {"version", 1},
                    {"commands", allowed},
                    {"explanation", "Offline structural format repair preview."}}.dump();
                Arc::AI::ToolCall call{"offline_repair_1", "propose_editor_plan", args};
                enqueued = mock_->enqueueScript({{{Arc::AI::Milliseconds{150},
                    Arc::AI::MockCompletion{Arc::AI::FinishReason::ToolCalls, {}, {std::move(call)}}}}});
            }
            else
            {
                const bool needsDecisionEnvelope =
                    reviewed.find("The outer decision envelope MUST include intent=edit.") != std::string::npos;
                Json envelope{
                    {"version", 1},
                    {"commands", allowed},
                    {"explanation", "Offline structural format repair preview."}};
                if (needsDecisionEnvelope)
                    envelope["intent"] = "edit";
                const std::string response = envelope.dump();
                enqueued = mock_->enqueueScript({{{Arc::AI::Milliseconds{100}, Arc::AI::TextDelta{response}},
                    {Arc::AI::Milliseconds{200}, Arc::AI::MockCompletion{Arc::AI::FinishReason::Stop}}}});
            }
            if (!enqueued)
            {
                status_->setText(Arc::Editor::I18n::translate("Offline demo unavailable"));
                return;
            }
        }
        session_->sendReviewed(project_, services_, assets_);
        preview_->clear();
        shownPlan_ = nullptr;
        updateUi();
    }

    void updateUi()
    {
        using namespace Arc::Editor;
        using State = Arc::Editor::Assistant::SessionState;

        if (!session_) return;
        session_->bindConversations(project_, services_);
        QStringList names, ids;
        for (const auto& conversation : conversationBook_->conversations())
            if (conversationBook_->compatible(conversation))
            {
                names.push_back(QString::fromStdString(conversation.name));
                ids.push_back(QString::fromStdString(conversation.id.toString()));
            }
        bool refresh = conversations_->count() != names.size();
        for (int index = 0; !refresh && index < names.size(); ++index)
            refresh = conversations_->itemText(index) != names[index] || conversations_->itemData(index).toString() != ids[index];
        const QSignalBlocker blocker(conversations_);
        if (refresh)
        {
            conversations_->clear();
            for (int i = 0; i < names.size(); ++i) conversations_->addItem(names[i], ids[i]);
        }
        conversations_->setCurrentIndex(conversations_->findData(QString::fromStdString(conversationBook_->activeId().toString())));

        QString history;
        if (const auto* conversation = conversationBook_->active())
            for (const auto& turn : conversation->turns)
            {
                history += I18n::translate("You") + "\n"
                    + (turn->intent == "Explain the last error" ? I18n::translate("Explain the last error...") : QString::fromStdString(turn->intent))
                    + "\n\n";
                history += I18n::translate("Assistant") + "\n";
                if (!turn->reply.empty())
                    history += QString::fromStdString(turn->reply) + "\n";
                const auto state = Arc::Editor::Assistant::turnStatus(*turn);
                const auto statusText = state == "waiting" ? "Waiting for reply"
                    : state == "preview" ? "Awaiting preview confirmation"
                    : state == "applied" ? "Applied"
                    : state == "undone" ? "Undone"
                    : state == "failed" ? "Failed"
                    : state == "stale" ? "Context changed"
                    : state == "explained" ? "Explanation only"
                    : state == "correction_review" ? "Reviewing format correction"
                    : "Cancelled";
                history += I18n::translate(statusText);
                if (turn->modelDecision.has_value())
                {
                    using Intent = Arc::Editor::Assistant::RequestIntent;
                    const char* decisionLabel = *turn->modelDecision == Intent::Chat
                        ? "Model decision: Chat"
                        : *turn->modelDecision == Intent::Clarify
                            ? "Model decision: Clarification"
                            : "Model decision: Edit proposal";
                    history += QStringLiteral(" · ") + I18n::translate(decisionLabel);
                }
                if (turn->correctionRequests > 0)
                    history += QStringLiteral(" · ") + I18n::translate("Format correction requests: %1/1").arg(turn->correctionRequests);
                if (turn->result && !turn->result->createdRoots.empty())
                    history += QStringLiteral(" · ") + I18n::translate("New objects: %1").arg(turn->result->createdRoots.size());
                if (turn->correctionSourceFailure)
                {
                    history += "\n" + I18n::translate("Source failure: ") + formatFailureLine(*turn->correctionSourceFailure);
                }
                if (turn->failure)
                {
                    const auto& error = *turn->failure;
                    history += "\n" + formatFailureLine(error);
                    auto message = QString::fromStdString(error.message);
                    if (error.finishReason == "length")
                    {
                        message = I18n::translate("The service stopped at its output limit. Partial output was not applied. Open Settings > Advanced to change output length or use the service default; also check the service's reasoning setting.")
                            + "\n" + I18n::translate("Original output setting: %1 · Received text: %2 bytes")
                                .arg(error.providerDefaultOutput ? I18n::translate("Service default")
                                    : error.outputLimit ? QString::number(*error.outputLimit)
                                    : I18n::translate("Unknown"))
                                .arg(error.responseBytes.value_or(0));
                    }
                    for (const auto prefix : {"Missing required fields: ", "Unexpected fields; allowed fields: "})
                        if (message.startsWith(prefix))
                        {
                            message = I18n::translate(prefix) + message.mid(static_cast<qsizetype>(std::char_traits<char>::length(prefix)));
                            break;
                        }
                    history += "\n" + message;
                }
                history += "\n\n────────────────\n\n";
            }
        if (history_->toPlainText() != history)
        {
            auto* bar = history_->verticalScrollBar();
            const auto position = bar->value();
            const bool follow = bar->maximum() - position < 8;
            history_->setPlainText(history);
            bar->setValue(follow ? bar->maximum() : position);
        }

        const auto* plan = session_->plan();
        if (plan && plan != shownPlan_)
        {
            QString output = QString::fromStdString(plan->explanation());
            for (const auto& change : plan->changes())
            {
                const bool file = change.command == "script.propose";
                const auto target = file ? change.property : change.entity.toString() + " " + change.component + (change.property.empty() ? "" : "." + change.property);
                output += "\n\n" + QString::fromStdString((file ? std::string("Update script") : change.command) + "\n" + target)
                    + "\nBEFORE:\n" + QString::fromStdString(change.before) + "\nAFTER:\n" + QString::fromStdString(change.after);
            }
            preview_->setPlainText(output);
            filesInPreview_ = plan->hasFileChanges();
            shownPlan_ = plan;
        }
        else if (!plan && shownPlan_ != nullptr)
        {
            preview_->clear();
            shownPlan_ = nullptr;
        }

        const bool inPreview = session_->state() == State::Preview && plan != nullptr && !plan->changes().empty();
        apply_->setEnabled(inPreview && services_.isEditing());
        const bool waiting = session_->state() == State::Waiting;
        send_->setEnabled(services_.isEditing() && !waiting);
        reviewChanges_->setVisible(inPreview);

        const auto* currentConversation = conversationBook_->active();
        const bool hasLatestFailure = currentConversation && !currentConversation->turns.empty() && currentConversation->turns.back()->failure.has_value();
        reviewCorrection_->setVisible(session_->canReviewCorrection());
        reviewCorrection_->setEnabled(services_.isEditing() && !waiting);
        explain_->setVisible(hasLatestFailure);
        explain_->setEnabled(services_.isEditing() && !waiting);
        responseAction_->setEnabled(!session_->responseText().empty());
        cancel_->setVisible(waiting || inPreview);

        const auto activeIntent = static_cast<Arc::Editor::Assistant::RequestIntent>(requestIntent_->currentData().toInt());
        const QString protocolSummary = activeIntent == Arc::Editor::Assistant::RequestIntent::Chat
            ? I18n::translate("Protocol: Read-only Text")
            : activeIntent == Arc::Editor::Assistant::RequestIntent::Edit
                ? I18n::translate("Protocol: Native tool (required, strict Schema)")
                : I18n::translate("Protocol: Native tool (auto) + Text");

        const QString fullSummaryTooltip = protocolSummary + "\n"
            + I18n::translate("Selected: %1 · Recent conversation: %2 · Project preferences: %3")
                  .arg(selected_->isChecked() ? services_.selectedEntities().size() : 0)
                  .arg(historyShared_->isChecked() ? I18n::translate("On") : I18n::translate("Off"))
                  .arg(notesShared_->isChecked() ? I18n::translate("On") : I18n::translate("Off"))
            + "\n" + I18n::translate("Output: %1").arg(providerDefault_->isChecked() ? I18n::translate("Service default") : QString::number(tokens_->value()))
            + " · " + I18n::translate(maxFormatCorrections_->isChecked() ? "Format correction: Max 1" : "Format correction: Off (0)");

        sharedSummary_->setText(protocolSummary);
        sharedSummary_->setToolTip(fullSummaryTooltip);

        // Phase 9 Step 3: Distinguish logical correction requests, transport attempts, and budget rejections
        const auto diagnostics = session_->diagnostics();
        const std::uint32_t turnCorrections = (currentConversation && !currentConversation->turns.empty())
            ? currentConversation->turns.back()->correctionRequests
            : 0;
        const std::uint32_t logicalCorrections = std::max(turnCorrections, session_->correctionAttempts());
        const bool budgetRejected = hasLatestFailure
            && currentConversation->turns.back()->failure->phase == "submit"
            && turnCorrections == 0;
        QString countTooltip = I18n::translate("Extra correction requests: %1/%2")
                                   .arg(logicalCorrections)
                                   .arg(maxFormatCorrections_->isChecked() ? 1 : 0);
        if (!diagnostics.empty())
        {
            countTooltip += QStringLiteral("\n") + I18n::translate("Transport attempts: %1").arg(diagnostics.back().attempts);
        }
        if (budgetRejected)
        {
            countTooltip += QStringLiteral("\n") + I18n::translate("Budget rejected (not sent)");
        }
        const QString compactCount = budgetRejected
            ? QStringLiteral("%1/%2 !").arg(logicalCorrections).arg(maxFormatCorrections_->isChecked() ? 1 : 0)
            : QStringLiteral("%1/%2").arg(logicalCorrections).arg(maxFormatCorrections_->isChecked() ? 1 : 0);
        correctionCount_->setText(compactCount);
        correctionCount_->setToolTip(countTooltip);
        const char* countBadge = logicalCorrections > 0 ? "ai" : "muted";
        if (correctionCount_->property("badge").toString() != QLatin1String(countBadge))
        {
            correctionCount_->setProperty("badge", countBadge);
            correctionCount_->style()->unpolish(correctionCount_);
            correctionCount_->style()->polish(correctionCount_);
        }

        QString status = I18n::translate(session_->status().c_str());
        QString details = status;
        if (!diagnostics.empty())
        {
            const auto& item = diagnostics.back();
            constexpr std::array states{"queued", "running", "retry wait", "completed", "failed", "cancelled", "timed out"};
            details += QString("\n%1 | attempts %2 | elapsed %3 ms | usage %4 | cost %5")
                           .arg(states.at(static_cast<std::size_t>(item.status)))
                           .arg(item.attempts)
                           .arg(item.elapsed.count())
                           .arg(item.usage.inputTokens && item.usage.outputTokens ? "reported" : "unknown")
                           .arg(item.costKnown ? QString::number(item.costMicros) : "unknown");
        }
        if (diagnosticsText_->toPlainText() != details)
            diagnosticsText_->setPlainText(details);

        if (session_->state() == State::Failed && session_->latestFailure())
            status_->setText(failureCategoryLabel(*session_->latestFailure()) + QStringLiteral(" — ") + I18n::translate("Request failed. See the recorded error in this conversation."));
        else
            status_->setText(status);
    }

    const Arc::Project::ProjectContext& project_;
    Arc::Editor::EditorServices& services_;
    Arc::Assets::AssetRegistry& assets_;
    std::shared_ptr<Arc::AI::MockProvider> mock_;
    Arc::AI::AIConfiguration configuration_;
    std::unique_ptr<Arc::Editor::Assistant::AssistantSession> session_;
    std::shared_ptr<Arc::Editor::Assistant::ConversationBook> conversationBook_ = std::make_shared<Arc::Editor::Assistant::ConversationBook>();
    QComboBox* conversations_ = nullptr;
    QComboBox* requestIntent_ = nullptr;
    QCheckBox *historyShared_ = nullptr, *notesShared_ = nullptr;
    QPlainTextEdit *history_ = nullptr, *notes_ = nullptr;
    QSpinBox* inputBudget_ = nullptr;
    QCheckBox* maxFormatCorrections_ = nullptr;
    QLabel* memoryStatus_ = nullptr;
    QLabel* correctionCount_ = nullptr;
    std::string savedNotes_;
    QCheckBox* providerDefault_ = nullptr;
    QLabel* preferencesStatus_ = nullptr;
    Arc::Editor::Assistant::AssistantPreferences savedPreferences_;
    QDialog* settingsDialog_ = nullptr;
    QTabWidget* settingsTabs_ = nullptr;
    QPlainTextEdit* diagnosticsText_ = nullptr;
    QLabel* sharedSummary_ = nullptr;
    QPushButton *reviewChanges_ = nullptr, *reviewCorrection_ = nullptr, *explain_ = nullptr;
    QAction* responseAction_ = nullptr;
    Arc::Editor::EditorServices::ListenerId modeListener_ = 0, documentListener_ = 0, sceneListener_ = 0;
    QComboBox* scenario_ = nullptr;
    QCheckBox *selected_ = nullptr, *reflection_ = nullptr, *sources_ = nullptr, *errors_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QListWidget* resources_ = nullptr;
    QPlainTextEdit *prompt_ = nullptr, *preview_ = nullptr;
    QSpinBox *tokens_ = nullptr, *timeout_ = nullptr;
    QPushButton *send_ = nullptr, *cancel_ = nullptr, *apply_ = nullptr;
    QLabel *route_ = nullptr, *status_ = nullptr;
    QTimer* timer_ = nullptr;
    const Arc::Editor::Assistant::PreparedPlan* shownPlan_ = nullptr;
    bool offline_ = true, applying_ = false, filesInPreview_ = false;
    std::function<void()> filesChanged_;
};

AssistantPanel::AssistantPanel(
    const Arc::Project::ProjectContext& project,
    Arc::Editor::EditorServices& services,
    Arc::Assets::AssetRegistry& assets,
    QWidget* parent,
    std::function<void()> filesChanged)
    : QWidget(parent)
{
    setObjectName("EditorAssistantPanel");
    setMinimumSize(0, 0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    core_ = new AssistantPanelCore(project, services, assets, this, std::move(filesChanged));
    layout->addWidget(core_);
}

AssistantPanel::~AssistantPanel()
{
    shutdown();
}

void AssistantPanel::shutdown()
{
    if (auto* core = static_cast<AssistantPanelCore*>(core_))
        core->shutdown();
}

void AssistantPanel::openSettings()
{
    if (auto* core = static_cast<AssistantPanelCore*>(core_))
        core->openSettings();
}

const Arc::Editor::Assistant::FailureDetail* AssistantPanel::currentFailure() const
{
    if (const auto* core = static_cast<const AssistantPanelCore*>(core_))
        return core->currentFailure();
    return nullptr;
}

bool AssistantPanel::beginPendingCloseSmoke()
{
    if (auto* core = static_cast<AssistantPanelCore*>(core_))
        return core->beginPendingCloseSmoke();
    return false;
}

bool AssistantPanel::smoke()
{
    if (auto* core = static_cast<AssistantPanelCore*>(core_))
        return core->smoke();
    return false;
}
