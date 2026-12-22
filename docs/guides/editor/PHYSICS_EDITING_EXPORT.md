# 阶段 5.8：编辑、转换、存档与导出

2026-11-27。步骤 4、5 的当前契约；步骤 1～3 的历史记录仍保留。按用户后续要求，**不再提供世界开启/关闭开关，Box2D 和 Jolt 默认都可用**。

## 按组件选择后端

`RigidBody2D / BoxCollider2D` 属于 Box2D，`RigidBody3D / Collider3D` 属于 Jolt。同一实体不能混用两套组件。视觉 Sprite/Mesh 不决定物理后端，也不会自动获得碰撞。

没有引用某后端组件时，不创建它的原生模拟世界、Jolt 临时分配器或工作线程。运行中首次生成另一个后端的新实体时，在固定步边界按需创建；已有实体不能在运行中更换后端。已经创建的世界在 Stop/切关/关闭时释放，不在最后一个实体删除时反复销毁重建。

场景格式升级为 v11，只保存两个世界的重力设置。v9/v10 的旧开关位会校验并读取，然后丢弃，避免旧的关闭标志阻止新组件运行；旧二维实体仍属于 Box2D。旧场景首次保存保留相邻备份，不清理已有备份。

## Inspector

顶部 Scene Physics 编辑 Box2D XY 重力与 Jolt XYZ 重力，支持撤销；Play/Pause 中只读。Transform 始终显示统一 XYZ TRS。

刚体类型和碰撞形状使用下拉框；3D 组件可编辑速度、角速度、阻尼、重力倍率、CCD、平面约束、深度、固定旋转、材质系数、密度、传感器和类别/掩码。凸包点按每行 `X Y Z` 输入，Apply Points 提交完整点数组；支持 4～256 点，点数、有限性及候选组件统一校验。先填合法点再选择 Convex。Static Mesh 需先选显式 CollisionMesh，再选形状；仅允许静态刚体或无刚体的静态碰撞体。

平面复选框使用转换命令，启用时将深度设为当前 Transform Z；平面深度编辑同时修改 Transform Z，作为一个可撤销事务。非法参数不能部分应用。物理根节点、均匀正缩放和有效体积的约束见 [形状与平面模式](../../contracts/physics/PHYSICS_SHAPES_AND_PLANES.md)。

View → Physics Collider Outlines 开启轮廓；Physics Outline Worlds 的 Box2D/Jolt 选项只过滤绘制，不改变模拟。蓝色为 Box2D，绿色为 Jolt，橙色为传感器；调试线带后端标签，传感器也能正确过滤。

## 显式转换

选中有碰撞组件的实体，在 Entity Physics Backend 中选择 Box2D、Jolt Planar 或 Jolt 3D。先显示预检结果与转换说明，只有支持时才能 Apply Conversion。停止运行后才允许提交；失败保持原文档，成功支持 Undo/Redo。底层同一命令支持多实体原子转换。

- Box2D Box → Jolt：保留 UUID、Transform、刚体类型、XY 速度、重力倍率、阻尼、固定旋转、CCD/传感器/过滤和材质系数；新增本地厚度 1。平面模式使用当前 Z 深度。
- Jolt Box → Box2D：保留可表示的公共字段；Z 成为视觉深度，移除厚度和平面约束。显式 Z 速度、角速度、角阻尼、非 XY 旋转不支持。
- Jolt 3D ↔ Planar：保留三维几何；进入平面前校验速度、旋转及当前深度，不偷偷清零运动。
- 非零 Box2D offset、非 Box 的 Jolt → Box2D、父节点物理实体，以及目标后端不能表示的尺寸/缩放/阻尼会明确拒绝，不使用近似形状或静默截断。

转换不重写 Lua。旧 `Physics.get/set_velocity` 仍只服务 Box2D；跨两后端二维逻辑使用 `Physics2D`，完整三维逻辑使用 `Physics3D`。求解器结果不保证一致。

## 存档兼容

运行时 Save.write 写 v2 存档，包含版本 1 的 physicsContract：世界使用集合、重力，以及实体 UUID → Box2D/JoltPlanar/Jolt3D 归属。仅保存引擎数据，不包含原生句柄、任务或接触缓存。

Save.load 在返回标量数据前验证契约；世界/重力不匹配或同 UUID 实体的后端/平面模式改变会拒绝，原输出不变。允许在兼容场景间共享进度：新增/移除实体不要求完整 UUID 集合相等，但共有实体的归属必须一致。后端不兼容需要显式迁移，不能把旧位置静默用于另一求解器。

旧 v1 标量存档仅在纯 Box2D/无物理场景按旧接口读取；Jolt 场景不猜测缺失的后端归属。v2 存档通过 ProjectSaveStore 的原生读取入口也必须提供兼容上下文。64 KiB、项目路径/UUID 隔离及原子写入约束保留。刚体姿态仍由游戏使用现有标量值保存，本阶段没有引入原生世界序列化。

## 导出

导出预检每个 Scene/Prefab 的后端、根节点、形状和显式碰撞资源，不启动模拟作业。清单声明 `physicsContractVersion=1`、实际资产使用的 `physicsWorlds`，以及默认可用的 `physicsBackendsAvailable=[Box2D,Jolt]`。

Lua 可以动态加载场景/Prefab，因此依赖范围是全部已识别资产的并集。运行库继续按现有 Player 的真实 PE 依赖闭包收集：当前 Player 同时链接两套后端，默认均可用，所以单世界包也保留二者必需 DLL；这与按需创建模拟资源不同，不能直接删掉 DLL 假装裁剪成功。混合包包含两套运行支持。显式 CollisionMesh 通过版本化 RuntimeModels 缓存打包，不依赖开发缓存；模型默认不生成碰撞。

导出排除 Qt/编辑器 DLL，保持中文空格路径、无关工作目录、系统 PATH、许可证和完整文件哈希验证。本阶段没有重新配置构建、安装依赖或重编第三方。

工程验收及测量结果见 5.8 验收。CharacterController、关节、动态凹网格及高度场仍在后续范围。
