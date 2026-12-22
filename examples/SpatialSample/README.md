# Spatial Sample

打开 `SpatialSample.arcproj`；首次打开时，在 Assets 中双击 `Scenes/SpatialDepthSample.arcscene`，再按 F5 运行。在 Game 视口按 **P** 切换正交/透视，按 **R** 重新加载本场景。Player 会直接使用项目启动场景。

- 倾斜父节点带动蓝色、红色 Sprite 移动和旋转；红色近平面遮住蓝色远平面。
- 绿色远透明层与黄色近透明层叠加，混合次序由世界距离决定。
- 低 alpha 白色平面被裁剪，不应遮住后方颜色。
- 左上青色单面正面应可见，右上镜像白色背面应被剔除。
- 粉色 Billboard 保持相机对齐，同时跟随父节点移动。

Scene 视口按 **F3** 开关三维编辑，右键拖动观察、右键加 WASDQE 飞行；W/E/R 选工具，X/Y/Z 选轴。编辑相机与 Game 主相机相互独立。

保存、关闭后重开保留编辑变换；Stop 恢复编辑场景，运行时动画不会写回源文件。样板只使用局部平面 Sprite，不需要 Mesh 或 3D 物理。

UUID 在项目上下文内解析。
