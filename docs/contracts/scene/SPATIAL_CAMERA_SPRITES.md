# 阶段 5.6 步骤 4、5：摄像机与空间 Sprite

2026-11-25。沿用步骤 1 的右手、Y 向上、默认相机看向 -Z 和 T×R×S 契约。没有新增依赖、重新配置或重编第三方，没有删除目录。步骤 2、3 记录中的 v4/Prefab v2 是历史格式；本轮写出场景 v5/Prefab v3，继续读取旧场景 v1～v4 和 Prefab v1～v2。

后续步骤 6、7 已加入 3D Scene 操作和统一 Lua 空间 API，并因 Vec3 参数将写出格式递增为 v6/Prefab v4，继续兼容本记录格式。最新用法见 [3D Scene 与 Lua](../../reference/lua/SPATIAL_EDITING_LUA.md)。

## 摄像机与转换

CameraComponent 新增 projectionMode（0 正交，1 透视）、verticalFovRadians、nearPlane、farPlane。保留旧正交 height/primary/clearColor。正交要求 height>0、near<far；透视另要求 near>0、0<FOV<π。默认正交裁剪区间仍为 [-1,1]，保留旧相机 Z=0 的取景结果。反射属性和反序列化都校验参数，非法或奇异相机在渲染入口报告错误并清屏。

ArcCore 的 cameraMatrices 生成同一套 view/projection，Renderer 按 bgfx homogeneousDepth 选择 RH_NO/RH_ZO，不将后端类型泄漏到场景。worldToScreen 返回逻辑像素 XY 和归一化深度 Z（0～1 为裁剪范围）；投影结果可位于视口/裁剪区间外，调用方自行判断可见性；透视背后或非有限结果返回空值。screenToWorldRay 返回以近裁剪面为起点、方向归一化的世界射线，适用于两种投影。ViewportMetrics 接收物理像素尺寸及像素比，屏幕原点左上、Y 向下。

EditorSceneView 的可选 spatialCamera/cameraWorld 独立于场景游戏 Camera。现有二维导航继续使用 center/height；三维导航与射线拾取交互在步骤 6 接入。Qt 二维 Gizmo 已通过共同射线计算映射回 XY，但保留旧逻辑像素格点，避免分数 DPI 背板取整改变拖拽事务；新空间转换由实际视口参数驱动。SDL Player 使用实际像素大小计算投影，输入维度不强制等同于空间维度。

## Sprite 提交与深度

Sprite 仍以自身局部 XY 平面、中心原点和 vec2 size 生成四边形，完整世界矩阵包含父节点的任意三维旋转/位移/缩放。Player 与 Editor Game View 共用 renderViewport；不再维护两套世界 Sprite 顶点构建/合批逻辑。

| 策略 | 深度测试 | 深度写入 | 混合及顺序 |
| --- | --- | --- | --- |
| depthMode=0（默认旧二维） | 无 | 无 | alpha 混合；layer 升序、同层 UUID 升序；在世界对象后作为二维层绘制 |
| depthMode=1，alphaMode=0 | LESS | 有 | 不透明，不混合；先于世界透明对象 |
| depthMode=1，alphaMode=1 | LESS | 有 | sampled alpha × tint alpha 小于 alphaCutoff 时 discard，被丢弃片元不写深度 |
| depthMode=1，alphaMode=2 | LESS | 无 | alpha 混合；相机空间中心远到近，相同距离按 UUID；layer 不覆盖世界距离 |

普通 Sprite 不自动转向相机。billboard=true 时显式使用相机朝向基向量，保留世界原点、轴长度和镜像方向；它是屏幕对齐 Billboard，不是角色控制器朝向规则，也不保留世界剪切。doubleSided 默认 true；世界模式关闭它时剔除 CW 背面，负缩放改变几何绕序。旧二维模式继续双面，不受世界背面策略影响。

先用 CPU draw order 固定顺序，再按连续的纹理、渲染状态和裁剪阈值合批；不跨越透明对象重排，不按材质重新排序。每个 bgfx View 使用 Sequential 提交。Editor 子视口显式请求 D24S8 深度缓冲；UI 仍使用自己的无深度屏幕视图，且每次重置 Sprite shader 的裁剪参数。

透明中心排序不能解决任意相交透明平面；本轮没有 OIT、Mesh 资产、材质/光照或 World UI。Renderer 的错误只证明诊断路径，不应当作完整 GPU 图像验收。

## 保存与兼容

v5 在已有 camera 行末追加 projectionMode/FOV/near/far；sprite 行末追加 depthMode/alphaMode/alphaCutoff/doubleSided/billboard。v4 及以前读入仍默认正交和旧 layer 模式。Prefab v3 内嵌当前场景；组件快照天然包含新增字段，反射和 Undo/Redo 继续使用统一 Command。

旧文件首次写入本轮格式时保留 `.pre-v5` 或 `.pre-v3` 备份，已有历史备份不删除；备份冲突拒绝覆盖，保存原子替换。SampleGame 原始资产和启动场景未被改写。

---

