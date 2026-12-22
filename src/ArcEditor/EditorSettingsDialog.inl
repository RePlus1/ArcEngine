// Included at the bottom of ConsolePanel.cpp to keep MainWindow.cpp under MSVC COFF limits.
#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorSettings.h"
#include "EditorTheme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QDir>
#include <QTableWidget>
#include <QVBoxLayout>

namespace Arc::Editor::Settings
{
static void settingsDialog(QWidget* parent, SettingsDialogCallbacks callbacks, bool toolsOnly)
{
    QDialog dialog(parent);
    dialog.setObjectName("EditorSettingsDialog");
    dialog.setWindowTitle(I18n::translate("Editor Settings"));
    dialog.resize(680, 440);

    auto* root = new QVBoxLayout(&dialog);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);

    // Left VS Code-style category navigation
    auto* nav = new QListWidget(&dialog);
    nav->setObjectName("EditorSettingsNav");
    nav->setFixedWidth(188);
    nav->setFrameShape(QFrame::NoFrame);
    nav->setStyleSheet(QStringLiteral(
        "QListWidget#EditorSettingsNav { background-color: %1; border-right: 1px solid %2; padding: 6px 4px; }"
        "QListWidget#EditorSettingsNav::item { padding: 7px 10px; border-radius: 4px; margin: 1px 2px; }"
        "QListWidget#EditorSettingsNav::item:selected { background-color: %3; color: %4; }")
                           .arg(Theme::Colors::bgPanel, Theme::Colors::borderSubtle,
                               Theme::Colors::bgSelection, Theme::Colors::textBright));
    nav->addItem(new QListWidgetItem(
        Icons::icon(Icons::Id::Language, 14, Theme::color(Theme::Colors::accentPrimary)),
        I18n::translate("General")));
    nav->addItem(new QListWidgetItem(
        Icons::icon(Icons::Id::Save, 14, Theme::color(Theme::Colors::statusSuccess)),
        I18n::translate("Startup & Saving")));
    nav->addItem(new QListWidgetItem(
        Icons::icon(Icons::Id::ScriptAsset, 14, Theme::color(Theme::Colors::statusWarn)),
        I18n::translate("External Tools")));
    nav->addItem(new QListWidgetItem(
        Icons::icon(Icons::Id::AiSparkle, 14, Theme::color(Theme::Colors::accentAI)),
        I18n::translate("AI Services")));
    body->addWidget(nav);

    auto* stack = new QStackedWidget(&dialog);
    body->addWidget(stack, 1);
    root->addLayout(body, 1);

