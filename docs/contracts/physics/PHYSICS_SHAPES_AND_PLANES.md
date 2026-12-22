# 阶段 5.8 步骤 2、3：形状、静态网格与平面物理

2026-12-14 扩展：BoxCollider2D 保持原组件 ID，新增原生 Circle/Capsule；CharacterController 新增中心 offset 与 Box。形状适用字段、精确缩放限制、统一亮绿/触发器琥珀线框、双后端转换及前端手柄接口见 [平台碰撞形状扩展](PLATFORM_COLLISION_SHAPES.md)。下文为原阶段记录。

2026-12-12 更新：下文的全体物理实体根节点限制是阶段 5.8 的历史范围。专项三新增 Jolt 与 Box2D 子 Collider 归属根刚体的复合碰撞；当前限制、查询和事件契约见 [父子复合碰撞](COMPOUND_COLLISION.md)。独立刚体仍须为根节点。

当前 5.8 已完成步骤 4、5；场景 v11 取消世界启用开关，后端默认可用、模拟按需创建，Inspector/转换/存档/导出契约见 [编辑、转换与导出](../../guides/editor/PHYSICS_EDITING_EXPORT.md)，最终结果见 工程验收。本文验收数字保留步骤 2、3 的历史含义。

本阶段继续使用已有 Jolt 5.6.0#1、Box2D 3.2.0 和 windows-vcpkg 构建，不安装或重编第三方。编辑与转换的当前实现见步骤 4 文档，角色控制器在 5.9；本阶段不添加关节或动态凹形碰撞。

## 组件与 C2

RigidBody3D 和 Collider3D 使用 C1 注册的 v2 契约，v1 数据按原 Box/default 值迁移。字段通过统一描述符、完整候选校验、快照和序列化入口读写；Scene 深复制、Play 快照、Prefab、通用添加/删除/字段命令、Undo/Redo 均保留数据。凸包 points 是新增的 Vector3Array 字段，不能绕过完整候选校验。运行对象只消费这些数据，不把原生 BodyID 存进组件。

| 组件 | 新增字段/约定 |
| --- | --- |
| RigidBody3D | angularVelocity、linearDamping、angularDamping、continuous、planar、planeDepth、fixedRotation；保留 bodyType、linearVelocity、gravityScale |
| Collider3D | shape、radius、halfHeight、points、meshAsset、friction、restitution、density、trigger、category、mask；保留 size |
| BoxCollider2D | category、mask；保留原二维类型、速度、阻尼、固定旋转和 bullet 行为 |

bodyType 为 0 静态、1 运动学、2 动态。shape 为 0 Box、1 Sphere、2 Capsule、3 Convex、4 Static Mesh。Box 的 size 是完整尺寸；Sphere 半径为 radius；Capsule 沿局部 Y 轴，中间段半高为 halfHeight，总高为 `2*(halfHeight+radius)`，halfHeight=0 使用球体。Convex 使用 4～256 个局部点；不是任意凹形，必须有非零体积及有限正质量。仅给出共面点会被预检拒绝，不能作为“零厚度二维凸包”提交给 Jolt。

场景格式升级到 v10，以保存 Box2D 过滤位；旧版本缺少过滤时迁移为 category=1、mask=65535。v9 升级前保留 `.pre-v10`；v8 及更早版本沿用已有备份规则。C2 的编辑和持久化入口已扩展，本阶段不把步骤 4 的完整后端转换流程或整个 C2 提前标记完成。

## 空间、形状和接触

继续使用引擎的米、秒、弧度、统一 Vec3/Quaternion 空间及模型导入坐标约定，不在物理运行时额外翻轴。所有物理实体保持根节点限制；正的均匀缩放可以应用到形状，非均匀、零、负缩放和物理父节点在预检中拒绝。纯视觉 Sprite/Mesh 子节点可以自由挂载，不会因此创建第二份物理写回来源。

三角网格仅允许静态刚体或无刚体的静态 Collider3D。动态和运动学物体用基础形状/凸包。CCD 通过 continuous 启用 Jolt LinearCast，用于高速动态物体。friction/restitution/density 使用原生形状和接触求解；trigger 对应原生传感器，不产生阻挡冲量，仍产生带来源的 enter/exit。

