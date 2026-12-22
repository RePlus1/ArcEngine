# Static model sample

Open `ModelSample.arcproj` in ArcEditor, then open `Assets/Scenes/ModelMixed.arcscene`
from Assets. Press F5 for Game view. ArcPlayer accepts the project with `--project`.

The scene contains a two-submesh glTF with an original 2×2 texture, a cutout material,
a negatively scaled instance, a transparent mesh, world sprites and a legacy layer
sprite. Model subresource UUIDs are stored in the glTF `.meta` file. The source glTF
also preserves a node hierarchy for the later model placement workflow.

Geometry and texture data are original CC0 fixtures; see `Assets/Models/LICENSE.txt`.
Drag an imported model from Assets into Scene to create its node hierarchy. The
editor switches to 3D view and frames the model. Use F in Scene or View → Focus
Selected Model, W/E/R and X/Y/Z; select a mesh node to inspect its material slots.
Placement, transforms and slot overrides support Undo/Redo and Prefabs.

Export Windows Game packages converted models and their dependencies. The Player
reads `RuntimeModels` from the package without a development cache or Qt.
See [model editing and export](../../docs/guides/editor/MODEL_EDITING_EXPORT.md).
Models have no physics collision; complete performance acceptance is a later step.
