#pragma once

#include "EditorIcons.h"
#include "EditorLanguage.h"
#include "EditorTheme.h"

#include <Arc/Editor/ProjectTemplates.h>
#include <Arc/Project/ProjectService.h>

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

#include <filesystem>
#include <optional>
#include <string>

namespace Arc::Editor
{
inline std::filesystem::path findBundledExamplesDirectory()
{
    auto probeFrom = [](std::filesystem::path dir) -> std::filesystem::path {
        std::error_code ec;
        for (int depth = 0; depth <= 6 && !dir.empty(); ++depth)
        {
            const auto candidate = dir / "examples";
            if (std::filesystem::is_regular_file(candidate / "SampleGame" / "SampleGame.arcproj", ec))
                return candidate;
            const auto parent = dir.parent_path();
            if (parent == dir)
                break;
            dir = parent;
        }
        return {};
    };

    if (const auto fromExe = probeFrom(std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString()));
        !fromExe.empty())
    {
        return fromExe;
    }
    if (const auto fromCwd = probeFrom(std::filesystem::path(QDir::currentPath().toStdWString()));
        !fromCwd.empty())
    {
        return fromCwd;
    }
    return {};
}

inline QString templateDisplayName(const std::string_view id)
{
    if (id == "blank-2d") return I18n::translate("Blank 2D Project");
    if (id == "blank-3d") return I18n::translate("Blank 3D Project");
    if (id == "sample-game") return I18n::translate("2D Sample Game");
    if (id == "spatial") return I18n::translate("3D Spatial Scene Sample");
    if (id == "models") return I18n::translate("3D Models & Materials Sample");
    if (id == "logic-graph") return I18n::translate("Logic Graph Sample");
    return QString::fromUtf8(id.data(), static_cast<qsizetype>(id.size()));
}

inline bool isSpatial3DProjectTemplate(const std::string_view id) noexcept
{
    return id == "blank-3d" || id == "spatial" || id == "models";
}

inline QString projectEditorSettingsPath(const Arc::Project::ProjectContext& project)
{
    return QString::fromStdWString((project.settingsPath() / "Editor.ini").wstring());
}

inline void seedTemplateViewportSettings(
    const Arc::Project::ProjectContext* project,
    const std::string_view templateId)
{
    if (project == nullptr || !isSpatial3DProjectTemplate(templateId))
        return;
    std::error_code ec;
    std::filesystem::create_directories(project->settingsPath(), ec);
    QSettings settings(projectEditorSettingsPath(*project), QSettings::IniFormat);
    settings.setValue(QStringLiteral("viewport/spatialEditing"), true);
    settings.sync();
}

inline QString sanitizeProjectFolderSlug(const QString& rawName)
{
    QString slug;
    slug.reserve(rawName.size());
    for (const QChar c : rawName.trimmed())
    {
        if ((c.unicode() < 128 && c.isLetterOrNumber()) || c == QLatin1Char('_') || c == QLatin1Char('-'))
            slug.append(c);
        else if (c.isSpace() && !slug.isEmpty() && slug.back() != QLatin1Char('_'))
            slug.append(QLatin1Char('_'));
    }
    while (slug.endsWith(QLatin1Char('_')) || slug.endsWith(QLatin1Char('-')))
        slug.chop(1);
    return slug.isEmpty() ? QStringLiteral("ArcProject") : slug;
}

struct ProjectTemplateSelection
{
    std::filesystem::path projectFile;
    std::string name;
    std::string templateId;
    std::filesystem::path bundledExamples;
};