    auto makePage = [&](const QString& title, const QString& subtitle, QVBoxLayout*& outLayout) {
        auto* page = new QWidget(stack);
        outLayout = new QVBoxLayout(page);
        outLayout->setContentsMargins(20, 16, 20, 16);
        outLayout->setSpacing(12);

        auto* titleLbl = new QLabel(title, page);
        QFont tf = titleLbl->font();
        tf.setPixelSize(15);
        tf.setWeight(QFont::DemiBold);
        titleLbl->setFont(tf);
        outLayout->addWidget(titleLbl);

        auto* subLbl = new QLabel(subtitle, page);
        subLbl->setProperty("muted", true);
        subLbl->setWordWrap(true);
        outLayout->addWidget(subLbl);

        auto* sep = new QFrame(page);
        sep->setFrameShape(QFrame::HLine);
        sep->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::Colors::borderSubtle));
        outLayout->addWidget(sep);

        stack->addWidget(page);
        return page;
    };

    // Page 0: General & Language
    QVBoxLayout* generalLayout = nullptr;
    QWidget* generalPage = makePage(
        I18n::translate("General"),
        I18n::translate("Personal editor preferences are stored globally in ArcEditor.ini and shared across projects."),
        generalLayout);

    auto* generalForm = new QFormLayout;
    generalForm->setSpacing(10);
    auto* langCombo = new QComboBox(generalPage);
    langCombo->setObjectName("EditorSettingsLanguage");
    Theme::configureComboBox(langCombo);
    langCombo->addItem(QString::fromUtf16(u"\u8ddf\u968f\u7cfb\u7edf / System"), QStringLiteral("auto"));
    langCombo->addItem(QString::fromUtf16(u"\u7b80\u4f53\u4e2d\u6587"), QStringLiteral("zh_CN"));
    langCombo->addItem(QStringLiteral("English"), QStringLiteral("en"));
    const QString currentLang = languagePreference();
    const int langIdx = langCombo->findData(currentLang);
    langCombo->setCurrentIndex(langIdx >= 0 ? langIdx : 0);
    generalForm->addRow(I18n::translate("Display Language"), langCombo);

    auto* langHint = new QLabel(I18n::translate("Language changes take effect after restarting ArcEditor."), generalPage);
    langHint->setProperty("muted", true);
    langHint->setWordWrap(true);
    generalForm->addRow(QString(), langHint);

    auto* configPathEdit = new QLineEdit(globalSettingsFile(), generalPage);
    configPathEdit->setReadOnly(true);
    generalForm->addRow(I18n::translate("Global Config File"), configPathEdit);

    generalLayout->addLayout(generalForm);
    generalLayout->addStretch(1);

    // Page 1: Startup & Saving
    QVBoxLayout* startupLayout = nullptr;
    QWidget* startupPage = makePage(
        I18n::translate("Startup & Saving"),
        I18n::translate("Control how ArcEditor opens projects on launch and how often scene recovery snapshots are saved."),
        startupLayout);

    auto* reopenCheck = new QCheckBox(
        I18n::translate("Reopen last project automatically on startup"),
        startupPage);
    reopenCheck->setObjectName("EditorSettingsReopenLastProject");
    reopenCheck->setChecked(reopenLastProject());
    startupLayout->addWidget(reopenCheck);

    auto* reopenHint = new QLabel(
        I18n::translate("When enabled, launching ArcEditor without arguments opens your most recent valid project directly."),
        startupPage);
    reopenHint->setProperty("muted", true);
    reopenHint->setWordWrap(true);
    startupLayout->addWidget(reopenHint);

    const int currentAutosave = autosaveSeconds();
    auto* autosaveEnable = new QCheckBox(
        I18n::translate("Enable automatic scene recovery snapshots"),
        startupPage);
    autosaveEnable->setObjectName("EditorSettingsAutosaveEnabled");
    autosaveEnable->setChecked(currentAutosave > 0);
    startupLayout->addWidget(autosaveEnable);

    auto* autosaveForm = new QFormLayout;
    autosaveForm->setSpacing(10);
    auto* autosaveSpin = new QSpinBox(startupPage);
    autosaveSpin->setObjectName("EditorSettingsAutosaveSeconds");
    autosaveSpin->setRange(MinAutosaveSeconds, MaxAutosaveSeconds);
    autosaveSpin->setSuffix(I18n::translate(" s"));
    autosaveSpin->setValue(currentAutosave > 0 ? currentAutosave : DefaultAutosaveSeconds);
    autosaveSpin->setEnabled(currentAutosave > 0);
    autosaveForm->addRow(I18n::translate("Autosave Interval (15-300s)"), autosaveSpin);
    startupLayout->addLayout(autosaveForm);
    startupLayout->addStretch(1);

    // Page 2: External Tools
    QVBoxLayout* toolsLayout = nullptr;
    QWidget* toolsPage = makePage(
        I18n::translate("External Tools"),
        I18n::translate("Choose the external editor used when opening Lua scripts from Assets or Console."),
        toolsLayout);

    auto* toolsForm = new QFormLayout;
    toolsForm->setSpacing(10);
    auto* editorModeCombo = new QComboBox(toolsPage);
    editorModeCombo->setObjectName("EditorSettingsScriptEditorMode");
    Theme::configureComboBox(editorModeCombo);
    editorModeCombo->addItem(I18n::translate("VS Code (code)"), QStringLiteral("code"));
    editorModeCombo->addItem(I18n::translate("System Default"), QStringLiteral("system"));
    editorModeCombo->addItem(I18n::translate("Custom Executable..."), QStringLiteral("custom"));

    auto* customRow = new QHBoxLayout;
    customRow->setSpacing(6);
    auto* customPathEdit = new QLineEdit(toolsPage);
    customPathEdit->setObjectName("EditorSettingsScriptEditorPath");
    customPathEdit->setPlaceholderText(I18n::translate("Path to editor executable..."));
    auto* browseBtn = new QPushButton(I18n::translate("Browse..."), toolsPage);
    customRow->addWidget(customPathEdit, 1);
    customRow->addWidget(browseBtn);

    const QString currentTool = externalScriptEditor();
    if (currentTool.compare(QStringLiteral("code"), Qt::CaseInsensitive) == 0)
    {
        editorModeCombo->setCurrentIndex(0);
    }
    else if (currentTool.compare(QStringLiteral("system"), Qt::CaseInsensitive) == 0)
    {
        editorModeCombo->setCurrentIndex(1);
    }
    else
    {
        editorModeCombo->setCurrentIndex(2);
        customPathEdit->setText(currentTool);
    }
    const auto updateCustomEnabled = [editorModeCombo, customPathEdit, browseBtn]() {
        const bool custom = editorModeCombo->currentData().toString() == QStringLiteral("custom");
        customPathEdit->setEnabled(custom);
        browseBtn->setEnabled(custom);
    };
    updateCustomEnabled();

    toolsForm->addRow(I18n::translate("External Script Editor"), editorModeCombo);
    toolsForm->addRow(I18n::translate("Custom Executable"), customRow);
    toolsLayout->addLayout(toolsForm);
    toolsLayout->addStretch(1);

    // Page 3: AI Services shortcut
    QVBoxLayout* aiLayout = nullptr;
    QWidget* aiPage = makePage(
        I18n::translate("AI Services"),
        I18n::translate("Manage AI model profiles, API keys, output limits, and format correction settings."),
        aiLayout);

    auto* openAiBtn = new QPushButton(I18n::translate("Open AI Model & API Key Settings..."), aiPage);
    openAiBtn->setIcon(Icons::icon(Icons::Id::AiSparkle, 14, Theme::color(Theme::Colors::textOnAccent)));
    openAiBtn->setProperty("variant", "primary");
    openAiBtn->setEnabled(static_cast<bool>(callbacks.onOpenAiSettings));
    aiLayout->addWidget(openAiBtn, 0, Qt::AlignLeft);

    auto* aiNote = new QLabel(
        I18n::translate("Model profiles and credentials are stored securely via the project AI configuration."),
        aiPage);
    aiNote->setProperty("muted", true);
    aiNote->setWordWrap(true);
    aiLayout->addWidget(aiNote);
    aiLayout->addStretch(1);

    // Bottom status + close bar
    auto* footer = new QFrame(&dialog);
    footer->setStyleSheet(QStringLiteral(
        "QFrame { background-color: %1; border-top: 1px solid %2; }")
                              .arg(Theme::Colors::bgPanel, Theme::Colors::borderSubtle));
    auto* footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(14, 8, 14, 8);
    auto* statusLbl = new QLabel(toolsOnly ? QString{} : I18n::translate("Changes are saved automatically."), footer);
    statusLbl->setProperty("muted", true);
    footerLayout->addWidget(statusLbl, 1);
    auto* closeBtn = new QPushButton(I18n::translate("Close"), footer);
    closeBtn->setObjectName("EditorSettingsClose");
    if (toolsOnly)
    {
        dialog.setWindowTitle(I18n::translate("External Tools"));
        auto* cancel = new QPushButton(I18n::translate("Cancel"), footer);
        cancel->setObjectName("EditorSettingsCancel");
        footerLayout->addWidget(cancel);
        QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
        closeBtn->setText(I18n::translate("Save"));
    }
    for (auto* button : dialog.findChildren<QPushButton*>())
    {
        button->setAutoDefault(false);
        button->setDefault(false);
    }
    footerLayout->addWidget(closeBtn);
    root->addWidget(footer);

    // Connections (instant save)
    QObject::connect(nav, &QListWidget::currentRowChanged, stack, &QStackedWidget::setCurrentIndex);
    nav->setCurrentRow(toolsOnly ? stack->indexOf(toolsPage) : 0);
    nav->setVisible(!toolsOnly);

    QObject::connect(langCombo, &QComboBox::currentIndexChanged, &dialog, [langCombo, statusLbl, &callbacks](int) {
        const QString lang = langCombo->currentData().toString();
        if (saveLanguagePreference(lang))
        {
            statusLbl->setText(I18n::translate("Language saved. Restart ArcEditor to apply it."));
            if (callbacks.onLanguageChanged)
                callbacks.onLanguageChanged(lang);
        }
    });

    QObject::connect(reopenCheck, &QCheckBox::toggled, &dialog, [statusLbl](bool checked) {
        setReopenLastProject(checked);
        statusLbl->setText(I18n::translate("Startup preference saved."));
    });

    const auto applyAutosave = [autosaveEnable, autosaveSpin, statusLbl, &callbacks]() {
        const int seconds = autosaveEnable->isChecked() ? autosaveSpin->value() : 0;
        setAutosaveSeconds(seconds);
        if (callbacks.onAutosaveChanged)
            callbacks.onAutosaveChanged(seconds);
        statusLbl->setText(seconds > 0
            ? I18n::translate("Autosave interval updated.")
            : I18n::translate("Autosave disabled."));
    };
    QObject::connect(autosaveEnable, &QCheckBox::toggled, &dialog, [autosaveSpin, applyAutosave](bool checked) {
        autosaveSpin->setEnabled(checked);
        applyAutosave();
    });
    QObject::connect(autosaveSpin, &QSpinBox::valueChanged, &dialog, [applyAutosave](int) {
        applyAutosave();
    });

    const auto saveEditorPref = [editorModeCombo, customPathEdit, statusLbl, toolsOnly](bool apply = false) {
        if (toolsOnly && !apply) return;
        const QString mode = editorModeCombo->currentData().toString();
        if (mode == QStringLiteral("custom"))
        {
            const QString custom = customPathEdit->text().trimmed();
            if (!custom.isEmpty())
            {
                setExternalScriptEditor(custom);
                statusLbl->setText(I18n::translate("External script editor saved."));
            }
        }
        else
        {
            setExternalScriptEditor(mode);
            statusLbl->setText(I18n::translate("External script editor saved."));
        }
    };
    QObject::connect(editorModeCombo, &QComboBox::currentIndexChanged, &dialog, [updateCustomEnabled, saveEditorPref](int) {
        updateCustomEnabled();
        saveEditorPref();
    });
    QObject::connect(customPathEdit, &QLineEdit::editingFinished, &dialog, [saveEditorPref]{ saveEditorPref(); });
    QObject::connect(browseBtn, &QPushButton::clicked, &dialog, [&dialog, customPathEdit, saveEditorPref]() {
        const QString chosen = QFileDialog::getOpenFileName(
            &dialog,
            I18n::translate("Select External Script Editor"),
            customPathEdit->text(),
            QStringLiteral("Executables (*.exe *.cmd *.bat);;All Files (*.*)"));
        if (!chosen.isEmpty())
        {
            customPathEdit->setText(chosen);
            saveEditorPref();
        }
    });

    QObject::connect(openAiBtn, &QPushButton::clicked, &dialog, [&dialog, &callbacks]() {
        dialog.accept();
        if (callbacks.onOpenAiSettings)
            callbacks.onOpenAiSettings();
    });
    QObject::connect(closeBtn, &QPushButton::clicked, &dialog, [&] {
        if (toolsOnly)
        {
            if (editorModeCombo->currentData().toString() == "custom" && customPathEdit->text().trimmed().isEmpty())
            {
                customPathEdit->setFocus();
                statusLbl->setText(I18n::translate("Select External Script Editor"));
                return;
            }
            saveEditorPref(true);
        }
        dialog.accept();
    });

    dialog.exec();
}

