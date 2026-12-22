# Lua API · 0.1.2

由 `scripts/lua_api.py` 生成。[用法与限制](lua/SCRIPTING.md) · [LuaLS 提示](Arc.lua) · [机器清单与补全](lua_api.json)

适用于 Editor Play 和 Player 的实体脚本。ID 为完整调用路径。组件示例的 p 由 `Entity.get_component(id, 类型名)` 返回，使用点调用。参数末尾 ? 表示可选，返回值末尾 ? 表示可能为 nil。≤0.1.1 表示该版本已存在，未追溯首次引入的开发快照。只读字段是宿主提供的值，改写 Lua 副本不会改写引擎。

MaterialKey 可选 `mode`、`base_color`、`emissive`、`metallic`、`roughness`、`normal_scale`、`occlusion`、`toon_bands`、`alpha_mode`、`alpha_cutoff`、`double_sided`、`base_texture`、`normal_texture`、`metallic_roughness_texture`、`occlusion_texture`、`emissive_texture`。

## 全局

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Quaternion(x:number, y:number, z:number, w:number)` | Quaternion | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Quaternion(x, y, z, w)` |
| `Vec3(x:number, y:number, z:number)` | Vec3 | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Vec3(x, y, z)` |
| `params` | table | 只读字段 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 宿主值仅供读取 | `params` |
| `print(...:any)` | void | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `print(...)` |
| `require(name:string)` | any | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `require(name)` |
| `script_instance_id` | string | 只读字段 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 宿主值仅供读取 | `script_instance_id` |

## Animation

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Animation.play(state:string, restart:boolean?)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.play(state, restart)` |
| `Animation.reset_trigger(name:string)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.reset_trigger(name)` |
| `Animation.sample()` | table | 读 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 参数错误抛出 Lua 错误 | `Animation.sample()` |
| `Animation.seek(time:number)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.seek(time)` |
| `Animation.set_bool(name:string, value:boolean)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.set_bool(name, value)` |
| `Animation.set_number(name:string, value:number)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.set_number(name, value)` |
| `Animation.set_paused(paused:boolean)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.set_paused(paused)` |
| `Animation.set_speed(speed:number)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.set_speed(speed)` |
| `Animation.set_time_scale(scale:number)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.set_time_scale(scale)` |
| `Animation.trigger(name:string)` | boolean | 行为 | ≤0.1.1 | 推荐 | 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 | 拒绝返回 false | `Animation.trigger(name)` |

## Audio

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Audio.play(id:string, volume:number, loop:boolean?)` | boolean | 行为 | ≤0.1.1 | 推荐 | 需音频后端及已登记资源 | 拒绝返回 false | `Audio.play(id, volume, loop)` |
| `Audio.set_looping(id:string, loop:boolean)` | boolean | 行为 | ≤0.1.1 | 推荐 | 需音频后端及已登记资源 | 拒绝返回 false | `Audio.set_looping(id, loop)` |
| `Audio.set_volume(id:string, volume:number)` | boolean | 行为 | ≤0.1.1 | 推荐 | 需音频后端及已登记资源 | 拒绝返回 false | `Audio.set_volume(id, volume)` |
| `Audio.stop(id:string)` | boolean | 行为 | ≤0.1.1 | 推荐 | 需音频后端及已登记资源 | 拒绝返回 false | `Audio.stop(id)` |

## Box2D

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Box2D.get_velocity()` | number,number | 读 | ≤0.1.1 | 推荐 | 仅 Box2D | 参数错误抛出 Lua 错误 | `Box2D.get_velocity()` |
| `Box2D.overlap_point_xy(x:number, y:number, filter:table?)` | table | 读 | ≤0.1.1 | 推荐 | 仅 Box2D | 参数错误抛出 Lua 错误 | `Box2D.overlap_point_xy(x, y, filter)` |
| `Box2D.raycast_xy(x:number, y:number, dx:number, dy:number, filter:table?)` | table | 读 | ≤0.1.1 | 推荐 | 仅 Box2D | 参数错误抛出 Lua 错误 | `Box2D.raycast_xy(x, y, dx, dy, filter)` |
| `Box2D.set_velocity(x:number, y:number)` | boolean | 写 | ≤0.1.1 | 推荐 | 仅 Box2D | 拒绝返回 false，保留原值 | `Box2D.set_velocity(x, y)` |

