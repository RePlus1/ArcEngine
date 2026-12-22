# A4 动画图和骨骼挂点

## 图资源与共同画布

`.arcanimgraph` 是版本 1 的项目资产。2D 图引用一个 Flipbook 资源，状态按片段名取帧。3D 图引用一个模型和一套骨架，状态按导入片段 UUID 取样。一个图的所有状态使用同一种片段类型。两类图共用状态 UUID、默认状态、参数、连线、条件和节点位置。连线优先级相同时按保存顺序评估。

在 Animator 或骨骼动画入口打开同一套画布。绑定 AnimationGraphAsset 的 `graph` 与 `nodePositions`。状态节点使用 UUID，连线使用图快照中的下标。用 `AnimationGraphPlayer::playback()` 的 `state`、`transitionIndex` 和 `fadeWeight` 更新高亮。2D 隐藏淡化时间编辑项，3D 可编辑交叉淡化和速度混合。骨骼片段预览保留在 Skeleton，图预览使用独立的播放器实例。

读取用 `loadAnimationGraph`。新建可将 `serializeAnimationGraph` 的结果用 `Core::writeNewTextFileAtomic` 写入 Assets 下的 `.arcanimgraph`，交由现有扫描和导入链路创建元数据并注册。编辑前用 `validateAnimationGraphBinding` 校验预览所用的资产快照。提交整份文档走 `EditAnimationGraphCommand`，使用项目会话、文档 ID 与代次及源哈希校验。保存后刷新导入队列。外部文件改动时拒绝覆盖。 编辑命令

## 持久化与运行

`AnimatorComponent` 是唯一注册的动画播放组件，ID 为 `Animator`。其 `animationAsset` 可引用 Flipbook 或 AnimationGraph。Flipbook 使用 `initialState / speed / paused / loopMode`。动画图使用 `initialGraphState / boolOverrides / numberOverrides`。3D 图绑定到含 Skeleton 的角色根，2D 图和 Flipbook 绑定到含 Sprite 的实体。更换资产类型后运行时切换播放器，原有 Sprite 底图和 UV 随解除绑定恢复。

用 `SetAnimatorCommand` 整体替换或移除绑定。属性面板用 `animatorFieldApplies` 筛选，用 `validateAnimatorTarget` 校验实体，用 `validateAnimatorOverrides` 校验图的初始状态和参数类型。加载播放依赖后用 `validateAnimatorGraphBinding` 做完整校验。旧 UI 暂可通过兼容值与旧绑定命令访问 Animator，迁移 UI 后统一改用 Animator 卡片。

场景格式 20 写入统一 Animator，读取旧版本和 v19 的独立图记录。v19 同时有 Flipbook 和有效动画图时，迁移保留原来实际播放的动画图及覆写。挂点与 Prefab 数据按现有契约读取。Play、切关及运行时实例化调用项目运行时的绑定逻辑。每个实例有独立参数和播放状态。资产变更后重新验证，成功才替换绑定，失败报告诊断。保存的数据用于重建明确配置的初始状态，当前播放时钟、待消费触发器和 GPU 句柄属于运行实例。独立导出打包图、所用 Flipbook、纹理、模型产物和蒙皮着色器，并预检图的资源及组件引用。

## 挂点

在角色根实体下创建一个直接子节点，添加 `BoneAttachmentComponent`。保存骨架 UUID 和从骨架根到关节的完整名称路径。挂点子节点的 Transform 是关节局部偏移，挂点下可放武器、装饰或特效。用 `boneJointPath` 生成路径、`resolveBoneAttachment` 预检唯一关节，通过 `SetBoneAttachmentCommand` 保存，可和父子调整合在一个事务中。 挂点查询

运行时先采样和混合姿态，再求关节模型矩阵，最后乘挂点偏移并发布临时局部矩阵。无动画图时使用参考姿态。模型重导入后的节点索引变化可通过完整路径重新解析。骨架 UUID 变化、关节缺失、路径歧义或挂点子树含物理组件时，挂点使用自身保存的 Transform。编辑器可对预览快照使用同样的矩阵顺序显示挂点位置。Play/Stop 后按会话重新发布临时矩阵。

## 前端验收

- 从 Animator 和骨骼动画入口分别进入同一画布，创建待机、跑步、跳跃，保存后重开确认布局及连线。3D 样板增加受击与武器挂点。
- 核对参数驱动、状态和转场高亮、撤销重做、Play/Stop、独立导出，以及 Skeleton 片段预览和动画图预览的实例隔离。
- 建议使用 `AnimationGraphCanvas`、`AnimationGraphApply`、`AnimationGraphParameters`、`AnimationGraphTransition`、`BoneAttachmentJoint` 作为稳定锚点。保留已有的 Skeleton 片段预览锚点。

---

