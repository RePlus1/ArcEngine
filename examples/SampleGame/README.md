# SampleGame: Key Escape and regression playgrounds

按制作顺序讲解项目搭建、玩法脚本、两关流程与导出：[SampleGame 项目制作教程](TUTORIAL.zh-CN.md)。

## Complete game: Key Escape (stage 5, steps 12-13)

Open **KeyEscape.arcproj** in ArcEditor, press F5, and choose **NEW GAME**.
This is a second startup profile for the same project, assets and project UUID;
`SampleGame.arcproj` keeps the original scripting playground startup.

Use **WASD/arrows** to move the orange player. Collect all three green keys in
each level, then reach the blue gate at the upper right. Collected keys
disappear and the gate turns blue when unlocked. The first exit loads level 2
with a different obstacle layout and a faster red patrol; the second exit shows
**YOU ESCAPED!**. Walls block movement. The red patrol moves between endpoints,
costs one HP on contact, and allows 1.2 seconds of immunity between hits.
At zero HP, **RETRY LEVEL** resets that level's keys, position, HP and timer.
Victory offers **NEW GAME** or **MENU**. Close the window to exit Player.

**Escape/PAUSE** freezes movement, patrols and game time. The pause menu offers
Resume, Save, Load, Menu and volume controls; mouse and Tab/arrows + Enter work.
**CONTINUE** restores the saved level, position, HP, keys and elapsed time even
after Stop/Play or a new Player launch. Level 2 entry, death and victory save
automatically; use Save in the pause menu for an intermediate checkpoint.
Volume persists separately and applies to subsequent cues. Files use
`.arc/Saves/escape-progress.json`, `escape-settings.json` and `escape-transfer.json`.
The transfer slot carries data across scene VMs and is consumed on arrival.
Invalid progress shows an error without replacement; choosing New Game explicitly
starts a new progress slot. If a level fails preflight, the old scene retains a
usable pause menu with a load failure message.

The sample needs no animation, Tilemap or particle module. Existing Sprite,
Box2D, Lua, generated PCM cues and immediate game UI cover its complete loop.
The earlier physics, scene-flow and UI/save scenes remain independent regression
examples. Open them directly in the editor or set them as startup for Player.

To export this complete game, use File → Export Windows Game while opening
KeyEscape.arcproj, or pass that project to ArcExportTool. Player launches without
a terminal; the latest engine/SDL log is `Logs/Player.log` beside ArcPlayer.exe.
Keep the whole package in a writable directory. Old export directories retain
their original binaries; create a new export to use the updated windowed Player.

Verification on 2026-11-24: 163/163 Debug tests passed, including mapped movement
through both levels, locked exit, patrol reversal, pause, damage/death/retry,
fresh-runtime cross-level continuation, volume, corrupt saves, same-UUID project
isolation, saves at boundary walls and Editor Stop restoration. Native Qt two-level/Continue/Stop smoke
and native SDL two-level smoke passed. A Release export copied to a Chinese and
space-containing path ran without --project from an unrelated working directory
with only Windows system paths in PATH. The executable's PE subsystem is Windows
GUI (2), and logs were written to the package directory. Automated checks do not
substitute for a clean-machine test; screenshot inspection remained unavailable
because the window tool could not target the background Player window.

## Original Lua script playground

Open `SampleGame.arcproj` in ArcEditor, then double-click
`Scenes/ScriptSample.arcscene` in Assets. This scene is also the project's
Player startup scene. The older `runtime_regression.arcscene` remains available
with its original UUID for renderer regression checks.

## Controls

Press F5 to play. Game receives focus automatically; click inside it again after
using another panel. WASD or arrow keys move the orange player; hold the left
mouse button to rotate; Space resets its position and rotation. F6 pauses, F7
advances one frame, and Shift+F5 stops and restores the edit scene. Leaving Game
or hiding its tab releases held inputs. No gameplay input is forwarded from
Scene, Inspector or Console.

Controls are configured in `Settings/Input.json`. `Motion.lua` reads the
`MoveX`/`MoveY` axes; the controller queries `Reset`, `Turn`, and `Diagnostic`
actions. Edit bindings and restart Play to apply them in both Editor and Player.
The `Pause` action is reserved for game logic; F6 remains the editor pause shortcut.

Select `Player - WASD and Mouse` in Edit mode. Its ScriptComponent declares
`speed` and `turn_speed`; the scene overrides speed to 4. Change parameters,
save the scene with Ctrl+S, and Play again. These are scene overrides, not edits
to Lua defaults. Undo/Redo uses the editor's normal command history.

## Modules, tasks and diagnostics

`PlayerController.lua` imports the pure helper `Motion.lua`. Both require
registered Script metadata under this project's Scripts directory. A small
scheduled task prints a readiness message after waiting one frame. Pausing
freezes task time; Stop cancels tasks and discards runtime changes.

