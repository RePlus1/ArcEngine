# ArcEngine Lua scripting contract

[Public signatures and permissions](../LUA_API.md) · [LuaLS library](../Arc.lua) · [Completion data](../lua_api.json)

Point LuaLS at `docs/reference` as a workspace library. Keep the declarations out of
the runtime script directory. The completion list uses stable qualified IDs, puts
preferred calls first and records the preferred target for shortcuts and aliases.
Update the explicit declarations in `scripts/lua_api.py`, regenerate with
`python scripts/lua_api.py` and verify with `python scripts/lua_api.py --check`.
Project-defined fields and methods come from each project's component schema.

Spatial API update (2026-11-27): use the local/world Vec3 API described in
[3D editing and Lua](SPATIAL_EDITING_LUA.md). Getters return value copies; setters validate
before committing. Shipped scripts, lifecycle examples and Lua test fixtures have migrated.
The old XY Transform entry points and `legacy_deprecated` flag have been removed;
external scripts must migrate explicitly. Box2D, screen UI and Vec2 input retain their
domain-specific two-dimensional APIs. `Vec3` parameters are
supported in scene v6 / Prefab v4; old scenes remain readable.

Status: phase 4, steps 1-14 complete (2026-11-24). Debug incremental build,
125/125 automated tests, and SampleGame Editor/Player smoke checks passed.

ArcEngine scripts are UTF-8 Lua 5.4 text assets. A script chunk must return one
module table. Lifecycle callbacks are optional; values with a lifecycle name
must be functions.

```lua
return {
    on_create = function(self) end,
    on_enable = function(self) end,
    fixed_update = function(self, dt) end,
    update = function(self, dt) end,
    on_disable = function(self) end,
    on_destroy = function(self) end
}
```

## Inspector parameters

Scripts declare editable parameters in the returned module. Declarations are
an ordered array so Inspector order is stable:

```lua
return {
    parameters = {
        { name = "speed", label = "Move Speed", type = "number",
          default = 2.0, min = 0.0, max = 10.0 },
        { name = "lives", type = "integer", default = 3, min = 1, max = 9 },
        { name = "enabled", type = "boolean", default = true },
        { name = "title", type = "string", default = "Player" },
        { name = "direction", type = "vec2", default = { 1, 0 } },
        { name = "texture", type = "asset", asset_type = "Texture", default = "" }
    },
    update = function(self, dt)
        local p = Transform.get_local_position()
        p.x = p.x + params.direction.x * params.speed * dt
        p.y = p.y + params.direction.y * params.speed * dt
        Transform.set_local_position(p)
    end
}
```

Supported types are `boolean`, `integer`, `number`, `string`, `vec2`, `vec3`,
`entity`, and `asset`. Asset types are `Any`, `Texture`, `Audio`, `Font`, `Script`, `Scene`, and
`Prefab`. Numeric declarations may provide `min` and `max`. Names must be Lua
identifier-style names and must be unique.

`vec2` values expose both `value.x`/`value.y` and `value[1]`/`value[2]`.
`vec3` parameters add `z`/`[3]`; defaults may use `Vec3(x,y,z)` or an XYZ table.

The scene stores only Inspector overrides. Reset removes an override and
restores the script default. Runtime values are built from declared defaults
plus type- and range-validated scene overrides; undeclared or stale overrides
are not exposed to the script. Parameter edits and resets use the shared editor
Command history and support Undo/Redo.

Parameter declarations are evaluated in a restricted schema environment.
Keep module top-level code declarative; engine APIs are available inside
lifecycle callbacks, not while the schema is being inspected.

## Lifecycle

For an enabled ScriptComponent, callbacks run in this order:

1. `on_create(self)` once after the module is loaded.
2. `on_enable(self)` once after successful creation.
3. Zero or more `fixed_update(self, dt)` and `update(self, dt)` calls.
4. `on_disable(self)` before an enabled instance stops or reloads.
5. `on_destroy(self)` after disable and before the instance is released.

`dt` is a finite, non-negative duration in seconds. Missing callbacks are
allowed. Each entity receives an independent module table and `self` state.

If `on_create` fails, ArcEngine does not call enable, update, disable, or
destroy for that instance. If a later callback fails, that instance is
deactivated without stopping other scripts; cleanup callbacks that correspond
to lifecycle stages already reached are still attempted.

## Available environment

