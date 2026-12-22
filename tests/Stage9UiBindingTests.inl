#include "ProjectTemplateDialog.h"
#include <QDir>
#include <QLineEdit>
#include <QKeyEvent>
#include <fstream>

namespace Stage9Ui {
inline std::filesystem::path fixture() {
    const auto root=std::filesystem::path(QDir::tempPath().toStdWString()) /
        ("s9-ui-binding-"+Arc::Core::Uuid::generate().toString());
    REQUIRE(root.is_absolute());
    std::filesystem::create_directories(root);
    return root; // Retain successful and failed fixtures; no cleanup.
}
}

TEST_CASE("Stage9 template UI creates each stable template through service binding", "[stage9-ui][editor][templates]") {
    int argc=1;char name[]="TemplateUiBinding";char* argv[]={name,nullptr};QApplication app(argc,argv);
    const auto root=Stage9Ui::fixture();
    for(const auto& item:Arc::Editor::projectTemplates()) {
        CAPTURE(item.id);
        Arc::Editor::ProjectTemplateDialog dialog(QString::fromStdWString(root.wstring()));
        auto* selector=dialog.findChild<QComboBox*>("ProjectTemplateSelector");
        auto* projectName=dialog.findChild<QLineEdit*>("ProjectTemplateName");
        auto* create=dialog.findChild<QPushButton*>("ProjectCreateFromTemplate");
        REQUIRE(selector);REQUIRE(projectName);REQUIRE(create);
        REQUIRE(selector->count()==6);
        const auto id=QString::fromUtf8(item.id.data(),static_cast<qsizetype>(item.id.size()));
        const int choice=selector->findData(id);REQUIRE(choice>=0);selector->setCurrentIndex(choice);
        projectName->setText(id);
        create->click();
        REQUIRE(dialog.result()==QDialog::Accepted);
        REQUIRE(dialog.selection().has_value());
        const auto& selection=*dialog.selection();CHECK(selection.templateId==item.id);
        CHECK_FALSE(std::filesystem::exists(selection.projectFile));
        Arc::Project::ProjectService service;std::string error;
        REQUIRE(Arc::Editor::createProjectFromTemplate(service,selection.projectFile,selection.name,
            selection.templateId,selection.bundledExamples,error));
        REQUIRE(service.context());CHECK(std::filesystem::is_regular_file(selection.projectFile));
    }
}

TEST_CASE("Stage9 template UI rejects existing destinations and invalid names without writing", "[stage9-ui][editor][templates]") {
    int argc=1;char name[]="TemplateUiProtection";char* argv[]={name,nullptr};QApplication app(argc,argv);
    const auto root=Stage9Ui::fixture();const auto existing=root/"Existing";
    std::filesystem::create_directory(existing);
    const auto sentinel=existing/"original.txt";std::ofstream(sentinel)<<"preserve original";
    Arc::Editor::ProjectTemplateDialog dialog(QString::fromStdWString(root.wstring()));
    auto* projectName=dialog.findChild<QLineEdit*>("ProjectTemplateName");
    auto* parent=dialog.findChild<QLineEdit*>("ProjectTemplateParentDir");
    auto* create=dialog.findChild<QPushButton*>("ProjectCreateFromTemplate");
    REQUIRE(projectName);REQUIRE(parent);REQUIRE(create);
    projectName->clear();create->click();CHECK_FALSE(dialog.selection());CHECK(dialog.result()!=QDialog::Accepted);
    projectName->setText("Existing");create->click();CHECK_FALSE(dialog.selection());CHECK(dialog.result()!=QDialog::Accepted);
    std::ifstream input(sentinel);std::string text;std::getline(input,text);CHECK(text=="preserve original");
    CHECK_FALSE(std::filesystem::exists(existing/"Existing.arcproj"));
    parent->setText(QString::fromStdWString((root/"absent-parent").wstring()));
    projectName->setText("NewProject");create->click();CHECK_FALSE(dialog.selection());
    CHECK_FALSE(std::filesystem::exists(root/"absent-parent"));
}
