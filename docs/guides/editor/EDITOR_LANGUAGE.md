# 编辑器语言

ArcEditor 支持简体中文和英文，默认跟随系统语言。

在菜单 **视图 → 语言**（英文界面为 **View → Language**）选择：

- 跟随系统 / System
- 简体中文
- English

设置保存在当前项目的 `settings` 路径下的 `Editor.ini`，键为
`interface/language`，取值为 `auto`、`zh_CN` 或 `en`。选择后重启编辑器生效。
仓库根项目的配置路径为 `.arc/Settings/Editor.ini`；示例项目通常为
`Settings/Editor.ini`，实际路径以 `.arcproj` 的 `paths.settings` 为准。

也可以临时指定语言，不修改已保存设置：

```powershell
& .\build\windows-vcpkg\bin\Debug\ArcEditor.exe --project .\ArcEngine.arcproj --language zh_CN
```

首次项目选择窗口使用系统语言，或使用命令行指定的语言；打开项目后读取项目语言设置。
中文系统自动选择简体中文，其余系统默认使用英文。原生文件选择窗口的系统控件文字由 Windows 决定。

翻译覆盖菜单、工具栏、场景层级、属性、资源、控制台、关卡编辑、AI 助手的主要控件及常用提示。
底层诊断、第三方工具和 AI 服务返回内容保留原文；未收录的文字回退为英文。
用户的实体名称、资源路径、脚本参数名称及序列化标识不会被翻译。

字体优先使用已安装的 Microsoft YaHei UI、Microsoft YaHei 或 Noto Sans CJK SC，
找不到时由 Qt 进行字体回退。无需下载或打包新字体。

翻译表位于 `src/ArcEditor/EditorLanguage.h`，使用现有 Qt Core，
无需 Qt Linguist、新的 vcpkg 依赖或构建配置变更。
添加界面文本时调用 `Arc::Editor::I18n::translate("English text")`，并在内置翻译表中补充对应项。
引擎属性的显示名称通过 `displayName()` 翻译，组件和字段的 ID 保持不变。