Scripts can use the safe `Entity`, `Transform`, `Input`, `Physics`, `Audio`, `Scene`, `Prefab`, `UI`, `Game`, and `Save` tables,
the serialized `params` table, selected Lua base functions, and the `math`,
`string`, `table`, and `utf8` libraries, plus controlled `require` and `Task` APIs. Engine objects are
validated handles; scripts never receive C++ pointers, Qt objects, or bgfx
objects.

File, process, package, native debug, and network access are not exposed.
In particular, `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`,
and raw `coroutine` access are unavailable.

See `docs/examples/LifecycleExample.lua` for the minimal executable shape.

### Safe engine API

- `Entity.id`, `Entity.name()`, `Entity.alive()`, and
  `Entity.has_component(name)` expose identity and validated component queries.
- `Transform` exposes explicit `get_local_*`/`set_local_*` and `get_world_*`/`set_world_*`
  position/scale (Vec3), rotation (Quaternion), and Euler angles (Vec3 radians).
  Getters return copies; setters reject invalid values, dead entities and nonrepresentable world TRS.
- `Scene.set_sprite_tint(entityUuid, r, g, b, a)` updates a Sprite inside the
  current runtime scene, allowing collected keys and unlocked exits to change
  appearance. It returns false for missing/dead entities, missing Sprite,
  malformed UUIDs, non-finite colors or channels outside `[0, 1]`.
- `Input` exposes key down/pressed/released state, mouse button
  down/pressed/released state, and mouse position, delta, and wheel tuples.
  Unknown key and button names safely return `false`.
  Editor Game forwards focused Qt input into a runtime-owned InputState; Player
  uses SDL input. Editor Step consumes one frame of input edges; held keys persist
  until released, focus/tab loss releases them, and Stop/Play resets input state.
  Action mappings add `Input.is_action_down(name)`,
  `Input.was_action_pressed(name)`, `Input.was_action_released(name)`, and
  `Input.get_axis(name)`. Unknown actions return false; unknown axes return zero.
- `Physics.set_velocity(x, y)` sets the current entity's non-static rigid body
  velocity; `Physics.get_velocity()` returns its velocity tuple. Invalid/dead
  entities, missing bodies, non-finite values, and speeds over 1000 per axis
  are rejected. Use this in `fixed_update` for physical movement.
- `Audio.play(assetUuid, volume, loop)` plays a project audio asset; `loop` is
  optional and defaults to false. Volume is clamped to `[0, 1]`.
  `Audio.stop(assetUuid)`, `Audio.set_volume(assetUuid, volume)`, and
  `Audio.set_looping(assetUuid, loop)` control it. Rejected requests return
  false and produce a diagnostic including backend/device/decode errors.

All engine API calls validate the captured entity or asset value at the call
boundary. Destroyed entities are removed from the runtime on its next update.

### Renderer instances and lights

Use `Entity.get_component` to address a renderer or a light. A material instance
belongs to one renderer slot. There is no separate MaterialInstance component.
Call proxy functions with a dot. Reacquire proxies after a scene change.

```lua
return {
    on_create = function(self)
        local light = Entity.get_component(Entity.id, "Light")
        if light then
            assert(light.set_color({r=1, g=0.6, b=0.2}))
            assert(light.set_intensity(4))
        end
        local mesh = Entity.get_component(Entity.id, "MeshRenderer")
        if not mesh or mesh.slot_count() == 0 then return end
        assert(mesh.set_enabled(true))
        if params.material then assert(mesh.set_material(1, params.material)) end
        assert(mesh.set_parameter(1, "roughness", 0.35))
        local value, overridden = mesh.get_parameter(1, "roughness")
        assert(overridden and math.abs(value - 0.35) < 0.00001)
        assert(mesh.reset_parameter(1, "roughness"))
    end
}
```

Light types are 0 directional, 1 point and 2 spot. RGB is linear in [0,1].
Intensity accepts 0–100000, range 0.001–100000. Use `set_angles(inner, outer)`
to commit both cone angles in degrees together. Inner accepts 0–89.8 and
outer 0.1–89.9, with inner strictly smaller. Changing type keeps the other settings.

Slots are **one-based** in Lua. Slot 1 maps to native primitive 0. Sprite always
has one slot, independent of any MeshRenderer on the same entity. Imported
meshes require a known primitive count. A missing count gives zero writable slots.
`get_material` returns the explicit UUID or `""` for inheritance.
`set_material(slot, "")` restores inheritance and preserves local parameter overrides.
`get_parameter` returns the resolved value and an override flag. A rejected
read returns `nil, false`. Invalid writes return false without changing the binding.

