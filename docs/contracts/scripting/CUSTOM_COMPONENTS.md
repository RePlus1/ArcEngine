# 脚本就是自定义组件

一个 Lua 文件同时声明组件类型、可编辑字段和行为。通过 **Add Component** 搜索并挂载，Inspector 为每个实例单独显示名称、字段、启用、排序、删除及重载。无需另写或额外挂载数据组件。

打开 `examples/ComponentSample/ComponentSample.arcproj`：角色依次挂载 Health、Inventory、Interaction。启动后生命值变为 75，拾取一把钥匙，打开门并变绿，最后写入并读回存档。

## 定义与使用

```lua
return {
    component = {
        id = 'project.Health',
        name = 'Health',
        version = 1,
        fields = {
            { id = 'hp', name = 'Hit Points', type = 'number',
              default = 100, min = 0, max = 100 }
        }
    },

    take_damage = function(self, amount)
        self.hp = math.max(0, self.hp - amount)
    end
}
```

其他组件可以查询并调用：

```lua
local health = Entity.get_component(Entity.id, 'project.Health')
if health then
    health:take_damage(10)
    print(health.hp)
end
```

`self.hp`、查询代理的 `health.hp`、Inspector 和场景保存访问同一份实例字段，不在 Lua 中另存一份生命值。`params.hp` 是这份字段的兼容访问别名。直接赋非法值会报错；需要自行处理失败时可调用 `health.set('hp', value)`，校验失败返回 false。`health.get('hp')` 返回字段值副本。

未声明的 `self.timer` 等成员是 Lua 临时状态，不保存到场景。生命周期函数、`component`、`parameters`、`get/set` 等名称不能声明为字段；字段也不能与同名方法冲突。定义了 `component.fields` 的脚本不再声明另一份 `parameters`。

字段支持 `bool`（也接受 `boolean`）、64 位 `integer`、`number`、`string`、`vec2/vec3/vec4` 和 `asset`。向量默认值可写 `{1, 2, 3}` 或 `Vec3(1, 2, 3)`；资源默认值为 UUID 字符串或空字符串。字段 ID 稳定，显示名可独立调整。数组、嵌套对象和泛型尚不作为可编辑字段类型开放。

声明沿用 Lua 资源的 `.meta` UUID、导入与缓存身份；内部 Schema 从 Lua 的受限声明求值结果生成，不调用生命周期或玩法方法。导入器、Core、Player 不依赖 Editor/Qt，也不存在额外的组件定义资源类型。

## 实例、生命周期与查询

- 每次挂载创建独立实例 UUID、字段数据、Lua 环境、模块缓存、任务及订阅。同一 Lua 可重复挂载。
- 执行顺序为实体 UUID、实体内组件列表顺序。上移/下移改变列表顺序，不依赖哈希遍历。
- `Entity.get_component(entityId, typeId)` 取首个可用实例。第三个可选参数为实例 UUID，可精确查询重复挂载的组件。缺失脚本或不可运行实例不能获得可执行代理。
- Play 中 **Reload Instance** 只重建指定行为；文件热重载重建使用该脚本/模块的实例。已保存的字段继续保留，临时 Lua 状态重新创建。旧代理、方法包装和本机实体写入接口检查实例代际。
- 单实例回调错误停止该实例，其他实例继续；诊断包含实例 UUID。缺失/无效实例与健康实例共存时，健康实例及物理继续运行，修复后可原位重载；旧单脚本全部加载失败仍拒绝启动。
- 关闭、Stop、删除和切关逐实例执行清理。Play 修改运行快照，Stop 恢复编辑场景；Lua 的运行时字段变化不进入编辑器撤销历史。

原来只返回生命周期和 `parameters` 的 Lua 继续可用，也从统一 Add Component 入口挂载；Inspector 按脚本文件名显示。通用 Script 容器不再作为主要挂载界面。

## Schema、约束与演进

`component` 可以声明 `requires` 和 `excludes` 类型列表。添加时校验依赖与互斥；移除最后一个被其他组件依赖的实例会被拒绝。重复类型定义由两份不同 Lua 提供时，两份都不注册，显示诊断。