两个后端都使用 16 位 category/mask，接触须同时满足 `(A.category & B.mask)!=0` 和反向条件。mask=0 禁止接触，但查询仍可按 category 找到该对象。传感器、过滤或形状重建后的事件在固定步完成后统一归并，保留旧接触的 trigger 分类；同一实体对的多个三角形接触不会重复派发 enter。Jolt 首版继续关闭睡眠，后续性能阶段再调整睡眠策略。

## 显式碰撞资源与导入缓存

模型 `.meta` 的 settings 中设置 `"collision.static": true` 后重新导入，为每个 Mesh 生成独立 CollisionMesh 子资源 UUID。其身份使用现有 `model.id/collision/<name-or-index>` / `model.live/collision/…` 持久映射，命名/序号匹配和删除墓碑规则与 Mesh 相同。默认不启用，显示模型或射线选中模型不等于有物理碰撞。

Collider3D 的 shape=4、meshAsset 指向 **CollisionMesh UUID**，不能把 Model 或普通 Mesh UUID 当作碰撞资源。资源以独立版本 1 的 collisionResources 描述保存到已存在的模型导入缓存；引用该缓存中经过校验的顶点/索引，不再复制一份大体积几何。现有模型缓存 v2 的无碰撞产物仍可读；启用碰撞但缺少 collisionResources 的缓存会失效并重新转换该模型，不触发第三方构建。

碰撞几何位于导入后的 Mesh 局部空间，不隐式烘焙 Model 节点层级或父矩阵。Collider 根 Transform 应与所需几何对应；不支持的父层级/非均匀缩放必须先由项目明确处理。碰撞提供器按项目运行会话保存不可变快照，重导入不在后台替换正在求解的原生形状；Stop/Play 后重新读取新资源。重导入失败继续保留已发布的有效产物。

Scene/Prefab 导入记录 CollisionMesh 依赖，CollisionMesh 又归属其 Model。移动源模型、缓存重开或资源重导入保持映射 UUID；关闭生成后旧 UUID 成为未解析引用并给出诊断，不回退到其他形状。运行时预检会验证版本、索引、坐标、三角形与资源所有权；跨项目缺少所有者时拒绝。零面积三角形在构造静态网格时跳过，全部退化时拒绝。

Windows 导出沿用模型的传递资源收集，将带 collisionResources 的模型缓存打包进 RuntimeModels。独立包只读取包内 catalog 和几何，缺失或损坏时失败，不回退到源码缓存。当前仍分发两个后端的运行 DLL，按世界裁剪二进制留在步骤 4。

## Jolt 平面模式

当前已支持父刚体约束整个复合体，也支持没有 Collider 的刚体；入口、持久化及验证见 [平面约束扩展](PLANAR_COMPOUND_COLLISION.md)。

给 RigidBody3D 设置 planar=true，并让根 Transform 的 Z 等于 planeDepth。实体只能 XY 平移、绕世界 Z 旋转；fixedRotation=true 时连 Z 旋转也锁定。输入速度必须 Z=0、角速度必须 X/Y=0，旋转必须原本就在 Z 轴平面内，传送不能偷偷改变 planeDepth。

约束通过 Jolt EAllowedDOFs 的逆质量/逆惯量参与求解，阻止重力、接触冲量和碰撞修正产生离面运动；不会在步进后强行清零坐标。平面刚体仍是真正的有限厚度三维形状：Box 厚度为 size.z（再乘均匀缩放），Sphere/Capsule 厚度为两倍半径，Convex 必须有非零 Z 厚度及体积。不同深度是否碰撞由这些实体的三维形状决定。

同一 Jolt 世界中，平面对象可以与三维 Box、静态 Mesh、传感器及其他平面对象交互；没有跨 Box2D/Jolt 的接触、触发或冲量。视觉组件类型不会改变后端归属。原 Box2D 的根 XY 规则及“Z 只用于视觉”继续保留。

## 查询和 Lua

