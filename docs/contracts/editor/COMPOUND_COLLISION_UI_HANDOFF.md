# 复合碰撞的编辑器显示与归属查询

刚体与碰撞体可以独立存在。显示选中碰撞体的归属时，需要区分命中的子形状和对应刚体。物理行为见[父子复合碰撞](../physics/COMPOUND_COLLISION.md)，平面限制见[平面约束](../physics/PLANAR_COMPOUND_COLLISION.md)。

## 可用接口与显示信息

头文件 `Arc/Physics/PhysicsAttachment.h`：

```cpp
std::optional<ColliderAttachment> resolveColliderAttachment(
    const Scene::Scene& scene, Scene::Entity collider,
    Scene::PhysicsBackend backend, std::string& error);
// ColliderAttachment { Scene::Entity body; glm::mat4 local; bool implicitStatic; }
```

对当前 Collider 查询归属；implicitStatic=true 时 body 是 Collider 自身，表示独立静态碰撞，不能误称为已挂载刚体。统计复合子形状时扫描 Collider 并按返回的刚体 body 聚合。此函数只读，不写场景，不加载模型。完整可运行性由 `ScenePhysics::preflight` 校验，不以归属查询成功替代缩放/形状/材料组合检查。Jolt 同体材料及过滤须一致，Box2D 各子形状可独立配置；Jolt 三角网格只归属静态体；每体最多 256 个 Collider。现有 InspectorPhysics 的 body==e 静态提示分支可直接处理本次扩展。

沿用两后端 `debugLines()` 和 `PhysicsColliderOutlinesAction`，Jolt 按叶形状输出世界线段，Box2D 包含父子世界变换。现有场景变化、Undo/Redo、live transform 的缓存失效仍需保留。

查询 `QueryHit.entity` 为刚体，`collider` 为子节点；事件 `first/second` 为刚体，`firstCollider/secondCollider` 为实际叶节点。Lua 查询 `collider`，回调 source 的 `self_collider/other_collider` 均为 UUID 字符串。完全没有 Collider 的刚体不产生这些命中/事件。

---

