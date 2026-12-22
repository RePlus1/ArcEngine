# 阶段 5.7：组件基础与静态模型契约 v1

5.8 步骤 2 补充：通过 `.meta` 的 `collision.static=true` 显式生成 CollisionMesh 子资源及可打包缓存；默认模型不自动获得碰撞。资源身份、缓存扩展及物理约束见 [形状与平面模式](../physics/PHYSICS_SHAPES_AND_PLANES.md)。

2026-11-27。C1、步骤 1～7 已实施并完成本机工程验收：模型后台导入、持久身份与版本缓存、MeshRenderer、无光照材质、混合渲染、编辑器操作及独立打包。步骤 5、6 的使用见 [模型编辑与导出](../../guides/editor/MODEL_EDITING_EXPORT.md)，统一 Lua 迁移、完整回归、性能及限制见 步骤 7 验收。下文步骤 1～4 的历史记录保留原义。

## 第 0 步前置核对

5.6 工程验收证据见 SPATIAL_ACCEPTANCE.md 和 tests/spatial/step8-validation.json：历史两配置各199项非删除回归、28项原生检查、12张图像像素检查，以及60/60主模型、24/24矩阵预算。两项缓存删除测试未执行，全新 Windows 未验证，用户最终截图确认仍待办。本轮另跑兼容回归，不把历史图像及性能数字称为本轮结果。

## C1 组件注册

ComponentRegistry 位于 Arc::Scene/ArcCore，不依赖 Qt/Editor。Transform、Sprite 为不可变内置类型，保留原稳定字符串 ID；version=1 是注册契约版本，不改变场景格式。显示名称、分组和控件仍由编辑器负责。PropertyValue/PropertyType 别名运行时类型，Inspector 规范字段及生命周期适配复用运行时描述。

Transform 规范字段为 translation3D、quaternion、scale3D；四元数为 xyzw。parent 是结构关系，继续通过 Scene.setParent 和层级 Command 校验，不开放裸字段修改。二维 translation/rotation/scale、度数及 Euler 是编辑器兼容视图。Sprite 全部现有反射字段拥有稳定 ID、类型、默认值和候选对象校验。失败写入不改变对象，旋转写入归一化。进程内 any 快照检查类型和有效值；包含层级的快照仍由 Scene/Command 事务维护。

创建、删除、字段访问和快照适配保留固定 Scene 存储；失效实体不创建组件，Transform 不可删除。注册不启动渲染或物理系统。Serializer、Prefab、Lua 保留现有路径，不同时重写 ECS 或全部序列化。

步骤 7 将 MeshRenderer 调整为挂载时独立分配；没有模型的实体只持有空指针，不内联预留完整模型组件。Scene 复制/赋值深复制已挂载组件及材质列表，Play/Stop、Undo 和场景快照不共享可变模型数据。其他组件存储及注册接口保持现有结构。

注册表由每个项目/会话持有，项目类型必须使用 project. 前缀。重复类型、重复字段、默认值类型不匹配、零版本或缺少适配器均原子拒绝。项目条目无覆盖/删除入口；内置表共享只读。描述/字段地址在所属注册表存活且未被整体赋值期间有效，关闭会话先释放引用者。初始化线程注册，不支持并发修改。原生注册适配器不提供动态插件；C4 的脚本组件字段、未知值保留和迁移使用会话级 Schema 目录，定义来自 Lua 自身，见 [自定义组件](../scripting/CUSTOM_COMPONENTS.md)。原生动态插件仍留到 C6。

## 模型解析库锁定

选择 cgltf **1.15，MIT**。依据本地 vcpkg/ports/cgltf 的版本和 portfile 锁定上游 v1.15，源码归档 SHA512：

`9474b2ae79ac34015b21e4a20813bfc14ad037636304a28ce91011989202a11568b7f7201bca745701163e2c1077425065782a2aa265d53fe6edeb2e7d0e0b0a`

步骤 1 仅锁定版本，未安装。步骤 2 只读检查发现 windows-vcpkg 中已有 cgltf 1.15（本地固定 baseline 也为 1.15），因此直接复用现有头文件，补齐 vcpkg.json 声明和 CMake 查找；没有执行 install/update、下载或重编第三方包。`CGLTF_IMPLEMENTATION` 在引擎 Model.cpp 中编译。图片解码复用现有 bimg。Windows 导出的既有 ThirdPartyNotices 收集器包含已安装 cgltf 的 MIT 版权文本；模型资源的独立打包仍待步骤 6。

## 首版输入支持表

