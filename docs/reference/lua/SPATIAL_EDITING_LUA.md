# 阶段 5.6 步骤 6、7：3D Scene、Lua 与二维边界

2026-11-25。前置空间与相机规则见 [空间契约](../../contracts/scene/SPATIAL_FOUNDATION.md)、[摄像机与 Sprite](../../contracts/scene/SPATIAL_CAMERA_SPRITES.md)。本轮使用现有 windows-vcpkg 和 D 盘工具链，不新增依赖、重新配置或删除目录。没有接入 3D 物理后端。

## 使用 3D Scene

### 修改父子关系

停止 Play 后，在 Hierarchy 中把子实体拖到目标实体上；拖到空白处解除挂载。也可选中子实体，在面板下方的 **Parent** 选择父节点，或点击 **Make Root**。拖到行间按同级挂载处理，不提供同级顺序编辑。

层级树在新打开场景时默认全部收起；当前文档中的展开/收起状态在选中实体、修改字段、Undo/Redo 和 Play/Stop 后保留，不因刷新自动展开。

默认 **Keep World Transform** 保持当前世界位置、旋转和缩放；**Keep Local Transform** 保留局部 TRS，切换父节点后世界姿态可能变化。改父和解除挂载均支持 Undo/Redo。循环、自己挂自己、Prefab 根移动/子节点脱离 Prefab，以及 Box2D 实体挂父节点会被拒绝。Keep World 无法表达剪切或父变换不可逆时显示诊断，可修正变换或明确选择 Keep Local。

### 视口操作

- `View → 3D Scene View` 或 **F3** 切换二维/三维编辑模式。Scene 使用独立的透视编辑相机，不修改游戏 Camera；Game 视口继续使用场景主相机。
- 三维模式右键拖动观察；按住右键配合 WASDQE 飞行，Q/E 沿编辑相机上下移动，Shift 加速；滚轮沿观察方向前后移动。二维模式仍为右键平移和滚轮缩放。
- **W/E/R** 选择平移/旋转/缩放，**X/Y/Z** 选择轴；也可使用 `View → 3D Transform` 菜单。黄色轴表示当前轴，悬停提示显示当前工具。
- 点击 Sprite 或模型进行射线选择；选中后，可直接点击并拖动箭头、旋转圆弧或缩放手柄切换对应轴，键盘和菜单也能选轴。平移沿世界轴，旋转和缩放沿局部轴；W/E/R 同时切入三维编辑。平行视线、投影不足四像素的平移轴不更新，可先转动观察方向。
- 空实体、父节点和相机可先从 Hierarchy 选择，再在视口中的当前轴柄或原点附近拖动，同样使用完整 Transform 事务；不要求实体拥有 Sprite。
- 拖动过程先校验候选 Transform；释放时形成一个完整 TRS Command，支持 Undo/Redo。Esc、失焦、隐藏、切换工具或模式会取消未提交的三维拖动并恢复起点；右键导航也会取消待提交拖动。
- Inspector 的 Transform 始终显示统一的 XYZ 位置、XYZ 角度和 XYZ 缩放，不随视口模式改变。二维对象使用 X/Y 位置及 Z 旋转即可。显示单位为度，内部仍为四元数；旋转组合为 Rz×Ry×Rx，欧拉角存在等价表示与万向锁，不累计保存欧拉角。

射线拾取使用当前编辑相机和物理像素/DPI，将射线变换到完整 Sprite 局部平面。支持父变换、倾斜和 Billboard；世界对象选最近交点，旧 layer 对象按二维覆盖层优先。单面世界 Sprite 拒绝背面，超出裁剪范围与奇异平面跳过。首版按四边形几何命中，不读取纹理 alpha，透明空白或被裁剪的纹理区域仍可能选中。相机与无 Sprite 实体可从 Hierarchy 选择，父子变换通过统一 Scene/Command 接口维护。

## 正式 Lua 空间 API

正式接口只区分 local/world，不增加 position2/position3。Vec3 和 Quaternion 是当前 VM 中的普通值表；每次 getter 都返回新副本，不暴露引擎指针。

```lua
local p = Transform.get_local_position()
p.x = p.x + Input.get_axis('MoveX') * params.speed * dt
Transform.set_local_position(p) -- 保留 Y、Z；仅修改副本不会移动实体

Transform.set_world_position(Vec3(2, 3, 4))
Transform.set_local_scale(Vec3(1, 1, 1))
Transform.set_local_rotation(Quaternion(0, 0, 0, 1)) -- x,y,z,w
Transform.set_local_euler(Vec3(0, 0, math.pi / 2)) -- 弧度
```