C++ ScenePhysics 提供显式世界的 raycast / overlapPoint，以及按实体归属的 raycastFor。结果包含实体 UUID、世界位置/法线、fraction、backend 和运行会话 UUID；按 fraction、UUID 稳定排序，同一实体保留最近命中。Box2D 查询拒绝非零 Z，Jolt 查询使用完整三维坐标；未知世界、停止状态、非法坐标或过滤位明确报错；尚未创建的空世界查询返回空结果。

射线的 delta 是完整线段位移，不是归一化方向；fraction 在 0～1。从实体内部开始时返回 fraction=0，法线取射线反方向；零长度射线返回空结果。点查询对原生凸形执行精确测试，**不返回三角网格**；开放地形不能用体积点查询判断“内部”，应使用三维射线。Jolt 射线遵守三角形绕序的正面规则。Box2D 首版按现有 Box 逐形状执行原生查询，没有宣称大型场景查询预算。

查询过滤支持 category mask、include_sensors、ignore UUID；它与对象用于接触的 mask 分开。修改器更新组件数据，下一固定步输入同步才提交到原生世界；查询看到最近完成同步的物理世界，不隐式推进模拟。

| Lua 入口 | 路由与返回值 |
| --- | --- |
| Physics.set_velocity(x,y) / get_velocity() | 原 Box2D 专用行为和两个标量返回值不变；不会在 Jolt 实体上静默改路由 |
| Box2D | 专用 get/set_velocity、raycast_xy、overlap_point_xy；不提供跨世界查询 |
| Physics.raycast_world(world, origin, delta, filter?) | world 必须明确为 `Box2D` 或 `Jolt`，向量使用 Vec3 |
| Physics.overlap_point_world(world, point, filter?) | 同上 |
| Physics2D | 只接受 Box2D 或显式 planar 的 Jolt 实体，按归属路由，get_velocity 返回两个标量 |
| Physics3D | 只接受 Jolt 实体，get/set_velocity 使用 Vec3，raycast / overlap_point 使用三维坐标 |

Physics2D 和 Physics3D 提供 get/set_body_type、get/set_gravity_scale、is/set_sensor、get/set_filter；Physics2D 还有 raycast_xy / overlap_point_xy，自动使用自身 planeDepth。capabilities 明确声明原生网格、查询及不支持的 joints/character_controller；Physics2D.require_capability 对不支持请求报错。3D Entity 组件代理提供速度读取/修改、is_planar，以及碰撞形状/trigger 读取和 trigger 修改；继续使用现有实例代次检查防止旧代理访问新会话。

```lua
assert(Physics2D.set_velocity(3, 0))
local vx, vy = Physics2D.get_velocity()
local hits = Physics2D.raycast_xy(-2, 3, 0, -6, {include_sensors=false})
for _, hit in ipairs(hits) do
    print(hit.backend, hit.entity, hit.position.y, hit.session)
end
-- 显式查询 Jolt 的三维地形，不会把结果当作跨世界物理接触。
local terrain = Physics.raycast_world("Jolt", Vec3(0,5,2), Vec3(0,-10,0))
```

## 调试与验证

Inspector 顶部 Scene Physics 编辑两后端的重力；按用户要求不再显示世界启用开关。组件直接决定后端，未使用世界不创建模拟资源。完整 Inspector 与显式后端转换现已在步骤 4 完成，详见上方当前契约。

View → Physics Collider Outlines 显示当前显式碰撞几何。编辑 Scene 视口使用独立预览适配器，不创建求解世界/工作线程；Game 视口在 Play/Pause 中显示最近写回的形状。Jolt 轮廓来自实际 cooked Shape 的三角形，覆盖球、胶囊、凸包和网格；Box2D 显示实际 Box 的位置、旋转、缩放及 offset。蓝色为 Box2D、绿色为 Jolt、橙色为传感器。单次 Jolt 调试最多 65536 条线，调试默认关闭，View → Physics Outline Worlds 提供按后端的绘制过滤。

新增测试覆盖各形状落地、运动学/静态行为、传感器 enter/exit、双向过滤、900m/s CCD、静态网格、3600 固定步的平面深度与旋转稳定、同世界三维墙体交互、双世界查询隔离、内部射线、无效凸包/索引、C2 字段/命令/快照/Prefab、模型碰撞缓存/依赖/移动/项目隔离，以及 Lua 专用/共有接口的明确路由。

---

