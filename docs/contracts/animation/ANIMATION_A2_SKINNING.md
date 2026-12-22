# 阶段 10 / A2：骨架资源与蒙皮（2026-12-13）

本页说明 glTF/GLB 骨架、权重与动画通道导入，派生资源、独立姿态、GPU 蒙皮、法线与包围盒。播放、循环和混合见[动画运行时](ANIMATION_A3_RUNTIME.md)。

## 支持契约

- 复用现有 cgltf、glm、bgfx，无新增依赖。glTF 2.0 / GLB，右手系、Y 向上、米/秒；不额外交换坐标轴或烘焙重复的模型单位缩放。
- 每个模型最多 64 个 skin、256 个 clip。每套骨架最多 1024 个默认场景节点，其中最多 516 个蒙皮关节。每顶点仅一组 JOINTS_0 / WEIGHTS_0，即最多四个影响，整个模型所有绑定累计最多一百万个绑定顶点。超过 256 个关节时，用 glTF 的无符号短整数索引表达 256～515。
- JOINTS_0 为不归一化 UBYTE/USHORT VEC4，WEIGHTS_0 为 FLOAT 或 normalized UBYTE/USHORT VEC4。索引必须在 joint 表范围内，权重有限非负；权重和需非零且偏差不超过 2%，随后归一化。零权重项也要求有效索引。额外影响组拒绝，不截掉后静默导入。
- 包含父子层级、参考 TRS、按 joint 顺序的逆绑定矩阵；缺省逆绑定矩阵按 glTF 规则视为单位阵。逆绑定必须有限、仿射、可逆。joint/通道目标须在默认场景中，拒绝环、多父、超过深度或不可表示的 TRS。
- 动画通道保留 Translation、Rotation、Scale 与 Step、Linear、CubicSpline；CubicSpline 保留入切线/值/出切线。所有 clip 合计最多一百万个 key，单 clip 最多 4096 通道，输入为严格递增的有限秒数，范围 0～86400。验证输出数量、重复目标、四元数及有限数值；动画目标使用 TRS，不能同时使用 matrix。
- Morph/weights 动画、sparse、Draco/meshopt 与未支持的 required 扩展继续拒绝。重复资源名拒绝；未命名资源按源索引匹配并诊断重排可能改变身份。极小或奇异矩阵、无效旋转/缩放与溢出姿态会拒绝，失败保留旧结果。

## 资源和持久化

`Animation/Skeleton.h` 定义 Skeleton、SkinnedMesh、AnimationClip。它们作为模型派生资源，分别使用 `model.id/skeleton/...`、`model.id/skinned/...`、`model.id/clip/...` 的持久 `.meta` 目录；移除的身份保留 tombstone，改名不把旧引用静默重指向新资源。

注册表暴露对应 AssetType；SkinnedMesh 依赖模型、基础 Mesh 和 Skeleton，clip 依赖模型与相关 Skeleton。Mesh 类型槽允许引用 SkinnedMesh，`findByType(Mesh)` 也包含可赋值的 SkinnedMesh；`findByType(SkinnedMesh)` 仅返回该类型。实际重导入用例验证依赖失效，旧姿态在同一 Skeleton UUID 下也会因拓扑/参考姿态/逆绑定的 revision 变化而被拒绝。

模型转换缓存升级为 v3，仍读取静态 v1/v2。旧转换缓存后续按需重新导入到 v3，保留资源 UUID 和旧缓存，不清缓存、不批量重导入用户项目。静态 ModelVertex 的 32 字节布局不变。场景继续用现有 MeshRenderer.mesh 引用 SkinnedMesh UUID，不增加场景格式版本；姿态、GPU 句柄不进入 Scene/Prefab 文件。导出包含模型转换数据、派生身份和蒙皮着色器；运行时缺少蒙皮着色器会明确失败。

模型 Prefab 仅实例化显示网格所需的节点及其祖先；内部骨骼不要求每骨骼一个场景实体。骨骼参考层级仍保存在只读 Skeleton 中。

## 姿态、绘制与包围盒

