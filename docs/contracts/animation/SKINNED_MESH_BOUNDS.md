# 蒙皮网格包围盒查询与视口接入

普通网格和蒙皮绑定 UUID 共用包围盒查询。视口点击、选中框与聚焦需要区分参考姿态和当前视口的已提交姿态。

## 接口与坐标空间

头文件：`Arc/Renderer/Renderer.h`、`Arc/Renderer/MeshBounds.h`。

```cpp
std::optional<Rendering::MeshBoundsSnapshot> Renderer::referenceMeshBounds(
    Core::Uuid mesh, const glm::mat4& entityWorld = glm::mat4(1)) const;
std::optional<Rendering::MeshBoundsSnapshot> Renderer::submittedMeshBounds(
    Rendering::ViewportId viewport, Core::Uuid entity) const;
```

返回值按值持有：

- `model`：所属模型 UUID；`mesh`：当前 MeshRenderer 引用的 UUID，蒙皮情况下是 SkinnedMesh 绑定 ID，不是基础 Mesh ID。
- `localBounds`：蒙皮矩阵作用后的保守局部 AABB，尚未乘 `meshDelta`。
- `meshToWorld`：已包含 `entityWorld * palette.meshDelta`；普通网格为 `entityWorld`。
- `worldBounds`：将 `localBounds` 的八个角乘 `meshToWorld` 后得到的世界 AABB。

**不要再对 `worldBounds` 乘实体矩阵，也不要再对 `meshToWorld` 乘 `meshDelta`。** `entityWorld` 应包含完整父链。反射和非等比缩放受支持；奇异、透视、非有限矩阵及溢出包围盒返回空。

`referenceMeshBounds` 适用于普通 Mesh 和 SkinnedMesh 绑定 UUID。模型必须已成功上传到该 Renderer。蒙皮查询复用上传时计算的不可变参考姿态，不重新解析模型、遍历骨架或计算蒙皮矩阵。不存在的资源或无效世界变换返回空。

`submittedMeshBounds` 返回该视口最近一次成功场景绘制提交时的实体包围盒，直接复用那次提交所使用的姿态与变换，查询本身不计算骨骼。它不是 GPU 完成或像素可见性证明，包围盒也不是精确三角形命中检测。

## 生命周期与缓存规则

- 查询与渲染、模型上传/释放一样，只能在 Renderer 所属提交线程调用；返回的值可独立保存，但不会自动更新。
- 按视口保存快照。Scene / Game 视口即使拥有同一实体 UUID，也分别使用自己的姿态结果。
- 每次 Scene / Game 渲染尝试先撤销该视口旧结果；仅成功完成场景提交后发布。未绘制、禁用、无效姿态、缺失主相机或失败的提交不会返回上一帧旧命中数据。
- 成功上传/重传模型、移除驻留模型、`clearModels()`、`renderFrame()` 的诊断画面及 shutdown 撤销所有提交快照。失败的上传保留原驻留模型与原快照。
- 销毁视口撤销该视口结果。资源参考查询在模型移除或 shutdown 后返回空。
- 前端切项目/文档时立即清除自己的缓存，并捕获、核验项目 session、文档 ID/代次与当前视口身份。新文档首轮提交前不使用旧文档快照；后端不会读取 Qt 文档代次。
- 同一文档中的 Transform、网格或姿态变化后，应先更新该视口，再使用新的提交快照。不要用一次性的参考包围盒代替当前姿态结果。

## 前端实施步骤

1. `EditorRenderContext.h/.cpp` 增加上述两个查询的薄封装，转发给现有 `renderer_`。不要在 UI 内重新调用 `skinningPalette`，也不要仅把 `model.meshes` 加到旧 `bounds_` 后忽略 `model.skinnedMeshes`。
2. `BgfxViewport.cpp` 点击拾取和框选使用**当前视口**的 `submittedMeshBounds(viewportId, entity.id)`。检查当前实体仍有效、MeshRenderer 仍启用，且 `snapshot.mesh == component.meshAsset`。空结果跳过；有显式姿态但被拒绝时，禁止悄悄改用参考姿态参与拾取。
3. 透视/正交空间点击共享射线检测：

   ```cpp
   auto snapshot = context.submittedMeshBounds(viewportId, entity.id);
   if (snapshot && snapshot->mesh == mesh.meshAsset) {
       auto distance = Arc::Assets::intersectModelBounds(
           snapshot->localBounds, snapshot->meshToWorld, ray);
       // 沿用已有最近距离、投影深度和 Sprite 遮挡判定。
   }
   ```

   对正交视口也应构造合法射线，沿用同一坐标空间；不要混用屏幕坐标与局部 AABB。
4. 选中包围框使用 `localBounds` 八角乘 `meshToWorld`，再投影到当前视口。聚焦使用当前实体及后代快照的 `worldBounds` 并集，直接传给已有世界包围盒聚焦接口。不得再次应用父节点或实体矩阵。
5. 需要在首次绘制前从层级树聚焦参考模型时，可显式使用 `referenceMeshBounds(meshId, scene.worldTransform(entity))`。这只是参考姿态聚焦回退，不应用于覆盖当前动态姿态的点击判定；资源尚未驻留时等待上传和下一次绘制。
6. 不要求 Collider3D 或刚体；可视网格的选择与物理碰撞解耦。操作仅改变编辑器选择/相机状态，不写场景、资源或 Undo 历史。

## 编辑器接口

`Renderer::referenceMeshBounds(Core::Uuid, const glm::mat4&) const`、`Renderer::submittedMeshBounds(ViewportId, Core::Uuid) const`，返回 `std::optional<MeshBoundsSnapshot>`，字段及坐标约定见上文。

---

