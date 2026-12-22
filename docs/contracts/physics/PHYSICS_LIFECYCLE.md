# 阶段 5.8 步骤 1：Jolt 接入与双世界生命周期

本文保留步骤 1 的历史范围与验收数据。当前步骤 4、5 已完成，世界开关按用户要求移除，改为两后端默认可用、按组件创建资源；当前契约见 [编辑、转换与导出](../../guides/editor/PHYSICS_EDITING_EXPORT.md)。当前步骤 2、3 的形状、静态网格、查询、平面约束及场景 v10 契约见 [形状与平面模式](PHYSICS_SHAPES_AND_PLANES.md)。

本步只建立依赖、适配边界、世界调度、归属预检和释放闭环。为了实际验证 Jolt 作业、接触及 Transform 写回，包含最小的显式 Box 刚体。其余形状、传感器、过滤、查询、静态网格、平面约束和完整 Inspector 留在步骤 2～4；本步不代表完整三维物理验收。

## 依赖与构建

经用户批准增加 `joltphysics 5.6.0#1`，MIT；使用现有 vcpkg 基线 `8f363bdc11359ede4bc51e5eb32a2617538049c8`，并在 manifest override 中锁定版本。端口源码 SHA512 为 `bc6f2436bef91a6ffd09eee98186be645f6e9a9b3f65a7a645abf00432ac40ada03320c1fe946661817a94eda372cf8d88e4889991cdd25f1c16ecf9a4486677`。依赖计划仅新增 Jolt，其他已安装依赖没有重编。

复用 `x64-windows`、动态 CRT 和 Debug/Release DLL。端口关闭测试、HelloWorld、Samples、Viewer、性能程序、LTO、跨平台确定性、RTTI、C++ 异常、渲染器和 profiler feature；使用单精度。Debug 保留 Jolt 默认断言；Release 不强制开启断言、不生成额外调试符号。保留该锁定端口的 SSE4/AVX/AVX2/F16C/FMA/LZCNT/TZCNT 默认值，AVX512 关闭，因此当前产物需要支持这些指令的 CPU，不能宣称任意 x64 CPU 均可运行。需要更低指令集的分发版本应另行批准依赖构建选项变更。


## 场景与组件契约

`Scene::PhysicsSettings` 保存 Box2D/Jolt 启用项与独立重力；默认仅启用 Box2D。场景格式升级为 v9；v1～v8 缺少世界配置时固定迁移为 Box2D，与未来项目默认值无关。v8 首次升级的原文保存在 `.pre-v9`，更早场景沿用现有 `.pre-v7` 备份规则；备份冲突拒绝覆盖。

已有 RigidBody2D/BoxCollider2D 明确归属 Box2D；新的 RigidBody3D/Collider3D 明确归属 Jolt，不再增加一份可能与组件类型矛盾的后端枚举字段。刚体、碰撞体不可混用后端，引用的世界必须启用，一个 Transform 只接受一个世界的写回。组件、Lua 和序列化不包含原生 BodyID/指针。

RigidBody3D 首版字段是 bodyType（0 静态、1 运动学、2 动态）、linearVelocity（Vec3）、gravityScale；Collider3D 首版只有显式 Box 的完整尺寸。无刚体的 Collider3D 为静态。要求有限的根节点 Transform、正的均匀缩放和合法尺寸；保留 Box2D 原来的根 XY 约束，Z 仍为视觉值。后端切换与世界配置变化须先 Stop，运行中及延迟事务均拒绝转换。

首版组件已通过 C1 注册和版本化持久化入口接通 Scene 深复制、Prefab、删除撤销及通用字段契约，避免生命周期测试使用临时私有组件。C2 的完整编辑/转换界面仍在步骤 4 验收，不因此提前勾选整个 C2。

## 调度、事件与释放

