# ArcEngine 入门

当前源码版本为 0.1.2。本文以 Windows 11 x64 和 Direct3D 11 为例。历史安装包 v1.0.0 使用早期版本编号。

## 选择项目

已有安装载荷：从 `ArcEditor.lnk` 或 `Release/ArcEditor.exe` 启动。源工作区：从 `build/windows-vcpkg/bin/Release/ArcEditor.exe` 启动。安装目录存放程序与只读样板；把个人项目建在可写目录，盘符不限。

项目选择器可新建或打开 `.arcproj`。新建模板包括空白 2D、空白 3D、SampleGame、Spatial、Models 和 Logic Graph；目标项目子目录必须尚不存在，父目录必须存在。创建失败不会覆盖已有目录，暂存夹具保留。模板中 sample-game 启动的是 ScriptSample，不是完整 Key Escape 游戏。

打开现有样板前，先把样板目录复制到新的可写练习目录，避免改动源示例。安装载荷的四个样板位于 `examples/`，可在模板选择器直接创建副本；源工作区另有物理、角色控制器等开发样板。

| 样板 | 项目入口（相对 examples） | 用途 |
|---|---|---|
| SampleGame | `SampleGame/SampleGame.arcproj` | Lua、物理、切关、Prefab 与游戏 UI 演示 |
| Key Escape | `SampleGame/KeyEscape.arcproj` | 两关收集逃脱游戏 |
| Spatial | `SpatialSample/SpatialSample.arcproj` | 混合二维/三维 Sprite 与相机 |
| Models | `ModelSample/ModelSample.arcproj` | 静态 glTF、材质与层级 |
| Logic Graph | `LogicGraphSample/LogicGraphSample.arcproj` | 可视逻辑图、等待/取消与离线运行 |

## 编辑、保存和运行

1. 在 Assets 打开场景，或通过 File → New Scene 创建；Hierarchy 选实体，Inspector 修改组件。普通编辑支持 Undo/Redo。
2. 新场景用 Save Scene As 保存到项目 `Assets/Scenes`；后续 Ctrl+S 保存。需要改变独立游戏启动场景时，在 Assets 对场景选择 Set as Startup Scene。
3. F5 运行当前编辑场景，暂停/单步后 Stop 返回编辑副本。Play 中的变化不自动写回编辑文档。
4. 保存后关闭并重开项目，核对实体、组件与脚本引用。恢复快照不是已保存文档，恢复后应检查并另存。
5. File → Export Windows Game 导出的是项目配置的启动场景；它可能与当前打开场景不同。完整步骤见 [导出与故障排查](../exporting/EXPORT_AND_TROUBLESHOOTING.md)。

编辑器启动仍为 2D。F3 切换独立 3D Scene 视角；W/E/R 选择变换工具，Game 相机不随 Scene 视角切换。3D 地面网格属于编辑辅助，不写入场景或导出游戏，见 [网格](../editor/EDITOR_SCENE_GRID.md)。

## 助手

先选实体，再打开 View → AI Assistant。默认离线 Mock 用于演示；真实服务需要自行配置和确认发送。Automatic 由模型在普通聊天与原生编辑提案之间选择；显式 Edit 要求编辑工具调用。两者都先预览，独立确认后才应用，整批可以 Undo/Redo。普通聊天文本、JSON 示例或旧代码块都不会直接执行。

只共享本次需要的实体、资源和脚本片段；在请求预览中核对共享数据与费用预算。取消、过期、网络失败或格式错误不会自动应用，也不会自动切换服务。错误解释是只读聊天。详见 [当前助手协议](../../contracts/ai/ASSISTANT_CONVERSATION_PROTOCOL.md)、[共享与会话](../editor/EDITOR_AI_CONVERSATIONS.md) 和 [模型设置](../editor/AI_MODEL_SETTINGS.md)。

## 迁移、许可和支持边界

旧项目迁移前保留原目录，在副本中另存、重开并导出；未来版本或损坏文件不猜测、不强制覆盖。支持版本见 [格式与 API](../../reference/file-formats/FORMAT_AND_API_COMPATIBILITY.md)。

ArcEngine 自有代码及未单列的自制样板采用 MIT，原有 CC0 和第三方许可保持；模板许可不自动决定用户新增内容的许可。见根目录 LICENSE、NOTICE.md 及 [依赖审计](../../release/THIRD_PARTY_NOTICES.md)。

载荷附带 Markdown 文档；工程验收记录中指向 tests/include/src 的链接对应源码工作区，安装载荷不包含这些开发文件。旧 Word 手册保留为历史资料，当前操作以本页及链接的现行协议为准。

当前不包含游戏内 NPC AI、骨骼动画、完整光照、Tilemap/地形或粒子制作闭环。模型是静态 glTF，Player 不依赖 Qt。云端模型质量、其他系统和干净目标机均不能由本机离线测试推断。