| Parameter | Value |
| --- | --- |
| `mode` | 0 Unlit, 1 Lambert, 2 PBR, 3 Toon |
| `base_color`, `emissive` | Tables with r,g,b,a in [0,1] or r,g,b in [0,10000], respectively |
| `metallic`, `occlusion`, `alpha_cutoff` | 0–1 |
| `roughness`, `normal_scale`, `toon_bands` | 0.045–1, 0–4, integer 1–8 |
| `alpha_mode`, `double_sided` | 0 opaque, 1 cutout or 2 blend, and a boolean |
| `base_texture`, `normal_texture`, `metallic_roughness_texture`, `occlusion_texture`, `emissive_texture` | Texture UUID or `""` for an explicit clear |

For example, use `mesh.set_parameter(1, "base_texture", params.texture)`.
Resetting that key removes its override. An empty Sprite material texture
leaves the Sprite's own texture in use. Color getters return copies.

Declare alternate materials and textures in the scene before Play, for example
on a hidden mesh. UUID strings alone do not create export dependencies. The
project runtime resolves the scene's material and texture references, Sprite
textures and referenced models at startup and on scene replacement. Imported
surface values are read lazily from a current cache or packaged model. The
first inherited read can incur synchronous I/O. Missing or unresolved resources
are unavailable. Scripts cannot import files, rewrite source assets or mutate
the shared material. Stop discards the runtime scene.

### API compatibility

Entity owns lookup and lifetime. Prefer component proxies for targeted edits,
Transform for the caller's own local or world transform, and Scene for level
operations. System queries stay in the relevant subsystem. This release adds
no generic System table. ComponentRegistry membership does not grant field
write access. Graph field operations keep their own restricted contract.

| Status | Calls and migration |
| --- | --- |
| Supported shortcuts | `Entity.get_world_position(id)` and other explicit space shortcuts match target proxy calls. The caller's Transform methods can raise errors where an expired target proxy returns nil or false. |
| Supported compatibility calls | Replace `Scene.set_sprite_tint(id,r,g,b,a)` or `Entity.set_sprite_tint(id,r,g,b,a)` with the Sprite proxy's `set_tint(r,g,b,a)`. Use Camera proxy `get_projection()` and `set_projection(mode)` for Scene camera shortcuts. Check for a missing proxy first. |
| Supported Box2D names | Physics XY queries and scalar velocity calls remain Box2D-specific. The same functions exist under Box2D. Physics2D additionally accepts planar Jolt and requires an active physics session for velocity operations. |
| Removed before 0.1.2 | The old XY Transform wrappers and `legacy_deprecated` are absent. See [migration](SPATIAL_EDITING_LUA.md) for Vec3 and quaternion examples. |

No supported alias is deprecated in 0.1.2. Before removing an entry, record the
deprecation version, replacement example and behavior differences, check the
compatibility commitment, migrate shipped scripts and pass Editor Play, Player
and standalone export regressions. Replacing an internal duplicate registration
does not retire a public call.

### Scene environment lighting

`Scene.environment` changes the live scene. Stop restores the edit scene.
Use `get_source()` and `set_source(name)` to select one source at a time.
`"none"` keeps the legacy unlit fallback, `"solid"` uses ambient color,
`"sky"` samples the assigned sky even when the background is hidden, and
`"texture"` uses a separate panorama. Assign the required texture in the
scene before selecting either image source. `get_ibl_texture()` returns the
independent texture UUID or an empty string. Scripts cannot assign a file.

```lua
local env = Scene.environment
if env.set_source("sky") then
    env.set_ibl_sync(false)
    env.set_ibl_rotation(45)
    env.set_ibl_intensity(0.75)
end
```

`get_ibl_intensity()` reads the multiplier (0 through 1000).
`get_ibl_rotation()` reads the stored angle (−360 through 360 degrees).
While `get_ibl_sync()` is true, both image sources follow sky rotation
and keep the independent angle for later. Invalid writes return false.
The legacy ambient color and intensity setters select solid lighting.
`set_enabled(true)` selects solid and `set_enabled(false)` selects none.

### Physics and audio sessions (phase 5)

