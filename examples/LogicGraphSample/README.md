# Logic Graph 0.8

打开 `LogicGraphSample.arcproj`，载入 `Assets/Scenes/Flow.arcscene`。

Play 后，绿色方块先移动到 x=7，等待一帧，再尝试一个故意无效的旋转写入；error 路径把位置设为 x=9，调试节点输出 `0.8 export passed` 及当前执行变量。控制台观察表显示最新数据，Stop 恢复原场景状态。

在资源面板双击 `Assets/Scripts/Flow.lua` 可编辑逻辑图。`Assets/Flow.arcprefab` 保存同一逻辑实体，可实例化验证。模型、网络和 AI Provider 均不需要。

本示例由版本 1 图文档编译为最小索引指令，保留普通脚本资源身份及节点 ID。详见[使用说明](../../docs/guides/editor/LOGIC_GRAPHS.md)。
