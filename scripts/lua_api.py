"""Arc Lua public methods. Run with --check in CI. No package or native build required."""
import argparse
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src/ArcScripting"
REF = ROOT / "docs/reference"
API = {}
PROXIES = ("Transform", "Sprite", "Camera", "Light", "MeshRenderer", "RigidBody2D",
           "BoxCollider2D", "RigidBody3D", "Collider3D", "Script", "ProjectComponent")
LIMIT = {
    "Replay": "仅录制或回放，需宿主 external 数据",
    "Physics": "XY / 速度仅 Box2D，world 指定 Box2D 或 Jolt",
    "Box2D": "仅 Box2D", "Physics2D": "Box2D 或平面 Jolt", "Physics3D": "仅 Jolt",
    "Character": "Jolt CharacterController", "UI": "仅 on_ui，有绘制预算",
    "Save": "项目存档服务", "Audio": "需音频后端及已登记资源",
    "Scene.environment": "运行场景，纹理 ID 只读", "Prefab": "项目预制体，延迟生成",
    "Animation": "动画图用状态 UUID，Flipbook 用名称。参数操作仅动画图",
    "Task": "当前实例协程，等待只在任务内使用",
    "Component.Sprite": "材质仅槽 1，保留 Sprite 纹理",
    "Component.MeshRenderer": "槽从 1 开始，限本场景资源",
    "Component.Light": "线性 RGB，锥角成对更新",
    "Component.ProjectComponent": "项目脚本声明的字段，实例失效后不可写",
}
ALIASES = {
    "Scene.set_sprite_tint": "Component.Sprite.set_tint",
    "Entity.set_sprite_tint": "Component.Sprite.set_tint",
    "Scene.get_camera_projection": "Component.Camera.get_projection",
    "Scene.set_camera_projection": "Component.Camera.set_projection",
}
for method in ("get_velocity", "set_velocity", "raycast_xy", "overlap_point_xy"):
    ALIASES["Physics." + method] = "Box2D." + method


def add(group, name, args="", result="boolean", kind="行为", *, since=None, example=None):
    code = (group + "." if group else "") + name
    if code in API:
        raise ValueError("duplicate API " + code)
    params = [a.split(":") for a in args.split()] if args else []
    target = ALIASES.get(code)
    shortcut = group == "Transform" or (group == "Entity" and ("_local_" in name or "_world_" in name))
    if shortcut:
        target = "Component.Transform." + name
    receiver = "p." if group.startswith("Component.") else (group + "." if group else "")
    call = receiver + name
    if kind != "只读字段":
        call += "(" + ", ".join(k for k, _ in params) + ")"
    error = ("拒绝返回 false，保留原值" if result.startswith("boolean") and kind == "写"
             else "无效句柄返回 nil、空值或哨兵" if group.startswith("Component.")
             else "参数错误抛出 Lua 错误")
    if group in ("Physics2D", "Physics3D", "Character", "Transform", "Task", "UI"):
        error = "参数、后端或上下文不符抛出 Lua 错误"
    elif result.startswith("boolean") and kind == "行为":
        error = "拒绝返回 false"
    elif group == "Save" and name != "exists":
        error = "失败见第二返回值"
    elif code == "Prefab.spawn":
        error = "拒绝返回空串"
    if group == "Component.Sprite" and name not in ("entity","get_tint","set_tint"):
        since = "0.1.2"
    if code == "Component.MeshRenderer.entity":
        since = "≤0.1.1"
    if kind == "只读字段":
        error = "宿主值仅供读取"
    elif code == "Replay.external":
        error = "不可用返回 nil"
    elif group == "Scene.environment":
        error = "无效输入返回 false，失效场景抛错" if kind=="写" else "失效场景抛错"
    elif code == "Entity.field":
        error = "注册表字段，数组或非法写入抛错"
    elif code == "Entity.get_component":
        error = "目标或组件不可用返回 nil"
    API[code] = dict(id=code, group=group, name=name, params=params, returns=result,
                     access=kind, environment="Editor Play / Player", limit=LIMIT.get(group,
                     "需存活目标组件" if group.startswith("Component.") else "实体脚本沙箱"),
                     since=since or ("0.1.2" if group in ("Scene.environment", "Component.Light",
                                                          "Component.MeshRenderer") else "≤0.1.1"),
                     status="图运行时" if code == "Entity.field" else "快捷" if shortcut else "兼容" if target else "推荐",
                     preferred=target or code, error=error, example=example or call)


