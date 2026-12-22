# A1 Flipbook 样板

用新构建的编辑器打开 `FlipbookSample.arcproj`，进入 Play。两个色块实例共享四状态资源，各自使用 1× 与 0.5× 播放速度，每 0.75 秒在 Idle / Run / Jump / Hurt 之间切换；Space / H 可触发 Jump / Hurt。Console 的 `animation:...` 输出来自进入标记。

`Assets/Animations/Hero.arcflipbook` 包含四张自制颜色图片、逐帧时长和左右脚步事件。脚步事件是音频/特效接入点，样板不以事件执行命中判定。完整契约见 [A1 文档](../../docs/contracts/animation/ANIMATION_A1_FLIPBOOK.md)。此样板验证帧动画与事件，不包含角色美术或骨骼蒙皮。
