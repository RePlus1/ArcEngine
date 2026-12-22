# Transform 与骨骼坐标空间

场景 Transform 继续保存相对父节点的局部位置、旋转和缩放。骨骼预览继续使用每个角色实例自己的临时局部姿态。空间切换只调用读接口显示数值，提交时才将输入换算回局部值。

| 类型 | Local | Model | World |
|---|---|---|---|
| 场景 Transform | 以父实体为基准 | | 以场景为基准 |
| 骨骼预览 | 以父骨架节点为基准 | 以导入模型空间为基准 | 以角色根实体所在的场景空间为基准 |

## 场景 Inspector 接入

1. 使用 `Arc/Editor/TransformSpaceCommand.h` 的 `inspectEntityTransform(scene, entity, space)` 获取读值和编辑状态。默认 Local。根实体的 Local 与 World 数值一致。多选时分别读取每个实体，再由 UI 呈现混合值。
2. 编辑一个轴时，以该对象的显示值补齐同一字段的其他轴。只填 `TransformFieldsEdit` 中实际改动的位置、旋转或缩放。位置和缩放是绝对三维向量，旋转使用单位四元数。角度显示和欧拉顺序沿用 Inspector 的约定。
3. 将当前选择的请求合并成一个 `TransformSpaceCommand(services, edits, failure)`，通过 `EditorServices::executeCommand` 提交。请求包含实体、空间和字段。可将 `std::shared_ptr<TransformSpaceFailure>` 留在 UI，用来读取失败原因和对象。多选支持同时编辑祖先、后代及未选中的中间父节点。后代的世界目标按本次批量编辑后的父级矩阵反算。失败时整批不写，成功编辑只占一条场景撤销记录。
4. Inspector 的 Local / World 切换和 Gizmo 的轴方向选择各自独立。单对象的旋转和缩放始终以其现有 Pivot 为中心。一次同时改父子时，子对象未显式编辑的位置按原局部位置继续继承父级变换。切换空间不触发提交。

## 骨骼预览接入

1. 使用 `Arc/Animation/JointTransformSpace.h`。以当前角色和骨架的参考姿态或已有临时姿态构造 `JointPoseHistory`。按项目会话、文档、角色根实体和骨架分开保存。用 `inspectJointTransform(skeleton, history.pose(), node, space, instanceWorld)` 刷新字段。`node` 是 `Skeleton::nodes` 索引。
2. 将角色外层根实体的当前世界矩阵传为 `instanceWorld`。预览仅有模型资源、没有场景角色实例时传空值并禁用 World。Model 包含骨架内部各级节点的变换，包括未列为关节的中间节点。
3. 单骨骼使用 `JointPoseHistory::edit`，多选使用 `editBatch`。批量以所有目标节点的预期父级变换换算，一次保存为可撤销的预览操作。用 `canUndo / canRedo` 和 `undo / redo` 管理预览历史。历史范围为当前预览控制器，退出预览时清理，场景撤销栈保持独立。
4. 成功编辑、预览撤销或重做后，将新 `history.pose()` 交给 A2 的 `prepareCharacterPosePreview`，整批刷新网格姿态和视口骨架。切文档、换角色、换骨架或以新 revision 重导入时，清理对应的旧预览数据和历史。

## 编辑状态与精度

- `TransformSpaceRead` 含可选显示值、`positionEditError` 和 `basisEditError`。空字段显示占位。`None` 表示当前字段可以尝试提交，实际旋转目标仍需验证能否反算。
- `Shear` 时可显示只读的各轴长度，旋转留空。父级可逆时，位置可以独立编辑，原局部旋转和缩放保持原值。已有局部变换维持完整矩阵渲染。
- `SingularParent` 时世界位置可以显示，世界编辑只读。可以切回 Local 修复父级零缩放。`DegenerateBasis`（轴长度为零）只阻止无法恢复的世界旋转和缩放。场景 Local 允许零缩放，骨骼继续遵守蒙皮要求的非零缩放。
- `Unrepresentable` 表示输入超出精度或局部 TRS 无法准确复现结果。父级非等比缩放时，某些世界旋转会在反算处被拒绝。对镜像世界变换，显示按确定规则把负号放在 X 轴。仅调整世界缩放时保留局部旋转，世界旋转若能精确反算则以新的局部 TRS 保存。
- `InvalidTarget`、`InvalidInput`、`MissingInstance`、`StalePose` 使用 I18n 显示相应提示。`NoChange` 无需提示或建立历史。

## 验收

- 父级在原点等比放大 10 倍。子节点 Local X = 1 时显示 World X = 10。输入 World X = 1 后显示 Local X = 0.1，局部旋转、缩放不变。
- 反复切换空间无写入、无撤销记录。世界旋转围绕原 Pivot。父子多选覆盖世界绝对值、中间父节点、失败整批回退，以及一次撤销和重做。
- 验证多层旋转、负缩放、非等比和零缩放，以及剪切只读提示。保存重开后，局部数据和世界显示一致。
- 同一模型放置两个角色，分别预览 Local、Model、World。编辑一个角色的骨骼时，另一角色姿态不变。验证骨骼批量编辑父子层级、缺少场景实例、旧 revision 和单独的预览撤销。
- 建议空间选择控件采用 `InspectorTransformSpace` 和 `SkeletonTransformSpace` 作为测试锚点。刷新与输入测试通过稳定对象名定位，Gizmo 测试从当前相机和手柄位置计算点击点。

---