def read(group, name, result, args=""):
    add(group, name, args, result, "读")


def pair(group, field, t, getter="get_", args=None, result="boolean"):
    read(group, getter + field, t)
    add(group, "set_" + field, args or "value:" + t.rstrip("?"), result, "写")


def declare():
    add("", "Vec3", "x:number y:number z:number", "Vec3")
    add("", "Quaternion", "x:number y:number z:number w:number", "Quaternion")
    add("", "print", "...:any", "void")
    read("", "require", "any", "name:string")
    for group, name, t in [("", "script_instance_id", "string"), ("", "params", "table"),
                           ("Entity", "id", "string")]:
        add(group, name, "", t, "只读字段")
    read("Replay", "external", "string?", "key:string")
    read("Entity", "alive", "boolean", "id:string?")
    read("Entity", "name", "string", "id:string?")
    read("Entity", "has_component", "boolean", "nameOrId:string name:string?")
    read("Entity", "get_component", "table?", "id:string name:string instance:string?")
    add("Entity", "field", "mode:string id:string component:string key:string value:any?", "any")
    add("Entity", "destroy", "target:string")
    add("Entity", "send", "target:string name:string data:table?")
    add("Events", "publish", "name:string data:table?")
    for method in ("subscribe", "unsubscribe"):
        add("Events", method, "name:string")
    for group in ("Entity", "Scene"):
        add(group, "set_sprite_tint", "id:string r:number g:number b:number a:number", "boolean", "写")
    read("Scene", "get_camera_projection", "integer", "id:string")
    add("Scene", "set_camera_projection", "id:string mode:integer", "boolean", "写")
    add("Scene", "load", "id:string")
    add("Scene", "emit_system_event", "topic:string payload:string")
    for group in ("Transform", "Entity", "Component.Transform"):
        prefix = "id:string " if group == "Entity" else ""
        for space in ("local_", "world_"):
            for key in ("position", "rotation", "scale", "euler"):
                t = "Quaternion" if key == "rotation" else "Vec3"
                read(group, "get_" + space + key, t if group == "Transform" else t+"?", prefix)
                add(group, "set_" + space + key, prefix+"value:"+t, "boolean", "写")
    for component in PROXIES[:-1]:
        add("Component."+component, "entity", "", "string", "只读字段")
    pair("Component.Sprite", "tint", "RGBA?", args="r:number g:number b:number a:number")
    pair("Component.Camera", "clipping", "table?", args="near:number far:number")
    pair("Component.Camera", "projection", "integer")
    for field in ("vertical_fov", "orthographic_height"):
        pair("Component.Camera", field, "number?")
    pair("Component.RigidBody2D", "velocity", "Vec3?", args="x:number y:number")
    pair("Component.RigidBody3D", "velocity", "Vec3?")
    read("Component.RigidBody3D", "is_planar", "boolean")
    read("Component.Collider3D", "get_shape", "integer")
    pair("Component.Collider3D", "trigger", "boolean", "is_")
    read("Component.BoxCollider2D", "is_trigger", "boolean")
    read("Component.Script", "is_enabled", "boolean")
    read("Component.ProjectComponent", "get", "any", "key:string")
    add("Component.ProjectComponent", "set", "key:string value:any", "boolean", "写")
    for field, t in [("type","integer"), ("enabled","boolean"), ("color","RGB"),
                     ("intensity","number"), ("range","number")]:
        pair("Component.Light", field, t+"?")
    pair("Component.Light", "angles", "table?", args="inner:number outer:number")
    mesh = "Component.MeshRenderer"
    pair(mesh, "enabled", "boolean", "is_")
    for mesh in ("Component.MeshRenderer", "Component.Sprite"):
        read(mesh, "slot_count", "integer")
        read(mesh, "get_material", "string?", "slot:integer")
        add(mesh, "set_material", "slot:integer id:string", "boolean", "写", example="p.set_material(1, params.material)")
        read(mesh, "get_parameter", "any,boolean", "slot:integer key:MaterialKey")
        add(mesh, "set_parameter", "slot:integer key:MaterialKey value:any", "boolean", "写",
            example='p.set_parameter(1, "roughness", 0.4)')
        add(mesh, "reset_parameter", "slot:integer key:MaterialKey", "boolean", "写")
    env = "Scene.environment"
    for field in ("skybox_texture", "ibl_texture"):
        read(env, "get_"+field, "string")
    for field in ("enabled", "skybox_enabled", "shadow_enabled"):
        pair(env, field, "boolean", "is_")
    read(env, "is_background_overridden", "boolean")
    add(env, "set_background_override", "enabled:boolean", "boolean", "写")
    pair(env, "background_color", "RGB", args="r:number g:number b:number")
    pair(env, "ambient_color", "RGB", args="r:number g:number b:number", result="boolean,string")
    pair(env, "ambient_intensity", "number", result="boolean,string")
    for field in ("skybox_rotation", "shadow_distance", "shadow_bias", "ibl_intensity", "ibl_rotation", "exposure_ev"):
        pair(env, field, "number")
    pair(env, "ibl_sync", "boolean")
    pair(env, "source", "string")
    pair(env, "tone_mapping", "string")
    for field in ("action", "key", "mouse_button"):
        for method in ("is_{}_down", "was_{}_pressed", "was_{}_released"):
            read("Input", method.format(field), "boolean", "name:string")
    read("Input", "get_axis", "number", "name:string")
    for method in ("mouse_position", "mouse_delta", "mouse_wheel"):
        read("Input", method, "number,number")
    for group in ("Physics", "Box2D", "Physics2D", "Physics3D"):
        spatial = group == "Physics3D"
        pair(group, "velocity", "Vec3" if spatial else "number,number",
             args="velocity:Vec3" if spatial else "x:number y:number")
        if not spatial:
            read(group, "raycast_xy", "table", "x:number y:number dx:number dy:number filter:table?")
            read(group, "overlap_point_xy", "table", "x:number y:number filter:table?")
        if group in ("Physics2D", "Physics3D"):
            read(group, "capabilities", "table")
            pair(group, "body_type", "integer")
            pair(group, "gravity_scale", "number")
            pair(group, "sensor", "boolean", "is_")
            pair(group, "filter", "integer,integer", args="category:integer mask:integer")
    for group, suffix, prefix in [("Physics","_world","world:string "), ("Physics3D","","")]:
        read(group, "raycast"+suffix, "table", prefix+"origin:Vec3 delta:Vec3 filter:table?")
        read(group, "overlap_point"+suffix, "table", prefix+"point:Vec3 filter:table?")
    read("Physics2D", "get_backend", "string")
    read("Physics2D", "require_capability", "boolean", "capability:string")
    read("Character", "state", "table")
    read("Game", "is_paused", "boolean")
    read("Save", "exists", "boolean", "slot:string")
    read("Save", "load", "table?,string", "slot:string")
    read("Animation", "sample", "table")
    for group, entries in {
        "Task": ["spawn fn:function", "cancel id:integer", "wait_frames count:integer", "wait_seconds seconds:number"],
        "Animation": ["play state:string restart:boolean?", "seek time:number", "set_speed speed:number",
                      "set_bool name:string value:boolean", "set_number name:string value:number", "trigger name:string",
                      "reset_trigger name:string", "set_paused paused:boolean", "set_time_scale scale:number"],
        "Character": ["move intent:Vec3", "move_planar x:number y:number", "jump", "teleport position:Vec3"],
        "Game": ["pause paused:boolean"], "Prefab": ["spawn id:string x:number y:number"],
        "Audio": ["play id:string volume:number loop:boolean?", "stop id:string", "set_volume id:string volume:number",
                  "set_looping id:string loop:boolean"],
        "UI": ["panel x:number y:number w:number h:number", "label text:string x:number y:number scale:number?",
               "button id:string text:string x:number y:number w:number h:number enabled:boolean?"],
        "Save": ["write slot:string values:table"]
    }.items():
        for entry in entries:
            method, _, args = entry.partition(" ")
            result = {"Task.spawn":"integer", "Task.wait_frames":"void", "Task.wait_seconds":"void",
                      "Prefab.spawn":"string", "UI.panel":"void", "UI.label":"void", "Save.write":"boolean,string"}
            add(group, method, args, result.get(group+"."+method, "boolean"))