void showEditorSettingsDialog(QWidget* parent, SettingsDialogCallbacks callbacks)
{
    settingsDialog(parent, std::move(callbacks), false);
}

static bool launchScript(const QString& path, std::size_t line)
{
    const QString choice = externalScriptEditor();
    if (choice.compare("system", Qt::CaseInsensitive) != 0)
    {
        QString program = choice;
        const bool code = choice.compare("code", Qt::CaseInsensitive) == 0;
#ifdef Q_OS_WIN
        // PATH usually points at VS Code's bin/code.cmd. Launch the executable
        // directly so project paths are never interpreted by a command shell.
        if (code)
        {
            program = QStandardPaths::findExecutable("code.exe");
            if (program.isEmpty())
            {
                const QString cli = QStandardPaths::findExecutable("code.cmd");
                if (!cli.isEmpty())
                {
                    const QString exe = QFileInfo(cli).dir().absoluteFilePath("../Code.exe");
                    if (QFileInfo(exe).isFile()) program = QDir::cleanPath(exe);
                }
            }
        }
#endif
        const QString name = QFileInfo(program).completeBaseName().toLower();
        const bool jump = line && (code || name == "code" || name == "code-insiders" || name == "code - insiders");
        const QStringList args = jump ? QStringList{"--goto", path + ":" + QString::number(line)} : QStringList{path};
        if (!program.isEmpty() && (scriptLaunchProbe && scriptLaunchProbe->start
            ? scriptLaunchProbe->start(program, args) : QProcess::startDetached(program, args))) return true;
    }
    const auto url = QUrl::fromLocalFile(path);
    return scriptLaunchProbe && scriptLaunchProbe->system
        ? scriptLaunchProbe->system(url) : QDesktopServices::openUrl(url);
}