`ArcPhysics` 隐藏 Jolt/Box2D 头文件和句柄，提供 PhysicsWorld2D、PhysicsWorld3D；ProjectScriptRuntime 持有 ScenePhysics。只为启用的世界创建适配器。Box2D native world 保持首次有碰撞体时创建；未启用 Jolt 时不注册 Jolt 类型、不分配模拟器、临时分配器或工作线程。当前 Player 静态链接依赖图仍会加载 Jolt DLL；这里的按需承诺是模拟和作业资源，不是按项目裁剪二进制依赖。

继续使用宿主 1/60 秒固定更新；适配器拒绝非有限值及 `(0, 0.1]` 之外的步长。每步顺序为：脚本 fixed_update → 两世界输入收集及完整预检 → Box2D 推进 → Jolt 推进并等待 Update 的作业屏障 → 两世界 Transform/速度写回 → 汇总并在调用线程派发事件。首版不并行推进两个世界，不保证求解器位置一致或逐帧确定性一致。输入预检失败时两个世界均不推进；原生资源耗尽/Update 容量错误属于运行失败，宿主停止并释放两个世界，不承诺跨求解器回滚已经执行的内部步进。

Jolt 每个启用世界使用最多 4 个 worker（至少 1 个）、8 MiB 临时区及 malloc fallback；初始上限 10000 bodies、65536 body pairs、10240 contact constraints。类型/Factory 注册按活跃世界计数共享，最后一个世界退出才注销。临时内存和线程池为世界独占；Update 同步完成后才销毁池、物理系统和分配器。初版 Box 关闭睡眠以稳定验证接触生命周期，睡眠策略待步骤 2 扩展。

Jolt worker 接触回调只写受互斥保护的引擎 UUID 事件，不读取 Scene、不调用 Lua。对外事件包含 backend 和会话 UUID；两个世界没有共享碰撞或关节对象。Lua 原回调第一个业务参数 other UUID 保持不变，追加第二个业务参数 `source={backend="Box2D"或"Jolt", session="…"}`。旧 Lua 可以忽略额外参数。

事件批次中禁止直接增删 Scene 实体。C++ 使用 `ScenePhysics::defer`，在下一固定边界对候选场景验证后提交；失败保留原场景。Lua Entity.destroy 在整批事件返回后统一执行；Scene.load/Prefab.spawn 沿用运行时请求队列。回调内 Stop 延迟到派发退出并取消剩余事件；重复 Stop 安全，停止/重开会清空事件及请求并更换会话 ID。

切关先验证候选配置、组件与资源，再创建并启动候选的全部世界；成功后才停止旧脚本/音频/世界并移动场景。通过 rebindScene 将已启动世界绑定到宿主稳定 Scene 地址，不在提交后重新分配物理世界。失败保留旧场景继续运行。Play 使用 Scene 深复制，Stop 丢弃运行快照；项目关闭复用同一退出路径。编辑器启动预检失败保留 Edit 模式并保留诊断。

Windows 导出预检同样使用 ScenePhysics。现有 PE 传递依赖收集自动包含 Jolt.dll，其 MIT 文本进入 `ThirdPartyNotices/joltphysics.txt`。当前构建会为单世界包也收集两个后端的二进制依赖；按项目裁剪二进制属于步骤 4，单世界不承担另一世界的模拟开销。

## 验证入口

在现有目录增量构建两个配置后，运行：

```powershell
./tests/physics/Run-Step1Regression.ps1 -Configuration Debug
./tests/physics/Run-Step1Regression.ps1 -Configuration Release
./tests/physics/Run-Step1Native.ps1 -Configuration Debug
./tests/physics/Run-Step1Native.ps1 -Configuration Release
```

回归脚本刷新各配置的 Catch discovery，排除两项会清理目录的旧测试，并保留所有夹具。原生脚本在指定 D 盘 TEMP 中创建独立测试项目（不是构建树），让同位置 Box2D/Jolt 刚体各自落到本世界地面，Lua 验证接触来源和同步位置；Release 还验证中文空格路径、无关工作目录、仅系统 PATH 的独立包，检查 Jolt DLL/许可证及 manifest 文件哈希。所有输出保留，不自动删除目录。

---