def audit_bindings():
    """Check explicit native argument types independently of runtime key enumeration."""
    groups = dict(replay="Replay", inputApi="Input", uiApi="UI", gameApi="Game", saveApi="Save",
                  ambientApi="Scene.environment", sceneApi="Scene", animationApi="Animation",
                  prefabApi="Prefab", audioApi="Audio", physicsApi="Physics", spatial="Physics3D",
                  common="Physics2D", character="Character")
    cpp = dict(float="number", double="number", bool="boolean", int="integer", string="string",
               string_view="string", table="table")
    seen = set()
    for file in ("ScriptEngine.cpp", "ScriptPhysicsApi.inl", "ScriptEntityApi.inl", "ScriptRenderApi.inl"):
        text = (SRC/file).read_text(encoding="utf8")
        if re.search(r'(?<!lua_)\.set_function\(', text):
            raise ValueError("unguarded binding in " + file)
        if file == "ScriptEngine.cpp":
            # A later instance.environment["params"] refresh is not a registration.
            names = re.findall(r'(?<!\.)environment\["(\w+)"\]\s*=(?!=)', text)
            if len(names) != len(set(names)):
                raise ValueError("duplicate global binding")
            for method, signature in re.findall(r'api\.(\w+)\s*=\s*function\(([^)]*)\)', text):
                group = "Task" if method in ("spawn","cancel","wait_frames","wait_seconds") else "Animation"
                code = group + "." + method
                if code in seen or len(API[code]["params"]) != len(signature.split(",") if signature else []):
                    raise ValueError("duplicate or mismatched Lua facade " + code)
                seen.add(code)
        for match in re.finditer(r'registerMethod\((\w+),\s*"(\w+)",\s*\[[^\]]*\]\s*\(([^)]*)\)', text):
            table, method, signature = match.groups()
            if method == "_dispatch":
                continue
            group = groups.get(table)
            if table == "api":
                group = "Events" if method in ("subscribe","unsubscribe","publish") else "Entity"
            elif table == "proxy":
                if file == "ScriptRenderApi.inl":
                    group = "Component.Light" if method.endswith("angles") else "Component.MeshRenderer"
                else:
                    group = "Component." + re.findall(r'name\s*==\s*"(\w+)"', text[:match.start()])[-1]
            code = group + "." + method
            if code in seen:
                raise ValueError("duplicate registration " + code)
            seen.add(code)
            args = API[code]["params"]
            signature = re.sub(r'const |std::|sol::|&', '', signature)
            native = [a.split()[0] for a in signature.split(",") if a.strip()]
            if native == ["variadic_args"]:
                continue
            if len(args) != len(native):
                raise ValueError(code + " arity mismatch")
            for (_, kind), raw in zip(args, native):
                optional = raw.startswith("optional<")
                raw = raw.removeprefix("optional<").removesuffix(">")
                if raw == "object":
                    continue
                expected = "table" if kind.rstrip("?") in ("Vec3","Quaternion","RGB","RGBA") else kind.rstrip("?")
                if cpp[raw] != expected or optional != kind.endswith("?"):
                    raise ValueError(f"{code} {kind} vs {raw}")
    return len(seen)