`RigidBody2D` and `BoxCollider2D` are editable through Inspector and the normal
Command history. Scene format 3 persists both and still loads versions 1/2.
Bodies use type 0 (static), 1 (kinematic), or 2 (dynamic). A box without a body
is static. Every body needs a box; physics entities must have root Transforms.
Box size and offset use the Transform scale. Invalid configuration produces a
project/session diagnostic before calling Box2D. Unsupported parented physics
and non-finite/zero-sized colliders are rejected rather than simulated incorrectly.

World gravity is `(0, -9.81)` metres/second squared. The default body gravity
scale is zero for the top-down sample; set it to 1 for falling bodies. A runtime
fixed step runs script `fixed_update`, synchronizes bodies, steps Box2D with four
substeps, writes world poses/velocities back, and delivers buffered events.
Fixed steps must be positive and at most 0.1 seconds (Editor/Player use 1/60).
Use velocity for movement; direct Transform writes teleport on the next step.
Kinematic bodies follow Box2D rules and do not block against static walls;
use dynamic bodies for the sample character. Arbitrary polygons, joints,
collision layers, and debug shape rendering are not included in this first pass.

Optional callbacks `on_collision_enter(self, otherUuid)`,
`on_collision_exit(self, otherUuid)`, `on_trigger_enter(self, otherUuid)`, and
`on_trigger_exit(self, otherUuid)` use the same protected execution and error
isolation as other callbacks. Events reach both active script instances.
`otherUuid` is an identifier, not a C++ pointer; it may identify an entity
removed during an exit. Removing bodies clears contacts safely.

Each ProjectScriptRuntime owns an independent physics world and a ProjectAudio
backend (tests may inject an AudioApi). Audio resolves registered Audio assets
strictly below that project's Assets root, including canonical path checks.
miniaudio decodes WAV/MP3/FLAC without extra codecs; Ogg/Vorbis is not enabled
in this build and decode failure is reported. Sources are limited to 64 MiB,
with at most 64 active assets and one voice per UUID; replay restarts that voice.
Device initialization is lazy and failure leaves other gameplay running.
Finished/removed assets are released during update. Editor Pause stops the
audio clock, Resume restarts it, and Step advances physics/scripts while audio
remains paused. Stop closes scripts, sounds/device, and the physics world before
the runtime scene is discarded. No state is shared across play sessions.

### Scene transitions and prefabs (phase 5, steps 7-8)

`Scene.load(sceneAssetUuid)` queues a registered Scene asset in the current
project. Its boolean result reports request acceptance, not completion. One
target is accepted per frame (duplicate requests for that target coalesce).
Requests are committed after `update` and its tasks return. Scene files, script
sources/schemas/modules, physics configuration and host texture loading are
checked before replacing the current scene; errors are reported under
`Scene.load` and leave the old scene running. Limits are 16 MiB per scene file
and 10,000 runtime entities. Lookup uses canonical project-relative paths.

On success the old VM, module/task state, physics world and sounds are released.
Shutdown callbacks cannot queue new scene loads or prefab spawns. Input is
reset before new `on_create` callbacks. Player releases textures used only by
the previous scene; Editor retains its shared project texture cache for the
edit viewport. A scene's lifecycle callback errors retain the existing per-script
failure behavior after the transition. There are no persistent cross-scene
entities in this version. Editor's edit document and Undo history are unaffected
by runtime switches; Stop restores that document.

`Prefab.spawn(prefabAssetUuid, x, y)` queues a detached instance and returns its
reserved root UUID string (empty on rejected requests). Entities appear at the
frame boundary; scripts activate on the next tick, so `on_create` runs once.
Requests are limited to 32 per frame and the shared runtime entity cap. Invalid
prefabs or asset/texture/script/physics preflight failures produce a diagnostic.
A scene load takes priority over spawns queued by the scene being replaced.

`.arcprefab` format 1 wraps a versioned scene with one root subtree (maximum
1024 entities / 4 MiB). Instantiation remaps entity and parent IDs, preserves
asset UUIDs, and places the root at `(x, y)`. Capturing a child subtree detaches
its root using that root's local rotation and scale. Current component types,
including script overrides and physics, are copied. Physical entities still
must satisfy the root-only physics rule. Instances are independent snapshots;
editing the source changes future instances. Nested prefab references, variants,
override propagation and automatic updates are outside this minimum version.