每角色持有独立 `SkeletonPose`，资源使用只读 ModelAsset 快照。`referencePose(skeleton)` 创建参考实例；`skinningPalette(...)` 验证身份/revision，计算当前层级、mesh-node 变换差、joint palette 和保守包围盒，失败不修改输出。

蒙皮公式为 `inverse(currentMeshNodeWorld) * currentJointWorld * inverseBind`；绘制实例再应用 `inverse(referenceMeshNodeWorld) * currentMeshNodeWorld`。因此非单位网格节点变换、网格节点姿态变化与外层场景 Transform 不会重复叠加。法线逐骨骼逆转置后按权重混合，再应用实例世界逆转置并归一化；CPU 参考使用同一定义。当前材质仍为已有无光照基础色，法线调试用于验证，实际受光留阶段 11。

包围盒按受各 joint 影响的绑定顶点建立 AABB，当前姿态逐 joint 变换后并集，包含非负归一化权重混合的结果。透明子网格采用角色整体保守 AABB 的中心排序，保留稳定次序，不承诺透明三角形的逐面精确排序。当前 Scene/Game 的 Opaque、Mask、Blend 均使用同一蒙皮路径；未来阴影等新通道不在现有渲染器范围。

每次 GPU 绘制最多上传 64 根关节的矩阵。超过 64 根时，渲染器在模型驻留阶段按原子网格及三角形顺序拆批，并把顶点骨骼索引映射到各批局部矩阵槽。正权重、材质槽、Mesh UUID 和保守包围盒沿用原绑定；分批后的顶点和索引总大小受每模型 512 MiB 预算限制。原有小骨架仍走原来的一次子网格提交路径。

缓存仍为 v3，既有模型无需迁移。此前因超过 64 根而导入失败的资源可在新版编辑器中重新导入该模型。

`SkinPoseOverride` 按绘制调用传入，不在 Renderer 中以实体 UUID 建立长期全局姿态表，避免 Edit/Play 克隆 UUID 相同时混用。资源上传、释放留在提交线程；移除/替换模型释放绑定顶点缓冲，借用的基础索引缓冲仅释放一次。没有 override 时绘制参考姿态。

`SkeletonQuery.h` 的 `jointModelTransform(...)` 返回模型根空间的骨骼变换，可供 A4 挂点使用：`modelRootWorld * jointModelTransform * attachmentLocal`。不要再乘网格节点世界矩阵，避免重复变换；本轮未实现挂点实体或自动更新系统。

## 样板

SkinningSample 使用自制资源，原始参考姿态和测量范围见文末记录。

## 前端接口

视口拾取、选中框与聚焦使用 [Renderer 包围盒查询](SKINNED_MESH_BOUNDS.md)。界面不重复计算骨骼，不用基础 Mesh 包围盒代替蒙皮绑定的当前姿态包围盒。

```cpp
std::shared_ptr<const Assets::ModelAsset> Editor::inspectSkeletalModel(
    const Project::ProjectContext&, const Assets::AssetRegistry&,
    Core::Uuid resource, std::string& error);
Animation::SkeletonPose Animation::referencePose(const Skeleton&);
bool Animation::skinningPalette(const Skeleton&, const SkinnedMesh&,
    const SkeletonPose&, SkinningPalette& out, std::string& error);
std::optional<glm::mat4> Animation::jointModelTransform(
    const Skeleton&, const SkeletonPose&, std::uint32_t joint, std::string& error);
```

`inspectSkeletalModel` 在工作线程读取捕获的项目/注册表快照，返回的数据保持只读。Scene 预览向 `Rendering::EditorSceneView::skinPoses` 填入 `{entityUuid, shared_ptr<const SkeletonPose>}`；Game 的 `renderGameView` / `renderGameViewWithReceipt` 最后一个参数接收同类 span。`setSkinningNormalDebug(bool)` 提供法线调试；只读预览不修改场景或配置文件。

## 编辑器接口

骨架树绑定 `Skeleton.nodes` 的 parent/rest 和 joints；资源列表绑定各类派生 UUID；预览绑定独立 SkeletonPose 和 SkinPoseOverride，包围盒使用 palette.bounds 与实例 world × meshDelta。

---

