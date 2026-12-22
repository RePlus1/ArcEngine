# 在外部编辑器使用 Lua 提示

从正在使用的 ArcEditor 安装目录打开 `docs`，确认其中有 [Arc.lua](Arc.lua)、[补全数据](lua_api.json) 和 [接口参考](LUA_API.md)。复制这个目录的完整路径。源码构建使用仓库的 `docs/reference`。请使用与可执行程序来自同一批次的声明，接口参考的版本标签表示目标 API 版本。

在 VS Code 中打开项目文件夹并启用 Lua Language Server。打开工作区设置 JSON，将下面的库路径替换为刚才复制的目录，Windows 可用正斜杠。已有 `Lua.workspace.library` 时只追加数组元素，保留其他设置和库。

```json
{
  "Lua.workspace.library": ["<安装目录>/docs"]
}
```

重新加载工作区，在脚本中输入 `Transform.`，查看候选、参数和返回类型。运行时拼接的组件名或动态字段可能无法推断。普通文本编辑无需 LuaLS。切换安装版本时同步替换库路径。不要把声明复制到 Assets、导入游戏或执行它。
