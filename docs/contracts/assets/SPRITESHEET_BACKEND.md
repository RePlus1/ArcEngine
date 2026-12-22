# SpriteSheet / Flipbook UV 后端契约

中央标签页使用纹理 UUID 与切片 UV 拼帧。后端提供数据、播放、渲染、撤销命令与 CPU 切片接口。

## 数据与兼容

- `Scene::SpriteComponent::uvRect`、`Animation::Frame::uvRect`、`Animation::Sample::uvRect` 均为 `{u0,v0,u1,v1}`，左上角为 `(0,0)`，默认整图 `{0,0,1,1}`。所有分量必须有限，且 `0 <= u0 < u1 <= 1`、`0 <= v0 < v1 <= 1`。
- SpriteSheet 从场景格式 17 引入，继续读取旧 1～16；后续格式 18 的物理扩展见 [平台碰撞形状](../physics/PLATFORM_COLLISION_SHAPES.md)。仅非整图 Sprite 写入可选 `spriteUV` 行，缺失时使用整图；Prefab 同样保留 UV。旧文件不在加载时覆写。
- `.arcflipbook` 继续使用版本 1，帧新增可选四数数组 `uvRect`；缺失即整图。保存整图帧仍省略该字段。错误数组、布尔/字符串或越界 UV 均拒绝。
- `FlipbookPlayer::sample()`、`Editor::previewFlipbook()` 输出当前 UV；`AnimatorSystem` 同步写入纹理与 UV。清理播放实例或移除 Animator 时，两者一起恢复作者初始值。
- `EditFlipbookCommand` 可一次提交整组切片帧，保留源文件哈希/文档代次检查和单步 Undo/Redo。撤销恢复原文件字节。Sprite 本身可用 `SetReflectedPropertyCommand(entity,"Sprite","uvRect",rect)`，非法值零写入。
- Scene / Game / Player 两种 Sprite 批处理路径均使用每个 Sprite 自己的 UV；同纹理不同裁剪仍可合批。整图四角端点与原顶点字节一致。

## CPU 切片接口

头文件：`include/Arc/Assets/SpriteSheet.h`，无 Qt、GPU、图像解码器或文件写入。

```cpp
Arc::Assets::SpriteSheetImage image{width, height, rgba8};
Arc::Assets::SpriteGridOptions options;
options.cellWidth = 32;
options.cellHeight = 32;
options.skipEmpty = true;
auto result = Arc::Assets::sliceSpriteSheetGrid(image, options);
// 或 options.mode = SpriteGridMode::RowsColumns; options.columns / rows。
auto automatic = Arc::Assets::sliceSpriteSheetAutomatic(image, {});
```

`SpriteSlice` 包含像素 `x/y/width/height` 和标准化 `uvRect`。传入 RGBA8 必须是左上原点、紧密排列的 `width*height*4` 字节。网格未开启 `skipEmpty` 时可传空像素跨度。

- `CellSize` 仅返回完整单格，舍弃不完整边缘；`RowsColumns` 要求可用像素能分成等尺寸整数单格，否则返回错误。
- `margin` 是四边相同的像素留白，`spacing` 为格间像素间距；网格按行优先返回。
- 判空与 Automatic 均以 `alpha > alphaThreshold` 为非透明，默认阈值 0。
- Automatic 使用四邻域连通，斜角接触的像素属于不同区域；返回每个区域的包围盒，按 `y` 再 `x` 排序。包围盒可能覆盖内部透明孔洞。
- `maxSlices` 默认 4096，可设 1～16384。图像单轴最多 16384，总像素最多 64 Mi；计算使用宽整数防溢出，Automatic 使用访问位图。超限失败，不返回截断后的部分结果。
- 成功但全透明时列表为空；失败时 `result.error` 非空且 `result.slices` 为空。调用方须先检查 `if(result)`，再创建帧 `{textureId, duration, slice.uvRect}`。

## 帧编辑约束

前端保持当前纹理 UUID，使用切片的 UV 构建帧并复用 `EditFlipbookCommand`；鼠标点选顺序由前端决定，不必按切片排序拼帧。预览读 `Sample::texture + uvRect`，按目标像素矩形显示；不将整张图集误当作单帧。保持 Edit 模式、文档 ID/代次失效和源哈希冲突保护，以及每 Clip 4096 / 总计 16384 帧的原限制。大图切片可在工作线程调用，须保持像素跨度的生命周期，并在回到 UI 后核对文档 ID/代次。无新增控件锚点，前端新增控件仍需稳定 `objectName`，新增文案走现有 I18n。

---

