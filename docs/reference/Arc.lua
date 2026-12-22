---@meta
-- Generated for LuaLS. Do not execute.
---@class Vec3
---@field x number
---@field y number
---@field z number
---@class Quaternion: Vec3
---@field w number
---@class RGB
---@field r number
---@field g number
---@field b number
---@class RGBA: RGB
---@field a number
---@alias MaterialKey 'mode'|'base_color'|'emissive'|'metallic'|'roughness'|'normal_scale'|'occlusion'|'toon_bands'|'alpha_mode'|'alpha_cutoff'|'double_sided'|'base_texture'|'normal_texture'|'metallic_roughness_texture'|'occlusion_texture'|'emissive_texture'
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param x number
---@param y number
---@param z number
---@param w number
---@return Quaternion
function Quaternion(x, y, z, w) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param x number
---@param y number
---@param z number
---@return Vec3
function Vec3(x, y, z) end
---推荐 · 实体脚本沙箱 · 宿主值仅供读取
---@type table
params = nil
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param ... any
function print(...) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return any
function require(name) end
---推荐 · 实体脚本沙箱 · 宿主值仅供读取
---@type string
script_instance_id = nil

---@class Animation
Animation = {}
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param state string
---@param restart? boolean
---@return boolean
function Animation.play(state, restart) end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param name string
---@return boolean
function Animation.reset_trigger(name) end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 参数错误抛出 Lua 错误
---@return table
function Animation.sample() end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param time number
---@return boolean
function Animation.seek(time) end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param name string
---@param value boolean
---@return boolean
function Animation.set_bool(name, value) end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param name string
---@param value number
---@return boolean
function Animation.set_number(name, value) end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param paused boolean
---@return boolean
function Animation.set_paused(paused) end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param speed number
---@return boolean
function Animation.set_speed(speed) end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param scale number
---@return boolean
function Animation.set_time_scale(scale) end
---推荐 · 动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图 · 拒绝返回 false
---@param name string
---@return boolean
function Animation.trigger(name) end

---@class Audio
Audio = {}
---推荐 · 需音频后端及已登记资源 · 拒绝返回 false
---@param id string
---@param volume number
---@param loop? boolean
---@return boolean
function Audio.play(id, volume, loop) end
---推荐 · 需音频后端及已登记资源 · 拒绝返回 false
---@param id string
---@param loop boolean
---@return boolean
function Audio.set_looping(id, loop) end
---推荐 · 需音频后端及已登记资源 · 拒绝返回 false
---@param id string
---@param volume number
---@return boolean
function Audio.set_volume(id, volume) end
---推荐 · 需音频后端及已登记资源 · 拒绝返回 false
---@param id string
---@return boolean
function Audio.stop(id) end

---@class Box2D
Box2D = {}
---推荐 · 仅 Box2D · 参数错误抛出 Lua 错误
---@return number,number
function Box2D.get_velocity() end
---推荐 · 仅 Box2D · 参数错误抛出 Lua 错误
---@param x number
---@param y number
---@param filter? table
---@return table
function Box2D.overlap_point_xy(x, y, filter) end
---推荐 · 仅 Box2D · 参数错误抛出 Lua 错误
---@param x number
---@param y number
---@param dx number
---@param dy number
---@param filter? table
---@return table
function Box2D.raycast_xy(x, y, dx, dy, filter) end
---推荐 · 仅 Box2D · 拒绝返回 false，保留原值
---@param x number
---@param y number
---@return boolean
function Box2D.set_velocity(x, y) end

---@class Character
Character = {}
---推荐 · Jolt CharacterController · 参数、后端或上下文不符抛出 Lua 错误
---@return boolean
function Character.jump() end
---推荐 · Jolt CharacterController · 参数、后端或上下文不符抛出 Lua 错误
---@param intent Vec3
---@return boolean
function Character.move(intent) end
---推荐 · Jolt CharacterController · 参数、后端或上下文不符抛出 Lua 错误
---@param x number
---@param y number
---@return boolean
function Character.move_planar(x, y) end
---推荐 · Jolt CharacterController · 参数、后端或上下文不符抛出 Lua 错误
---@return table
function Character.state() end
---推荐 · Jolt CharacterController · 参数、后端或上下文不符抛出 Lua 错误
---@param position Vec3
---@return boolean
function Character.teleport(position) end