| 输入 | 固定策略 |
| --- | --- |
| glTF 2.0 JSON / GLB v2 | 使用默认场景，未指定则第一个，无场景报错；保留节点层级与局部 TRS/matrix |
| primitive | 只支持 TRIANGLES，缺省 mode=4；索引可省略，此时每三个顶点一组三角形 |
| POSITION | FLOAT VEC3，必须存在且有限；重新计算包围盒 |
| NORMAL | FLOAT VEC3；缺失按三角形面积加权生成，零面积不累加，孤立顶点回退 +Z 并警告 |
| TEXCOORD_0 | FLOAT 或 normalized UBYTE/USHORT VEC2；缺失填零；支持交错 bufferView |
| indices | UBYTE/USHORT/UINT SCALAR，转 uint32；数量为3倍数且索引小于顶点数 |
| 材质 | 无光照 baseColorFactor × baseColorTexture；每 primitive 一个材质槽，无材质使用白色默认槽 |
| 图像 | PNG/JPEG，外置文件、限定 MIME 的 base64 data URI 或 GLB bufferView；仅 TEXCOORD_0 |
| alpha | OPAQUE 忽略贴图 alpha；MASK 按 cutoff，默认0.5；BLEND 深度测试、不写深度，按相机空间后到前 |
| 双面与采样 | doubleSided 默认 false；repeat/clamp/mirror；首版按 magFilter 为缩小/放大统一选择最近或线性，不保留独立 minFilter，mipmap 需求降级并诊断 |
| 扩展 | 支持 KHR_materials_unlit；未知 required 拒绝，未知 optional 警告后使用标准字段 |
| 其他字段 | COLOR_0、额外 UV、切线、金属/粗糙度、法线/遮蔽/自发光贴图警告并忽略，保留基础色显示 |
| 骨架与蒙皮（A2） | Skeleton / SkinnedMesh / AnimationClip 派生资源、每套骨架最多 516 根关节、每顶点四个影响及 GPU 蒙皮。详见 [A2 契约](../animation/ANIMATION_A2_SKINNING.md) |
| 动画通道（A2） | 导入 TRS 与 Step/Linear/CubicSpline 数据；播放和混合留 A3，不将通道存在视为已支持播放 |
| 暂不支持 | Morph、sparse accessor；Draco/meshopt/KTX2 required 扩展拒绝；不承诺完整 PBR |

## 数据、坐标与材质契约

2026-12-13 A2 补充：当前转换缓存为 v3，新增骨架、绑定、权重和通道数据，仍读取静态 v1/v2；旧转换缓存按需导入升级，身份与旧缓存保留。下文 v2 描述对应静态几何编码，32 字节 ModelVertex 不变；蒙皮 GPU 顶点另含 joints/weights，为 64 字节。完整资源/坐标/法线/包围盒及失败规则见 [A2 交付说明](../animation/ANIMATION_A2_SKINNING.md)。

ModelContract.h 固定 position(float3)、normal(float3)、uv0(float2)，GPU 顶点32字节，索引 uint32。缓存 v2 保留 UTF-8 JSON 外层，几何使用标记为 base64-le32 的紧凑数据：position/normal/uv0 逐分量编码为 IEEE754 float32 little-endian，索引为 uint32 little-endian，图片使用 base64 编码的原始 PNG/JPEG 字节；不落盘 GLM 内存。缓存版本与 ModelContract/导入器版本分开，仍可读取 v1 显式标量数组旧产物。开发缓存首次使用时按模型升级到 v2，保留旧缓存文件及子资源 UUID，不需要清理缓存或重建依赖。子网格包含 firstIndex、indexCount、materialSlot、局部 AABB。primitive 原顺序即子网格顺序；materialSlot 引用源 materials，末尾追加默认材质。MeshRenderer.materials 是按 primitive 顺序的覆盖 UUID 数组，空槽继承导入材质，避免源 materials 重排改变覆盖槽含义。节点可以共享 Mesh，分别保留 Transform 和资源引用。

glTF 与 5.6 同为右手、Y-up、米、列向量，转换矩阵 C=I，不额外翻 Z/Y。局部 T×R×S，世界父×子；matrix 和 TRS 同时出现拒绝，matrix 不能无损分解为引擎 TRS 时诊断拒绝。四元数按 xyzw 读取并按引擎规则归一化。节点树拒绝循环、多父及深度超限。

源三角形逆时针为正面；缓存保留绕序和节点负缩放，渲染依据世界矩阵行列式符号选择剔除方向，不同时重排索引与翻剔除。法线用完整世界线性矩阵逆转置并归一化；奇异缩放跳过绘制并诊断，不能产生 NaN。世界 AABB 由局部八角点变换计算，不能只变换 min/max。

UV (0,0) 为源图片左上，保留源 UV；图片解码/上传边界一次适配后端，不同时翻图片和 V。夹具 PNG 的四角颜色用于后续方向验收。基础色贴图 sRGB，因子和运算在线性空间，输出按渲染边界编码。首版无光照材质不以法线计算光照。