Script asset parameter declarations accept `asset_type='Prefab'`. Editor's
File menu saves a selected subtree as a Prefab; Assets double-click opens it as
a document, and its context menu instantiates it with normal Undo/Redo. Edits
and recovery preserve prefab format and the existing `.meta` UUID. Adding an
entity while editing a prefab parents it under the selected entity or root.

### Game UI and gameplay pause (phase 5, step 9)

Optional `on_ui(self)` declares an immediate-mode overlay before each gameplay
`update`. It also runs once after startup so the menu can appear before the first
frame. `UI.panel(x,y,w,h)`, `UI.label(text,x,y,scale)` (default scale 3), and
`UI.button(id,text,x,y,w,h,enabled)` (default enabled true) use a 1280x720 reference
canvas. Buttons return true on left mouse press or Enter on the focused button.
Tab/Down and Up navigate enabled buttons. Button IDs are scoped to their entity;
duplicate IDs within one callback frame are rejected. Widgets must be declared
in `on_ui`, and layouts must fit the canvas. Limits are 64 buttons, 128 label
declarations, 128 characters per label and 16,384 geometry quads per frame.
The built-in 5x7 ASCII font maps lowercase to uppercase; Unicode fonts, rich
text, layout containers and a visual UI editor are not part of this first pass.

`Game.pause(bool)` pauses gameplay: fixed update/physics, normal update, tasks
and audio stop, while UI callbacks and scene requests remain responsive.
`Game.is_paused()` queries this state. Editor F6/Pause is separate: it stops the
editor scheduler and audio; F7 runs a controlled frame without unpausing sound.
New prefab scripts activate on the next gameplay tick, including when spawned
from a paused UI. A scene transition clears the old UI/focus/pause state before
new lifecycle callbacks, and Stop clears the overlay. Qt and SDL normalize
pointer coordinates consistently for viewport size/DPI; focus loss cancels
pending presses. Rendering uses ArcRenderer for both Editor and the non-Qt Player.

### Project save slots (phase 5, step 10)

`Save.write(slot, table)` returns `ok, error`; `Save.load(slot)` returns
`table, error` or `nil, error`; `Save.exists(slot)` checks for a file. These APIs
are unavailable after entity/runtime closure and do not expose arbitrary paths.
Storage is `<project>/.arc/Saves/<slot>.json`, outside import/cache directories.
Format 1 records the project UUID and scalar values. Slots allow 1-32 ASCII
letters/digits/underscore/hyphen (Windows reserved names are rejected); keys
allow 1-64 such characters. A slot supports up to 64 scalar boolean, integer,
finite number or string values, 4096 bytes per string and 64 KiB per file.
Lua integer values retain their 64-bit representation. Tables/arrays, duplicate
JSON keys, unsupported versions and foreign project UUIDs are rejected.

Writes validate before creating an adjacent temporary file and atomically
replace the destination. Failed validation leaves the old file intact. Loads
never repair or overwrite missing/corrupt data, and C++ loads leave the output
map unchanged on failure. Canonical path checks prevent directory escape or
redirection to other project folders; file symlinks are rejected. Slots survive
Stop, scene changes and reopening the project; moving the whole project carries
its saves, while distinct project directories stay independent even with equal
UUIDs. Games should add their own schema/version and value validation to the
table. UiSaveController demonstrates explicit Continue failure reporting rather
than silently replacing a damaged save with defaults.

### Project input mapping (phase 5)

Editor and Player load `Settings/Input.json` through `ProjectScriptRuntime`
when creating a play session. Paths are relative to the project's configured
Settings directory. Missing files use WASD/arrows for `MoveX`/`MoveY`, Escape
for `Pause`, Space for `Reset`, left mouse for `Turn`, and E for `Diagnostic`.
The Pause action is a query for game scripts; editor F6/F7 shortcuts are separate.

The version 1 JSON contains `version`, `actions`, and `axes`. Actions map names
to arrays of key names or `MouseLeft`, `MouseMiddle`, `MouseRight`,
`MouseExtra1`, `MouseExtra2`. Axes reference actions through `negative` and
`positive`; opposing actions cancel to zero. See SampleGame's Input.json.
Files replace the complete mapping. Edit the JSON and restart Play to apply;
runtime rebinding, gamepads, and a settings UI are outside this first version.

