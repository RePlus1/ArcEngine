# 阶段 5.6 步骤 2、3：统一 Transform 与资产迁移

日期：2026-11-25。空间设计输入见 [步骤 1 契约](SPATIAL_FOUNDATION.md)，步骤 1 的源资产、存档、导出包、旧可执行文件与 5.5 性能预算保持原样。

后续格式更新：步骤 4、5 写出场景 v5/Prefab v3，仍兼容本文的 v4/Prefab v2；最新能力及验证见 [摄像机与空间 Sprite](SPATIAL_CAMERA_SPRITES.md)。本文保留步骤 2、3 当时的实现及测试记录。

## 运行时与写入

`TransformComponent` 只保留 `vec3 translation`、`quat rotation`、`vec3 scale` 和父 UUID。局部矩阵为 T×R×S，世界矩阵仍按父先子后组合。实时查询、Full/Reuse 快照与复制/移动缓存沿用 5.5 边界；按值比较增加 Z 和四元数全部分量。直接写组件后，下次实时查询/同步可见；非法数值在求矩阵时诊断，不发布半成品快照。

`Scene::setTransform` 在提交前校验有限值、非零四元数、父实体及完整祖先链，规范化四元数。`setParent` 默认 KeepLocal，新增 KeepWorld；后者先求逆、分解、重组验证，剪切、近零缩放、奇异矩阵和非法层级均保持原 Transform 并返回错误。负缩放分解采用负 X 表示。删除父实体继续删除子树。

位置/缩放允许普通视觉对象使用零值，但要求可逆矩阵的操作拒绝它。纯二维旧 C++ 调用方显式在 XY 边界转换；旧 `rotationRadians` 字段改为 `rotation2D()` / `setRotation2D()` 适配方法，不另外存储一个角度。四元数只保存方向，二维角度读值按等价方向返回，不保存累计旋转圈数；需要累计圈数的脚本应保留独立游戏状态标量。

Lua 二维位置返回值仍为两个，位置/位移只更新 XY，二维缩放只更新 XY；旋转/缩放写入遇到倾斜姿态会诊断失败。Box2D 使用 XY 与绕 Z 旋转，拒绝倾斜刚体，写回保留 Z。这里仅做原二维调用链适配，完整 Lua 三维 API、物理边界 UI 与三维编辑操作仍由步骤 6、7 完成。

后续接口决策（2026-11-25 用户确认）：正式空间 API 统一 Vec3，优先表达 local/world，不增加 position2/position3。`get_local_position()` 返回值副本，`set_local_position(Vec3)` 校验后提交；世界坐标采用对应明确命名。二维控制器可把 Vec2 输入映射到三维平面。步骤 6 先迁移项目内脚本，再弃用旧 XY 入口；当前兼容包装仅用于迁移过渡。

## 场景与 Prefab 格式

场景写出 `ARC_SCENE 4`，Transform 行字段依次为：

```text
transform tx ty tz qx qy qz qw sx sy sz parentUUID-or-none
```

v1/v2/v3 继续读取：位置补 Z=0，缩放补 Z=1，旧弧度转换为绕 Z 的四元数，旧相机保留正交高度、主相机标记与背景色。UUID、资源引用和脚本参数不变。新相机模式及投影参数留在步骤 4；不在这一步写入尚未支持的参数。

Prefab 外层写出 `ARC_PREFAB 2`，内嵌场景 v4；旧外层 v1 继续读取。`instantiateSpatial` 接收三维位置；旧 `instantiate(vec2)` 仅替换根的 XY，保留模板 Z。两种路径都复制全部 TRS 并重映射实体/父 UUID，不重映射资源 UUID。

SceneSerializer 和 Editor 场景保存统一使用原子文件写入。旧文件首次保存时，在原文件旁保留 `.pre-v4`；旧 Prefab 则保留 `.pre-v2`。备份已存在且字节不同时拒绝覆盖，备份失败也不会替换原文件。无效/未来文件头不静默覆盖。中文、空格路径使用原生 filesystem path 拼接后缀。加载失败仍由现有候选场景机制保留原编辑文档；不批量改写 SampleGame 源资产。

存档不随场景格式改版。既有标量 x/y、角度和业务状态继续原意，存档格式及项目 UUID 均不改动；未来三维存档需另行显式版本化。

## 反射、命令与撤销

反射保留旧 `translation`、`rotation`、`scale` 标识，作为 XY/平面兼容属性；新增 `translation3D`、`quaternion`（显示/写入 x,y,z,w）和 `scale3D`。Vector3 属性接通现有 Qt 通用属性编辑器；当前是基础数值入口，步骤 6 再提供角度显示与二维轴锁定。

反射 Command 先在局部候选值上写入，再经 Scene 写入接口验证。新增 `ReparentEntityCommand` 保存挂载前后完整 Transform，Undo/Redo 不重新计算分解结果。Prefab Command 支持 vec3 位置；实例快照和删除恢复都包含全部三维 TRS、层级与 UUID。二维 Gizmo 的起点/终点快照升级为 vec3，既有二维拖拽和撤销不会丢弃 Z。

---

