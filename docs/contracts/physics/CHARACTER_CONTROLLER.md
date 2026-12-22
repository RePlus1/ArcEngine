# 5.9 步骤 1～5：Jolt 角色控制器

实施日期：2026-11-27。使用已安装的 Jolt 5.6.0（port 1），没有新增或重编第三方依赖。原生接口按安装目录内 `CharacterVirtual.h`、`CharacterBase.h` 核对；[Jolt 官方接口说明](https://jrouwe.github.io/JoltPhysics/class_character_virtual.html) 作为设计参考。

## 组件与输入契约

`CharacterControllerComponent` 是纯配置组件，运行时封装 `CharacterVirtual`，只属于本场景 Jolt 世界。不能与任何刚体或碰撞组件共存；不能同时由 Box2D、刚体和控制器驱动。要求根节点、单位缩放、有限 Transform。2026-12-14 扩展为 `shape=0` Capsule（旧默认）与 `shape=1` Box，并新增 `offset` 和 Box 的完整 `size`。Transform 的位置是控制器锚点，碰撞中心叠加 offset；偏移为 0 时保留旧语义。Capsule 总高为 `2 * (halfHeight + radius)`，上方向固定世界 +Y，形状和偏移不随视觉 Transform 旋转。视口中心、原生皮肤余量、反射、迁移和手柄约定见 [平台碰撞形状扩展](PLATFORM_COLLISION_SHAPES.md)。

位置、距离使用米，速度米/秒，加速度及重力米/秒²，坡度使用度。控制器仅支持 `(0, -g, 0)` 世界重力和非负重力倍率；任意重力不在本阶段范围。配置包括半径、半高、速度、加速度、空中控制比例、跳跃速度、重力倍率、坡度上限、台阶高度、贴地距离、最大推力和双向碰撞过滤。每世界最多 128 个虚拟角色，普通刚体上限仍为 10000。

默认半径 0.3、半高 0.6、速度 4、加速度 30、空中控制 0.25、跳跃速度 5、重力倍率 1、坡度 45°、台阶 0.3、贴地 0.25、最大推力 100N。

原生调用 `ScenePhysics::moveCharacter(entity, intent, jump, error)`：输入为空间 Vec3 无量纲意图，分量范围 [-1,1]。行走模式移除世界 Y 分量，平面模式还移除平面法线分量，再对剩余方向归一化。垂直移动由重力和跳跃控制，不提供飞行。移动意图保持到下一次提交，停止需显式提交零。跳跃为一次请求，下一个固定步消费；仅可行走地面允许跳跃，空中请求不缓冲。`jumpCharacter` 单独请求跳跃并保留移动方向，脚本应提交按键边沿。步骤 4 已提供 Lua Character API 和 Inspector。

`characterState` 返回已完成固定步的实际位移/步长速度、地面法线/速度/实体、Grounded/Steep/Unsupported/InAir、spatial/planar 模式和单步 jumped/landed 脉冲。尚未到达第一个固定边界的新角色返回零速度、InAir 和配置模式，意图/跳跃可以提前提交并在生成后消费；停止或删除后读取失败。顶头时清除向上积分速度，避免继续向天花板施压。

## 固定步进与生命周期

顺序固定为：脚本 fixedUpdate 提交输入 → 延迟场景修改与两个世界共同预检 → 同步刚体/角色创建、销毁和外部 Transform → 必要时刷新支撑接触、读取平台速度 → 消费角色输入、加速度/重力/跳跃 → CharacterVirtual ExtendedUpdate → Jolt 刚体步进 → 两世界 Transform 写回 → 角色状态/动作回调 → 主线程分发接触回调。Jolt 工作线程不访问 Scene/Lua。角色推力在同一步刚体更新前提交。

暂停复用现有 Runtime/Editor 门控，不消费角色输入和跳跃；单步执行一次完整固定步。原生物理步长限定 `(0,0.1]` 秒，非法步长不推进角色。渲染 update 不推进控制器。延迟编辑、懒创建、场景重绑定、Stop、删除与项目隔离复用 5.8 生命周期，不持久化 Jolt 指针、运行速度或接触缓存。

运行时外部修改角色 Transform.translation 视为传送，清空实际速度、水平惯性及旧地面状态；保持当前移动意图，下一步重新建立接触并执行 Jolt 穿透恢复。这里只保证可恢复的浅穿透；完全封闭空间或深埋生成不承诺一定脱困。传送平台按位置跳变处理，不把位置差换算成速度或把角色瞬移到平台新位置。正常步进由 CharacterVirtual 更新支撑，平台移走后角色下落；只在生成/传送时显式 RefreshContacts，并在此次刷新中排除传感器，防止传感器接触被提前标记为已处理后参与阻挡。

Scene 写出 v12，继续读取 v1～v11；旧场景不增加控制器。原生组件契约版本 2，继续读取版本 1 并按 spatial 默认迁移。注册表校验、捕获/恢复、Scene 深复制、Prefab 捕获/实例化和实体删除撤销均保留配置。Prefab 外层格式仍为 v5，嵌入 Scene 为 v12。保存旧 Scene 按现有机制留 `.pre-v12` 等迁移备份。

## 地形、平台与接触策略

行走/停止通过加速度接近目标速度，空中乘 airControl；0 表示保留起跳水平速度。胶囊扫掠负责墙面滑动、陡坡阻挡、顶头与落地；ExtendedUpdate 负责台阶和贴地，跳跃向上时不吸回地面。不在扫掠前取消指向墙面的全部速度，否则台阶前沿会失去前进意图。台阶边界受胶囊半径、接触容差、接近方向和步长影响，配置值不是对任意几何的绝对通行保证。

移动平台使用 Jolt 支撑点速度，每步只叠加一次，不把上一步平台水平速度积入角色自主水平速度。普通动态物体可被角色以 maxPushForce 推动，0 禁止角色施加推力。角色之间使用 CharacterVsCharacterCollisionSimple、UUID 顺序更新、双向 category/mask 检查，互相阻挡并关闭被另一角色速度推挤的行为；不是群体动力学求解器。

触发器不阻挡，按有效接触与传感器重叠合并为所属 Jolt 世界的 begin/end 事件；与刚体接触共用会话标记、主线程分发和实体级去重。预测距离之外的接触不产生事件。Box2D 平台和触发器不参与控制器碰撞或事件。

本版不创建 inner body 代理。引擎 `ScenePhysics::raycast` / `overlapPoint` 显式查询虚拟角色的 TransformedShape，保留 mask/ignore/session/排序规则。直接调用 Jolt NarrowPhaseQuery 无法查询这些角色。普通刚体不会自动把虚拟角色当作求解器刚体；高速物体被动撞击、防穿越代理及完整动态双向交互不在当前保证中，如样板需要可另配代理，不能直接给同实体添加 Collider3D。

## 步骤 3：固定平面约束

`mode=0` 为三维行走，`mode=1` 为 2.5D。平面由 planeOrigin、planeNormal、planeAxis 描述，上轴固定世界 +Y。第一版接受法线 ±Z（XY）或 ±X（YZ），水平轴严格等于 `cross(+Y, normal)`。原点是世界坐标，初始位置必须已处于平面；不支持任意旋转基或水平 XZ 平面。

`moveCharacterPlanar(entity, vec2(x,y), jump, error)` 将 XY 输入映射为 `planeAxis*x + worldY*y`，然后使用行走输入投影规则。Y 在重力行走中被移除，向上操作应请求 jump，不会把纵轴当作飞行速度。`Character.move(Vec3)` 在两种模式均可用，平面模式会投影世界方向。

约束独立于刚体 Plane2D：输入、自主速度、平台线速度/角速度和接触响应均受平面约束，Y 重力天然处于平面。OnContactSolve/OnCharacterContactSolve 保留原生求解结果的法线分离速度（含浅穿透恢复），用投影到平面的接触法线重新求解，在平面内满足碰撞约束。台阶/贴地上下扫掠沿 Y，前进扫掠来自已约束意图。没有在 Transform 写回时强制清零某坐标；每步验证原生位置深度误差不超过 0.0001m，超出时报告求解失败。接触法线完全垂直平面时不存在平面内的分离方向，不保证从完全夹住或深埋的无解位置恢复。

XY/YZ 测试分别持续 3600 步撞击斜墙，要求位置和状态速度深度误差小于 0.00001；另覆盖浅穿透、平台带深度速度、平面外传送拒绝和视觉子节点随父旋转。保持完整三维世界 Transform、正交/透视相机和 Sprite/模型挂载规则，不会把普通 Sprite 自动改为 Billboard。平面角色存档兼容契约记录原点/法线/轴，防止不同平面配置复用同一存档。

## 步骤 4：脚本、Inspector 与动作状态

每实体环境提供 `Character` 表，只控制所属实体的角色，不修改刚体速度：

| API | 含义 |
| --- | --- |
| `Character.move(Vec3(x,y,z))` | 提交世界方向意图，停止提交 Vec3(0,0,0) |
| `Character.move_planar(x,y)` | 仅平面角色使用的二维输入映射 |
| `Character.jump()` | 请求一次跳跃，保留已有移动方向 |
| `Character.teleport(Vec3(x,y,z))` | 校验后提交传送，下一固定步消费 |
| `Character.state()` | 读取上一已完成步的状态值副本 |

状态包含 grounded、ground_state（0 可行走地面，1 陡坡，2 未支撑，3 空中）、velocity、ground_normal、ground_velocity、ground_entity、mode（spatial/planar）、jumped、landed、backend 和 session。

每固定步写回后调用可选 `on_character_state(self,state)`；有跳跃/落地脉冲时额外调用 `on_character_jump` / `on_character_land`。随后分发已有 `on_collision_enter/exit`、`on_trigger_enter/exit`，保留 Jolt backend/session。回调可提交下一步角色输入，实体销毁沿用回调批次后的延迟提交。暂停不分发动作状态回调，单步分发一次。切关、关闭、重载和同 UUID 项目保持各自的 ScenePhysics、脚本环境和世界会话，不使用全局角色输入缓存。

```lua
return {
  fixed_update = function(self, dt)
    Character.move_planar(1, 0) -- 用项目输入轴替换常量；松开后提交 0,0
  end,
  on_character_land = function(self, state)
    assert(state.grounded)
    -- 可据此切换静态 Sprite/模型表现。
  end
}
```

Inspector 可添加/移除角色组件，修改胶囊、运动/地形参数、推力及过滤，均走统一反射命令和 Undo/Redo。添加角色与刚体/碰撞组件互斥。切换平面模式以当前位置作为原点；切换法线自动更新水平轴，调整原点/法线时将实体移动到新平面，配置和 Transform 在同一事务中撤销。水平轴显示为派生只读值，不提供任意平面的伪可用选项。

场景重力位于 Inspector 底部的 Scene settings，Gravity settings 默认折叠；它是场景共享设置，不是实体组件。按用户要求，通过 Inspector 添加 Collider3D 时，若没有 RigidBody3D，会在同一次命令中补上静态刚体；已有刚体及其参数保持不变。删除碰撞体保留刚体，可单独删除；撤销最初的添加操作则一次撤销碰撞体和此次自动生成的刚体，重新添加碰撞体不重复创建已有刚体。缺少碰撞体的刚体在 Inspector 提示需要补回匹配碰撞体或移除刚体后再 Play。已有的仅碰撞体数据仍可作为静态碰撞体，加载和后端转换不会擅自补建组件；BoxCollider2D 的添加行为不受本次变更影响。

物理调试显示胶囊轮廓、贴地探针、实际速度、地面法线及平面内轴；编辑态可预览胶囊，运行/暂停态显示运行时状态。可视化沿用现有 Physics Debug 开关，不改变模型/Sprite 渲染或 Billboard 配置。Flipbook、骨骼动画及 Root Motion 尚未实现。

`Run-Step34Regression.ps1` 和 `Run-Step34Native.ps1` 保留前四步的基础回归入口；该阶段夹具只验证两种移动模式、挂载、动作状态及正交/透视显示。最终可通关源样板为 `examples/CharacterSample`，完整阶段由 `Run-Step5Native.ps1` 和 `Run-Step5Regression.ps1` 验证，包含 Windows 独立导出、旧 Box2D 回归、角色 CPU 基线和真实关卡帧率矩阵。

---

