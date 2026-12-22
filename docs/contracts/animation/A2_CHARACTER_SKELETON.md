# A2 后续骨骼组件与整角色姿态预览

把带骨架的模型放入场景时，模型外层实体自动获得 `Scene::SkeletonComponent`。组件保存模型资源 UUID 和其中的骨架资源 UUID。各蒙皮网格继续使用 `MeshRendererComponent`，其 `skeletonOwner` 保存所属角色根实体的 UUID。角色实例通过实体引用区分，改名或挂到其他父节点下不会改变绑定。

普通网格无需骨骼配置。用户手动给实体选用蒙皮网格时，需显式选择角色实例。A2 只允许同一模型内的匹配骨架和蒙皮绑定。绑定操作保留实体 Transform，手动添加的网格需放在合适的参考位置。换绑由撤销命令记录。

场景格式 16 保存骨骼组件和网格归属，继续读取 1–15。Prefab 放置时会重映射内部归属 UUID。旧场景中的蒙皮网格仍可按参考姿态渲染。现有场景不会自动推断角色归属。要获得自动绑定，可重新放置骨骼模型，再将需要保留的蒙皮实体显式绑定到相应角色。关闭预览后恢复参考姿态，预览姿态不保存到场景或 Prefab。

## 骨架绑定与预览约束

- **绑定接口与数据** — 使用 `Arc/Animation/CharacterSkinning.h` 查询和准备预览。使用 `Arc/Editor/SkeletonBindingCommand.h` 通过 `EditorServices::executeCommand` 绑定或解绑。

按项目会话、文档代次、角色根实体和骨架资源隔离预览。只在 Edit 模式编辑。点击关节点改变骨骼选择。Gizmo 和 Inspector 只编辑当前骨骼的临时姿态。关闭预览、退出 Edit、切换项目或文档、删除根实体或重新导入时，清理对应批次的覆盖数据与骨架线框。隐藏骨架线框时独立保留网格选中框与点击拾取。UI 文案走现有 I18n。

### 绑定与权重查询

1. 加载当前 Mesh 所属的模型资源快照。调用 `inspectSkinBinding(scene, meshEntity, model)`。返回值含 `status`、`owner` 和 `skeleton`。普通 Mesh 隐藏骨骼栏。蒙皮网格未绑定、引用失效或不兼容时显示对应状态。根据模型资源路径与资源类型处理资源本身缺失的情况。
2. 对用户选择的目标调用 `SetSkeletonOwnerCommand(meshEntity, ownerEntity, meshAsset, &model)`。命令校验目标兼容性并记录绑定变化。解绑时传入空 `Scene::Entity{}`。异步资源查询返回后复核项目和文档代次、当前网格 UUID 及资源版本，再创建命令。
3. 调用 `characterSkinInfluences(scene, owner, model, skeleton)` 获取每块网格及直接有权重的骨架节点索引。选中 Mesh 时从结果反查节点。选中关节时对各网格调用 `jointMeshInfluence(skeleton, node, mesh)`，在界面区分直接影响和经后代骨骼间接影响。普通节点挂载的网格可直接查模型节点的 mesh/skin 索引。网格别名和骨架节点索引可跨视图对应，显示名称仅用于阅读。

### 姿态与骨架显示

1. 每个预览角色和骨架从 `Animation::referencePose` 开始。选中关节时使用 `CharacterPreviewJoint::node` 定位其局部 Transform。编辑只更新当前输入对应的属性，保留其余数值和导入精度。
2. 姿态改变时调用 `prepareCharacterPosePreview(scene, owner, model, pose, error)`。成功后用返回的 `skinPoses` 整批替换对应角色和骨架的预览数据，并原样传入 `EditorSceneView::skinPoses`。现有只保存单实体 `SkeletonPose` 的入口会丢失准备好的矩阵，需要新增批次存储与提交。预览姿态已准备好各网格的蒙皮矩阵，避免每帧重复求解。
3. 使用返回的 `joints` 绘制骨架。关节点取 `world` 的平移列，连线连接 `parentJointNode` 所指关节。连线可跨越导入用的中间节点。模型实例移动或父级变换后重取世界关节点。
4. 绑定列表、资源版本或文档变化时撤销旧提交并重建。根据同一套实例绑定准备 Scene 视口的变形、关节选中与高亮。点击任意目标网格时从 `skeletonOwner` 找到对应角色实例。多个视口按各自预览状态提交。

---

