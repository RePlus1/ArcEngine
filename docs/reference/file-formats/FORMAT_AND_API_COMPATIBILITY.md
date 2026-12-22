# 1.0 发布收敛：格式、模板与 API 兼容

本表记录阶段 9 的兼容范围。该轮验证使用 0.8.0，发行切换和安装包验证见阶段 9 步骤 10。判断数据格式兼容性时按下表分别核对版本。

## 格式矩阵

| 数据 | 可读版本 | 写出与拒绝规则 |
|---|---|---|
| Project `.arcproj` | 1 | 写 1；不支持 0 或未来版本。打开失败不替换当前项目；保存拒绝已有损坏/未来版本文件 |
| Scene `.arcscene` | 1～14 | 写 14；载入不修改原文，另存后可重开和导出；同路径迁移先保留历史备份，备份冲突拒绝 |
| Prefab `.arcprefab` | 1～6 | 普通根写 5、集合写 6；旧版 1～4 同路径更新保留 `.pre-v5`；损坏/未来版本和冲突备份拒绝 |
| Asset `.meta` / 数据库 | 1 | 写 1；元数据保存拒绝已有损坏/未来版本文件。资源 UUID 不因新项目、另存或导出而重建 |
| Input.json | 1 | 缺失使用默认映射；非法配置失败，不部分覆盖已载入映射 |
| 玩家存档 | 1、2 | 无物理契约写 1，有契约写 2；验证项目与物理契约；旧 Box2D 兼容必须显式允许，不自动转成 Jolt |
| 逻辑图文档与指令 | 1 | 已有 Lua 资产承载；校验全部节点，不运行任意表达式，AI 指令仍保留且不可执行 |
| 物理存档契约 | 1 | 后端及相关设置必须兼容，不做静默跨后端迁移 |
| AI 请求与编辑计划 | 1 | 默认原生工具调用、严格 Schema；旧文字/JSON 示例不可编辑；仅显式兼容回归可使用旧 JSON 路径 |
| 统一诊断 / 崩溃元数据 | 1 | 独立版本；稳定数字码、作用域和对象标识；诊断包默认仅脱敏元数据，dump 单独确认 |

Scene 的既有备份名按源版本选择：1～7 使用 `.pre-v7`，8 使用 `.pre-v9`，9～13 分别使用 `.pre-v10`～`.pre-v14`。这些历史后缀不是当前发行号，不重命名或删除已有备份。

不支持自动降级保存，也不支持多个进程并发编辑同一项目时自动合并。复制或迁移前保留原文；转换后的结果先另存，确认重开与导出，再决定是否替换原文。资源导入只在新夹具中生成必要数据，不删除或清理既有工程缓存，更不涉及第三方依赖重编。

## 模板入口

`Arc::Editor::projectTemplates()` 提供稳定 ID：`blank-2d`、`blank-3d`、`sample-game`、`spatial`、`models`、`logic-graph`。后四种读取分发的 examples，保留实体、资源、脚本与场景引用，生成新项目身份；只复制 Assets 和 Input.json，不带入开发缓存、自动恢复或模型凭据。

`createProjectFromTemplate(service, projectFile, name, templateId, bundledExamples, error)` 要求关闭当前项目并选择尚不存在的新项目目录。先在同一父目录的唯一暂存项目中准备，完成后发布整个目录；不替换已有目录，失败夹具保留，不自动清理。空白模板有可运行的主相机与启动场景。UI 负责模板名称翻译和路径选择。

## 脚本与服务 API

| 接口 | 兼容规则 |
|---|---|
| Lua 生命周期 | 保留 `on_create/on_enable/fixed_update/update/on_disable/on_destroy` 及既有 Task/Event/输入/物理/音频/游戏 UI/存档接口；回调时间单位为秒，原有沙箱与配额不放宽 |
| Lua 组件 | `self` 字段使用现有持久化类型，项目组件保持明确 ID、版本及迁移声明；实体与实例引用不靠名字重绑 |
| Scene / Prefab 序列化 | 使用上述版本矩阵与现有 UUID/层级/引用规则；未知版本不猜测，不就地覆盖损坏文件 |
| EditorServices | 现有编辑、事务、Play/Stop、恢复及 Undo/Redo 语义保留；失败不改当前文档、脏状态、选择与历史 |
| 统一诊断 | 新增 `DiagnosticHub`、`EditorDiagnostics`、有界 spdlog sink、日志 journal、崩溃捕获与导出审计 API；数字码只追加，不复用旧码 |
| ScriptDiagnostic | 新增 `resolved` 与可查询的丢弃计数；成功重新加载后保留历史诊断，但它们不再进入当前 Problems；历史 Console 不能当作当前错误列表 |
| 助手 | `Automatic` 允许文字或原生提案，手动 Edit 要求原生提案；所有编辑仍须宿主校验、独立预览与确认 |
| C++ 二进制 | 本轮不承诺不同构建之间的 C++ ABI。应用、静态库、头文件与符号应来自同一构建；本机符号索引记录 EXE/PDB 哈希，禁止给不匹配的 dump 使用旧符号 |

## 编辑器接口

`ProjectTemplates.h` 的 `std::span<const ProjectTemplate> projectTemplates()` 和 `bool createProjectFromTemplate(Project::ProjectService&, const std::filesystem::path&, std::string, std::string_view, const std::filesystem::path&, std::string&)`；用稳定 ID 绑定，显示名称由 UI 翻译。

---

