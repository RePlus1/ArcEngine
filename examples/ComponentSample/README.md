# Component Composition

打开 `ComponentSample.arcproj`，启动 Play，或用 ArcPlayer 的 `--project` 指定此文件。

角色只挂载 Health、Inventory、Interaction 三个有序脚本组件，每个 Lua 同时声明字段与行为。启动时受伤 25 点、获得钥匙、打开门并变绿；最后一个组件读回存档并输出：

```text
Component composition passed: hp=75 keys=1 doorOpen=true
```

通过 **Add Component** 搜索并添加组件，在 Inspector 中分别启停、排序、编辑字段、Reset、删除和撤销。Health 的 Damage 与 Inventory 的 Pickup Keys 是可编辑配置；hp、keys 和 doorOpen 也保存在同一个组件实例中。更改顺序可观察顺序断言与错误隔离。Play 中 **Reload Instance** 只重建指定行为，字段继续保留；Stop 恢复编辑快照。

详见 [组件契约](../../docs/contracts/scripting/CUSTOM_COMPONENTS.md)。
