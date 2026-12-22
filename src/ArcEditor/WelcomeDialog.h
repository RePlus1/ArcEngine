#pragma once

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorSettings.h"
#include "EditorTheme.h"
#include "ProjectTemplateDialog.h"

#include <Arc/Project/ProjectService.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <filesystem>
#include <string>

namespace Arc::Editor
{
class WelcomeDialog final : public QDialog
{
public:
    explicit WelcomeDialog(
        Arc::Project::ProjectService& projects,
        const QString& cliLanguageOverride = {},
        QWidget* parent = nullptr)
        : QDialog(parent)
        , projects_(projects)
        , cliLanguageOverride_(cliLanguageOverride)
    {
        setObjectName("ArcWelcomeDialog");
        setWindowTitle(I18n::translate("Welcome to ArcEngine"));
        setWindowIcon(Icons::appWindowIcon());
        setFixedSize(760, 470);

        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(0);

        // Top Brand Header
        auto* header = new QFrame(this);
        header->setObjectName("WelcomeHeader");
        header->setStyleSheet(QStringLiteral(
            "QFrame#WelcomeHeader { background-color: %1; border-bottom: 1px solid %2; }")
                                  .arg(Theme::Colors::bgPanel, Theme::Colors::borderSubtle));
        auto* headerLayout = new QHBoxLayout(header);
        headerLayout->setContentsMargins(24, 18, 24, 16);
        headerLayout->setSpacing(12);

        auto* brandCol = new QVBoxLayout;
        brandCol->setSpacing(4);
        auto* logoLbl = new QLabel(header);
        logoLbl->setPixmap(Icons::arcLogoHorizontalPixmap(40));
        brandCol->addWidget(logoLbl);

        subtitleLbl_ = new QLabel(header);
        subtitleLbl_->setProperty("muted", true);
        brandCol->addWidget(subtitleLbl_);
        headerLayout->addLayout(brandCol, 1);

        // Top-right quick language switcher
        auto* langCol = new QVBoxLayout;
        langCol->setAlignment(Qt::AlignTop | Qt::AlignRight);
        langCombo_ = new QComboBox(header);
        langCombo_->setObjectName("WelcomeLanguageCombo");
        langCombo_->setMinimumWidth(148);
        langCombo_->addItem(QString::fromUtf16(u"\u8ddf\u968f\u7cfb\u7edf / System"), QStringLiteral("auto"));
        langCombo_->addItem(QString::fromUtf16(u"\u7b80\u4f53\u4e2d\u6587"), QStringLiteral("zh_CN"));
        langCombo_->addItem(QStringLiteral("English"), QStringLiteral("en"));
        const QString currentLang = cliLanguageOverride_.isEmpty()
            ? Settings::languagePreference()
            : cliLanguageOverride_;
        const int idx = langCombo_->findData(currentLang);
        langCombo_->setCurrentIndex(idx >= 0 ? idx : 0);
        langCombo_->setEnabled(cliLanguageOverride_.isEmpty());
        langCol->addWidget(langCombo_);
        headerLayout->addLayout(langCol);

        root->addWidget(header);

        // Main 2-column content
        auto* body = new QHBoxLayout;
        body->setContentsMargins(24, 20, 24, 16);
        body->setSpacing(20);

        // Left column: Recent Projects
        auto* leftCol = new QVBoxLayout;
        leftCol->setSpacing(8);

        auto* recentHeaderRow = new QHBoxLayout;
        recentTitleLbl_ = new QLabel(this);
        QFont secFont = recentTitleLbl_->font();
        secFont.setPixelSize(13);
        secFont.setWeight(QFont::DemiBold);
        recentTitleLbl_->setFont(secFont);
        recentHeaderRow->addWidget(recentTitleLbl_);
        recentHeaderRow->addStretch(1);

        clearRecentBtn_ = new QPushButton(this);
        clearRecentBtn_->setProperty("variant", "ghost");
        clearRecentBtn_->setFixedHeight(22);
        recentHeaderRow->addWidget(clearRecentBtn_);
        leftCol->addLayout(recentHeaderRow);

        recentList_ = new QListWidget(this);
        recentList_->setObjectName("WelcomeRecentList");
        recentList_->setStyleSheet(QStringLiteral(
            "QListWidget#WelcomeRecentList { background-color: %1; border: 1px solid %2; border-radius: 6px; padding: 4px; }"
            "QListWidget#WelcomeRecentList::item { padding: 8px 10px; border-radius: 4px; }"
            "QListWidget#WelcomeRecentList::item:hover { background-color: %3; }"
            "QListWidget#WelcomeRecentList::item:selected { background-color: %4; color: %5; }")
                                       .arg(Theme::Colors::bgPanel, Theme::Colors::borderSubtle,
                                           Theme::Colors::bgHover, Theme::Colors::bgSelection,
                                           Theme::Colors::textBright));
        leftCol->addWidget(recentList_, 1);

        body->addLayout(leftCol, 3);

        // Right column: Start action cards
        auto* rightCol = new QVBoxLayout;
        rightCol->setSpacing(12);

        startTitleLbl_ = new QLabel(this);
        startTitleLbl_->setFont(secFont);
        rightCol->addWidget(startTitleLbl_);

        openCardBtn_ = new QPushButton(this);
        openCardBtn_->setObjectName("WelcomeOpenProject");
        openCardBtn_->setProperty("variant", "primary");
        openCardBtn_->setMinimumHeight(56);
        openCardBtn_->setIcon(Icons::icon(Icons::Id::OpenFolder, 20, Theme::color(Theme::Colors::textOnAccent)));
        openCardBtn_->setIconSize(QSize(20, 20));
        rightCol->addWidget(openCardBtn_);

        createCardBtn_ = new QPushButton(this);
        createCardBtn_->setObjectName("WelcomeCreateProject");
        createCardBtn_->setMinimumHeight(56);
        createCardBtn_->setIcon(Icons::icon(Icons::Id::NewFile, 20, Theme::color(Theme::Colors::accentPrimary)));
        createCardBtn_->setIconSize(QSize(20, 20));
        rightCol->addWidget(createCardBtn_);

        rightCol->addStretch(1);

        reopenCheck_ = new QCheckBox(this);
        reopenCheck_->setObjectName("WelcomeReopenLastProject");
        reopenCheck_->setChecked(Settings::reopenLastProject());
        rightCol->addWidget(reopenCheck_);

        body->addLayout(rightCol, 2);
        root->addLayout(body, 1);

        // Connections
        connect(langCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
            const QString lang = langCombo_->currentData().toString();
            if (Settings::saveLanguagePreference(lang))
            {
                I18n::chinese = I18n::resolveLanguage(lang) == QStringLiteral("zh_CN");
                retranslateUi();
            }
        });
        connect(reopenCheck_, &QCheckBox::toggled, this, [](bool checked) {
            Settings::setReopenLastProject(checked);
        });
        connect(clearRecentBtn_, &QPushButton::clicked, this, [this]() {
            Settings::clearRecentProjects();
            populateRecentProjects();
        });
        connect(recentList_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
            if (item == nullptr)
                return;
            const QString path = item->data(Qt::UserRole).toString();
            if (!path.isEmpty())
                tryOpenProject(path);
        });
        connect(openCardBtn_, &QPushButton::clicked, this, [this]() { browseAndOpenProject(); });
        connect(createCardBtn_, &QPushButton::clicked, this, [this]() { createNewProject(); });

