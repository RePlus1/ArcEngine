# 3D Scene 地面网格

默认启动仍为 2D。按 F3（View / 3D Scene View）切换到 3D 时，独立编辑相机使用俯视原点的初始位置；这不会修改游戏 Camera 组件、2D 相机或场景文件。后续切换视图保留编辑相机的导航位置，不会每次重置。

3D 默认显示 y=0 的 XZ 平面网格。View / 3D Ground Grid（视图 / 3D 地面网格）控制显示，测试锚点为 `SceneGridToggle`；在 2D 模式下该项禁用。显示选择仅保存在当前编辑器会话中，新启动默认开启。

近处默认每格 1 单位、每 10 格标记主线，红色表示 X 轴、蓝色表示 Z 轴。随相机高度增加调整刻度，远处逐渐淡出。网格采用有限、有界的可视区域模拟延伸地面，不宣称无限几何或新增任意大世界精度。它不创建实体、不参与拾取/物理/撤销、不进入 Game 或导出场景。

## 渲染实现

`Rendering::buildEditorGroundGrid(cameraWorld, camera, viewportHeight)` 位于 `include/Arc/Renderer/EditorGrid.h`，生成有界网格顶点和索引。仅接受有效透视相机；正交相机沿用原二维网格。几何始终位于 y=0，轴线单独着色，分段顶点透明度实现远端淡出；线宽使用实际 framebuffer 高度。

Renderer 复用现有 Sprite 着色器和白色纹理，网格作为一个批次提交，安排在不透明物体之后、透明物体与选择辅助图形之前。启用深度测试、不写深度，使前方物体能遮挡网格。模型路径同样只增加一个网格批次，不将每条网格线拆为模型排序列表中的独立绘制。

## 编辑器接口

`EditorRenderContext::setSpatialGridVisible(bool)`、`spatialGridVisible()`；空间视图通过 `EditorSceneView::showGrid` 传入 Renderer。

---

