# 阶段 10 / A1：动画契约与 2D Flipbook

本页说明帧动画资源、实例、事件与 Lua 接口。骨架与蒙皮见 [A2](ANIMATION_A2_SKINNING.md)，状态与混合见 [A3](ANIMATION_A3_RUNTIME.md)，动画图和挂点见 [A4](ANIMATION_A4_BACKEND.md)。

## 资源与实例

`.arcflipbook` 是带版本的 JSON 源资源，由独立 `.meta` 保存 UUID，类型为 `AssetType::Flipbook`、导入器 `FlipbookImporter`。资源含命名片段，每片段有逐帧纹理 UUID、时长、循环开关和按时间排序的事件标记。单个帧使用整张图片；首轮不要求图集切片。共享资源只读，每个实体的 CPU 播放实例独立，GPU 纹理由既有 Sprite 渲染器共享。

限制：资源最大 4 MiB、嵌套 32 层、64 片段，每片段 1～4096 帧，全资源最多 16384 帧；每帧 0.001～60 秒，每片段总时长最多 3600 秒；每片段最多 256 个标记、全资源最多 4096 个。片段名唯一且 1～64 字节，标记名 1～64 字节，payload 最多 256 字节。标记时间在 `[0, duration)` 内；同一时间按资源中的先后顺序派发。

纹理依赖由导入器写入数据库，Scene/Prefab 依赖包含动画资源，导出验证全部帧纹理并打包。Player 进场及 Prefab/切关准备时预加载所有片段的纹理，不等待第一次切到某帧才发现缺图。解码缓存属于当前 provider/项目会话，按导入内容哈希及路径失效，没有全局跨项目缓存；失败不写坏旧数据。运行中源资源尚未重新导入时继续使用既有快照；注册资源为 Importing/Failed/Missing 时保持上一帧、不推进该实例。发布包首次扫描为 NotImported 时，在验证项目路径、meta 身份、JSON 和纹理引用后允许只读加载源资源，不要求先生成缓存。

`Scene::AnimatorComponent` 持久化 `animationAsset`、`initialState`（片段索引）、`speed`、`paused`、`loopMode`。索引为 0 基，修改片段顺序时需要核对初始索引；Lua 播放使用片段名称。`loopMode` 为 0 跟随片段、1 强制循环、2 单次。速度范围 `[0,100]`，零速度冻结。未绑定资源的组件允许作为占位；绑定有效资源时运行/导出要求同实体具有 Sprite 且初始片段存在，不自动创建 Sprite、刚体或碰撞体。

当前时间、帧号、结束状态、循环计数和事件队列属于运行实例，不进场景文件。场景格式升为 15，继续读取 1～14；覆盖旧场景时使用既有迁移备份机制，14 版备份后缀为 `.pre-v15`。Prefab 会复制组件配置并创建独立播放实例。

## 时间、状态和事件契约

- 运行顺序为 `fixed_update` 游戏逻辑 → 动画推进/表现事件 → 既有物理步骤。Editor 和 Player 使用相同 ProjectScriptRuntime / ScriptEngine 链路。渲染帧仅读取上一固定步的 Sprite 纹理，不额外推进动画。
- `Game.pause` 冻结动画和既有游戏固定步；编辑器 Pause 不调用普通运行 tick，显式“前进一帧”沿用已有单步语义。恢复不补播暂停期间的事件。
- `Animation.set_time_scale` 只缩放当前运行场景的动画时间；物理、游戏脚本时间和 UI 时间不随它改变。它与单实例 speed 相乘，范围 `[0,100]`，零值冻结。A1 不新增全局游戏时间缩放功能。
- A1 状态切换为立即切换，进入新片段从零开始；同名 play 默认幂等，不反复重置步伐，显式 `restart=true` 才重播。交叉淡化/混合留给 A3，不能将图片硬切描述为骨骼混合。
- 第一次正时间推进派发零时刻标记；后续派发跨越的 `(old,new]` 标记。循环跨越按时间顺序、循环序号和资源同时间标记顺序派发；大步长也遵循此规则。浮点边界使用数个机器精度的容差，避免十进制时长产生一帧偏差。
- seek 和只读预览不触发标记；暂停、零速度、零动画时间缩放和零 delta 不触发标记。单次结束保持最后帧，继续推进不重复派发。
- 每实例单步最多派发 256 标记，全场景最多 4096；按时间顺序保留最早项，其余计入 `AnimatorSystem::droppedEvents()`，不无限追赶或分配。切换状态后丢弃该批旧代次的剩余通知。事件是音频/特效提示，不保证作为权威玩法判定；攻击命中、伤害和角色位移仍由明确逻辑执行。
- native consumer 通过 `ScriptEngineConfig::animationEvent` 接收；Lua 在每个活跃脚本实例的 `on_animation_event(self,event)` 中接收。脚本异常沿用既有限额和诊断。停止清理实例并恢复运行场景原始 Sprite 纹理，重新开始从配置初始状态与默认动画时间缩放启动。