void openScriptInExternalEditor(QWidget* parent, std::filesystem::path filePath, std::size_t line)
{
    const QString path = QDir::toNativeSeparators(QFileInfo(QString::fromStdWString(filePath.wstring())).absoluteFilePath());
    auto attempt = [&] { return QFileInfo(path).isFile() && launchScript(path, line); };
    if (attempt()) return;

    QDialog dialog(parent);
    dialog.setObjectName("ScriptOpenFailure");
    dialog.setWindowTitle(I18n::translate("External Script Editor"));
    dialog.setMinimumWidth(490);
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18,16,18,16);
    layout->setSpacing(12);
    auto* reason = new QLabel(&dialog);
    reason->setWordWrap(true);
    layout->addWidget(reason);
    auto* target = new QLineEdit(path, &dialog);
    target->setObjectName("ScriptOpenPath");
    target->setReadOnly(true);
    target->setToolTip(path);
    layout->addWidget(target);
    if (line)
    {
        auto* location = new QLabel(I18n::translate("Line %1").arg(line), &dialog);
        location->setObjectName("ScriptOpenLine");
        location->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        layout->addWidget(location);
    }
    auto* actions = new QHBoxLayout;
    layout->addLayout(actions);
    auto add = [&](const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog);
        button->setObjectName(name);
        button->setAutoDefault(false);
        button->setDefault(false);
        actions->addWidget(button);
        return button;
    };
    auto* tools = add("ScriptOpenTools", I18n::translate("External Tools"));
    actions->addStretch();
    auto* cancel = add("ScriptOpenCancel", I18n::translate("Cancel"));
    auto* retry = add("ScriptOpenRetry", I18n::translate("Retry"));
    retry->setProperty("primary", true);
    auto explain = [&] {
        const bool missing = !QFileInfo(path).isFile();
        tools->setEnabled(!missing);
        reason->setText(missing ? I18n::translate("The file is missing. Restore it before retrying.")
            : I18n::translate("Could not open the file. Choose an editor in External Tools, then retry."));
    };
    QObject::connect(tools, &QPushButton::clicked, &dialog, [&] { settingsDialog(&dialog, {}, true); explain(); });
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(retry, &QPushButton::clicked, &dialog, [&] {
        if (attempt()) dialog.accept();
        else explain();
    });
    explain();
    target->selectAll();
    dialog.exec();
}