def outputs():
    fields = re.findall(r'if \(key == "(\w+)"\) return visit', (SRC/"ScriptRenderApi.inl").read_text())
    if len(set(fields)) != 16 or len(fields) != 16:
        raise ValueError("material fields changed")
    md = ["# Lua API · 0.1.2", "", "由 `scripts/lua_api.py` 生成。[用法与限制](lua/SCRIPTING.md) · [LuaLS 提示](Arc.lua) · [机器清单与补全](lua_api.json)",
          "", "适用于 Editor Play 和 Player 的实体脚本。ID 为完整调用路径。组件示例的 p 由 `Entity.get_component(id, 类型名)` 返回，使用点调用。参数末尾 ? 表示可选，返回值末尾 ? 表示可能为 nil。≤0.1.1 表示该版本已存在，未追溯首次引入的开发快照。只读字段是宿主提供的值，改写 Lua 副本不会改写引擎。", "",
          "MaterialKey 可选 " + "、".join(f"`{x}`" for x in fields) + "。"]
    lua = ["---@meta", "-- Generated for LuaLS. Do not execute.",
           "---@class Vec3", "---@field x number", "---@field y number", "---@field z number",
           "---@class Quaternion: Vec3", "---@field w number",
           "---@class RGB", "---@field r number", "---@field g number", "---@field b number",
           "---@class RGBA: RGB", "---@field a number",
           "---@alias MaterialKey " + "|".join(repr(x) for x in fields)]
    test = ["-- Generated by scripts/lua_api.py. Compare both directions in the real VM.",
            "return {on_create=function()",
            "local function check(name,t,fields)",
            "  assert(type(t)=='table',name)",
            "  for k,v in pairs(t) do assert(fields[k]==type(v),name..'.'..k) end",
            "  for k,v in pairs(fields) do assert(type(t[k])==v,name..'.'..k) end",
            "end"]
    rows = sorted(API.values(), key=lambda a:(a["group"], a["status"]!="推荐", a["name"]))
    for group in sorted({r["group"] for r in rows}):
        proxy = group.startswith("Component.")
        receiver = group.replace("Component.","Arc")
        md += ["", "## " + (group or "全局"), "", "| ID 与签名 | 返回 | 权限 | 版本 | 入口 | 后端与条件 | 失败处理 | 示例 |",
               "| --- | --- | --- | --- | --- | --- | --- | --- |"]
        if group:
            lua += ["", "---@class " + receiver.replace(".", "_"), receiver + " = {}"]
        members = {"environment":"table"} if group=="Scene" else {}
        for r in (r for r in rows if r["group"] == group):
            code, name, args = r["id"], r["name"], r["params"]
            field = r["access"] == "只读字段"
            signature = code if field else code + "(" + ", ".join(k+":"+v for k,v in args) + ")"
            if r["preferred"] not in API:
                raise ValueError(code + " has no preferred target")
            role = r["status"] + (" → " + r["preferred"] if r["preferred"] != code else "")
            md.append("| " + " | ".join(["`"+signature+"`", r["returns"], r["access"], r["since"],
                                        role, r["limit"], r["error"], "`"+r["example"]+"`"]) + " |")
            lua.append("---" + role + " · " + r["limit"] + " · " + r["error"])
            symbol = (receiver+"." if receiver else "") + name
            if field:
                lua += ["---@type "+r["returns"], symbol+" = nil"]
            else:
                if code=="Entity.get_component":
                    for component in PROXIES[:-1]:
                        lua.append(f"---@overload fun(id:string, name:'{component}'): Arc{component}?")
                if code=="Entity.has_component":
                    lua.append("---@overload fun(name:string): boolean")
                for k,v in args:
                    lua.append("---@param "+k+("?" if v.endswith("?") else "")+" "+v.rstrip("?"))
                if r["returns"]!="void":
                    lua.append("---@return "+r["returns"])
                lua.append("function "+symbol+"("+", ".join(k for k,_ in args)+") end")
            kind = r["returns"] if field else "function"
            if not group:
                test.append(f"assert(type({name})=='{kind}','{name}')")
            else:
                members[name] = kind
        if group and group != "Component.ProjectComponent":
            expr = group
            if proxy:
                component = group.split(".")[1]
                target = "params.spatial" if component in ("RigidBody3D","Collider3D") else "Entity.id"
                expr = f'Entity.get_component({target},"{component}")'
            body = ",".join(k+"='"+v+"'" for k,v in members.items())
            test.append(f"check('{group}',{expr},{{{body}}})")
    test += ["assert(Transform.get_position==nil and Transform.set_position==nil)",
             "assert(Entity.get_component(Entity.id,'MaterialInstance')==nil)",
             "assert(Replay.external('probe')=='verified')", "end}"]
    return {REF/"LUA_API.md": "\n".join(md), REF/"Arc.lua": "\n".join(lua),
            REF/"lua_api.json": json.dumps(dict(materialKeys=fields, completions=sorted(rows, key=lambda r:r["status"]!="推荐")), ensure_ascii=False, indent=2),
            ROOT/"tests/lua/PublicApi.lua": "\n".join(test)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    declare()
    checked = audit_bindings()
    for path, text in outputs().items():
        content = text+"\n"
        if path.exists() and path.read_text(encoding="utf8") == content:
            continue
        if args.check:
            raise SystemExit(f"stale: {path}")
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(content.encode("utf8"))
    print(f"{len(API)} entries, {checked} declaration checks, 4 outputs OK")
