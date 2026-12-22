# 专项三：父子复合碰撞

范围经 2026-12-12 用户确认扩展为 Jolt 和 Box2D。父实体持有对应 RigidBody，子实体持有 Collider，允许中间存在多个纯 Transform 节点。每个子形状归属最近的兼容祖先刚体，不跨另一刚体、另一物理后端或 CharacterController。根节点原有单碰撞体/隐式静态体保持可用。父子挂载与无 Collider 刚体的界面归属查询见[编辑器显示说明](../editor/COMPOUND_COLLISION_UI_HANDOFF.md)。

## 使用与限制

刚体必须处于场景根节点；不能给子节点挂独立刚体来绕过归属，也不自动删除旧刚体组件。刚体可以完全没有 Collider：静态、运动学、动态类型均合法，没有碰撞形状时不参与碰撞、查询或碰撞事件，仍按刚体类型响应速度和重力。Jolt 使用原生 EmptyShape（占位质量 1、单位惯量），Box2D 创建无 Shape 的原生刚体并给无形状动态体设置单位质量/惯量；不偷偷创建默认盒子。后续添加或移除最后一个子 Collider，在固定步边界切换有形状/无形状状态。添加 Collider3D / BoxCollider2D 均不自动添加刚体，单独添加刚体也不自动添加 Collider。有兼容祖先刚体时子 Collider 归属该复合体，否则 Collider 自身在完整世界变换下作为独立静态碰撞；根节点和子节点行为一致，不在场景数据中创建隐含 RigidBody 组件。

Jolt：复合挂载支持空间刚体和平面约束刚体，父及路径上每个 Transform 的缩放必须为正数等比缩放。相对父刚体的平移、旋转、缩放组合进形状，刚体位置保持对象原点语义，质心由 Jolt 计算。支持盒、球、胶囊、凸包和静态三角网格；三角网格仅能归属静态刚体，不能借父节点成为动态凹形。一个复合体共享 trigger/category/mask/friction/restitution，不同设置明确拒绝；各凸形密度参与质量计算。平面约束统一设置在父刚体，子形状保留三维几何，无碰撞体的刚体也可开启，详见 [平面约束扩展与前端说明](PLANAR_COMPOUND_COLLISION.md)。

Box2D：路径为 XY 变换和 Z 轴旋转，Z 仍只用于显示。把矩形顶点和 offset 转换至父刚体坐标后构造凸四边形，支持非等比缩放、反射及层级组合产生的平面剪切；不支持退化、极短边或超出本地边界的四边形。每个子形状保留自己的密度、摩擦、弹性、传感器和过滤设置。不会与 Jolt 碰撞。

每刚体最多 256 个 Collider。非法缩放、跨后端路径、循环或缺失父节点均预检失败，不静默忽略。沿用现有 Scene/Prefab 格式及组件数据；旧 Player 不支持本轮复合、无 Collider 刚体和父级下独立静态碰撞语义，需要使用本轮配套 Player/ExportTool。已有场景中的显式刚体不会被自动删除。

## 同步、事件与脚本

运行时结构修改通过 `ScenePhysics::defer` 在下一固定步先构造并验证候选场景，验证两套世界后才应用。新增、删除、改父、局部变换和 Collider 更新会重建受影响物理体。写回只更新父刚体 Transform，子节点局部 Transform 保持不变；替换形状不会把父节点重定位到质心。

`resolveColliderAttachment(scene, collider, backend, error)` 是 Qt 无关的只读归属接口，返回 `ColliderAttachment { body, local, implicitStatic }`；local 不含父刚体缩放。implicitStatic=true 时 body 是 Collider 自身、local 为单位矩阵，原生静态体由完整世界变换创建。静态碰撞不写回 Scene Transform，父级移动在下次同步时更新物理位置。预检及原生物理 API 保持 owner thread 调用，Jolt 工作线程不访问 Scene 或 Lua。

`QueryHit.entity` 表示所属刚体实体；独立静态碰撞没有刚体组件，此字段为 Collider 自身。`collider` 为命中子节点。射线按子 Collider 返回，ignore 为刚体时忽略整个复合体，为子节点时只忽略该子形状。事件保留 `first/second` 物理所有者 ID，增加 `firstCollider/secondCollider`；接触生命周期按所有者与叶碰撞体组合区分，避免一个子形状离开导致其他接触提前退出。Jolt 多叶复合体关闭共面 manifold 合并以保留叶节点事件，可能增加接触求解成本，不宣称与单形状完全等价的性能。

Lua 查询增加 `collider` UUID；父刚体脚本的既有碰撞回调继续收到 other 刚体 UUID，source 增加 `self_collider`、`other_collider`，保留 backend/session。不把父刚体事件额外广播到子脚本，避免重复业务回调。

## 编辑器接口

`Arc/Physics/PhysicsAttachment.h` 的 `resolveColliderAttachment(const Scene::Scene&, Scene::Entity, Scene::PhysicsBackend, std::string&)`；展示所属刚体，可选跳转；沿用 `ScenePhysics::preflight` 和两后端 debugLines；查询和事件的叶节点字段如上。

---