## 资源边界与后续接入

源文件最多256 MiB，单次累计已解析 buffer/图像最多512 MiB（含base64解码），节点65536、层级256。所有字节乘加防溢出，校验 accessor 对齐、跨度、范围和索引。图片单边最大8192。每个模型的图片按 RGBA8 计算，累计解码预算为 1024 MiB。导入和渲染器在解码前核对尺寸与预算，超限时报告当前图片尺寸、像素数和占用，以及累计占用与限额。

外置 URI 只允许项目 Assets 内相对路径；百分号解码后规范化，并检查最终磁盘目标（含 junction/symlink）。拒绝盘符、绝对路径、UNC、越界、网络及未知 scheme。GLB 校验版本、总长度、chunk 范围和四字节对齐。不自动获取网络资源。

第2步复用 AssetImportQueue：后台解析/转换、临时缓存，GPU创建遵守渲染线程规则。缓存键包含源和依赖哈希、设置、cgltf版本及契约版本。子资源 UUID 使用持久映射，不能只依赖可变下标，新增/删除/歧义匹配须诊断。失败保留旧产物，取消和旧会话结果不得发布。

## 自有许可样板

tests/models/contract-v1 为 CC0-1.0 原创几何及 PNG，无外部下载。external.gltf 覆盖外置 buffer/图片、多节点、双子网格材质、镜像/非均匀缩放；embedded.glb 内嵌 buffer 及 PNG。负例覆盖缺失资源、目录越界、网络 URI、缓冲区越界、索引越界、required 压缩扩展、截断 GLB、非法 JSON。manifest 记录预期及 SHA256。独立校验脚本只验证契约夹具，不冒充生产导入器验收。

## 步骤 2～4 实现

- `Model.cpp` 仅在后台队列解析源文件；外部 URI 解码后校验最终物理路径，限制内嵌数据、图片尺寸/解码预算、buffer/accessor/index 范围、非有限数、节点循环/多父/层级和不支持的功能。不会调用网络加载器。
- `.meta` 的 `model.id/<类型>/<名称>` 保存随机 UUID 持久映射，`model.live/…` 标记存活。命名资源按名称匹配，重复名称拒绝；无名资源按原索引匹配并明确警告。删除条目保留身份墓碑、标记失效并诊断；模型及其 .meta 一起移动时身份不变。源节点层级和 TRS 保存到导入产物，实例化操作留到步骤 5。
- 数据库仍保存源 Model 记录及映射，Registry 将存活 Mesh/Material 暴露为带所有者依赖的子资源视图，数据库和 .meta 重开后可以恢复；不伪造子资源源文件。源文件及所有外置 buffer/图片 SHA256、导入设置、映射与导入器版本共同决定缓存键。
- 缓存损坏或版本不符时重新导入。旧有效缓存保留；失败、取消、旧 generation、旧项目会话、导入后源文件变更或 .meta 冲突不会发布。主线程只提交结果及创建 GPU 对象，使用工作线程交来的不可变模型数据，不再次解析 glTF。
- MeshRenderer 使用 C1 的类型/字段 ID、创建/移除、候选校验和快照接口，提供版本化持久化适配。场景格式升级为 8，1～7 继续读取且默认无 Mesh；未知 MeshRenderer 版本拒绝打开，保留原文档。Scene 复制、Play 快照、Prefab、Delete、属性 Command 与 Undo/Redo 包含全部材质覆盖槽。
- GPU 缓冲按模型共享给视口；更新先完整创建新资源，再替换旧资源。上传失败保留旧 GPU 对象；关闭项目释放，Player 切关按引用集合释放。缓存命中且已驻留时不重复上传。GPU 侧不保留完整 CPU 顶点和编码图片副本。
- Mesh 使用完整世界矩阵、相机和深度。不透明/裁剪先绘制并写深度；Mesh 和世界 Sprite 的透明项合并按相机空间远近排序，材质不会重排透明项；随后旧 layer Sprite、编辑装饰及原屏幕 UI。没有 Mesh 的场景保留原 Sprite 批处理路径。法线逆转置、八角点世界 AABB 和负缩放剔除规则有独立验证，首版无光照着色器不计算光照。
- 新增 `examples/ModelSample`，包含两子网格贴图/裁剪材质、负缩放模型、透明模型与世界 Sprite 遮挡，以及旧 layer 对象。Editor/Player 可以显示；拖入模型、模型包围盒拾取、聚焦及完整材质槽 UI 属于步骤 5。本轮补齐旧二维 Windows 包所需的两份基础 Mesh 着色器，未宣称模型导出闭环完成。

---