位置、缩放、四元数旋转和欧拉角均提供 `get_local_*` / `set_local_*` 以及对应 `get_world_*` / `set_world_*`。位置与缩放采用 Vec3（x/y/z），旋转采用 Quaternion（x/y/z/w），Euler 采用 Vec3 弧度。set 成功返回 true；失效实体、缺失/非有限分量、零四元数、非法父链或不能表示的世界 TRS 通过受控脚本错误诊断，不提交半成品。四元数在写入时归一化与规范符号。

世界位置可直接查询完整世界矩阵；写入世界位置通过父逆矩阵转换，保留局部旋转/缩放。世界旋转/缩放需要无剪切且非零缩放的 TRS 分解；世界写入还需局部结果可表示和重组检查，遇到非均匀缩放造成的剪切、奇异父矩阵等情况拒绝，而不静默丢失剪切。

Vec3、Quaternion 在运行环境和参数解析环境内均可构造，不使用跨项目全局类型或缓存。`type='vec3'` 参数支持 `default=Vec3(1,2,3)`、`{x=1,y=2,z=3}` 或 `{1,2,3}`，运行时参数提供 XYZ 值，场景保存和 Inspector 支持全部三个分量。新增参数类型使场景写出版本递增为 **v6**，Prefab 外层为 **v4**；旧版本仍可读取，首次保存保留 `.pre-v6` / `.pre-v4` 备份，保留以前的备份。

2026-11-27：移除旧 `get_position/set_position/translate/get_rotation/set_rotation/get_scale/set_scale` 和 `Transform.legacy_deprecated`。此前 5.6 的弃用兼容期结束，不再注册旧函数或自动补零包装。SampleGame、生命周期示例及测试中的 Lua 均使用统一空间接口，UUID、资源引用与旧存档字段含义保持不变。外部项目的旧脚本需要显式迁移，不自动改写项目文件。

迁移时，旧 XY 读操作改为 `local p = Transform.get_local_position()` 后读取 `p.x/p.y`；XY 写操作先取副本、只改 X/Y，再 `Transform.set_local_position(p)`，保留现有 Z。平移同样在副本上累加所需轴。缩放先取 Vec3 副本并保留未修改轴；绕 Z 的角度使用 `get/set_local_euler` 的 `z`（弧度），完整旋转使用 Quaternion。按需求明确 local/world，避免迁移时意外覆盖其他轴或改变坐标空间。缺失 Z 的二维值不被空间 setter 接受。

输入仍可为 Vec2，由角色控制器映射到 XY 或其他运动平面。引擎空间 API 不通过少一个参数来限制二维移动。存档仍只支持受控标量；三维状态应显式保存 x/y/z 并定义游戏自己的 schema，不能直接把 Vec3 表塞进旧标量存档或自动改变旧 x/y 的含义。

## 二维物理与 UI 边界

Box2D 继续只模拟一个固定 XY 平面。刚体/碰撞体必须位于根级，旋转仅绕 Z，Transform 与碰撞参数必须有限，缩放后的 XY 碰撞尺寸必须合法且非零；负 XY 缩放按镜像处理，碰撞尺寸取绝对值、偏移保留符号。Z 位置与 Z 缩放只影响显示；不同显示 Z 的物体仍可发生二维碰撞，不把 Z 当作碰撞层。物理写回只改变 XY 和绕 Z 旋转，保留显示 Z 及缩放。

纯视觉 Sprite 子树可以任意三维挂载；它不会让 Box2D 刚体获得任意父变换模拟能力。倾斜或带父节点的物理实体在完整预检阶段拒绝，保留原物理世界，错误包含实体名和具体二维边界。按当前路线图，RigidBody3D/Collider3D 与 Jolt 在 5.8 接入；Box2D 与 Jolt 两个世界互不交互，同一 Jolt 世界中的平面约束对象可以与三维对象碰撞。本轮仅固定边界，不安装或接入 Jolt。

GameUi 保持 1280×720 参考屏幕布局与原有鼠标/键盘输入，独立屏幕视图不受实体 XYZ、挂载或世界深度影响。没有新增 WorldCanvas/Widget；纹理绘制、遮挡、射线命中和像素/世界单位映射必须作为未来独立能力，不能靠设置 parent 自动获得。

---

