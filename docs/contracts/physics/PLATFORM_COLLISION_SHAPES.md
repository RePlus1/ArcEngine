# 2D 多形状碰撞与角色控制器偏移

## 数据与兼容

组件 ID 保持 `BoxCollider2D` 和 `CharacterController`。

| 组件 | shape | 生效几何字段 | 公共偏移 |
| --- | --- | --- | --- |
| BoxCollider2D | 0 Box（旧默认） | size：二维完整边长 | offset：局部 XY |
| BoxCollider2D | 1 Circle | radius | offset：局部 XY |
| BoxCollider2D | 2 Capsule | radius、halfHeight（中间直段的半长，局部 Y 轴） | offset：局部 XY |
| CharacterController | 0 Capsule（旧默认） | radius、halfHeight | offset：相对直立角色锚点 |
| CharacterController | 1 Box | size：三维完整边长，默认 `(0.6,1.8,0.6)` | offset：相对直立角色锚点 |

旧配置新增字段默认 `shape=0`、角色 `offset=(0,0,0)`、2D `radius=halfHeight=0.5`。角色原生组件契约升为 v3，读取 v1/v2/v3；缺失新几何字段使用默认值。场景格式 18 读取旧 1～17；BoxCollider2D 仅在非默认几何时新增可选 `collider2dGeometry` 行，旧场景无需该行。保存、Prefab、完整组件快照、反射命令及 Undo/Redo 均包含新增字段。

角色偏移每分量有限且在 `[-10000,10000]`，Box size 每分量在 `[0.01,10000]`。原角色 Capsule 的 radius / halfHeight 范围不变。BoxCollider2D 的 radius 为 `[0.005,5000]`、halfHeight 为 `[0,5000]`；其原 size、offset、材质和过滤校验保持。隐藏字段仍保存且必须有效，切换形状不会抹掉原数值。

## 物理与坐标

- Box2D 使用原生 Polygon / Circle / Capsule，没有圆的多边形近似。Capsule 的 halfHeight 为 0 时退化为 Circle。非零直段在缩放后至少 0.01m；超小或浮点塌缩的端点在预检时拒绝，避免触发原生断言。
- Circle/Capsule 要求 XY 等比例缩放、无剪切和倾斜，允许 XY 反射；Box 继续保留已有四边形仿射行为。曲面不静默变成椭圆或近似多边形。不支持的映射返回明确预检错误，运行中的原物理形状保持不变。
- 复合碰撞继续归属最近兼容祖先刚体，支持同一刚体混合 Box/Circle/Capsule，查询与事件保留 owner / collider UUID。独立子碰撞体的静态归属规则不变。
- `BoxCollider2D.offset` 随实体/父级 XY 缩放和旋转。Z 仍是视觉数据，二维查询返回 Z=0，线框使用实体的视觉 Z。
- 角色保持旧契约：根实体、单位缩放、独占物理归属、固定世界 Y-up；视觉 Transform 旋转不会旋转角色几何或 offset。`Transform.translation` 现在明确是角色锚点，`offset` 沿这个直立坐标系叠加。Native shape 通过 `RotatedTranslatedShape` 平移，支撑平面随中心偏移，Box 采用平底支撑。
- 角色仍只与 Jolt 的地形、平台和触发器交互；Box2D 是独立世界。2D 画面使用 CharacterVirtual 时，平台应采用 Jolt 碰撞体或通过已有转换命令转换。
- 角色平面约束仍锁定 **锚点** `Transform.translation`，planeOrigin / planeNormal / planeAxis 语义不变。offset 可含法线方向分量，碰撞形状中心会有对应深度偏移，不反向移动实体锚点。
- 角色保留 Jolt 原有 0.02m `CharacterPadding`。查询中的几何中心与预览中心均为 `anchor + offset + (0, Physics::characterPadding, 0)`。编辑态和运行态线框使用同一中心；平面辅助线仍位于锚点平面。不要将角色手柄乘以视觉 Transform 旋转。
- Box2D 与 Jolt 转换现在支持 Box、Circle↔Sphere、Y Capsule↔Capsule，保留半径、半高、XY offset、材质和过滤。Convex/Mesh、Z 偏移丢失、独立 Collider3D 旋转或不兼容缩放等情况继续拒绝。无刚体的碰撞体保持静态，JoltPlanar 仍要求显式刚体；转换本身可撤销。

## 线框颜色

`Physics::colliderDebugColor = (0.2,1,0.4,1)`（亮绿，约 `#33FF66`）统一普通 Box2D/Jolt 碰撞体与两种角色轮廓；`Physics::triggerDebugColor = (1,0.7,0,1)`（琥珀橙，约 `#FFB300`）用于触发器。编辑、预览和运行相同，不再用黄色角色轮廓表示空中状态。

角色辅助线仍有独立语义：灰色贴地探测距离、白色地面法线、紫色实际速度、青色约束平面基线。这些不是碰撞轮廓，不应用其端点拟合碰撞 AABB。落地/空中状态继续通过 `CharacterState.ground` 查询。

## 前端绑定

- `include/Arc/Editor/Collider2DProperties.h`：`collider2DPropertyApplies(c, property)`、`characterControllerPropertyApplies(c, property)`。按组件和 shape 隐藏无效字段，保留公共 offset / 材质 / 过滤等字段。
- `include/Arc/Physics/Collider2DGeometry.h`：`roundCollider2DGeometry(c, matrix, error)` 返回圆心、胶囊两端球心及缩放后半径，可用 `scene.worldTransform(entity)` 获取世界手柄几何；返回空时显示预检错误。此辅助函数无 Box2D/Qt/GPU 依赖。
- 属性编辑仍走 `SetReflectedPropertyCommand`。同次拖拽按现有事务/合并规则收为一个撤销步骤；必须保持 Edit 模式、实体/文档失效检查、稳定 `objectName` 和 I18n 文案。

---

