# A3 动画运行时

`AnimationGraphPlayer` 使用同一份状态、参数和转场契约播放 2D Flipbook 或模型内的骨骼片段。每个播放器独立保存参数、时间和转场进度。图定义以状态 UUID 建立连接，显示名称可独立编辑。单片段预览可以创建一个只有默认状态的图。运行契约见 AnimationGraph.h。

## 播放与转场

- 2D 状态通过片段名称绑定已加载的 `.arcflipbook`，复用帧时长、纹理、UV、事件和默认循环设置。
- 3D 状态通过片段 UUID 绑定已导入模型内的一套骨架。TRS 通道支持 glTF STEP、LINEAR 和 CUBICSPLINE。线性旋转取最短路径，三次旋转插值后归一化，缺失通道使用参考姿态。跳转使用片段秒数，暂停和速度修改作用于该播放器。
- 默认将骨架根节点在模型 XZ 平面上的平移锁定到参考姿态。指定 `motionNode` 时，锁定该节点在模型 XZ 平面的参考位置，保留垂直动画。选用实际携带位移的节点，例如部分资产的髋部。动画系统只输出姿态，CharacterController 负责场景位移。
- 状态可读取布尔、数值和触发参数。条件全部成立才转场。同一更新最多接受一条边，优先级越大越先评估，同级按定义顺序。只有实际采用的边消耗触发参数。退出时间为 `[0,1]` 内的归一化阈值，当前状态首次走到阈值后，下一次更新即可评估该边。跳转会将阈值进度同步至跳转位置。
- 2D 转场立即切换。3D 交叉淡化在局部姿态上混合，淡化期间继续推进源和目标片段的时间，完成后恢复条件转场评估。状态内速度混合用一个数值参数和两个速度阈值在两段动作间插值，次片段按主片段的归一化相位采样。

## 事件与运行边界

- 正向播放按时间顺序派发跨越的标记。首次正步长派发时刻 0 的标记，之后按开左闭右区间处理。循环进入新一轮时带上新的循环序号，大步长保留每实例首 256 条事件，场景每次更新最多提交 4096 条，超量可通过 `droppedEvents()` 查询。
- 跳转清空待派发事件。暂停、零速和零步长均无事件。交叉淡化只派发目标状态的事件。速度混合只派发主片段的事件。同一状态的多个同时间标记按声明顺序输出。
- 3D 标记随 A3 的状态定义传入，时间范围为 `[0, 片段时长)`。运行时复用 `on_animation_event` 和 `ScriptEngineConfig::animationEvent`。图在变帧更新中读取最新的物理状态。原有 2D Animator 沿用固定步更新。
- 有可用的 CharacterController 时，系统会写入图中已声明且类型匹配的三个参数。数值 `speed` 为世界 XZ 平面速度大小，布尔 `grounded` 表示控制器报告 Grounded，数值 `movementMode` 为自由移动 0 或平面移动 1。未绑定控制器的角色可由宿主或脚本设置这些参数。
- 模型资源应作为不可变快照传入。模型重导入、骨架或绑定变化时宿主应重新绑定。皮肤准备失败时该帧回落到参考姿态，错误可通过 `AnimationGraphSystem::lastError()` 查看。

## 宿主和前端绑定

- 在 Edit 预览中持有独立的 `AnimationGraphPlayer`。使用 `bind`、`play`、`seek`、`setPaused`、`setSpeed` 和 `advance` 驱动预览。画布用 `playback().state`、`fadingFrom`、`fadeWeight` 更新高亮。2D 读 `sprite()`，3D 用 `pose(error)` 和 `prepareCharacterPosePreview` 生成现有视口所需的数据。
- Play 会话可通过 `EditorServices::configureProjectScripting` 的第三个参数，或 `ScriptEngineConfig::initializeAnimationGraphs`，在脚本 `on_create` 前绑定。调用 `AnimationGraphSystem::bindSprite` 或 `bindSkeleton`，骨骼传角色的 Skeleton 所在实体。游戏渲染通过 `EditorServices::runtimeAnimationGraphs()` 或 `ProjectScriptRuntime::animationGraphs()` 获取系统，提交 `skinPoses()` 给渲染器。切换场景和更新后重新获取系统及姿态视图。
- 运行态 Sprite 纹理和 UV 由图播放器接管。ScriptEngine 中若同一实体配置了旧 Animator，它在图活跃期间暂停写入。解除绑定会恢复底图，旧 Animator 在下一固定步从其配置的初始状态重新播放。
- Lua 在图绑定实体上可用 `Animation.set_bool`、`set_number`、`trigger`、`reset_trigger`，以及现有的 `play`、`seek`、`set_paused`、`set_speed`、`set_time_scale` 和 `sample`。图模式下 `play` 接收状态 UUID 字符串。
- 图形画布、资源持久化、Undo/Redo 和导出依赖接入归 A4。A3 的预览数据和 Play 实例都在内存中。前端测试用稳定的 `objectName` 识别控件，可见文本统一通过编辑器国际化接口。
