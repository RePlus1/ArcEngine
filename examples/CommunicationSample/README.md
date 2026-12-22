# 实体通信与死区镜头样板

在 Editor 打开 `CommunicationSample.arcproj`，从 Assets 双击
`Scenes/Communication.arcscene`，按 F5 运行；也可用 Player 的 `--project` 打开。

- WASD 移动玩家。玩家在死区内时镜头保持不动，越界后平滑跟随。
- E 给指定的门发送 `open` 消息，门升起并发布 `door_opened` 事件，玩家收到事件后变绿。
- R 发布 `reset` 事件，门关闭、玩家恢复蓝色。
- X 请求销毁门；门及其脚本在当前更新批次结束后移除。Stop 后再 Play 恢复样板。
- Stop 后在 Inspector 调整 Camera 的 target、死区、平滑速度和相机中心范围。
  target 和 door 是实体引用，可从 Hierarchy 拖入或使用下拉框选择。

门是纯视觉示范，没有碰撞；相机范围限制的是相机中心，不自动从地图计算边界。
这是 XY 卷轴镜头示例，使用未旋转的正交相机。
接口、投递时序和限制见 [脚本文档](../../docs/reference/lua/SCRIPTING.md#entity-communication)。