## Character

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Character.jump()` | boolean | 行为 | ≤0.1.1 | 推荐 | Jolt CharacterController | 参数、后端或上下文不符抛出 Lua 错误 | `Character.jump()` |
| `Character.move(intent:Vec3)` | boolean | 行为 | ≤0.1.1 | 推荐 | Jolt CharacterController | 参数、后端或上下文不符抛出 Lua 错误 | `Character.move(intent)` |
| `Character.move_planar(x:number, y:number)` | boolean | 行为 | ≤0.1.1 | 推荐 | Jolt CharacterController | 参数、后端或上下文不符抛出 Lua 错误 | `Character.move_planar(x, y)` |
| `Character.state()` | table | 读 | ≤0.1.1 | 推荐 | Jolt CharacterController | 参数、后端或上下文不符抛出 Lua 错误 | `Character.state()` |
| `Character.teleport(position:Vec3)` | boolean | 行为 | ≤0.1.1 | 推荐 | Jolt CharacterController | 参数、后端或上下文不符抛出 Lua 错误 | `Character.teleport(position)` |

## Component.BoxCollider2D

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.BoxCollider2D.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 需存活目标组件 | 宿主值仅供读取 | `p.entity` |
| `Component.BoxCollider2D.is_trigger()` | boolean | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.is_trigger()` |

## Component.Camera

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.Camera.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 需存活目标组件 | 宿主值仅供读取 | `p.entity` |
| `Component.Camera.get_clipping()` | table? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_clipping()` |
| `Component.Camera.get_orthographic_height()` | number? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_orthographic_height()` |
| `Component.Camera.get_projection()` | integer | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_projection()` |
| `Component.Camera.get_vertical_fov()` | number? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_vertical_fov()` |
| `Component.Camera.set_clipping(near:number, far:number)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_clipping(near, far)` |
| `Component.Camera.set_orthographic_height(value:number)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_orthographic_height(value)` |
| `Component.Camera.set_projection(value:integer)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_projection(value)` |
| `Component.Camera.set_vertical_fov(value:number)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_vertical_fov(value)` |

## Component.Collider3D

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.Collider3D.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 需存活目标组件 | 宿主值仅供读取 | `p.entity` |
| `Component.Collider3D.get_shape()` | integer | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_shape()` |
| `Component.Collider3D.is_trigger()` | boolean | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.is_trigger()` |
| `Component.Collider3D.set_trigger(value:boolean)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_trigger(value)` |