## 可绑定接口

`include/Arc/Animation/Flipbook.h`：资源结构、校验、`FlipbookPlayer` 的 bind/play/seek/advance/sample/暂停/速度/循环控制及事件/丢弃统计。

`include/Arc/Assets/Flipbook.h`：`serializeFlipbook`、`parseFlipbook`、`loadFlipbook` 与 `flipbookProvider(assetsRoot, registry)`。调用者必须保证注册表及项目会话在 provider 使用期存活，provider 在所属线程使用。

`include/Arc/Animation/AnimatorSystem.h`：每场景实例、固定步推进与原生事件，Qt 无关，实现在 ArcCore 的既有编译单元内。

`include/Arc/Editor/FlipbookEditing.h`：

```cpp
std::optional<Animation::Sample> previewFlipbook(
    std::shared_ptr<const Animation::Flipbook> asset, std::size_t state, double time);

EditFlipbookCommand(const Project::ProjectContext&, Assets::AssetRegistry&,
    Core::Uuid asset, Core::Uuid capturedDocumentId, std::size_t capturedDocumentGeneration,
    std::string expectedSourceHash,
    Animation::Flipbook next, std::shared_ptr<std::string> error = {});
```

预览返回纹理 UUID、0 基帧号、时间、状态名和结束标记，不运行脚本或修改场景。UI 直接从同一资源快照读取帧表与事件标记。编辑先在 UI 副本暂存，确认后执行命令；命令检查 Edit/项目会话/文档、源文件哈希、路径与 `.meta` 身份、目标格式和纹理引用，原子写入并加入现有 Undo/Redo。撤销/重做同样检查外部修改，冲突时拒绝覆盖并保留历史，状态字符串经共享 error 返回。成功将资源标记待导入，由文件监听和既有 Scanner/ImportQueue 刷新。项目上下文和注册表必须活到命令历史清除；切项目按现有流程先清历史。

Animator 的添加、删除和字段编辑使用既有 `AddComponentCommand` / `RemoveComponentCommand` / `SetReflectedPropertyCommand`，共享运行时注册契约，资源属性 ID 是 `animation`。

## Lua 与样板

```lua
Animation.play('Run')             -- 同名状态不重新开始
Animation.play('Jump', true)      -- 显式重新开始
Animation.set_speed(1.5)
Animation.set_paused(true)
Animation.set_time_scale(0.5)     -- 当前场景的动画时间
Animation.seek(0.25)              -- 不派发事件
local s = Animation.sample()     -- state/frame/time/finished/texture
-- module.on_animation_event(self, event): name/payload/state/frame/cycle
```

实例控制 API 只操作持有该脚本能力的实体，set_time_scale 作用于当前运行场景，旧实例/销毁实体能力失效；采样外的控制返回 bool。样板为 `examples/FlipbookSample/FlipbookSample.arcproj`：四张可辨认颜色的自制 1×1 BMP、Idle/Run/Jump/Hurt 四状态与左右脚步标记、两个不同播放速度的实例。每 0.75 秒自动切状态，Space/H 可触发跳跃/受伤表现；样板没有用动画事件施加伤害或移动角色。颜色方块用于验证时序与帧切换，不代表已提供角色美术或骨骼动画。

## 编辑器接口

帧动画预览和编辑使用 `previewFlipbook`、`EditFlipbookCommand`；组件继续走公共属性 Command。帧表绑定纹理 UUID 与逐帧 duration，事件表绑定 time/name/payload，状态列表使用片段名称并显示对应初始索引；导入/重排后校验初始索引。

---