class ProjectTemplateDialog final : public QDialog
{
public:
    explicit ProjectTemplateDialog(
        const QString& initialParentDir = {},
        QWidget* parent = nullptr)
        : QDialog(parent)
    {
        setObjectName("ProjectTemplateDialog");
        setWindowTitle(I18n::translate("New Project from Template"));
        setMinimumWidth(520);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(10);

        auto* intro = new QLabel(
            I18n::translate("Choose an official project template, parent folder, and project name. A new subfolder will be created without overwriting existing folders."),
            this);
        intro->setProperty("muted", true);
        intro->setWordWrap(true);
        layout->addWidget(intro);

        auto* form = new QFormLayout;
        form->setSpacing(8);

        templateCombo_ = new QComboBox(this);
        templateCombo_->setObjectName("ProjectTemplateSelector");
        Theme::configureComboBox(templateCombo_);
        for (const ProjectTemplate& tpl : projectTemplates())
        {
            const QString id = QString::fromUtf8(tpl.id.data(), static_cast<qsizetype>(tpl.id.size()));
            templateCombo_->addItem(templateDisplayName(tpl.id), id);
        }
        form->addRow(I18n::translate("Template"), templateCombo_);

        nameEdit_ = new QLineEdit(QStringLiteral("MyArcGame"), this);
        nameEdit_->setObjectName("ProjectTemplateName");
        form->addRow(I18n::translate("Project Name"), nameEdit_);

        auto* dirRow = new QHBoxLayout;
        dirRow->setContentsMargins(0, 0, 0, 0);
        dirRow->setSpacing(6);
        parentDirEdit_ = new QLineEdit(
            initialParentDir.isEmpty() ? QDir::currentPath() : initialParentDir,
            this);
        parentDirEdit_->setObjectName("ProjectTemplateParentDir");
        auto* browseBtn = new QPushButton(I18n::translate("Browse..."), this);
        dirRow->addWidget(parentDirEdit_, 1);
        dirRow->addWidget(browseBtn);
        form->addRow(I18n::translate("Parent Folder"), dirRow);

        previewLabel_ = new QLabel(this);
        previewLabel_->setProperty("muted", true);
        previewLabel_->setWordWrap(true);
        form->addRow(I18n::translate("Target Path"), previewLabel_);

        layout->addLayout(form);

        statusLabel_ = new QLabel(this);
        statusLabel_->setProperty("warningBanner", true);
        statusLabel_->setWordWrap(true);
        statusLabel_->hide();
        layout->addWidget(statusLabel_);

        auto* btnRow = new QHBoxLayout;
        btnRow->addStretch(1);
        auto* cancelBtn = new QPushButton(I18n::translate("Cancel"), this);
        createBtn_ = new QPushButton(I18n::translate("Create Project"), this);
        createBtn_->setObjectName("ProjectCreateFromTemplate");
        createBtn_->setProperty("variant", "primary");
        createBtn_->setIcon(Icons::icon(Icons::Id::NewFile, 13, Theme::color(Theme::Colors::textOnAccent)));
        createBtn_->setDefault(true);
        btnRow->addWidget(cancelBtn);
        btnRow->addWidget(createBtn_);
        layout->addLayout(btnRow);

        connect(browseBtn, &QPushButton::clicked, this, [this]() {
            const QString chosen = QFileDialog::getExistingDirectory(
                this,
                I18n::translate("Choose Parent Folder"),
                parentDirEdit_->text());
            if (!chosen.isEmpty())
                parentDirEdit_->setText(chosen);
        });
        connect(nameEdit_, &QLineEdit::textChanged, this, [this](const QString&) { updatePreview(); });
        connect(parentDirEdit_, &QLineEdit::textChanged, this, [this](const QString&) { updatePreview(); });
        connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
        connect(createBtn_, &QPushButton::clicked, this, [this]() { validateAndAccept(); });

        updatePreview();
    }

    [[nodiscard]] const std::optional<ProjectTemplateSelection>& selection() const noexcept
    {
        return selection_;
    }

private:
    void updatePreview()
    {
        statusLabel_->hide();
        const QString parentText = parentDirEdit_->text().trimmed();
        const QString slug = sanitizeProjectFolderSlug(nameEdit_->text());
        if (parentText.isEmpty())
        {
            previewLabel_->setText(QStringLiteral("—"));
            return;
        }
        const std::filesystem::path targetDir =
            std::filesystem::path(parentText.toStdWString()) / slug.toStdWString();
        const std::filesystem::path targetFile =
            targetDir / (slug.toStdWString() + L".arcproj");
        previewLabel_->setText(QDir::toNativeSeparators(QString::fromStdWString(targetFile.wstring())));
    }

    void validateAndAccept()
    {
        const QString name = nameEdit_->text().trimmed();
        const QString parentText = parentDirEdit_->text().trimmed();
        if (name.isEmpty())
        {
            statusLabel_->setText(I18n::translate("Please enter a project name."));
            statusLabel_->show();
            return;
        }
        std::error_code ec;
        const std::filesystem::path parentPath(parentText.toStdWString());
        if (parentText.isEmpty() || !std::filesystem::is_directory(parentPath, ec))
        {
            statusLabel_->setText(I18n::translate("Parent folder must be an existing directory."));
            statusLabel_->show();
            return;
        }
        const QString slug = sanitizeProjectFolderSlug(name);
        const std::filesystem::path targetDir = parentPath / slug.toStdWString();
        const std::filesystem::path targetFile = targetDir / (slug.toStdWString() + L".arcproj");
        if (std::filesystem::exists(targetDir, ec) || std::filesystem::exists(targetFile, ec))
        {
            statusLabel_->setText(I18n::translate("Target project folder already exists. Choose a different name or parent folder."));
            statusLabel_->show();
            return;
        }

        const std::string templateId = templateCombo_->currentData().toString().toStdString();
        const std::filesystem::path examplesDir = findBundledExamplesDirectory();
        if (templateId != "blank-2d" && templateId != "blank-3d" && examplesDir.empty())
        {
            statusLabel_->setText(I18n::translate("Bundled examples directory could not be located."));
            statusLabel_->show();
            return;
        }

        selection_ = ProjectTemplateSelection{
            targetFile,
            name.toStdString(),
            templateId,
            examplesDir,
        };
        accept();
    }

    QComboBox* templateCombo_ = nullptr;
    QLineEdit* nameEdit_ = nullptr;
    QLineEdit* parentDirEdit_ = nullptr;
    QLabel* previewLabel_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* createBtn_ = nullptr;
    std::optional<ProjectTemplateSelection> selection_;
};
} // namespace Arc::Editor