While playing or paused, save either script to reload the affected instance.
An invalid source preserves the last usable code. Press E in Game to trigger
an intentional runtime error; inspect its source line and traceback in Console,
then save `PlayerController.lua` to recreate the instance and resume execution.
Double-click the diagnostic to open its source. Reload recreates script-local
state at the current runtime transform; it does not rewind the scene.

The entire directory can be copied to a different location and reopened
through its `.arcproj`. Relative asset paths, metadata UUIDs and the startup
scene reference remain valid; the new open session owns fresh module/task state.

## Verification

From the repository root, with TEMP/TMP set to the configured location:

```powershell
build/windows-vcpkg/bin/Debug/ArcEditor.exe --project examples/SampleGame/SampleGame.arcproj --viewport-smoke-test
build/windows-vcpkg/bin/Debug/ArcPlayer.exe --project examples/SampleGame/SampleGame.arcproj --smoke-test
```

Both return 0 on success. The Editor smoke injects Qt keyboard/mouse events,
checks Step/focus release and script diagnostic recovery, then checks viewport
resize, docks, DPI, focus and texture upload. Player smoke routes synthetic SDL
events through the normal translator and Application input state, then checks
actual movement/rotation and script errors.

`SampleGame accepts input parameters pause reload recovery and project relocation`
is the automated integration test. It copies only source project assets into
small inspection fixtures under the configured TEMP, verifies parameter save,
input, Pause/Step, errors, failed/successful reload, Stop, restart, project
relocation, equal asset UUIDs across isolated sessions, and closed-session
rejection. These fixtures are retained for inspection; no extra build directory
is created.

Stage 4 verification on 2026-11-24: Debug ArcEditor/ArcPlayer/ArcTests built
incrementally; 125/125 tests passed; Editor and Player smoke exit codes were 0.
The original ScriptSample does not require textures, audio or physics assets.

Stage 5 input mapping verification on 2026-11-24: Debug incremental build,
129/129 tests, Editor Qt input smoke, and Player SDL input smoke passed.

## Physics and audio sample (stage 5, steps 4-6)

Open `Scenes/PhysicsAudioSample.arcscene` and press F5. WASD/arrows move a
dynamic orange box, blue walls block it, and the green area is a trigger.
Entering the trigger plays a pickup tone; hitting a wall plays a collision tone.
Space resets the character. L toggles a looping cue. F6 pauses simulation and
audio, F7 advances one physics/script frame with audio paused, and Shift+F5
stops playback and restores the edit scene. Console logs enter/exit events.

Inspector exposes RigidBody2D and BoxCollider2D with Undo/Redo, including body
type (0 static / 1 kinematic / 2 dynamic), gravity scale, velocity, collider size,
offset, material values, and Trigger. Keep physical entities at scene root.
The sample uses zero body gravity; set gravity scale to 1 for gravity experiments.
Its PhysicsController uses `fixed_update` and collision callbacks rather than
translating the Transform for normal movement.

To run it in Player, right-click its scene asset, choose **Set as Startup Scene**,
then launch Player with the normal `--project` option. Restore ScriptSample as
startup to return to the original scripting sample. The checked-in project
keeps ScriptSample as startup. Both native smoke commands also support a project
whose startup scene is PhysicsAudioSample and validate collision/audio callbacks.

The short PCM WAV tones in `Assets/Audio` were generated for this project; no
external audio assets or additional codecs are required. miniaudio opens the
default output device on first playback. Unavailable devices or corrupt assets
produce Console diagnostics; gameplay can continue.

Verification on 2026-11-24: Debug incremental build and 136/136 tests passed;
new PhysicsAudioSample Editor Qt physics/Step/Stop smoke and Player SDL
physics/collision/audio smoke both exited 0. Tests use the real decoder/mixer
offline to check PCM output, looping, volume, pause, cleanup and restart.

## Scene transitions and prefabs (stage 5, steps 7-8)

Open `Scenes/SceneFlowA.arcscene` and press F5. **N** switches between scenes A
and B; **P** spawns another pickup. Scene A plays a looping cue, which stops
when it is replaced. Scene B includes the physics sample and automatically
spawns a rotating yellow pickup from `Prefabs/Pickup.arcprefab`; Console logs
the new instance's UUID. WASD/arrows still move its orange physics player.
Stop restores the original edit document. To use Player, set SceneFlowA as the
startup scene through the Assets context menu; the checked-in startup remains
ScriptSample. The existing native smoke options recognize SceneFlowA and
validate switching and prefab script activation.

