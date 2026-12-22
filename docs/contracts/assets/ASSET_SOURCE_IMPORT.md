# 外部资源导入（1.0 后优先专项 1）

## 支持范围

导入服务位于 `ArcAssets`，不依赖 Qt。导入不改变项目、Scene 或 Prefab 格式。

支持文件、文件夹及两者混合选择。单独选择文件时支持扫描器已经识别的图片、音频、字体、Lua、Scene、Prefab、glTF/GLB；选择模型时自动收集外置 buffers/images。选择文件夹时递归保留其名称、层级和空目录，也复制 `.bin`、说明文本等尚无导入器的配套文件。文件复制和格式支持仍是两件事，不承诺原始配套文件能直接运行。内嵌 GLB 和 data URI 不额外复制文件。外部 `.meta` 不复制，扫描器在项目内生成新 UUID。Scene/Prefab 的内部引用原样保留，不承诺迁移外部项目的 UUID 依赖。

不覆盖已有文件、不自动重命名。单独选择模型时源包边界仍为模型所在目录；选择文件夹时边界扩大到所选目录，允许 `Models/robot.gltf` 引用 `../Textures/robot.png`，但不能逃出所选目录。网络/绝对 URI、缺失输入、非法容器、被排除的依赖和 `.meta` 依赖拒绝。已有模型导入器继续负责几何、图像和扩展等语义校验；复制成功并不代表后台转换成功。

文件夹遍历不跟随符号链接，遇到链接或逃逸路径拒绝整批。排除项在预览中用 `skipped=true` 和原因列出：以 `.` 或 `~` 开头的条目，目录 Library、Cache、Temp、Tmp、Build、Bin、Obj、Logs、CMakeFiles（大小写不敏感），以及文件 `.meta`、`.tmp`、`.arcproj` 和 CMakeCache.txt。被排除目录不继续遍历。若模型依赖位于排除项内，不会生成一份不完整的模型包，而是拒绝整批。

## 调用契约

头文件：`include/Arc/Assets/AssetFileOperations.h`。

```cpp
AssetFileOperations operations(project.assetsPath(), registry);
auto preview = operations.importFiles(sources, destination,
    AssetImportConflictPolicy::Reject, true);
auto copied = operations.importFiles(sources, destination,
    AssetImportConflictPolicy::Reject);
```

`sources` 为多选或拖入的本机文件/文件夹路径，原函数签名不变。选择父目录后，重复选择的子目录和文件会被归入父目录，不再平铺复制一份。`destination` 必须相对 Assets，空值或 `.` 表示根目录。例如选择 `Sources/Robot`，目标 `Characters`，得到 `Assets/Characters/Robot/...`。不能把文件夹导入自身或后代目录，不能写入扫描器排除的隐藏目录、Library、Cache 或通过链接逃逸 Assets。UI 应在当前项目有效且为 Edit 模式时启用入口，复制与扫描期间避免并发修改同一注册表/目标文件；耗时工作采用现有任务机制，不能阻塞界面。

`Reject` 为默认策略。`SkipExisting` 遇到已存在的选中主文件会跳过整份源包，不补写该模型的依赖。新模型的依赖与已有文件冲突仍拒绝，避免悄悄绑定不同内容。同一目标被不同源文件占用（含大小写差异）拒绝；重复选择同一个源文件去重。已有文件、旁车及注册记录均参与冲突检查。

文件夹首轮不合并已有目录：目标存在时 Reject 拒绝整批；SkipExisting 仅在目标确实为目录时跳过整个所选源目录，不补写其中新文件。两个不同源目录同名时拒绝整批；空目录也属于导入条目。执行中目标目录突然出现同样拒绝，不静默合并。

预检失败整批零复制。预览只读取文件，不创建目标目录；真正执行重新预检并冻结源哈希。文件先写到目标目录的唯一 `.import.tmp` 文件，校验复制及源哈希后发布。I/O 失败回滚本次新文件，保留创建的空目录；回滚异常时 `copied=true` 表示仍需检查的文件，不删除既有资产，不清理目录或缓存。预检是文件复制层的整批校验，后续后台转换仍按原队列逐资源反馈失败。

返回 `AssetSourceImportResult`：`succeeded` 表示复制层结果，`message` 为批次诊断；新增 `fileCount`、`directoryCount`、`totalBytes` 表示排除跳过项后的计划文件数、目录数和文件字节总量。`files` 现在也包含目录和排除项，新增 `directory` 与文件 `bytes`，并保留实际源路径、项目相对路径、`AssetSourceImportError`、`message`、`skipped` 和 `copied`。`copied=true && directory=true` 表示创建的目录，包括失败后按用户约束保留的目录，不能计为已复制文件。错误分类：`InvalidPath`、`UnsupportedType`、`InvalidModel`、`DestinationExists`、`BatchAborted`、`IoError`、`SourceChanged`。没有文件级结果的顶层错误使用批次 message。界面按错误枚举提供本地化文案，路径和诊断详情分开显示，不能把复制成功显示成模型已 Ready。

`succeeded=false` 时始终展示批次失败，即便存在 `copied=true` 的保留目录或回滚残留文件；可以安排一次扫描协调磁盘状态，但不能因此显示“导入成功/已提交完整资源包”。目录清理仍需用户单独确认，失败后重试可选择新的目标目录。

复制成功后，复用现有刷新流程：

1. `AssetScanner(assetsPath, registry).scan()`，报告扫描问题，生成项目自身旁车。
2. 复用项目已有 `AssetImportTracker::pendingImports(...)`，将待导入记录传给当前项目的 `AssetImportQueue::enqueue(...)`；不另建队列，不重复扫描/排队。
3. 按原主线程流程 `drainCompleted()`、`commit(...)`，刷新资源列表、缩略图和诊断。必须沿用项目 session/generation 校验，切换项目后旧结果不能提交到新项目。
4. 后台失败保留源文件和诊断，允许修复后重试。文件复制不进入场景 Undo 历史；场景中添加资源仍走现有 Command。

模型源包只读检查另有 `modelSourceFiles(const std::filesystem::path&, std::string&, const std::filesystem::path& packageRoot={})`，位于 `include/Arc/Assets/Model.h`，同时用于 glTF 与 GLB，复用现有 cgltf 解析和 URI 解码，不引入第二套解析依赖。

## 预检生命周期

应用持有的 `AssetImportPreviewExecutor` 统一执行单个预检任务，并合并单槽待办请求；关闭弹窗撤销请求，正在执行的只读预检由统一线程持有，不为每个弹窗遗留 detach 线程。预检与复制结果通过应用对象投递主线程，再检查 `QPointer`、请求序号和项目会话。`aboutToQuit` 与事件循环返回后的 `shutdown()` 统一 join，保证线程在应用对象销毁前结束。

## 编辑器接口

`AssetFileOperations::importFiles(const std::vector<std::filesystem::path>&, const std::filesystem::path&, AssetImportConflictPolicy, bool previewOnly=false)`；结果及扫描/队列接续规则见上文。

---

