"""Reviewed source paths and independent install names. No recursive documentation copy."""
import json
from pathlib import Path
import posixpath
import re

LINK = re.compile(r'(!?)\[([^\]\n]*)\]\(([^)\n]+)\)')
def unique(pairs):
    result = {}
    seen = set()
    for name, value in pairs:
        if name.casefold() in seen:
            raise ValueError(f"Duplicate document: {name}")
        seen.add(name.casefold())
        result[name] = value
    return result

def documents(repo):
    names = json.loads((repo/"packaging/windows/documents.json").read_text("utf8"), object_pairs_hook=unique)
    paths = set()
    for name, rel in names.items():
        if (Path(rel).name != name or Path(name).name != name or Path(rel).drive or
                Path(rel).root or ".." in Path(rel).parts or ":" in rel or "\\" in rel or
                rel.casefold() in paths or name.startswith(".") or name.endswith((" ", "."))):
            raise ValueError(f"Unsafe document mapping: {name} -> {rel}")
        paths.add(rel.casefold())
    return names

def links(text, src, out, mapped):
    def replace(m):
        image, label, url = m.groups()
        if url.startswith(("https://","http://","mailto:","#")):
            return m.group()
        raw, sep, anchor = url.partition("#")
        key = posixpath.normpath(posixpath.join(posixpath.dirname(src),raw))
        if key not in mapped:
            return label
        target = posixpath.relpath(mapped[key],posixpath.dirname(out))
        return f"{image}[{label}]({target}{sep}{anchor})"
    return LINK.sub(replace,text)

def collect(repo, dest, public=False):
    mapped = {"LICENSE":"LICENSE", "NOTICE.md":"NOTICE.md"}
    for name, rel in documents(repo).items():
        if name == "RELEASE_NOTES_1_0.md" and "VERSION 1.0.0" not in (repo/"CMakeLists.txt").read_text("utf8"):
            continue
        mapped["docs/"+rel] = "docs/"+(rel if public else name)
    pending = {}
    for src, out in mapped.items():
        p = repo/src
        target = dest/out
        if p.resolve()!=p or not p.is_file() or target.exists() or target.resolve()!=target:
            raise ValueError(f"Missing, linked or conflicting document: {src} -> {out}")
        data = p.read_bytes()
        if not data.strip() or b"internal-doc-redirect" in data or b"<!-- redirect" in data:
            raise ValueError(f"Expected full text: {src}")
        if p.suffix == ".md":
            text = links(data.decode("utf-8-sig"),src,out,mapped)
            if public:
                # Drop navigation-only footers whose internal links were removed.
                text = re.sub(r"(?m)^历史资料[ \t　]+(?:后端交接原文|前端交接原文|历史验证)(?: · (?:后端交接原文|前端交接原文|历史验证))*\r?\n?", "", text)
                if src == "NOTICE.md":
                    text = text.replace("项目所有者在本次会话确认", "项目所有者确认")
            if not text.lstrip().startswith("#"):
                raise ValueError(f"Missing title in {src}")
            data = text.encode("utf8")
        pending[target] = data
    for path, data in pending.items():
        path.parent.mkdir(parents=True,exist_ok=True)
        with path.open("xb") as stream:
            stream.write(data)

def sample_text(text):
    text = re.sub(r"(?i)[a-z]:[\\/][^\x60\r\n ]*?[\\/]ArcEngine[\\/]", r".\\", text)
    return text.replace("D 盘", "可写").replace("可写现有", "现有可写")


def public_docs(repo,dest):
    collect(repo,dest,True)
    version = json.loads((repo/"vcpkg.json").read_text("utf8"))["version-semver"]
    template = repo / "PUBLIC_README.md"
    if template.is_symlink():
        raise ValueError("Linked public README")
    if template.exists():
        data = template.read_bytes()
        title = f"# ArcEngine {version}"
        if not data or data.decode("utf8").splitlines()[0] != title:
            raise ValueError(f"Expected first line: {title}")
        with (dest / "README.md").open("xb") as stream:
            stream.write(data)
        return
    (dest/"README.md").write_text(f"""# ArcEngine {version}

Build 2D and 3D games with the [scene editor](docs/guides/editor/LEVEL_EDITING.md),
[model and animation tools](docs/guides/editor/MODEL_EDITING_EXPORT.md),
[visual logic graphs](docs/guides/editor/LOGIC_GRAPHS.md) and [Lua](docs/reference/LUA_EDITOR.md).
See [Windows export](docs/guides/exporting/EXPORT_AND_TROUBLESHOOTING.md) to create a standalone game.

Windows x64 • Direct3D 11 • MSVC C++20 • CMake • Ninja • Python 3.10+

From an x64 Developer shell set VCPKG_ROOT and use the dependencies in vcpkg.json.
With an existing compatible dependency tree run
`cmake --preset windows-vcpkg -DVCPKG_MANIFEST_INSTALL=OFF -DVCPKG_INSTALLED_DIR=<installed-root>`.
Build with `cmake --build --preset windows-release` and `cmake --build --preset windows-debug`.
Run `python -B tests/batch.py --task BE-029 --require lua.xml tests/run_lua_contract.py`.
To prepare an offline test installer, point ARC_VCPKG_CACHE at the matching downloads and registries
and run `./scripts/Package-ArcEditor.ps1 -Candidate -InnoCompiler <ISCC.exe>` from PowerShell.
The MSVC runtime directory can be supplied via ARC_WINDOWS_REDIST_DIRECTORY at CMake configuration.

[Getting started](docs/guides/getting-started/GETTING_STARTED.md) · [Lua](docs/reference/LUA_EDITOR.md) · [License](LICENSE) · [Notices](NOTICE.md)
""", encoding="utf8")
