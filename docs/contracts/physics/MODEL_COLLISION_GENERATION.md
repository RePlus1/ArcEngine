# 从模型生成碰撞（1.0 后专项 2）

## 范围与验收边界

使用 ArcAssets、ArcPhysics 和 ArcEditorServices 完成形状生成、预览、命令提交与物理预检，复用 Jolt 与 glTF/GLB 管线。

首轮固定三种形状，来源可选目标 MeshRenderer 的网格、其单个子网格，或同项目另一份低面数模型的指定网格。不合并多个模型节点，不进行网格简化或多凸包分解，不自动创建刚体、转换后端、改父或移动实体。父子复合归属仍属于专项 3。

- 包围盒：对实际被索引顶点计算 Collider 局部 AABB。薄片按明确的 `minimumBoxThickness` 加厚，默认 0.02m，允许范围 0.01..10000m。使用八点凸盒保存偏心中心，Collider3D 的底层 shape 为 Convex（3），不会将实体移到包围盒中心。它是精确的轴对齐盒，不是对任意模型的精确贴面碰撞。
- 单凸包：复用 Jolt ConvexHullBuilder，输入上限 65536 个顶点，距离容差 1e-5m；不使用顶点预算简化，最终凸包超过 256 点或共面/退化/无有效体积时明确拒绝。
- 静态三角网格：最多 2000000 顶点、6000000 索引；索引按所选 primitive 范围重排压紧。拒绝越界/非有限输入，剔除零面积三角形并报告数量，全部退化时失败；镜像映射翻转三角形绕序。仅允许静态刚体或无刚体的静态 Collider，动态/运动学刚体明确拒绝。

`sourceToCollider` 是显式、有限、可逆的仿射映射，默认单位矩阵，烘焙到顶点中。当前 MeshRenderer 本地网格通常用单位映射；独立低面模型或来自其他节点的几何需要调用者明确提供对齐映射。预览几何均为目标 Collider 的局部空间，绘制时再乘目标实体的世界变换。

保留现有 Collider 的摩擦、恢复系数、密度、触发器与过滤值。目标仍遵守现有 Jolt 限制：实体为根节点、正的均匀缩放，不能与 CharacterController 或另一个物理后端冲突。生成不绕过全场景 `ScenePhysics::preflight`，非法目标不改场景。

## 接口与线程契约

头文件：`include/Arc/Editor/ModelCollision.h`。

```cpp
// 在项目/场景的 owner thread 获取完整值快照。
auto context = captureModelCollisionContext(services, project, assets);

// 在应用/项目持有的有界任务执行器中使用快照做预览。
ModelCollisionRequest request;
request.entity = target;
request.shape = ModelCollisionShape::StaticMesh;
request.submesh = -1; // 全网格；非负值选择单个 primitive。
auto preview = previewModelCollision(context, request);

// 回 owner thread，只有用户确认后执行一次命令。
auto status = std::make_shared<ModelCollisionCommandStatus>();
bool applied = services.executeCommand(std::make_unique<GenerateModelCollisionCommand>(
    project, assets, preview, status));
```

`request.model` 和 `request.mesh` 均为空时使用目标 MeshRenderer。独立来源指定 `model` 的 UUID；若它只有一个 mesh，可省略 mesh，否则必须明确选择。`submesh` 是当前模型的 primitive 索引，重新预览后再确认，不把旧序号当作跨版本稳定身份。

`ModelCollisionPreview` 提供稳定错误分类、详细诊断、生成后的 Collider、只读几何、输入顶点/三角数、剔除数、生成/物理预检耗时，以及静态源资源的计划路径与字节数（不含小型 `.meta` 旁车）。`plan` 是不可变实施计划，命令不信任界面改写的展示字段。

