# Collider3D 几何字段适用范围

目标：避免凸包和静态网格仍显示可编辑“尺寸”，使用户误以为该字段能改变碰撞几何。尺寸是原生盒碰撞的完整局部边长；凸包由顶点定义，静态网格由碰撞资源定义。本轮不将 size 偷偷应用为新的缩放系数，不改碰撞资源或已修好的模型生成比例映射。

## 字段规则

| shape | 类型 | 显示的几何字段（稳定属性 ID） |
|---|---|---|
| 0 | Box | `size` |
| 1 | Sphere | `radius` |
| 2 | Capsule (Y) | `radius`、`halfHeight` |
| 3 | Convex | `points` |
| 4 | Static Mesh | `mesh` |

`shape`、密度、摩擦、弹性、传感器与过滤字段沿用现有规则。`mesh` 是注册表和 Inspector 的属性 ID，C++ 成员名是 meshAsset，两者不要混用。模型生成的偏心包围盒按八点凸包保存，因此也显示 points，不显示盒 size。

使用 `include/Arc/Editor/Collider3DProperties.h` 的 Qt 无关只读接口：

```cpp
bool collider3DPropertyApplies(const Scene::Collider3DComponent&, std::string_view propertyId) noexcept;
std::string_view collider3DGeometryHint(const Scene::Collider3DComponent&) noexcept;
```

前端的 Collider3D 属性循环在创建编辑器前调用适用性函数，不适用字段隐藏。多选仅显示对全部选中 Collider 都适用的几何字段，例如 Box/Sphere 混选不显示 size 或 radius，Sphere/Capsule 混选可显示 radius。类型切换、撤销/重做和选择变化后重新计算；复用现有 Mixed 状态，不用主选中实体的形状覆盖整组。

手动切换到 Convex / Static Mesh 时，如果还没有目标顶点或资源，不能先提交无效 shape 再让控件消失。需保留目标几何的配置途径：复用已有“从模型生成”入口，或先在 UI 暂存目标 points/mesh，确认后用现有事务先提交几何、再提交 shape；取消不写场景。不自动伪造凸包、不清空隐藏数据，不通过放宽组件校验允许空凸包/无资源网格。底层允许准备非当前形状的数据，正是为了这个流程。

在形状区显示几何来源说明，使用 `I18n::translate(collider3DGeometryHint(c).data())`。凸包可编辑顶点或重新生成；网格可替换碰撞资源或重新生成。重新生成时调整碰撞映射可以仅改变碰撞几何。实体 Transform 的统一缩放会同时影响渲染和物理，不应描述为仅缩放碰撞。若需要显示包围盒统计，请明确标为只读统计，不新增无效的可编辑尺寸字段。

多选形状不同的时候，不使用主选中实体的来源说明代表整组；显示本地化的混合形状说明，或按类型列出来源。

## 数据与运行时

隐藏字段不是删除字段。所有已有数据继续持久化，切回旧形状时恢复原值，Undo/Redo、Prefab 与程序化预先准备顶点/资源继续有效。因此适用性接口是呈现规则，不是对底层字段写入的统一禁令，也不修改场景格式。

Jolt 预检现在仅在 shape=0 时计算和检查缩放后的 size 边长。球/胶囊、凸包和网格检查各自真正使用的几何数据，不再因闲置盒尺寸乘以缩放而误报。持久化字段自身仍须满足既有安全校验，隐藏字段中的 NaN 等非法数据不会被接受。

## 编辑器接口

`collider3DPropertyApplies(...)`、`collider3DGeometryHint(...)`；属性 ID 按上表，读取原 Collider 数据，不加载模型文件。

---

