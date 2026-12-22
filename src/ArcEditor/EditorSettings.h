#pragma once

#include "EditorLanguage.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QWidget>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>

namespace Arc::Editor::Settings
{
inline constexpr int MaxRecentProjects = 10;
inline constexpr int DefaultAutosaveSeconds = 30;
inline constexpr int MinAutosaveSeconds = 15;
inline constexpr int MaxAutosaveSeconds = 300;

inline QString globalSettingsFile()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/ArcEditor.ini");
}

inline QString languagePreference()
{
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    const QString value = settings.value(QStringLiteral("interface/language"), QStringLiteral("auto")).toString();
    if (value == QStringLiteral("zh_CN") || value == QStringLiteral("en") || value == QStringLiteral("auto"))
        return value;
    return QStringLiteral("auto");
}

inline bool saveLanguagePreference(const QString& language)
{
    return I18n::saveLanguage(globalSettingsFile(), language);
}

inline void initializeLanguage(
    const QString& legacyProjectIniPath = {},
    const QString& cliOverride = {})
{
    const QString globalPath = globalSettingsFile();
    QSettings globalSettings(globalPath, QSettings::IniFormat);
    if (!globalSettings.contains(QStringLiteral("interface/language")) && !legacyProjectIniPath.isEmpty())
    {
        QSettings legacySettings(legacyProjectIniPath, QSettings::IniFormat);
        const QString legacyLang = legacySettings.value(QStringLiteral("interface/language")).toString();
        if (legacyLang == QStringLiteral("auto")
            || legacyLang == QStringLiteral("zh_CN")
            || legacyLang == QStringLiteral("en"))
        {
            static_cast<void>(I18n::saveLanguage(globalPath, legacyLang));
        }
    }
    I18n::initialize(globalPath, cliOverride);
}

inline bool reopenLastProject()
{
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    return settings.value(QStringLiteral("startup/reopenLastProject"), true).toBool();
}

inline void setReopenLastProject(bool enabled)
{
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("startup/reopenLastProject"), enabled);
    settings.sync();
}

inline QString normalizeProjectPath(const std::filesystem::path& path)
{
    std::error_code ec;
    const std::filesystem::path absPath = std::filesystem::absolute(path, ec);
    const std::filesystem::path normalized = (ec ? path : absPath).lexically_normal();
    return QString::fromStdWString(normalized.wstring());
}

inline QStringList recentProjects()
{
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    const QStringList raw = settings.value(QStringLiteral("recent/projects")).toStringList();
    QStringList result;
    for (const QString& entry : raw)
    {
        const QString trimmed = entry.trimmed();
        if (trimmed.isEmpty())
            continue;
        bool duplicate = false;
        for (const QString& existing : result)
        {
            if (existing.compare(trimmed, Qt::CaseInsensitive) == 0)
            {
                duplicate = true;
                break;
            }
        }
        if (!duplicate)
            result.push_back(trimmed);
        if (result.size() >= MaxRecentProjects)
            break;
    }
    return result;
}

inline void saveRecentProjects(const QStringList& list)
{
    QStringList trimmed = list;
    while (trimmed.size() > MaxRecentProjects)
        trimmed.removeLast();
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("recent/projects"), trimmed);
    settings.sync();
}

inline void addRecentProject(const std::filesystem::path& projectFile)
{
    if (projectFile.empty())
        return;
    const QString normalized = normalizeProjectPath(projectFile);
    QStringList list = recentProjects();
    for (qsizetype i = list.size() - 1; i >= 0; --i)
    {
        if (list[i].compare(normalized, Qt::CaseInsensitive) == 0)
            list.removeAt(i);
    }
    list.prepend(normalized);
    saveRecentProjects(list);
}

inline void removeRecentProject(const QString& path)
{
    QStringList list = recentProjects();
    for (qsizetype i = list.size() - 1; i >= 0; --i)
    {
        if (list[i].compare(path, Qt::CaseInsensitive) == 0)
            list.removeAt(i);
    }
    saveRecentProjects(list);
}

inline void clearRecentProjects()
{
    saveRecentProjects({});
}

inline QStringList validRecentProjects()
{
    QStringList valid;
    for (const QString& entry : recentProjects())
    {
        const QFileInfo info(entry);
        if (info.exists() && info.isFile())
            valid.push_back(entry);
    }
    return valid;
}

inline int autosaveSeconds()
{
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    const int value = settings.value(QStringLiteral("editor/autosaveSeconds"), DefaultAutosaveSeconds).toInt();
    if (value <= 0)
        return 0;
    return std::clamp(value, MinAutosaveSeconds, MaxAutosaveSeconds);
}

inline void setAutosaveSeconds(int seconds)
{
    const int clamped = seconds <= 0 ? 0 : std::clamp(seconds, MinAutosaveSeconds, MaxAutosaveSeconds);
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("editor/autosaveSeconds"), clamped);
    settings.sync();
}

inline QString externalScriptEditor()
{
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    const QString value = settings.value(QStringLiteral("tools/externalScriptEditor"), QStringLiteral("code")).toString().trimmed();
    return value.isEmpty() ? QStringLiteral("code") : value;
}

inline void setExternalScriptEditor(const QString& editor)
{
    const QString cleaned = editor.trimmed().isEmpty() ? QStringLiteral("code") : editor.trimmed();
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("tools/externalScriptEditor"), cleaned);
    settings.sync();
}

void openScriptInExternalEditor(QWidget* parent, std::filesystem::path filePath, std::size_t line = 0);

// Only overridden by the in-process external tools probe in a disposable project.
struct ScriptLaunchProbe
{
    std::function<bool(const QString&, const QStringList&)> start;
    std::function<bool(const QUrl&)> system;
};
inline thread_local ScriptLaunchProbe* scriptLaunchProbe = nullptr;

inline void saveWindowGeometry(const QWidget& window)
{
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("window/maximized"), window.isMaximized());
    if (!window.isMaximized())
        settings.setValue(QStringLiteral("window/geometry"), window.saveGeometry());
    settings.sync();
}

inline bool restoreWindowGeometry(QWidget& window)
{
    QSettings settings(globalSettingsFile(), QSettings::IniFormat);
    const QByteArray geometry = settings.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geometry.isEmpty())
        window.restoreGeometry(geometry);
    return settings.value(QStringLiteral("window/maximized"), false).toBool();
}

struct SettingsDialogCallbacks
{
    std::function<void(const QString& language)> onLanguageChanged;
    std::function<void(int autosaveSeconds)> onAutosaveChanged;
    std::function<void()> onOpenAiSettings;
};

// Implemented in EditorSettingsDialog.inl (compiled via ConsolePanel.cpp) to keep
// MainWindow.cpp well under MSVC Debug COFF section limits.
void showEditorSettingsDialog(QWidget* parent, SettingsDialogCallbacks callbacks = {});
void showKeyboardShortcutsDialog(QWidget* parent);
} // namespace Arc::Editor::Settings
