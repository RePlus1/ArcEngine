# A2 Skinning Sample

自制四顶点、双骨骼面片，用于验证骨架资源和 GPU 蒙皮，不使用下载模型。打开 `SkinningSample.arcproj` 可看到两个共享同一蒙皮网格的参考姿态实例。

`Assets/Models/rig.gltf` 与 `rig.bin` 是模型源文件，`.meta` 保留 Skeleton、SkinnedMesh、AnimationClip 的稳定派生 UUID。`SourceAlternatives/rig.glb` 是同一自制输入的独立容器版本，可另行导入验证；它不属于此项目的 Assets，也不参与默认导出。

模型包含 Translation/Linear、Rotation/Step、Scale/CubicSpline 三类通道数据。A2 只导入这些通道，尚不播放 AnimationClip。打开或 Play 时保持参考姿态是预期行为，自动采样、循环、状态与混合属于 A3。

接口与支持限制见 [A2 交付说明](../../docs/contracts/animation/ANIMATION_A2_SKINNING.md)。