## Component.Light

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.Light.entity` | string | 只读字段 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 宿主值仅供读取 | `p.entity` |
| `Component.Light.get_angles()` | table? | 读 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 无效句柄返回 nil、空值或哨兵 | `p.get_angles()` |
| `Component.Light.get_color()` | RGB? | 读 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 无效句柄返回 nil、空值或哨兵 | `p.get_color()` |
| `Component.Light.get_enabled()` | boolean? | 读 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 无效句柄返回 nil、空值或哨兵 | `p.get_enabled()` |
| `Component.Light.get_intensity()` | number? | 读 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 无效句柄返回 nil、空值或哨兵 | `p.get_intensity()` |
| `Component.Light.get_range()` | number? | 读 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 无效句柄返回 nil、空值或哨兵 | `p.get_range()` |
| `Component.Light.get_type()` | integer? | 读 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 无效句柄返回 nil、空值或哨兵 | `p.get_type()` |
| `Component.Light.set_angles(inner:number, outer:number)` | boolean | 写 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 拒绝返回 false，保留原值 | `p.set_angles(inner, outer)` |
| `Component.Light.set_color(value:RGB)` | boolean | 写 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 拒绝返回 false，保留原值 | `p.set_color(value)` |
| `Component.Light.set_enabled(value:boolean)` | boolean | 写 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 拒绝返回 false，保留原值 | `p.set_enabled(value)` |
| `Component.Light.set_intensity(value:number)` | boolean | 写 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 拒绝返回 false，保留原值 | `p.set_intensity(value)` |
| `Component.Light.set_range(value:number)` | boolean | 写 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 拒绝返回 false，保留原值 | `p.set_range(value)` |
| `Component.Light.set_type(value:integer)` | boolean | 写 | 0.1.2 | 推荐 | 线性 RGB，锥角成对更新 | 拒绝返回 false，保留原值 | `p.set_type(value)` |

## Component.MeshRenderer

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.MeshRenderer.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 槽从 1 开始，限本场景资源 | 宿主值仅供读取 | `p.entity` |
| `Component.MeshRenderer.get_material(slot:integer)` | string? | 读 | 0.1.2 | 推荐 | 槽从 1 开始，限本场景资源 | 无效句柄返回 nil、空值或哨兵 | `p.get_material(slot)` |
| `Component.MeshRenderer.get_parameter(slot:integer, key:MaterialKey)` | any,boolean | 读 | 0.1.2 | 推荐 | 槽从 1 开始，限本场景资源 | 无效句柄返回 nil、空值或哨兵 | `p.get_parameter(slot, key)` |
| `Component.MeshRenderer.is_enabled()` | boolean | 读 | 0.1.2 | 推荐 | 槽从 1 开始，限本场景资源 | 无效句柄返回 nil、空值或哨兵 | `p.is_enabled()` |
| `Component.MeshRenderer.reset_parameter(slot:integer, key:MaterialKey)` | boolean | 写 | 0.1.2 | 推荐 | 槽从 1 开始，限本场景资源 | 拒绝返回 false，保留原值 | `p.reset_parameter(slot, key)` |
| `Component.MeshRenderer.set_enabled(value:boolean)` | boolean | 写 | 0.1.2 | 推荐 | 槽从 1 开始，限本场景资源 | 拒绝返回 false，保留原值 | `p.set_enabled(value)` |
| `Component.MeshRenderer.set_material(slot:integer, id:string)` | boolean | 写 | 0.1.2 | 推荐 | 槽从 1 开始，限本场景资源 | 拒绝返回 false，保留原值 | `p.set_material(1, params.material)` |
| `Component.MeshRenderer.set_parameter(slot:integer, key:MaterialKey, value:any)` | boolean | 写 | 0.1.2 | 推荐 | 槽从 1 开始，限本场景资源 | 拒绝返回 false，保留原值 | `p.set_parameter(1, "roughness", 0.4)` |
| `Component.MeshRenderer.slot_count()` | integer | 读 | 0.1.2 | 推荐 | 槽从 1 开始，限本场景资源 | 无效句柄返回 nil、空值或哨兵 | `p.slot_count()` |

## Component.ProjectComponent

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.ProjectComponent.get(key:string)` | any | 读 | ≤0.1.1 | 推荐 | 项目脚本声明的字段，实例失效后不可写 | 无效句柄返回 nil、空值或哨兵 | `p.get(key)` |
| `Component.ProjectComponent.set(key:string, value:any)` | boolean | 写 | ≤0.1.1 | 推荐 | 项目脚本声明的字段，实例失效后不可写 | 拒绝返回 false，保留原值 | `p.set(key, value)` |

## Component.RigidBody2D

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.RigidBody2D.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 需存活目标组件 | 宿主值仅供读取 | `p.entity` |
| `Component.RigidBody2D.get_velocity()` | Vec3? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_velocity()` |
| `Component.RigidBody2D.set_velocity(x:number, y:number)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_velocity(x, y)` |

## Component.RigidBody3D

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.RigidBody3D.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 需存活目标组件 | 宿主值仅供读取 | `p.entity` |
| `Component.RigidBody3D.get_velocity()` | Vec3? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_velocity()` |
| `Component.RigidBody3D.is_planar()` | boolean | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.is_planar()` |
| `Component.RigidBody3D.set_velocity(value:Vec3)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_velocity(value)` |

## Component.Script

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.Script.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 需存活目标组件 | 宿主值仅供读取 | `p.entity` |
| `Component.Script.is_enabled()` | boolean | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.is_enabled()` |