An action is down while any binding is held. Pressed/released queries compare
the combined state to the start of the input frame, so an alternate held key
does not cause extra edges. A tap within one frame reports both edges.
Queries do not consume state. Focus loss releases held actions, and each new
runtime owns an independent mapping. Invalid settings prevent script startup
and report a project/session diagnostic, rather than silently using defaults.
Loading rejects duplicate names, invalid keys, missing axis references, future
versions, and files over 64 KiB (maximum 128 actions, 16 bindings per action,
64 axes, and 64 characters per name).

## Project isolation boundary

`ProjectScriptRuntime` resolves script UUIDs only through one project's asset
registry and accepts source files only below that project's configured Scripts
directory. Each runtime owns a separate Lua VM for one runtime scene and keeps
the project UUID plus the unique open-session UUID. Closing it stops callbacks,
destroys instances, coroutines, and the VM, without touching another project.

Editor Play creates this bridge for the isolated runtime scene, advances fixed
and per-frame callbacks, pauses without ticking, executes one deterministic
fixed/update pair for Step, and destroys the bridge before Stop or project
close releases the runtime scene. Hot reload and module loading use this same
project boundary and never share a VM or module cache across runtime scenes.

The runnable acceptance sample is documented in
`examples/SampleGame/README.md`: input-driven movement, saved parameter overrides,
Pause/Step, module reload, error recovery, relocated projects and Player execution.

## Project modules

`local movement = require("game.movement")` resolves only a registered Script
at `<project Scripts>/game/movement.lua`. Names consist of dot-separated Lua
identifiers; filesystem paths, traversal, native modules and package searchers
are rejected. Canonical paths must stay inside the configured Scripts root.
Modules must return tables. Cycles and nesting beyond 32 modules are rejected.
The same provider is used for Inspector schema evaluation.

Each script instance owns its module cache and safe library tables. Repeated
`require` returns the cached table for that instance, but mutable module state
does not leak to another entity, project, session or runtime scene. Reloading a
module asset reloads instances that imported it, including nested imports.
Failed loads retain the previous instance and cache; successful replacement
starts a fresh cache and cancels the old instance's tasks. Modules used while
evaluating parameter declarations should be pure helpers, without engine calls
at module scope, because Inspector schema evaluation has no runtime entities.

## Entity communication

Entity references, target component access, queued messages and scene events are
available in Editor and Player. The runnable
CommunicationSample demonstrates
a dead zone camera, a door message and an event response. Script `self` and
`require` caches remain private to each instance.

### Entity references and target components

```lua
parameters = {
    { name = "target", type = "entity" }
}
```

Select a target from Inspector or drag an entity from Hierarchy into the field.
Entity defaults must be omitted or `''`; assign concrete targets in the scene's
parameter overrides. Runtime `params.target` is a UUID string, or `''` when
unassigned. Scene format 7 distinguishes entity references from asset UUIDs;
Prefab format 5 remaps internal entity overrides during instantiation. External
references retain their IDs and may remain unresolved. Missing targets display
`[Missing]`; deletion does not silently erase references, so Undo can restore
them. Saving older files preserves `.pre-v7` / `.pre-v5` migration backups.

```lua
local target = params.target
if Entity.alive(target) and Entity.has_component(target, "Transform") then
    local p = Entity.get_world_position(target) -- value copy
    p.x = p.x + 1
    Entity.set_world_position(target, p)
end

local transform = Entity.get_component(target, "Transform")
if transform then
    local p = transform.get_world_position()
    transform.set_world_position(p)
end
```

Use dot calls, not colon calls: proxies already capture the target. A proxy
resolves its entity and component again on each call; it never exposes a C++
component pointer. Target APIs require a live caller in the current runtime.
Unresolved queries return nil (identity predicates return false / empty name),
and rejected writes return false. The existing no-argument `Entity.alive()` /
`Entity.name()` and single-argument `Entity.has_component(name)` retain their
own-entity meanings. `Entity.get_component` returns nil for absent components.

| Component | Available proxy methods |
| --- | --- |
| Transform | `get/set_local/world_position`, `scale`, `rotation`, `euler` |
| Sprite | `get_tint()` returns an RGBA copy; `set_tint(r,g,b,a)` and single-slot material operations |
| Light | Get/set enabled, type, color, intensity, range and paired spot angles |
| MeshRenderer | `is_enabled()`, `set_enabled(bool)`, `slot_count()`, get/set material and get/set/reset parameter |
| RigidBody3D, Collider3D | Velocity and planar flag on the body, shape and trigger on the collider |
| Camera | `get/set_projection`, `get/set_clipping`, `get/set_orthographic_height`, `get/set_vertical_fov` |
| RigidBody2D | `get_velocity()` returns XYZ with Z=0; `set_velocity(x,y)` |
| BoxCollider2D | `is_trigger()` |
| Script | `is_enabled()`; no access to another script's private self |

