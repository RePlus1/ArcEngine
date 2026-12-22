#include "EditorLanguage.h"
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QLineEdit>
#include <QSettings>
#include <QDir>
#include <QUuid>

TEST_CASE("Editor language persists in the temporary directory and preserves Unicode entity data", "[editor][language]")
{
    using namespace Arc;
    int argc = 1;
    char name[] = "EditorLanguage";
    char* argv[] = {name, nullptr};
    QApplication app(argc, argv);
    struct RestoreLanguage
    {
        bool previous = Editor::I18n::chinese;
        ~RestoreLanguage() { Editor::I18n::chinese = previous; }
    } restore;

    CHECK(Editor::I18n::resolveLanguage("auto", QLocale("zh_CN")) == "zh_CN");
    CHECK(Editor::I18n::resolveLanguage("auto", QLocale("en_US")) == "en");
    CHECK(Editor::I18n::resolveLanguage("en", QLocale("zh_CN")) == "en");
    const QString settingsFile = QDir::tempPath()
        + "/editor-language-" + QUuid::createUuid().toString(QUuid::Id128) + ".ini";
    REQUIRE(Editor::I18n::saveLanguage(settingsFile, "zh_CN"));
    Editor::I18n::initialize(settingsFile);
    REQUIRE(Editor::I18n::chinese);
    CHECK(Editor::I18n::translate("Hierarchy") == QString::fromUtf16(u"\u573a\u666f\u5c42\u7ea7"));
    CHECK(Editor::I18n::translate("Unknown label") == "Unknown label");
    CHECK_FALSE(Editor::I18n::saveLanguage(settingsFile, "invalid"));
    CHECK(QSettings(settingsFile, QSettings::IniFormat).value("interface/language").toString() == "zh_CN");

    Editor::I18n::StandardButtonTranslator translator;
    app.installTranslator(&translator);
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    CHECK(buttons.button(QDialogButtonBox::Cancel)->text() == QString::fromUtf16(u"\u53d6\u6d88"));

    Editor::EditorServices services;
    Assets::AssetRegistry assets;
    const QString entityName = QString::fromUtf16(u"\u4e2d\u6587\u5b9e\u4f53");
    const auto entity = services.editScene().createEntity(entityName.toUtf8().toStdString());
    REQUIRE(services.selectEntity(entity));
    InspectorPanel panel(services, assets, std::filesystem::path(ARC_TEST_SOURCE_DIR));
    bool translatedTransform = false;
    for (auto* group : panel.findChildren<QGroupBox*>())
        translatedTransform |= group->title() == QString::fromUtf16(u"\u53d8\u6362");
    CHECK(translatedTransform);
    auto* position = panel.findChild<QWidget*>("Transform_translation3D");
    REQUIRE(position);
    CHECK(services.editScene().entityName(entity) == entityName.toUtf8().toStdString());
    QLineEdit* nameEdit = nullptr;
    for (auto* edit : panel.findChildren<QLineEdit*>())
        if (edit->text() == entityName) nameEdit = edit;
    REQUIRE(nameEdit);
    const QString renamed = QString::fromUtf16(u"\u91cd\u547d\u540d\u540e\u7684\u4e2d\u6587\u5b9e\u4f53");
    nameEdit->setText(renamed);
    REQUIRE(QMetaObject::invokeMethod(nameEdit, "editingFinished", Qt::DirectConnection));
    CHECK(services.editScene().entityName(entity) == renamed.toUtf8().toStdString());
    REQUIRE(services.undo());
    CHECK(services.editScene().entityName(entity) == entityName.toUtf8().toStdString());
    REQUIRE(services.executeCommand(std::make_unique<Editor::AddComponentCommand>(entity, "Collider3D")));
    InspectorPanel colliderPanel(services, assets, std::filesystem::path(ARC_TEST_SOURCE_DIR));
    auto* shape = colliderPanel.findChild<QComboBox*>("Collider3D_shape");
    REQUIRE(shape);
    REQUIRE(shape->count() == 5);
    CHECK(shape->itemText(1) == QString::fromUtf16(u"\u7403\u4f53"));
    shape->setCurrentIndex(1);
    CHECK(services.editScene().getComponent<Scene::Collider3DComponent>(entity).shape == 1);
    // Changing the language must not change component/property identifiers or scene data.
    REQUIRE(Editor::I18n::saveLanguage(settingsFile, "en"));
    Editor::I18n::initialize(settingsFile);
    CHECK(Editor::I18n::translate("Hierarchy") == "Hierarchy");
    CHECK(Editor::I18n::displayName("Transform") == "Transform");
    Editor::I18n::initialize(settingsFile, "zh_CN");
    CHECK(Editor::I18n::chinese);
    CHECK(QSettings(settingsFile, QSettings::IniFormat).value("interface/language").toString() == "en");
}