字段状态随脚本实例保存，内部包含类型 ID、版本、值和按字段记录的资源引用。普通字符串即使恰好是 UUID，也不会被当成资源。复制、Prefab 和 Undo 保留字段值，生成或恢复正确的实例身份；实体引用参数与实例 UUID 分开处理。

版本升级显式声明逐级迁移：

```lua
migrations = {
    { from = 1, rename = { oldHp = 'hp' }, remove = { 'obsolete' } }
}
```

每条迁移升一级，新字段补默认值。显示名变更无需更改字段 ID；类型变化不隐式转换，可显式移除旧字段并采用新默认值。字段冲突、版本缺口、未来版本及非法候选均保持原实例不变。

未知字段继续保留；只有显式 remove 才会删除。脚本缺失、声明不兼容或迁移失败时，Inspector 显示诊断，实例字段仍可保存和恢复。项目和运行时各自拥有组件目录，关闭会释放；不同项目使用相同资源 UUID 不会共享定义或实例。

## 编辑器、AI 与导出

Inspector 的字段编辑、Reset、添加、删除和排序通过统一场景事务执行，支持 Undo/Redo。结构变更先在私有候选中完成，实体或世界矩阵借用未释放时不提交替换。

AI 沿用 `component.add/remove`、`entity.set_property` 操作内置组件和自定义组件；项目类型必须有显式共享的 Lua 资源。重复实例的修改/删除需要提供 `instance` UUID。源文件变化会让已准备预览过期。`script.propose` 在一个 Lua 文件中生成声明与行为，并校验语法和声明；元数据模块也必须显式共享，不执行玩法回调。

旧 `data.add/remove/set/propose` 命令和单独的数据组件入口已移除。模型仍不能执行 Shell、联网、任意文件读写或绕过用户的应用确认。

Windows 导出预检所有脚本声明、实例迁移和资源引用，收集 Lua 与字段依赖。Player 使用相同的运行时 Schema 与行为实现，不依赖编辑器。存档通过现有 `Save.write/load` 显式保存玩法字段，示例包含读回断言。

## 本次直接迁移

按本轮要求，旧 `.arccomponent` 不保留兼容执行路径。仓库中实际使用的三份定义已合入 `Health.lua`、`Inventory.lua`、`Interaction.lua`，场景值迁入对应脚本实例；保留脚本资源 UUID、执行顺序和实例 UUID。旧定义与 sidecar 叶文件已移除，未删除目录或清理缓存。

场景格式更新为 14。旧单脚本场景及不含独立数据组件的旧多脚本场景仍可读取；包含旧独立数据条目的文件明确拒绝加载并要求先迁移，不静默忽略其数据。保存版本 13 文件前保留 `.pre-v14` 备份。

## 验证

```powershell
./tests/Run-CustomComponents.ps1 -Configuration Debug
./tests/Run-CustomComponents.ps1 -Configuration Release -ExportSmoke
```

脚本只使用现有 `windows-vcpkg` 和指定的 D 盘 TEMP/缓存，保留测试夹具，并排除会清空目录的两项既有缓存测试。Release 导出验证将示例复制到临时夹具，生成独立游戏，在纯系统 PATH、不同工作目录启动 Player，检查玩法及存档断言。日志和二进制哈希保存在构建目录。

C6 原生动态插件仍属后续范围。实际模型生成质量仍需逐次预览验收。

2026-12-03 验收：Editor、Player、Tests、ExportTool 均在原 `windows-vcpkg` 增量编译成功。Debug/Release 各 **419/419** 通过，包含 19 项组件专项；总发现 421 项，按约束排除两项清空目录的缓存测试。独立 Release 导出计划包含 61 个源文件，Player 在纯系统 PATH、不同工作目录下退出码 0，确认 `hp=75 keys=1 doorOpen=true` 和存档读回断言通过。夹具保留，未重新配置构建，未安装或重编第三方依赖。