---@class ArcBoxCollider2D
ArcBoxCollider2D = {}
---推荐 · 需存活目标组件 · 宿主值仅供读取
---@type string
ArcBoxCollider2D.entity = nil
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return boolean
function ArcBoxCollider2D.is_trigger() end

---@class ArcCamera
ArcCamera = {}
---推荐 · 需存活目标组件 · 宿主值仅供读取
---@type string
ArcCamera.entity = nil
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return table?
function ArcCamera.get_clipping() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return number?
function ArcCamera.get_orthographic_height() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return integer
function ArcCamera.get_projection() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return number?
function ArcCamera.get_vertical_fov() end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param near number
---@param far number
---@return boolean
function ArcCamera.set_clipping(near, far) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value number
---@return boolean
function ArcCamera.set_orthographic_height(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value integer
---@return boolean
function ArcCamera.set_projection(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value number
---@return boolean
function ArcCamera.set_vertical_fov(value) end

---@class ArcCollider3D
ArcCollider3D = {}
---推荐 · 需存活目标组件 · 宿主值仅供读取
---@type string
ArcCollider3D.entity = nil
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return integer
function ArcCollider3D.get_shape() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return boolean
function ArcCollider3D.is_trigger() end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value boolean
---@return boolean
function ArcCollider3D.set_trigger(value) end

---@class ArcLight
ArcLight = {}
---推荐 · 线性 RGB，锥角成对更新 · 宿主值仅供读取
---@type string
ArcLight.entity = nil
---推荐 · 线性 RGB，锥角成对更新 · 无效句柄返回 nil、空值或哨兵
---@return table?
function ArcLight.get_angles() end
---推荐 · 线性 RGB，锥角成对更新 · 无效句柄返回 nil、空值或哨兵
---@return RGB?
function ArcLight.get_color() end
---推荐 · 线性 RGB，锥角成对更新 · 无效句柄返回 nil、空值或哨兵
---@return boolean?
function ArcLight.get_enabled() end
---推荐 · 线性 RGB，锥角成对更新 · 无效句柄返回 nil、空值或哨兵
---@return number?
function ArcLight.get_intensity() end
---推荐 · 线性 RGB，锥角成对更新 · 无效句柄返回 nil、空值或哨兵
---@return number?
function ArcLight.get_range() end
---推荐 · 线性 RGB，锥角成对更新 · 无效句柄返回 nil、空值或哨兵
---@return integer?
function ArcLight.get_type() end
---推荐 · 线性 RGB，锥角成对更新 · 拒绝返回 false，保留原值
---@param inner number
---@param outer number
---@return boolean
function ArcLight.set_angles(inner, outer) end
---推荐 · 线性 RGB，锥角成对更新 · 拒绝返回 false，保留原值
---@param value RGB
---@return boolean
function ArcLight.set_color(value) end
---推荐 · 线性 RGB，锥角成对更新 · 拒绝返回 false，保留原值
---@param value boolean
---@return boolean
function ArcLight.set_enabled(value) end
---推荐 · 线性 RGB，锥角成对更新 · 拒绝返回 false，保留原值
---@param value number
---@return boolean
function ArcLight.set_intensity(value) end
---推荐 · 线性 RGB，锥角成对更新 · 拒绝返回 false，保留原值
---@param value number
---@return boolean
function ArcLight.set_range(value) end
---推荐 · 线性 RGB，锥角成对更新 · 拒绝返回 false，保留原值
---@param value integer
---@return boolean
function ArcLight.set_type(value) end

---@class ArcMeshRenderer
ArcMeshRenderer = {}
---推荐 · 槽从 1 开始，限本场景资源 · 宿主值仅供读取
---@type string
ArcMeshRenderer.entity = nil
---推荐 · 槽从 1 开始，限本场景资源 · 无效句柄返回 nil、空值或哨兵
---@param slot integer
---@return string?
function ArcMeshRenderer.get_material(slot) end
---推荐 · 槽从 1 开始，限本场景资源 · 无效句柄返回 nil、空值或哨兵
---@param slot integer
---@param key MaterialKey
---@return any,boolean
function ArcMeshRenderer.get_parameter(slot, key) end
---推荐 · 槽从 1 开始，限本场景资源 · 无效句柄返回 nil、空值或哨兵
---@return boolean
function ArcMeshRenderer.is_enabled() end
---推荐 · 槽从 1 开始，限本场景资源 · 拒绝返回 false，保留原值
---@param slot integer
---@param key MaterialKey
---@return boolean
function ArcMeshRenderer.reset_parameter(slot, key) end
---推荐 · 槽从 1 开始，限本场景资源 · 拒绝返回 false，保留原值
---@param value boolean
---@return boolean
function ArcMeshRenderer.set_enabled(value) end
---推荐 · 槽从 1 开始，限本场景资源 · 拒绝返回 false，保留原值
---@param slot integer
---@param id string
---@return boolean
function ArcMeshRenderer.set_material(slot, id) end
---推荐 · 槽从 1 开始，限本场景资源 · 拒绝返回 false，保留原值
---@param slot integer
---@param key MaterialKey
---@param value any
---@return boolean
function ArcMeshRenderer.set_parameter(slot, key, value) end
---推荐 · 槽从 1 开始，限本场景资源 · 无效句柄返回 nil、空值或哨兵
---@return integer
function ArcMeshRenderer.slot_count() end

---@class ArcProjectComponent
ArcProjectComponent = {}
---推荐 · 项目脚本声明的字段，实例失效后不可写 · 无效句柄返回 nil、空值或哨兵
---@param key string
---@return any
function ArcProjectComponent.get(key) end
---推荐 · 项目脚本声明的字段，实例失效后不可写 · 拒绝返回 false，保留原值
---@param key string
---@param value any
---@return boolean
function ArcProjectComponent.set(key, value) end

---@class ArcRigidBody2D
ArcRigidBody2D = {}
---推荐 · 需存活目标组件 · 宿主值仅供读取
---@type string
ArcRigidBody2D.entity = nil
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Vec3?
function ArcRigidBody2D.get_velocity() end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param x number
---@param y number
---@return boolean
function ArcRigidBody2D.set_velocity(x, y) end

---@class ArcRigidBody3D
ArcRigidBody3D = {}
---推荐 · 需存活目标组件 · 宿主值仅供读取
---@type string
ArcRigidBody3D.entity = nil
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Vec3?
function ArcRigidBody3D.get_velocity() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return boolean
function ArcRigidBody3D.is_planar() end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Vec3
---@return boolean
function ArcRigidBody3D.set_velocity(value) end

---@class ArcScript
ArcScript = {}
---推荐 · 需存活目标组件 · 宿主值仅供读取
---@type string
ArcScript.entity = nil
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return boolean
function ArcScript.is_enabled() end

---@class ArcSprite
ArcSprite = {}
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 宿主值仅供读取
---@type string
ArcSprite.entity = nil
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 无效句柄返回 nil、空值或哨兵
---@param slot integer
---@return string?
function ArcSprite.get_material(slot) end
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 无效句柄返回 nil、空值或哨兵
---@param slot integer
---@param key MaterialKey
---@return any,boolean
function ArcSprite.get_parameter(slot, key) end
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 无效句柄返回 nil、空值或哨兵
---@return RGBA?
function ArcSprite.get_tint() end
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 拒绝返回 false，保留原值
---@param slot integer
---@param key MaterialKey
---@return boolean
function ArcSprite.reset_parameter(slot, key) end
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 拒绝返回 false，保留原值
---@param slot integer
---@param id string
---@return boolean
function ArcSprite.set_material(slot, id) end
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 拒绝返回 false，保留原值
---@param slot integer
---@param key MaterialKey
---@param value any
---@return boolean
function ArcSprite.set_parameter(slot, key, value) end
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 拒绝返回 false，保留原值
---@param r number
---@param g number
---@param b number
---@param a number
---@return boolean
function ArcSprite.set_tint(r, g, b, a) end
---推荐 · 材质仅槽 1，保留 Sprite 纹理 · 无效句柄返回 nil、空值或哨兵
---@return integer
function ArcSprite.slot_count() end

---@class ArcTransform
ArcTransform = {}
---推荐 · 需存活目标组件 · 宿主值仅供读取
---@type string
ArcTransform.entity = nil
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Vec3?
function ArcTransform.get_local_euler() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Vec3?
function ArcTransform.get_local_position() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Quaternion?
function ArcTransform.get_local_rotation() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Vec3?
function ArcTransform.get_local_scale() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Vec3?
function ArcTransform.get_world_euler() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Vec3?
function ArcTransform.get_world_position() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Quaternion?
function ArcTransform.get_world_rotation() end
---推荐 · 需存活目标组件 · 无效句柄返回 nil、空值或哨兵
---@return Vec3?
function ArcTransform.get_world_scale() end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Vec3
---@return boolean
function ArcTransform.set_local_euler(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Vec3
---@return boolean
function ArcTransform.set_local_position(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Quaternion
---@return boolean
function ArcTransform.set_local_rotation(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Vec3
---@return boolean
function ArcTransform.set_local_scale(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Vec3
---@return boolean
function ArcTransform.set_world_euler(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Vec3
---@return boolean
function ArcTransform.set_world_position(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Quaternion
---@return boolean
function ArcTransform.set_world_rotation(value) end
---推荐 · 需存活目标组件 · 拒绝返回 false，保留原值
---@param value Vec3
---@return boolean
function ArcTransform.set_world_scale(value) end

---@class Entity
Entity = {}
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id? string
---@return boolean
function Entity.alive(id) end
---推荐 · 实体脚本沙箱 · 拒绝返回 false
---@param target string
---@return boolean
function Entity.destroy(target) end
---推荐 · 实体脚本沙箱 · 目标或组件不可用返回 nil
---@overload fun(id:string, name:'Transform'): ArcTransform?
---@overload fun(id:string, name:'Sprite'): ArcSprite?
---@overload fun(id:string, name:'Camera'): ArcCamera?
---@overload fun(id:string, name:'Light'): ArcLight?
---@overload fun(id:string, name:'MeshRenderer'): ArcMeshRenderer?
---@overload fun(id:string, name:'RigidBody2D'): ArcRigidBody2D?
---@overload fun(id:string, name:'BoxCollider2D'): ArcBoxCollider2D?
---@overload fun(id:string, name:'RigidBody3D'): ArcRigidBody3D?
---@overload fun(id:string, name:'Collider3D'): ArcCollider3D?
---@overload fun(id:string, name:'Script'): ArcScript?
---@param id string
---@param name string
---@param instance? string
---@return table?
function Entity.get_component(id, name, instance) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@overload fun(name:string): boolean
---@param nameOrId string
---@param name? string
---@return boolean
function Entity.has_component(nameOrId, name) end
---推荐 · 实体脚本沙箱 · 宿主值仅供读取
---@type string
Entity.id = nil
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id? string
---@return string
function Entity.name(id) end
---推荐 · 实体脚本沙箱 · 拒绝返回 false
---@param target string
---@param name string
---@param data? table
---@return boolean
function Entity.send(target, name, data) end
---图运行时 · 实体脚本沙箱 · 注册表字段，数组或非法写入抛错
---@param mode string
---@param id string
---@param component string
---@param key string
---@param value? any
---@return any
function Entity.field(mode, id, component, key, value) end
---快捷 → Component.Transform.get_local_euler · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return Vec3?
function Entity.get_local_euler(id) end
---快捷 → Component.Transform.get_local_position · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return Vec3?
function Entity.get_local_position(id) end
---快捷 → Component.Transform.get_local_rotation · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return Quaternion?
function Entity.get_local_rotation(id) end
---快捷 → Component.Transform.get_local_scale · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return Vec3?
function Entity.get_local_scale(id) end
---快捷 → Component.Transform.get_world_euler · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return Vec3?
function Entity.get_world_euler(id) end
---快捷 → Component.Transform.get_world_position · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return Vec3?
function Entity.get_world_position(id) end
---快捷 → Component.Transform.get_world_rotation · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return Quaternion?
function Entity.get_world_rotation(id) end
---快捷 → Component.Transform.get_world_scale · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return Vec3?
function Entity.get_world_scale(id) end
---快捷 → Component.Transform.set_local_euler · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param value Vec3
---@return boolean
function Entity.set_local_euler(id, value) end
---快捷 → Component.Transform.set_local_position · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param value Vec3
---@return boolean
function Entity.set_local_position(id, value) end
---快捷 → Component.Transform.set_local_rotation · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param value Quaternion
---@return boolean
function Entity.set_local_rotation(id, value) end
---快捷 → Component.Transform.set_local_scale · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param value Vec3
---@return boolean
function Entity.set_local_scale(id, value) end
---兼容 → Component.Sprite.set_tint · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param r number
---@param g number
---@param b number
---@param a number
---@return boolean
function Entity.set_sprite_tint(id, r, g, b, a) end
---快捷 → Component.Transform.set_world_euler · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param value Vec3
---@return boolean
function Entity.set_world_euler(id, value) end
---快捷 → Component.Transform.set_world_position · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param value Vec3
---@return boolean
function Entity.set_world_position(id, value) end
---快捷 → Component.Transform.set_world_rotation · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param value Quaternion
---@return boolean
function Entity.set_world_rotation(id, value) end
---快捷 → Component.Transform.set_world_scale · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param value Vec3
---@return boolean
function Entity.set_world_scale(id, value) end

---@class Events
Events = {}
---推荐 · 实体脚本沙箱 · 拒绝返回 false
---@param name string
---@param data? table
---@return boolean
function Events.publish(name, data) end
---推荐 · 实体脚本沙箱 · 拒绝返回 false
---@param name string
---@return boolean
function Events.subscribe(name) end
---推荐 · 实体脚本沙箱 · 拒绝返回 false
---@param name string
---@return boolean
function Events.unsubscribe(name) end

---@class Game
Game = {}
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@return boolean
function Game.is_paused() end
---推荐 · 实体脚本沙箱 · 拒绝返回 false
---@param paused boolean
---@return boolean
function Game.pause(paused) end

---@class Input
Input = {}
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return number
function Input.get_axis(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.is_action_down(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.is_key_down(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.is_mouse_button_down(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@return number,number
function Input.mouse_delta() end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@return number,number
function Input.mouse_position() end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@return number,number
function Input.mouse_wheel() end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.was_action_pressed(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.was_action_released(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.was_key_pressed(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.was_key_released(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.was_mouse_button_pressed(name) end
---推荐 · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param name string
---@return boolean
function Input.was_mouse_button_released(name) end

---@class Physics
Physics = {}
---推荐 · XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt · 参数错误抛出 Lua 错误
---@param world string
---@param point Vec3
---@param filter? table
---@return table
function Physics.overlap_point_world(world, point, filter) end
---推荐 · XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt · 参数错误抛出 Lua 错误
---@param world string
---@param origin Vec3
---@param delta Vec3
---@param filter? table
---@return table
function Physics.raycast_world(world, origin, delta, filter) end
---兼容 → Box2D.get_velocity · XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt · 参数错误抛出 Lua 错误
---@return number,number
function Physics.get_velocity() end
---兼容 → Box2D.overlap_point_xy · XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt · 参数错误抛出 Lua 错误
---@param x number
---@param y number
---@param filter? table
---@return table
function Physics.overlap_point_xy(x, y, filter) end
---兼容 → Box2D.raycast_xy · XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt · 参数错误抛出 Lua 错误
---@param x number
---@param y number
---@param dx number
---@param dy number
---@param filter? table
---@return table
function Physics.raycast_xy(x, y, dx, dy, filter) end
---兼容 → Box2D.set_velocity · XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt · 拒绝返回 false，保留原值
---@param x number
---@param y number
---@return boolean
function Physics.set_velocity(x, y) end

---@class Physics2D
Physics2D = {}
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return table
function Physics2D.capabilities() end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return string
function Physics2D.get_backend() end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return integer
function Physics2D.get_body_type() end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return integer,integer
function Physics2D.get_filter() end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return number
function Physics2D.get_gravity_scale() end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return number,number
function Physics2D.get_velocity() end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return boolean
function Physics2D.is_sensor() end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param x number
---@param y number
---@param filter? table
---@return table
function Physics2D.overlap_point_xy(x, y, filter) end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param x number
---@param y number
---@param dx number
---@param dy number
---@param filter? table
---@return table
function Physics2D.raycast_xy(x, y, dx, dy, filter) end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param capability string
---@return boolean
function Physics2D.require_capability(capability) end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param value integer
---@return boolean
function Physics2D.set_body_type(value) end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param category integer
---@param mask integer
---@return boolean
function Physics2D.set_filter(category, mask) end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param value number
---@return boolean
function Physics2D.set_gravity_scale(value) end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param value boolean
---@return boolean
function Physics2D.set_sensor(value) end
---推荐 · Box2D 或平面 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param x number
---@param y number
---@return boolean
function Physics2D.set_velocity(x, y) end

---@class Physics3D
Physics3D = {}
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return table
function Physics3D.capabilities() end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return integer
function Physics3D.get_body_type() end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return integer,integer
function Physics3D.get_filter() end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return number
function Physics3D.get_gravity_scale() end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return Vec3
function Physics3D.get_velocity() end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@return boolean
function Physics3D.is_sensor() end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param point Vec3
---@param filter? table
---@return table
function Physics3D.overlap_point(point, filter) end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param origin Vec3
---@param delta Vec3
---@param filter? table
---@return table
function Physics3D.raycast(origin, delta, filter) end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param value integer
---@return boolean
function Physics3D.set_body_type(value) end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param category integer
---@param mask integer
---@return boolean
function Physics3D.set_filter(category, mask) end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param value number
---@return boolean
function Physics3D.set_gravity_scale(value) end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param value boolean
---@return boolean
function Physics3D.set_sensor(value) end
---推荐 · 仅 Jolt · 参数、后端或上下文不符抛出 Lua 错误
---@param velocity Vec3
---@return boolean
function Physics3D.set_velocity(velocity) end

---@class Prefab
Prefab = {}
---推荐 · 项目预制体，延迟生成 · 拒绝返回空串
---@param id string
---@param x number
---@param y number
---@return string
function Prefab.spawn(id, x, y) end

---@class Replay
Replay = {}
---推荐 · 仅录制或回放，需宿主 external 数据 · 不可用返回 nil
---@param key string
---@return string?
function Replay.external(key) end

---@class Save
Save = {}
---推荐 · 项目存档服务 · 参数错误抛出 Lua 错误
---@param slot string
---@return boolean
function Save.exists(slot) end
---推荐 · 项目存档服务 · 失败见第二返回值
---@param slot string
---@return table?,string
function Save.load(slot) end
---推荐 · 项目存档服务 · 拒绝返回 false
---@param slot string
---@param values table
---@return boolean,string
function Save.write(slot, values) end

---@class Scene
Scene = {}
---推荐 · 实体脚本沙箱 · 拒绝返回 false
---@param topic string
---@param payload string
---@return boolean
function Scene.emit_system_event(topic, payload) end
---推荐 · 实体脚本沙箱 · 拒绝返回 false
---@param id string
---@return boolean
function Scene.load(id) end
---兼容 → Component.Camera.get_projection · 实体脚本沙箱 · 参数错误抛出 Lua 错误
---@param id string
---@return integer
function Scene.get_camera_projection(id) end
---兼容 → Component.Camera.set_projection · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param mode integer
---@return boolean
function Scene.set_camera_projection(id, mode) end
---兼容 → Component.Sprite.set_tint · 实体脚本沙箱 · 拒绝返回 false，保留原值
---@param id string
---@param r number
---@param g number
---@param b number
---@param a number
---@return boolean
function Scene.set_sprite_tint(id, r, g, b, a) end

---@class Scene_environment
Scene.environment = {}
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return RGB
function Scene.environment.get_ambient_color() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return number
function Scene.environment.get_ambient_intensity() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return RGB
function Scene.environment.get_background_color() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return number
function Scene.environment.get_exposure_ev() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return number
function Scene.environment.get_ibl_intensity() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return number
function Scene.environment.get_ibl_rotation() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return boolean
function Scene.environment.get_ibl_sync() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return string
function Scene.environment.get_ibl_texture() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return number
function Scene.environment.get_shadow_bias() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return number
function Scene.environment.get_shadow_distance() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return number
function Scene.environment.get_skybox_rotation() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return string
function Scene.environment.get_skybox_texture() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return string
function Scene.environment.get_source() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return string
function Scene.environment.get_tone_mapping() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return boolean
function Scene.environment.is_background_overridden() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return boolean
function Scene.environment.is_enabled() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return boolean
function Scene.environment.is_shadow_enabled() end
---推荐 · 运行场景，纹理 ID 只读 · 失效场景抛错
---@return boolean
function Scene.environment.is_skybox_enabled() end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param r number
---@param g number
---@param b number
---@return boolean,string
function Scene.environment.set_ambient_color(r, g, b) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value number
---@return boolean,string
function Scene.environment.set_ambient_intensity(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param r number
---@param g number
---@param b number
---@return boolean
function Scene.environment.set_background_color(r, g, b) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param enabled boolean
---@return boolean
function Scene.environment.set_background_override(enabled) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value boolean
---@return boolean
function Scene.environment.set_enabled(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value number
---@return boolean
function Scene.environment.set_exposure_ev(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value number
---@return boolean
function Scene.environment.set_ibl_intensity(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value number
---@return boolean
function Scene.environment.set_ibl_rotation(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value boolean
---@return boolean
function Scene.environment.set_ibl_sync(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value number
---@return boolean
function Scene.environment.set_shadow_bias(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value number
---@return boolean
function Scene.environment.set_shadow_distance(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value boolean
---@return boolean
function Scene.environment.set_shadow_enabled(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value boolean
---@return boolean
function Scene.environment.set_skybox_enabled(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value number
---@return boolean
function Scene.environment.set_skybox_rotation(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value string
---@return boolean
function Scene.environment.set_source(value) end
---推荐 · 运行场景，纹理 ID 只读 · 无效输入返回 false，失效场景抛错
---@param value string
---@return boolean
function Scene.environment.set_tone_mapping(value) end

---@class Task
Task = {}
---推荐 · 当前实例协程，等待只在任务内使用 · 参数、后端或上下文不符抛出 Lua 错误
---@param id integer
---@return boolean
function Task.cancel(id) end
---推荐 · 当前实例协程，等待只在任务内使用 · 参数、后端或上下文不符抛出 Lua 错误
---@param fn function
---@return integer
function Task.spawn(fn) end
---推荐 · 当前实例协程，等待只在任务内使用 · 参数、后端或上下文不符抛出 Lua 错误
---@param count integer
function Task.wait_frames(count) end
---推荐 · 当前实例协程，等待只在任务内使用 · 参数、后端或上下文不符抛出 Lua 错误
---@param seconds number
function Task.wait_seconds(seconds) end

---@class Transform
Transform = {}
---快捷 → Component.Transform.get_local_euler · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@return Vec3
function Transform.get_local_euler() end
---快捷 → Component.Transform.get_local_position · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@return Vec3
function Transform.get_local_position() end
---快捷 → Component.Transform.get_local_rotation · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@return Quaternion
function Transform.get_local_rotation() end
---快捷 → Component.Transform.get_local_scale · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@return Vec3
function Transform.get_local_scale() end
---快捷 → Component.Transform.get_world_euler · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@return Vec3
function Transform.get_world_euler() end
---快捷 → Component.Transform.get_world_position · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@return Vec3
function Transform.get_world_position() end
---快捷 → Component.Transform.get_world_rotation · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@return Quaternion
function Transform.get_world_rotation() end
---快捷 → Component.Transform.get_world_scale · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@return Vec3
function Transform.get_world_scale() end
---快捷 → Component.Transform.set_local_euler · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@param value Vec3
---@return boolean
function Transform.set_local_euler(value) end
---快捷 → Component.Transform.set_local_position · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@param value Vec3
---@return boolean
function Transform.set_local_position(value) end
---快捷 → Component.Transform.set_local_rotation · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@param value Quaternion
---@return boolean
function Transform.set_local_rotation(value) end
---快捷 → Component.Transform.set_local_scale · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@param value Vec3
---@return boolean
function Transform.set_local_scale(value) end
---快捷 → Component.Transform.set_world_euler · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@param value Vec3
---@return boolean
function Transform.set_world_euler(value) end
---快捷 → Component.Transform.set_world_position · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@param value Vec3
---@return boolean
function Transform.set_world_position(value) end
---快捷 → Component.Transform.set_world_rotation · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@param value Quaternion
---@return boolean
function Transform.set_world_rotation(value) end
---快捷 → Component.Transform.set_world_scale · 实体脚本沙箱 · 参数、后端或上下文不符抛出 Lua 错误
---@param value Vec3
---@return boolean
function Transform.set_world_scale(value) end

---@class UI
UI = {}
---推荐 · 仅 on_ui，有绘制预算 · 参数、后端或上下文不符抛出 Lua 错误
---@param id string
---@param text string
---@param x number
---@param y number
---@param w number
---@param h number
---@param enabled? boolean
---@return boolean
function UI.button(id, text, x, y, w, h, enabled) end
---推荐 · 仅 on_ui，有绘制预算 · 参数、后端或上下文不符抛出 Lua 错误
---@param text string
---@param x number
---@param y number
---@param scale? number
function UI.label(text, x, y, scale) end
---推荐 · 仅 on_ui，有绘制预算 · 参数、后端或上下文不符抛出 Lua 错误
---@param x number
---@param y number
---@param w number
---@param h number
function UI.panel(x, y, w, h) end