## Component.Sprite

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.Sprite.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 宿主值仅供读取 | `p.entity` |
| `Component.Sprite.get_material(slot:integer)` | string? | 读 | 0.1.2 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 无效句柄返回 nil、空值或哨兵 | `p.get_material(slot)` |
| `Component.Sprite.get_parameter(slot:integer, key:MaterialKey)` | any,boolean | 读 | 0.1.2 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 无效句柄返回 nil、空值或哨兵 | `p.get_parameter(slot, key)` |
| `Component.Sprite.get_tint()` | RGBA? | 读 | ≤0.1.1 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 无效句柄返回 nil、空值或哨兵 | `p.get_tint()` |
| `Component.Sprite.reset_parameter(slot:integer, key:MaterialKey)` | boolean | 写 | 0.1.2 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 拒绝返回 false，保留原值 | `p.reset_parameter(slot, key)` |
| `Component.Sprite.set_material(slot:integer, id:string)` | boolean | 写 | 0.1.2 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 拒绝返回 false，保留原值 | `p.set_material(1, params.material)` |
| `Component.Sprite.set_parameter(slot:integer, key:MaterialKey, value:any)` | boolean | 写 | 0.1.2 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 拒绝返回 false，保留原值 | `p.set_parameter(1, "roughness", 0.4)` |
| `Component.Sprite.set_tint(r:number, g:number, b:number, a:number)` | boolean | 写 | ≤0.1.1 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 拒绝返回 false，保留原值 | `p.set_tint(r, g, b, a)` |
| `Component.Sprite.slot_count()` | integer | 读 | 0.1.2 | 推荐 | 材质仅槽 1，保留 Sprite 纹理 | 无效句柄返回 nil、空值或哨兵 | `p.slot_count()` |

## Component.Transform

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Component.Transform.entity` | string | 只读字段 | ≤0.1.1 | 推荐 | 需存活目标组件 | 宿主值仅供读取 | `p.entity` |
| `Component.Transform.get_local_euler()` | Vec3? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_local_euler()` |
| `Component.Transform.get_local_position()` | Vec3? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_local_position()` |
| `Component.Transform.get_local_rotation()` | Quaternion? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_local_rotation()` |
| `Component.Transform.get_local_scale()` | Vec3? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_local_scale()` |
| `Component.Transform.get_world_euler()` | Vec3? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_world_euler()` |
| `Component.Transform.get_world_position()` | Vec3? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_world_position()` |
| `Component.Transform.get_world_rotation()` | Quaternion? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_world_rotation()` |
| `Component.Transform.get_world_scale()` | Vec3? | 读 | ≤0.1.1 | 推荐 | 需存活目标组件 | 无效句柄返回 nil、空值或哨兵 | `p.get_world_scale()` |
| `Component.Transform.set_local_euler(value:Vec3)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_local_euler(value)` |
| `Component.Transform.set_local_position(value:Vec3)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_local_position(value)` |
| `Component.Transform.set_local_rotation(value:Quaternion)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_local_rotation(value)` |
| `Component.Transform.set_local_scale(value:Vec3)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_local_scale(value)` |
| `Component.Transform.set_world_euler(value:Vec3)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_world_euler(value)` |
| `Component.Transform.set_world_position(value:Vec3)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_world_position(value)` |
| `Component.Transform.set_world_rotation(value:Quaternion)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_world_rotation(value)` |
| `Component.Transform.set_world_scale(value:Vec3)` | boolean | 写 | ≤0.1.1 | 推荐 | 需存活目标组件 | 拒绝返回 false，保留原值 | `p.set_world_scale(value)` |

