# Jolt Character Course (5.9)

Open `Game.arcproj`, then Play. No downloaded artwork or additional dependencies are required.

- **A / D**: walk, **Space**: jump, **R**: reset to the starting position.
- Reach the gold goal at the far right, then press **N** to enter the free 3D room.
- In the room use **WASD**, Space and R. Open `Assets/Scenes/Free.arcscene` directly for independent 3D editing.

The course uses a planar CharacterVirtual, a Sprite child, original concave mesh terrain (flat ground, ramp, three stair heights, a low obstacle and an overhang), a jump gap, a moving lift, a checkpoint sensor and a goal sensor. The 3D room uses the same controller contract and a static mesh visual. The physical roots retain unit scale; visual scaling belongs to children. Neither character uses Box2D.

View → Physics Collider Outlines shows the capsule, floor probe, support normal, velocity and plane axes. Physics Outline Worlds can filter Jolt/Box2D. Inspector exposes controller tuning and a fixed XY/YZ plane. Scene gravity is under the collapsed Scene settings section at the bottom.

Stop restores the edit scene. Sample scripts submit intent and read state; they do not integrate position or implement a second collision solver. Camera follow uses world positions. The sample deliberately has no animation, arbitrary-gravity movement, arbitrary-plane constraint, wall walking or root motion.

Source scenes contain `autoplay=false`.

All geometry, Lua and scene fixtures in this directory are original and dedicated to the public domain under CC0-1.0. Caches are generated locally and are not source artifacts. See [the controller contract](../../docs/contracts/physics/CHARACTER_CONTROLLER.md).