错误分类为 `InvalidContext`、`InvalidSource`、`InvalidGeometry`、`UnsupportedPhysics`、`Stale`、`IoError`。后台预览不访问 EditorServices、共享注册表、QObject 或 GPU。快照必须在 owner thread 捕获，结果先投递到生命周期有保证的主线程执行器，再校验窗口和 session；关闭弹窗撤销请求并忽略过期结果，禁止逐弹窗 detach 线程。

确认命令在 owner thread 执行，含源哈希复验、候选场景 Jolt 预检和原子发布。UI 应显示忙碌状态；不承诺最大输入规模下的主线程提交耗时。实际固定样板的预览/提交/运行开销由下述计量记录提供，不将小样板结果外推到所有模型。

## 原子修改、撤销与持久化

Collider3D 的 size 仅适用于原生盒碰撞。模型生成的八点包围盒/凸包使用 points，静态网格使用独立碰撞资源；Inspector 不应继续为这两类提供可编辑的 size。动态字段适用性接口、闲置尺寸预检修正及显示规则见 [碰撞几何字段说明](../../reference/components/COLLIDER3D_PROPERTY_APPLICABILITY.md)。此项不改变已经修好的模型比例映射。

预览只读，不写资源、元数据、缓存或场景。首次应用校验项目 session、文档身份/代次、完整场景快照、源模型注册及 `.meta` 哈希、源文件/缓冲/纹理哈希。预览后任何这些状态变化均拒绝并要求重新预览。候选场景先完整预检，再发布资源和替换 Collider。

包围盒/凸包点直接进入现有 Collider3D 持久化字段。三角网格写入 `Assets/Collisions/<UUID>.arccollision` 与匹配的 `.meta`，格式版本 1，包含资源 UUID、顶点与索引，场景只保存既有 `meshAsset` UUID。采用拒绝覆盖的原子写入，注册表先在局部副本准备，成功后才发布；失败仅回滚本次新建的文件，保留新建目录，不覆盖任何既有文件。失败状态可通过外部持有的 `ModelCollisionCommandStatus` 在命令对象销毁后读取。

单次 Undo/Redo 恢复 Collider 的完整形状/点数组/资源引用和材料参数，不删除已经创建的可复用源资源。撤销不等于资源清理。Redo 保持同一资源 UUID，并验证资源和旁车未丢失/被篡改；受控重命名/移动资源后仍按 UUID 找到它。若目标 Collider 被命令历史以外的操作改动，拒绝覆盖。

烘焙资源是独立几何快照，模型重导入、移动或不再注册不会破坏已有碰撞引用；它不会自动跟随源模型几何变化，需要用户再次生成才能更新形状。生成出处存为元数据说明，不形成运行时对渲染模型的依赖。此资源的 UUID 同时存在于源文件和旁车；外部项目资产迁移必须协调两者和场景引用，不承诺无元数据的跨项目复制自动重映射 UUID。

独立 CollisionMesh 源格式及其导入器是本轮新增能力，已经发布的旧 1.0 Player 不支持它；应使用本轮构建的 ExportTool / Player 配套导出。本轮没有改动发行版本号，不以 Scene/Prefab 版本未变宣称旧引擎支持新资源。

Scanner / CollisionMeshImporter / 现有导入队列支持独立资源。新 Play 或新 provider 从当前项目注册表解析并验证几何；单个运行实例持有不可变快照，重导入不会在物理步中替换指针。隔离项目即使拥有同名文件，也不能通过另一项目的注册表访问资源。导出沿用既有预检和包收集，Player 直接消费独立资源，不需要编辑器或导出后重建模型碰撞。

## 编辑器接口

`captureModelCollisionContext(...)`、`previewModelCollision(context, request)`、`GenerateModelCollisionCommand(project, assets, preview, status)`。来源模型/网格/primitive、三种形状、局部对齐映射及盒厚度输入均重新触发预览；展示生成计数、目标资源路径/大小、错误码及局部线框，现有注册表可查询独立和派生 CollisionMesh。

---