To create your own Prefab, select an entity in Hierarchy and choose **File →
Save Selection as Prefab...**, saving inside the project's Assets directory.
The selected subtree is captured. Double-click the resulting asset to edit
its document with Hierarchy/Inspector, then use Ctrl+S to save. New entities
in that document become children of the selected entity or prefab root.
Open a regular scene and right-click the Prefab asset → **Instantiate Prefab**.
Instantiation supports Undo/Redo and generates fresh entity UUIDs. Each instance
is a separate copy; editing the source affects future instances only.

Verification on 2026-11-24: Debug incremental build, 144/144 tests, Editor Qt
scene-switch/prefab/Step/Stop smoke, and Player SDL scene-switch/prefab smoke
passed. Automated cases also cover rejected targets, resource preflight failure,
old task/audio cleanup, project isolation, asset identity, recovery and undo IDs.

## Game UI and saves (stage 5, steps 9-10)

Open `Scenes/UiSaveSample.arcscene` and press F5. **NEW GAME** starts the
collection demo; WASD/arrows move, the HUD shows keys/HP/time, and collecting
three green keys opens the win screen and saves progress. Touching the red
wall costs HP. Escape or the HUD **PAUSE** button opens the pause menu, where
you can **RESUME**, **SAVE**, **LOAD**, return to **MENU**, or adjust volume.
Menus support mouse input or Tab/Up/Down followed by Enter.

To verify continuation: start, move, pause and save; Stop and Play again, then
choose **CONTINUE**. Position, HP, collected keys, elapsed time and completion
state are restored. Volume is stored separately when changed and restored on
the next Play. Files live inside this project at `.arc/Saves/progress.json` and
`.arc/Saves/settings.json`. Corrupt or unsupported saves show a load error;
Continue does not overwrite them. The original edit scene is restored by Stop.

For Player, set UiSaveSample as startup through the Assets context menu, then
run with `--project`. The checked-in project still starts ScriptSample. The UI
uses a small built-in ASCII font and shared ArcRenderer overlay; it introduces
no Qt dependency into Player and no external font dependency. This is the UI/save
demonstration, not the final two-level patrol-enemy game.

Verification on 2026-11-24: Debug incremental build and 150/150 tests passed.
Native Editor Qt UI/pause/save/restart/result and Player SDL
UI/pause/save/reload/result smoke checks both exited 0. Native UI smoke writes
save slots, so verification used copied projects under the configured
TEMP. Layout bounds and native rendering/input were tested; screenshot visual
inspection was unavailable for the background Player window.

## Windows export (stage 5, step 11)

In Edit mode, save your scene and choose **File → Export Windows Game...**.
Choose an existing parent directory; the exporter creates a new uniquely named
game directory inside it. It packages the project's configured startup scene.
The checked-in sample still starts ScriptSample. Set another scene as startup
in Assets before exporting when you want the UI/save or scene-flow demo.

Export requires the current **Release x64 ArcPlayer**, already built in the
existing `build/windows-vcpkg` tree. It validates the build stamp and executable
hash and reports missing files; it never installs or builds dependencies.
The console tool also supports a read-only `--dry-run` and an export-only
`--startup-scene UUID` override without changing the source project:

```powershell
.\build\windows-vcpkg\bin\Debug\ArcExportTool.exe `
  --project examples/SampleGame/SampleGame.arcproj `
  --runtime build/windows-vcpkg/bin/Release `
  --output build/windows-vcpkg/exports/MyGame-Windows
```

Copy the entire resulting directory and run **ArcPlayer.exe**. No `--project`,
editor, Qt, CMake or vcpkg is required. `game.runtime.json` points to
`project/Game.arcproj` relative to the executable, regardless of working
directory. Keep the directory writable: runtime caches and new save slots
are created inside `project/.arc`, with progress in `project/.arc/Saves`.

The package includes Player, its transitive DLL imports and installed MSVC
redistributable DLLs, four compiled shaders, Input.json, recognized Assets and
their .meta files. All recognized assets are included because Lua can load
scenes and prefabs dynamically; this is a directory package, not an archive
or asset-pruning pass. UUIDs are preserved. Missing metadata, broken declared
asset references, invalid scenes and missing runtime files block export.
Source caches, editor settings, autosaves, existing progress and PDBs are excluded.

`export-manifest.json` records relative file paths, sizes and SHA-256 hashes.
`ThirdPartyNotices` contains the installed dependency notice set, including
some unused libraries. Existing export directories are never replaced or
deleted. Failed writes retain a named `.partial-UUID` sibling for inspection;
choose a new output path to retry. No automatic cleanup occurs.

Verification on 2026-11-24: Debug incremental build, Release Player build and
156/156 tests passed. Real exports launched without `--project` from an unrelated
directory with only Windows system directories in PATH. The UI/save export
also passed its pause/save/reload/result smoke after copying to a path containing
Chinese characters and spaces. This was verified on the development machine;
a clean Windows system has not yet been tested.

The final native Editor input/Step/focus/reload smoke and a separately exported
scene-transition/Prefab sample also exited 0.