## Entity

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Entity.alive(id:string?)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.alive(id)` |
| `Entity.destroy(target:string)` | boolean | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 拒绝返回 false | `Entity.destroy(target)` |
| `Entity.get_component(id:string, name:string, instance:string?)` | table? | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 目标或组件不可用返回 nil | `Entity.get_component(id, name, instance)` |
| `Entity.has_component(nameOrId:string, name:string?)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.has_component(nameOrId, name)` |
| `Entity.id` | string | 只读字段 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 宿主值仅供读取 | `Entity.id` |
| `Entity.name(id:string?)` | string | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.name(id)` |
| `Entity.send(target:string, name:string, data:table?)` | boolean | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 拒绝返回 false | `Entity.send(target, name, data)` |
| `Entity.field(mode:string, id:string, component:string, key:string, value:any?)` | any | 行为 | ≤0.1.1 | 图运行时 | 实体脚本沙箱 | 注册表字段，数组或非法写入抛错 | `Entity.field(mode, id, component, key, value)` |
| `Entity.get_local_euler(id:string)` | Vec3? | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_local_euler | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.get_local_euler(id)` |
| `Entity.get_local_position(id:string)` | Vec3? | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_local_position | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.get_local_position(id)` |
| `Entity.get_local_rotation(id:string)` | Quaternion? | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_local_rotation | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.get_local_rotation(id)` |
| `Entity.get_local_scale(id:string)` | Vec3? | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_local_scale | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.get_local_scale(id)` |
| `Entity.get_world_euler(id:string)` | Vec3? | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_world_euler | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.get_world_euler(id)` |
| `Entity.get_world_position(id:string)` | Vec3? | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_world_position | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.get_world_position(id)` |
| `Entity.get_world_rotation(id:string)` | Quaternion? | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_world_rotation | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.get_world_rotation(id)` |
| `Entity.get_world_scale(id:string)` | Vec3? | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_world_scale | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Entity.get_world_scale(id)` |
| `Entity.set_local_euler(id:string, value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_local_euler | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_local_euler(id, value)` |
| `Entity.set_local_position(id:string, value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_local_position | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_local_position(id, value)` |
| `Entity.set_local_rotation(id:string, value:Quaternion)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_local_rotation | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_local_rotation(id, value)` |
| `Entity.set_local_scale(id:string, value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_local_scale | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_local_scale(id, value)` |
| `Entity.set_sprite_tint(id:string, r:number, g:number, b:number, a:number)` | boolean | 写 | ≤0.1.1 | 兼容 → Component.Sprite.set_tint | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_sprite_tint(id, r, g, b, a)` |
| `Entity.set_world_euler(id:string, value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_world_euler | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_world_euler(id, value)` |
| `Entity.set_world_position(id:string, value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_world_position | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_world_position(id, value)` |
| `Entity.set_world_rotation(id:string, value:Quaternion)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_world_rotation | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_world_rotation(id, value)` |
| `Entity.set_world_scale(id:string, value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_world_scale | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Entity.set_world_scale(id, value)` |

## Events

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Events.publish(name:string, data:table?)` | boolean | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 拒绝返回 false | `Events.publish(name, data)` |
| `Events.subscribe(name:string)` | boolean | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 拒绝返回 false | `Events.subscribe(name)` |
| `Events.unsubscribe(name:string)` | boolean | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 拒绝返回 false | `Events.unsubscribe(name)` |

## Game

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Game.is_paused()` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Game.is_paused()` |
| `Game.pause(paused:boolean)` | boolean | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 拒绝返回 false | `Game.pause(paused)` |

## Input

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Input.get_axis(name:string)` | number | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.get_axis(name)` |
| `Input.is_action_down(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.is_action_down(name)` |
| `Input.is_key_down(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.is_key_down(name)` |
| `Input.is_mouse_button_down(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.is_mouse_button_down(name)` |
| `Input.mouse_delta()` | number,number | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.mouse_delta()` |
| `Input.mouse_position()` | number,number | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.mouse_position()` |
| `Input.mouse_wheel()` | number,number | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.mouse_wheel()` |
| `Input.was_action_pressed(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.was_action_pressed(name)` |
| `Input.was_action_released(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.was_action_released(name)` |
| `Input.was_key_pressed(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.was_key_pressed(name)` |
| `Input.was_key_released(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.was_key_released(name)` |
| `Input.was_mouse_button_pressed(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.was_mouse_button_pressed(name)` |
| `Input.was_mouse_button_released(name:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Input.was_mouse_button_released(name)` |

## Physics

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Physics.overlap_point_world(world:string, point:Vec3, filter:table?)` | table | 读 | ≤0.1.1 | 推荐 | XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt | 参数错误抛出 Lua 错误 | `Physics.overlap_point_world(world, point, filter)` |
| `Physics.raycast_world(world:string, origin:Vec3, delta:Vec3, filter:table?)` | table | 读 | ≤0.1.1 | 推荐 | XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt | 参数错误抛出 Lua 错误 | `Physics.raycast_world(world, origin, delta, filter)` |
| `Physics.get_velocity()` | number,number | 读 | ≤0.1.1 | 兼容 → Box2D.get_velocity | XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt | 参数错误抛出 Lua 错误 | `Physics.get_velocity()` |
| `Physics.overlap_point_xy(x:number, y:number, filter:table?)` | table | 读 | ≤0.1.1 | 兼容 → Box2D.overlap_point_xy | XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt | 参数错误抛出 Lua 错误 | `Physics.overlap_point_xy(x, y, filter)` |
| `Physics.raycast_xy(x:number, y:number, dx:number, dy:number, filter:table?)` | table | 读 | ≤0.1.1 | 兼容 → Box2D.raycast_xy | XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt | 参数错误抛出 Lua 错误 | `Physics.raycast_xy(x, y, dx, dy, filter)` |
| `Physics.set_velocity(x:number, y:number)` | boolean | 写 | ≤0.1.1 | 兼容 → Box2D.set_velocity | XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt | 拒绝返回 false，保留原值 | `Physics.set_velocity(x, y)` |

## Physics2D

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Physics2D.capabilities()` | table | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.capabilities()` |
| `Physics2D.get_backend()` | string | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.get_backend()` |
| `Physics2D.get_body_type()` | integer | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.get_body_type()` |
| `Physics2D.get_filter()` | integer,integer | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.get_filter()` |
| `Physics2D.get_gravity_scale()` | number | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.get_gravity_scale()` |
| `Physics2D.get_velocity()` | number,number | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.get_velocity()` |
| `Physics2D.is_sensor()` | boolean | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.is_sensor()` |
| `Physics2D.overlap_point_xy(x:number, y:number, filter:table?)` | table | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.overlap_point_xy(x, y, filter)` |
| `Physics2D.raycast_xy(x:number, y:number, dx:number, dy:number, filter:table?)` | table | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.raycast_xy(x, y, dx, dy, filter)` |
| `Physics2D.require_capability(capability:string)` | boolean | 读 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.require_capability(capability)` |
| `Physics2D.set_body_type(value:integer)` | boolean | 写 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.set_body_type(value)` |
| `Physics2D.set_filter(category:integer, mask:integer)` | boolean | 写 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.set_filter(category, mask)` |
| `Physics2D.set_gravity_scale(value:number)` | boolean | 写 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.set_gravity_scale(value)` |
| `Physics2D.set_sensor(value:boolean)` | boolean | 写 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.set_sensor(value)` |
| `Physics2D.set_velocity(x:number, y:number)` | boolean | 写 | ≤0.1.1 | 推荐 | Box2D 或平面 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics2D.set_velocity(x, y)` |

## Physics3D

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Physics3D.capabilities()` | table | 读 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.capabilities()` |
| `Physics3D.get_body_type()` | integer | 读 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.get_body_type()` |
| `Physics3D.get_filter()` | integer,integer | 读 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.get_filter()` |
| `Physics3D.get_gravity_scale()` | number | 读 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.get_gravity_scale()` |
| `Physics3D.get_velocity()` | Vec3 | 读 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.get_velocity()` |
| `Physics3D.is_sensor()` | boolean | 读 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.is_sensor()` |
| `Physics3D.overlap_point(point:Vec3, filter:table?)` | table | 读 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.overlap_point(point, filter)` |
| `Physics3D.raycast(origin:Vec3, delta:Vec3, filter:table?)` | table | 读 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.raycast(origin, delta, filter)` |
| `Physics3D.set_body_type(value:integer)` | boolean | 写 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.set_body_type(value)` |
| `Physics3D.set_filter(category:integer, mask:integer)` | boolean | 写 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.set_filter(category, mask)` |
| `Physics3D.set_gravity_scale(value:number)` | boolean | 写 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.set_gravity_scale(value)` |
| `Physics3D.set_sensor(value:boolean)` | boolean | 写 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.set_sensor(value)` |
| `Physics3D.set_velocity(velocity:Vec3)` | boolean | 写 | ≤0.1.1 | 推荐 | 仅 Jolt | 参数、后端或上下文不符抛出 Lua 错误 | `Physics3D.set_velocity(velocity)` |

## Prefab

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Prefab.spawn(id:string, x:number, y:number)` | string | 行为 | ≤0.1.1 | 推荐 | 项目预制体，延迟生成 | 拒绝返回空串 | `Prefab.spawn(id, x, y)` |

## Replay

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Replay.external(key:string)` | string? | 读 | ≤0.1.1 | 推荐 | 仅录制或回放，需宿主 external 数据 | 不可用返回 nil | `Replay.external(key)` |

## Save

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Save.exists(slot:string)` | boolean | 读 | ≤0.1.1 | 推荐 | 项目存档服务 | 参数错误抛出 Lua 错误 | `Save.exists(slot)` |
| `Save.load(slot:string)` | table?,string | 读 | ≤0.1.1 | 推荐 | 项目存档服务 | 失败见第二返回值 | `Save.load(slot)` |
| `Save.write(slot:string, values:table)` | boolean,string | 行为 | ≤0.1.1 | 推荐 | 项目存档服务 | 拒绝返回 false | `Save.write(slot, values)` |

## Scene

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Scene.emit_system_event(topic:string, payload:string)` | boolean | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 拒绝返回 false | `Scene.emit_system_event(topic, payload)` |
| `Scene.load(id:string)` | boolean | 行为 | ≤0.1.1 | 推荐 | 实体脚本沙箱 | 拒绝返回 false | `Scene.load(id)` |
| `Scene.get_camera_projection(id:string)` | integer | 读 | ≤0.1.1 | 兼容 → Component.Camera.get_projection | 实体脚本沙箱 | 参数错误抛出 Lua 错误 | `Scene.get_camera_projection(id)` |
| `Scene.set_camera_projection(id:string, mode:integer)` | boolean | 写 | ≤0.1.1 | 兼容 → Component.Camera.set_projection | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Scene.set_camera_projection(id, mode)` |
| `Scene.set_sprite_tint(id:string, r:number, g:number, b:number, a:number)` | boolean | 写 | ≤0.1.1 | 兼容 → Component.Sprite.set_tint | 实体脚本沙箱 | 拒绝返回 false，保留原值 | `Scene.set_sprite_tint(id, r, g, b, a)` |

## Scene.environment

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Scene.environment.get_ambient_color()` | RGB | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_ambient_color()` |
| `Scene.environment.get_ambient_intensity()` | number | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_ambient_intensity()` |
| `Scene.environment.get_background_color()` | RGB | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_background_color()` |
| `Scene.environment.get_exposure_ev()` | number | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_exposure_ev()` |
| `Scene.environment.get_ibl_intensity()` | number | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_ibl_intensity()` |
| `Scene.environment.get_ibl_rotation()` | number | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_ibl_rotation()` |
| `Scene.environment.get_ibl_sync()` | boolean | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_ibl_sync()` |
| `Scene.environment.get_ibl_texture()` | string | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_ibl_texture()` |
| `Scene.environment.get_shadow_bias()` | number | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_shadow_bias()` |
| `Scene.environment.get_shadow_distance()` | number | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_shadow_distance()` |
| `Scene.environment.get_skybox_rotation()` | number | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_skybox_rotation()` |
| `Scene.environment.get_skybox_texture()` | string | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_skybox_texture()` |
| `Scene.environment.get_source()` | string | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_source()` |
| `Scene.environment.get_tone_mapping()` | string | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.get_tone_mapping()` |
| `Scene.environment.is_background_overridden()` | boolean | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.is_background_overridden()` |
| `Scene.environment.is_enabled()` | boolean | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.is_enabled()` |
| `Scene.environment.is_shadow_enabled()` | boolean | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.is_shadow_enabled()` |
| `Scene.environment.is_skybox_enabled()` | boolean | 读 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 失效场景抛错 | `Scene.environment.is_skybox_enabled()` |
| `Scene.environment.set_ambient_color(r:number, g:number, b:number)` | boolean,string | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_ambient_color(r, g, b)` |
| `Scene.environment.set_ambient_intensity(value:number)` | boolean,string | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_ambient_intensity(value)` |
| `Scene.environment.set_background_color(r:number, g:number, b:number)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_background_color(r, g, b)` |
| `Scene.environment.set_background_override(enabled:boolean)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_background_override(enabled)` |
| `Scene.environment.set_enabled(value:boolean)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_enabled(value)` |
| `Scene.environment.set_exposure_ev(value:number)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_exposure_ev(value)` |
| `Scene.environment.set_ibl_intensity(value:number)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_ibl_intensity(value)` |
| `Scene.environment.set_ibl_rotation(value:number)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_ibl_rotation(value)` |
| `Scene.environment.set_ibl_sync(value:boolean)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_ibl_sync(value)` |
| `Scene.environment.set_shadow_bias(value:number)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_shadow_bias(value)` |
| `Scene.environment.set_shadow_distance(value:number)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_shadow_distance(value)` |
| `Scene.environment.set_shadow_enabled(value:boolean)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_shadow_enabled(value)` |
| `Scene.environment.set_skybox_enabled(value:boolean)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_skybox_enabled(value)` |
| `Scene.environment.set_skybox_rotation(value:number)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_skybox_rotation(value)` |
| `Scene.environment.set_source(value:string)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_source(value)` |
| `Scene.environment.set_tone_mapping(value:string)` | boolean | 写 | 0.1.2 | 推荐 | 运行场景，纹理 ID 只读 | 无效输入返回 false，失效场景抛错 | `Scene.environment.set_tone_mapping(value)` |

## Task

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Task.cancel(id:integer)` | boolean | 行为 | ≤0.1.1 | 推荐 | 当前实例协程，等待只在任务内使用 | 参数、后端或上下文不符抛出 Lua 错误 | `Task.cancel(id)` |
| `Task.spawn(fn:function)` | integer | 行为 | ≤0.1.1 | 推荐 | 当前实例协程，等待只在任务内使用 | 参数、后端或上下文不符抛出 Lua 错误 | `Task.spawn(fn)` |
| `Task.wait_frames(count:integer)` | void | 行为 | ≤0.1.1 | 推荐 | 当前实例协程，等待只在任务内使用 | 参数、后端或上下文不符抛出 Lua 错误 | `Task.wait_frames(count)` |
| `Task.wait_seconds(seconds:number)` | void | 行为 | ≤0.1.1 | 推荐 | 当前实例协程，等待只在任务内使用 | 参数、后端或上下文不符抛出 Lua 错误 | `Task.wait_seconds(seconds)` |

## Transform

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `Transform.get_local_euler()` | Vec3 | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_local_euler | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.get_local_euler()` |
| `Transform.get_local_position()` | Vec3 | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_local_position | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.get_local_position()` |
| `Transform.get_local_rotation()` | Quaternion | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_local_rotation | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.get_local_rotation()` |
| `Transform.get_local_scale()` | Vec3 | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_local_scale | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.get_local_scale()` |
| `Transform.get_world_euler()` | Vec3 | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_world_euler | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.get_world_euler()` |
| `Transform.get_world_position()` | Vec3 | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_world_position | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.get_world_position()` |
| `Transform.get_world_rotation()` | Quaternion | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_world_rotation | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.get_world_rotation()` |
| `Transform.get_world_scale()` | Vec3 | 读 | ≤0.1.1 | 快捷 → Component.Transform.get_world_scale | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.get_world_scale()` |
| `Transform.set_local_euler(value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_local_euler | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.set_local_euler(value)` |
| `Transform.set_local_position(value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_local_position | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.set_local_position(value)` |
| `Transform.set_local_rotation(value:Quaternion)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_local_rotation | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.set_local_rotation(value)` |
| `Transform.set_local_scale(value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_local_scale | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.set_local_scale(value)` |
| `Transform.set_world_euler(value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_world_euler | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.set_world_euler(value)` |
| `Transform.set_world_position(value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_world_position | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.set_world_position(value)` |
| `Transform.set_world_rotation(value:Quaternion)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_world_rotation | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.set_world_rotation(value)` |
| `Transform.set_world_scale(value:Vec3)` | boolean | 写 | ≤0.1.1 | 快捷 → Component.Transform.set_world_scale | 实体脚本沙箱 | 参数、后端或上下文不符抛出 Lua 错误 | `Transform.set_world_scale(value)` |

## UI

| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `UI.button(id:string, text:string, x:number, y:number, w:number, h:number, enabled:boolean?)` | boolean | 行为 | ≤0.1.1 | 推荐 | 仅 on_ui，有绘制预算 | 参数、后端或上下文不符抛出 Lua 错误 | `UI.button(id, text, x, y, w, h, enabled)` |
| `UI.label(text:string, x:number, y:number, scale:number?)` | void | 行为 | ≤0.1.1 | 推荐 | 仅 on_ui，有绘制预算 | 参数、后端或上下文不符抛出 Lua 错误 | `UI.label(text, x, y, scale)` |
| `UI.panel(x:number, y:number, w:number, h:number)` | void | 行为 | ≤0.1.1 | 推荐 | 仅 on_ui，有绘制预算 | 参数、后端或上下文不符抛出 Lua 错误 | `UI.panel(x, y, w, h)` |