        retranslateUi();
        populateRecentProjects();
    }

private:
    void retranslateUi()
    {
        setWindowTitle(I18n::translate("Welcome to ArcEngine"));
        subtitleLbl_->setText(I18n::translate("2D / 3D Game Engine & AI-Assisted Workbench"));
        recentTitleLbl_->setText(I18n::translate("Recent Projects"));
        clearRecentBtn_->setText(I18n::translate("Clear"));
        startTitleLbl_->setText(I18n::translate("Start"));
        openCardBtn_->setText(QStringLiteral("  ") + I18n::translate("Open Project..."));
        createCardBtn_->setText(QStringLiteral("  ") + I18n::translate("New Project..."));
        reopenCheck_->setText(I18n::translate("Reopen last project on startup"));
    }

    void populateRecentProjects()
    {
        recentList_->clear();
        const QStringList recents = Settings::validRecentProjects();
        clearRecentBtn_->setEnabled(!recents.isEmpty());
        if (recents.isEmpty())
        {
            auto* empty = new QListWidgetItem(I18n::translate("No recent projects yet. Open or create a project to get started."));
            empty->setFlags(Qt::NoItemFlags);
            recentList_->addItem(empty);
            return;
        }
        for (const QString& path : recents)
        {
            const QFileInfo info(path);
            auto* item = new QListWidgetItem(
                Icons::icon(Icons::Id::Folder, 16, Theme::color(Theme::Colors::accentPrimary)),
                info.completeBaseName() + QStringLiteral("\n") + QDir::toNativeSeparators(path));
            item->setData(Qt::UserRole, path);
            item->setToolTip(path);
            recentList_->addItem(item);
        }
    }

    void tryOpenProject(const QString& path)
    {
        std::string error;
        const std::filesystem::path file(path.toStdWString());
        if (projects_.open(file, &error))
        {
            Settings::addRecentProject(file);
            accept();
            return;
        }
        Settings::removeRecentProject(path);
        populateRecentProjects();
        QMessageBox::critical(
            this,
            I18n::translate("Unable to Open Project"),
            QString::fromStdString(error));
    }

    void browseAndOpenProject()
    {
        const QString selected = QFileDialog::getOpenFileName(
            this,
            I18n::translate("Open ArcEngine Project"),
            {},
            QStringLiteral("ArcEngine Project (*.arcproj)"));
        if (selected.isEmpty())
            return;
        tryOpenProject(selected);
    }

    void createNewProject()
    {
        ProjectTemplateDialog dialog(QDir::currentPath(), this);
        if (dialog.exec() != QDialog::Accepted || !dialog.selection().has_value())
            return;
        const auto& sel = *dialog.selection();
        std::string error;
        if (createProjectFromTemplate(
                projects_,
                sel.projectFile,
                sel.name,
                sel.templateId,
                sel.bundledExamples,
                error))
        {
            seedTemplateViewportSettings(projects_.context(), sel.templateId);
            Settings::addRecentProject(sel.projectFile);
            accept();
            return;
        }
        QMessageBox::critical(
            this,
            I18n::translate("Unable to Open Project"),
            QString::fromStdString(error));
    }

    Arc::Project::ProjectService& projects_;
    QString cliLanguageOverride_;
    QLabel* subtitleLbl_ = nullptr;
    QLabel* recentTitleLbl_ = nullptr;
    QLabel* startTitleLbl_ = nullptr;
    QComboBox* langCombo_ = nullptr;
    QListWidget* recentList_ = nullptr;
    QPushButton* clearRecentBtn_ = nullptr;
    QPushButton* openCardBtn_ = nullptr;
    QPushButton* createCardBtn_ = nullptr;
    QCheckBox* reopenCheck_ = nullptr;
};
} // namespace Arc::Editor