void showKeyboardShortcutsDialog(QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setObjectName("KeyboardShortcutsDialog");
    dialog.setWindowTitle(I18n::translate("Keyboard Shortcuts"));
    dialog.resize(520, 420);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(14, 14, 14, 12);
    layout->setSpacing(10);

    auto* table = new QTableWidget(&dialog);
    table->setColumnCount(2);
    table->setHorizontalHeaderLabels({I18n::translate("Command"), I18n::translate("Shortcut")});
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);

    struct ShortcutRow
    {
        const char* command;
        const char* keys;
    };
    static constexpr ShortcutRow rows[] = {
        {"New Scene", "Ctrl+N"},
        {"Open Scene...", "Ctrl+O"},
        {"Save Scene", "Ctrl+S"},
        {"Save Scene As...", "Ctrl+Shift+S"},
        {"Settings...", "Ctrl+,"},
        {"Undo", "Ctrl+Z"},
        {"Redo", "Ctrl+Y"},
        {"Copy Entity", "Ctrl+C"},
        {"Paste Entity", "Ctrl+V"},
        {"Duplicate Entity", "Ctrl+D"},
        {"Toggle AI Assistant", "Ctrl+Alt+I"},
        {"3D Scene View", "F3"},
        {"Move / Rotate / Scale Tool", "W / E / R"},
        {"Play", "F5"},
        {"Pause", "F6"},
        {"Step", "F7"},
        {"Stop", "Shift+F5"},
    };
    table->setRowCount(static_cast<int>(std::size(rows)));
    for (int i = 0; i < static_cast<int>(std::size(rows)); ++i)
    {
        table->setItem(i, 0, new QTableWidgetItem(I18n::translate(rows[i].command)));
        auto* keyItem = new QTableWidgetItem(QString::fromLatin1(rows[i].keys));
        keyItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        table->setItem(i, 1, keyItem);
    }
    layout->addWidget(table, 1);

    auto* btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    auto* closeBtn = new QPushButton(I18n::translate("Close"), &dialog);
    closeBtn->setDefault(true);
    QObject::connect(closeBtn, &QPushButton::clicked, &dialog, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    layout->addLayout(btnRow);

    dialog.exec();
}
} // namespace Arc::Editor::Settings
