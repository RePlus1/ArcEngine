# ArcEngine 0.1.2

ArcEngine is a C++20 game engine for 2D and 3D games. Build a scene in the Qt editor, add gameplay with Lua or visual logic graphs, and run it in the editor or export a standalone Windows game.

**Development release · Windows x64 · Direct3D 11**  
This source preview includes the editor, player, export tool and sample projects. Project formats and APIs can change. Keep a backup before saving an older project.

**中文入门**　编译后启动 ArcEditor，打开 `examples/SampleGame/KeyEscape.arcproj`，按 F5 并选择 **NEW GAME**。每关收集三把绿色钥匙，再走到右上角的蓝色出口。可对照[制作教程](examples/SampleGame/TUTORIAL.zh-CN.md)查看脚本、碰撞与切关实现。

## Build on Windows

Use Visual Studio 2022 with **Desktop development with C++**, CMake 3.25+, Ninja, Git, Python 3.10+ and a bootstrapped [vcpkg](https://github.com/microsoft/vcpkg) checkout. Set `VCPKG_ROOT` to the checkout directory. Run these commands from the repository root in an x64 Developer PowerShell.

```powershell
cmake --preset windows-vcpkg
cmake --build --preset windows-release
.\build\windows-vcpkg\bin\Release\ArcEditor.exe
```

The first configure can download and compile dependencies from [vcpkg.json](vcpkg.json). To reuse a compatible installed tree, run the following **instead of** the first command. Replace the example path with the directory containing `x64-windows`.

```powershell
cmake --preset windows-vcpkg -DVCPKG_MANIFEST_INSTALL=OFF -DVCPKG_INSTALLED_DIR="<installed-root>"
```

For a Debug build, run `cmake --build --preset windows-debug`. Check the Lua API reference and editor declarations with `python -B scripts/lua_api.py --check`.

## Play a sample

Open a project in ArcEditor and press **F5**. Use **Stop** to return to the scene. Work on a copy if you want to keep the original sample unchanged.

| Project | What to try |
| --- | --- |
| [Key Escape](examples/SampleGame/README.md) · `examples/SampleGame/KeyEscape.arcproj` | Choose **NEW GAME**. Use WASD or the arrow keys to collect three green keys per level, avoid the red patrol and reach the blue gate. |
| [Character Course](examples/CharacterSample/README.md) · `examples/CharacterSample/Game.arcproj` | Walk with A/D, jump with Space and reset with R. Inspect the Jolt character controller and follow camera. |
| [Logic Graph](examples/LogicGraphSample/README.md) · `examples/LogicGraphSample/LogicGraphSample.arcproj` | Open `Assets/Scenes/Flow.arcscene` to explore visual gameplay logic. |

## What to explore

- **Scenes and gameplay** — Edit entities and components, script behavior in Lua, or connect logic graph nodes. Box2D and Jolt simulate separate physics worlds.
- **Rendering** — Combine sprites and 3D geometry, preview skinned models, and light a scene with direct lights, directional shadows and image-based lighting through bgfx.
- **Export** — Build a standalone game and run it outside the editor. See the [Windows export guide](docs/guides/exporting/EXPORT_AND_TROUBLESHOOTING.md).

Most guides are in Chinese. Start with [Getting started](docs/guides/getting-started/GETTING_STARTED.md), [Scene editing](docs/guides/editor/LEVEL_EDITING.md), [Models and animation](docs/guides/editor/MODEL_EDITING_EXPORT.md), [Logic graphs](docs/guides/editor/LOGIC_GRAPHS.md), [Lua editor setup](docs/reference/LUA_EDITOR.md) or the [Lua API reference](docs/reference/LUA_API.md).

## License

ArcEngine's own code and documentation are available under the [MIT License](LICENSE). Some sample assets and test fixtures carry separate notices. See [NOTICE.md](NOTICE.md) and [third-party notices](docs/release/THIRD_PARTY_NOTICES.md) for details.