`Entity.get/set_local/world_position/scale/rotation/euler(target, ...)` are
direct Transform shortcuts. `Entity.set_sprite_tint(target,r,g,b,a)` is also
available. Transform units, quaternion normalization, finite checks and world
TRS/shear restrictions match the own-entity API. Euler/FOV units are radians.
Camera projection is 0=orthographic, 1=perspective; perspective requires positive
near clipping, so use `camera.set_clipping(0.1,100)` before switching a default
orthographic camera. `get_clipping()` returns a copy with `near` and `far` fields.
Velocity writes require a non-static body and finite speeds within +/-1000.
Fields outside this table are not exposed for arbitrary mutation.

### Directed messages

```lua
-- sender
Entity.send(params.target, "damage", { amount = 10, source = Entity.id })

-- receiver module member
on_message = function(self, name, data, senderUuid)
    if name == "damage" then self.health = self.health - data.amount end
end
```

`send(target,name,data)` returns acceptance into the queue, not handler success
or a return value from the receiver. The target must have an active enabled
script in this scene. All initial script instances are loaded before on_create
callbacks so directed startup messages can resolve later entities. Delivery
waits until a valid fixed_update or update tick has completed its callbacks and
tasks. Messages emitted during delivery stay queued for the next tick; UI and
collision callbacks also queue rather than dispatch recursively.

Targets are checked again at delivery. Deleted/disabled/failed scripts are
skipped, and recipient generations prevent old messages reaching a reloaded
script. Reload failure preserves the previous instance, subscriptions and queue.
Successful replacement cancels old recipient messages and subscriptions. Stop
and scene replacement clear all messages/subscriptions; shutdown callbacks
cannot publish new messages. Sender IDs are values and may no longer be alive
when a notification arrives. Handler errors use normal protected-call isolation
and instruction/memory budgets.

### Scene events

```lua
-- subscriber: register inside a lifecycle callback
on_create = function(self) Events.subscribe("enemy_died") end
on_event = function(self, name, data, senderUuid)
    if name == "enemy_died" then self.score = (self.score or 0) + data.points end
end

-- publisher
Events.publish("enemy_died", { points = 100 })
```

Subscriptions belong to an instance. Repeated subscribe is idempotent;
`Events.unsubscribe(name)` removes an existing subscription and returns whether
one existed. Disable, deletion, callback failure, successful reload and Stop
remove subscriptions automatically. Publishing snapshots the current live
subscribers; delivery also requires the subscription still to exist. A subscriber
added after publication does not receive that past event. Each recipient gets
its own data copy. Events are local to the runtime scene, not a global/network
bus, and are not sent to child entities just because they are parented.

Message/event names are 1-64 printable ASCII bytes. Data is an optional table
of booleans, finite numbers, strings and nested tables with string/integer keys;
Lua integers retain their 64-bit representation. No functions, userdata or
threads may cross instance boundaries. Payloads are copied at enqueue, limited
to 8 levels, 256 entries and 16 KiB of logical content, with strings/keys limited
to 4096 bytes. Cycles are rejected by the depth limit. Default queue capacity is
256 recipient deliveries; an event exceeding remaining capacity is rejected
atomically. Subscription limits are 64 per instance and 4096 per runtime.
Rejected messages produce source/entity diagnostics. C++ configuration can set
`maximumPendingMessages` and `maximumEventSubscriptions`. These content limits
are not measurements of peak C++/Lua memory use.

### Destroying runtime entities

```lua
Entity.destroy(Entity.id)       -- request destruction of this entity
Entity.destroy(params.target)  -- request destruction of another entity
```

The target UUID is required. `destroy` returns whether the request was accepted,
not whether the entity has already disappeared. Duplicate requests coalesce;
there can be at most 256 distinct pending roots in one batch. Invalid/dead
targets return false with a diagnostic. Requests are scoped to this runtime
scene and include the target's descendants.

Destruction is deferred until the current callback batch finishes. For a normal
fixed_update/update tick, this is after callbacks, scheduled tasks and the
current message batch. A create/reload batch, collision pair, or UI pass also
commits at its end, including UI while gameplay is paused. The entity stays
alive within the requesting callback; use `return` after requesting destruction
if subsequent gameplay code should stop immediately.

