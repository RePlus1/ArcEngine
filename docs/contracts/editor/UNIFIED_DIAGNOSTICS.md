# 统一诊断、日志与崩溃捕获

诊断 v1 独立于发行版和 AI 计划版本。`Arc::Core::Diagnostic` 保存严重程度、系统、稳定错误码、宿主原始详情码、UTC 时间、项目/会话/文档/活动及运行场景代数、实体/资源/脚本实例/图节点、源码位置、关联操作、调用栈、实际处置与建议。实际处置不由建议文字推断；`resolved` 表示已不属于当前问题，不等同于宣称源文件已经修好。

`DiagnosticCode` 固定编号：0 普通消息、1 操作失败、2 资源缺失、3 数据无效、4 不支持版本、5 脚本失败、6 物理预检拒绝、7 助手拒绝、8 导出拒绝、9 恢复拒绝、10 日志溢出、11 崩溃捕获不可用、12 资源加载失败。模块原有详情继续保留，不从错误正文猜测实体、节点或错误码。

`DiagnosticSystem` 固定为 Core=0、Project=1、Assets=2、Scripting=3、Physics=4、Assistant=5、Export=6、Recovery=7、Graph=8。`DiagnosticStage` 为 None=0、Load=1、Validate=2、Prepare=3、Apply=4、Transport=5、Reply=6、Recovery=7，助手保留其原始阶段和详情码。

## 入口与消费

`makeDiagnosticLogSink(hub, immutableScope, system)` 可接入 spdlog。工作线程只写有界服务队列，不持有 QWidget、不投递每条 Qt 回调。UI 定时取 `hub.drain(128)`，一次批量刷新；待处理事件上限 1024、Problems 上限 512。重复按作用域、位置、错误码聚合；通用文本日志用内部指纹去重。溢出保留累计 dropped/evictedProblems，不能只隐藏或静默丢弃。

消息、建议和脚本栈分别最多 4096 字节，源码位置 1024 字节、图节点/修订标识 128 字节、原生栈 32 帧。脚本内部诊断总条目也限定为 1024，普通消息限长；既有图观察有 128 个活动槽，超大观察直接拒绝，不截断为损坏 JSON。`droppedDiagnostics()` 与 `EditorServices::scriptDiagnosticsDropped()` 提供源头丢弃计数。

`problems(filter)` 读取当前状态，可按系统、严重程度、完整作用域过滤。`reconcile` 将不再出现的问题标记已解决，保留历史；成功脚本重载会解除旧错误，失败重载仍保留当前问题。关闭文档、切项目/场景或进入新的 Play 生命周期后，旧记录不能定位到新对象。`canNavigate` 同时检查当前记录和作用域，实体/资源/实例及图节点修订由相应文档服务验证。

`EditorDiagnostics::refresh(project, services, assets, currentAssistantFailure)` 适配已有脚本、物理预检、资源状态和当前助手失败。助手参数只能传当前失败，不能每次拿历史 latestFailure 重新制造当前问题。图编译错误使用 `Scripting::diagnosticRecord(LogicGraphResult, scope, script, revision)`；源码/节点跳转必须通过类型化 resolver 校验，不能解析日志文本。

静态图编译问题使用独立 Graph 系统，由图文档拥有者提供文档代数、节点和 sourceRevision，并在重新编译或关闭时 reconcile/resolve；运行时 Scripting 刷新不会将它们误清除。配置文件等非实体目标可使用 Core 的通用定位 resolver；服务层测试不代替 UI 的实际打开文件或节点跳转。

Player 已接入有界入口、每帧批次、元数据日志和固定四个 512 KiB 文本日志文件。`DiagnosticJournal` 采用四个 512 KiB 槽及索引，保留上一会话，单目录单写者；正常轮转只覆盖自己的最旧文件，不删除目录。Console 使用有界入口和 50 ms 定时批次，持续刷屏响应预算单独测量。

## 手动诊断包与隐私

`bundlePreview()` 显示可导出内容，`exportBundle(newPath,error)` 不覆盖已有目标。默认仅含版本、稳定代码、UUID、时间、重复与丢弃计数、状态等关联日志元数据；不含自由文本、源码路径、脚本栈、原生内存地址、凭据、完整源码或模型上下文。故障详情仍在本机有界内存和 Player 文本日志中供查看，不自动上传。

dump 不自动进入诊断包。只有显式选择并单独确认后，才能调用 `copyCrashAttachment(source,newDestination,true,error)`；附件不超过 64 MiB，不覆盖已有文件。dump 可能含敏感内存，即使它叫 MiniDumpNormal 也不是脱敏文本。

## Windows 原生捕获

`CrashCapture::install(directory,buildId,error)` 在健康状态预加载系统 DbgHelp、预打开 dump 与状态文件，启动专用写线程并安装异常过滤器。异常线程只交接异常指针并最多等 5 秒；写线程不访问 Qt、Scene 或日志锁。成功留下 `.dmp`、`.dmp.json` 与 `.dmp.status`，失败保留 pending 与状态；状态为四个 little-endian uint32：版本、完成位、dump 错误、改名错误，IO_PENDING 表示未完成。

最多保留 32 份崩溃元数据；达到上限拒绝新捕获，不删除旧 dump。正常关闭只移除本实例拥有的空预留文件。强制结束进程、调试器接管、其他库覆盖异常过滤器、严重堆/加载器损坏或磁盘故障仍可能阻止捕获，不能保证所有崩溃都生成文件。实现依据 [Microsoft MiniDumpWriteDump](https://learn.microsoft.com/en-us/windows/win32/api/minidumpapiset/nf-minidumpapiset-minidumpwritedump)，不安装新依赖或下载符号。

`Build-Stage9Release.ps1` 在同一构建目录生成符号 Ninja 入口，为已有图中的第一方 C++ 对象添加 `/Zi /FS`，四个可执行文件使用 `/DEBUG:FULL`；Release 显式保留 `/OPT:REF /OPT:ICF`。不修改 CMake 配置或重编第三方。后两项用于避免 `/DEBUG` 改变 Release 链接优化默认值，依据 [Microsoft /DEBUG 文档](https://learn.microsoft.com/en-gb/cpp/build/reference/debug-generate-debug-info?view=msvc-170)。

## 编辑器接口

`Core::makeDiagnosticLogSink`、`DiagnosticHub::drain(128)/stats()/problems(filter)`、`EditorDiagnostics::refresh/close/canNavigate`、`bundlePreview/exportBundle`、`CrashCapture::install/available/dumpPath` 与 `copyCrashAttachment`；源码/图节点 resolver 校验 asset、node、sourceRevision。

---

