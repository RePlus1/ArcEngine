# Jolt 平面约束：复合碰撞与无碰撞体刚体

## 当前契约

根实体的 `RigidBody3D.planar` 可以用于单碰撞体、多个子碰撞体构成的复合体，以及完全没有碰撞体的刚体。约束统一作用于父刚体：允许 X/Y 位移和 Z 轴旋转，固定对象原点的 Z 为 `planeDepth`；`fixedRotation=true` 时旋转全部锁定。

子碰撞体的局部平移、旋转、正数等比缩放及几何保持原样。子形状允许有 Z 偏移或绕 X/Y 旋转，形状仍是三维几何，整个刚体的运动受平面限制。没有碰撞体时使用既有 EmptyShape，不产生碰撞、查询或调试线；后续增删最后一个子碰撞体仍保持该刚体的约束。

根刚体仍要求有效的根 Transform、正数等比缩放、仅绕 Z 旋转；启用前 Z 方向速度和 X/Y 角速度须为 0，失败不静默清零。静态三角网格仅能归属静态刚体；既有 Jolt 复合体的传感器、过滤和材料一致性限制保留。独立子刚体、关节、任意朝向运动平面不在本轮范围。Box2D 原本就在 XY 平面运动。

## 服务与同步

沿用 `Arc/Editor/SceneCommands.h`：

```cpp
previewPhysicsConversion(services, {root}, PhysicsBodyMode::JoltPlanar);
services.executeCommand(std::make_unique<ConvertPhysicsCommand>(
    std::vector{root}, PhysicsBodyMode::JoltPlanar));
// 关闭：PhysicsBodyMode::Jolt3D
```

Jolt 内部的平面开关根据 RigidBody3D 判断，不再要求根实体自身具有 Collider3D。开启时取根 Transform 当前 Z 作为 planeDepth；操作不添加或转换任何碰撞体，支持批量原子预检和单次 Undo/Redo。纯静态 Collider 没有刚体组件，仍不能设置刚体运动约束。

修改平面深度须在同一事务内同步修改根 Transform.translation.z 和 RigidBody3D.planeDepth；子节点局部 Transform 不变。现有 Inspector 已有这个事务入口。本轮不扩大跨后端转换的范围：没有本体 Collider 的对象跨 Box2D/Jolt 转换仍明确拒绝，平面开关可独立使用。

运行时复用原有原生 DOF 约束，删除了子复合体的人工拒绝。安全固定步重建形状时保留约束设置；关闭约束后恢复三维自由度。持久化沿用既有 Scene/Prefab/存档物理契约，无新依赖或格式版本。

## 前端接入

平面约束通过 `RigidBody3D_planar` 设置，深度字段为 `RigidBody3D_planeDepth`。

平面约束属于刚体自身。跨物理后端转换是另一项独立操作。

本地化诊断使用以下原文作为翻译键。

- `Each selected entity needs exactly one physics backend.`
- `Cross-backend conversion requires a collider on the selected entity.`

## 编辑器接口

`previewPhysicsConversion(...)`、`ConvertPhysicsCommand(..., JoltPlanar/Jolt3D)`；深度使用现有 Transform.translation3D 与 RigidBody3D.planeDepth 事务。

---