The hierarchy is planned iteratively, children before parents, and overlapping
subtrees are processed once. Created scripts receive on_disable (if enabled)
and on_destroy while their own entity still exists; their tasks, subscriptions
and pending incoming messages are cleared. Destruction callbacks cannot request
further destruction. Saved component proxies then fail their normal live-target
checks. Box2D removes retired bodies at its next synchronization, before stepping
the simulation. In Editor Play, changes apply to the runtime scene; Stop restores
the edit document. Stop/scene replacement discard pending destruction requests.

## Scheduled tasks and limits

```lua
return {
    on_create = function(self)
        self.task = Task.spawn(function()
            Task.wait_frames(2)
            local p = Transform.get_local_position()
            p.x = p.x + 1
            Transform.set_local_position(p)
            Task.wait_seconds(0.5)
            p = Transform.get_local_position()
            p.y = p.y + 1
            Transform.set_local_position(p)
        end)
    end
}
```

`Task.spawn(function)` returns an instance-local task ID. The task first runs on
the next update. `Task.cancel(id)` removes it and returns whether it existed.
`wait_frames(n)` accepts a positive integer; `wait_seconds(t)` accepts finite
nonnegative seconds and resumes no earlier than the next update. Time advances
only with runtime updates: Pause freezes tasks, Step advances them once, and
fixed updates do not resume them. Ready tasks resume in deterministic round-robin
order, once each per update. There is no filesystem/network/background-thread
API; these asynchronous tasks are cooperative Lua work on the runtime thread.

Defaults in `ScriptEngineConfig` are 64 live tasks per instance, 16 task resumes
per instance per update, 100,000 instructions per callback/task resume, 4 MiB per
source, and 32 MiB of Lua heap per runtime VM. Lua allocations during execution
are capped by the VM allocator; temporary C++ source buffers and host-side
binding setup are outside this heap budget. Schema evaluation has its own
32 MiB heap and 100,000-instruction cap. A task error or exceeded execution
limit emits a diagnostic, disables its owning instance and cancels its tasks.
Stop, successful reload, component removal, entity destruction and project
close discard pending work; old tasks cannot resume against a replacement.

ArcPlayer opens a `.arcproj`, scans its project-local asset registry, resolves
the startup-scene UUID, and creates the same `ProjectScriptRuntime` bridge with
Player input. Shutdown closes the script runtime before the project and SDL
resources.

## Diagnostics and hot reload

Script diagnostics carry severity, project UUID, project-session UUID, entity
UUID, script asset UUID, callback, source path, line, error trace, and a repeat
count. ArcEditor publishes each unique diagnostic to Console once; identical
messages increment their repeat count instead of flooding the log. Double-click
a diagnostic line to open its project-local source (ArcEditor uses VS Code
`--goto` when available and otherwise opens the file with the system handler).

While Editor Play or Pause is active, changes below the current project's
Scripts directory are debounced through the project file watcher and reload
only the matching script asset. Reload requests must match both the active
project UUID boundary and its unique session UUID. A successful reload replaces
instances after loading the new module; a compile or load failure leaves the
previous working instance active and reports the failure. Watcher results from
a closed or different project session are rejected.


## Physics backends and planar bodies (5.8 steps 2–3)

The existing `Physics.get_velocity` / `set_velocity` remain Box2D APIs with two scalar velocity values. `Box2D` provides dedicated XY queries; `Physics2D` routes shared operations to Box2D or explicitly planar Jolt bodies, while `Physics3D` uses Jolt and Vec3 values. World queries require an explicit `Box2D` or `Jolt` selector and return backend/session provenance. Unsupported capabilities report errors. See [shapes, planes and the Lua API](../../contracts/physics/PHYSICS_SHAPES_AND_PLANES.md) for signatures, filters, synchronization and mesh query limits.


Physics 5.8 completion: both backends are available by default; components determine ownership and simulation worlds activate on demand. Save.write now writes a v2 slot with a versioned physics compatibility contract. Save.load rejects incompatible backend/world settings before returning values; legacy v1 slots are accepted only for Box2D/no-physics scenes. Cross-scene progress remains supported when worlds/gravity and shared entity ownership agree. See [editing, conversion, save and export](../../guides/editor/PHYSICS_EDITING_EXPORT.md) and acceptance.
