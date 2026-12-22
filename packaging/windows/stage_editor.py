"""Prepare a Release-only editor payload using installed dependencies, without builds/downloads."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import sys
from stage_notices import stage_qt_sources


from release_docs import collect, sample_text, links


def absolute(path):
    path = Path(path).absolute()
    if path.resolve()!=path:
        raise ValueError(f"Linked path: {path}")
    return path


def pe_imports(path):
    data = path.read_bytes()
    u16 = lambda offset: struct.unpack_from("<H", data, offset)[0]
    u32 = lambda offset: struct.unpack_from("<I", data, offset)[0]
    pe = u32(0x3C)
    if data[:2] != b"MZ" or data[pe:pe+4] != b"PE\0\0" or u16(pe+4) != 0x8664:
        raise ValueError(f"Expected x64 PE: {path}")
    optional = pe + 24
    if u16(optional) != 0x20B:
        raise ValueError(f"Expected PE32+: {path}")
    image_base = struct.unpack_from("<Q", data, optional+24)[0]
    sections = pe + 24 + u16(pe+20)

    def rva(value):
        if value < u32(optional+60):
            return value
        for index in range(u16(pe+6)):
            section = sections + 40*index
            size, address, raw_size, raw = struct.unpack_from("<IIII", data, section+8)
            if address <= value < address + max(size, raw_size):
                return raw + value - address
        raise ValueError(f"Invalid PE RVA in {path}")

    result = set()
    for directory, stride, name_offset in [(1, 20, 12), (13, 32, 4)]:
        address, size = struct.unpack_from("<II", data, optional+112+directory*8)
        if not address or not size:
            continue
        start = rva(address)
        for offset in range(start, start+size, stride):
            if not any(data[offset:offset+stride]):
                break
            name = u32(offset+name_offset)
            if directory == 13 and not (u32(offset) & 1):
                name -= image_base
            position = rva(name)
            text = data[position:data.index(0, position)].decode("ascii").lower()
            if Path(text).name != text or "/" in text or "\\" in text:
                raise ValueError(f"Invalid DLL import: {text}")
            result.add(text)
    return sorted(result)


def stage(repo, destination, candidate=False):
    repo, destination = absolute(repo), absolute(destination)
    if destination.exists():
        raise ValueError(f"Payload already exists; nothing is overwritten or removed: {destination}")
    build = Path(os.environ.get("ARC_BUILD_DIR", repo / "build/windows-vcpkg"))
    runtime = build / "bin/Release"
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    def cache_value(name):
        return next(line.split("=", 1)[1] for line in cache.splitlines() if line.startswith(name+":"))
    installed = Path(cache_value("VCPKG_INSTALLED_DIR")) / cache_value("VCPKG_TARGET_TRIPLET")
    redist = absolute(cache_value("ARC_WINDOWS_REDIST_DIRECTORY"))
    version = json.loads((runtime / "ArcPlayer.runtime.json").read_text(encoding="utf-8"))
    player_hash = hashlib.sha256((runtime / "ArcPlayer.exe").read_bytes()).hexdigest()
    if version["configuration"] != "Release" or version["architecture"] != "x64" or version["playerSha256"] != player_hash:
        raise ValueError("Release Player/manifest mismatch; incrementally build ArcPlayer first")

    target = destination / "Release"
    target.mkdir(parents=True)
    def copy(source, relative):
        source = absolute(source)
        if not source.is_file() or source.is_symlink():
            raise ValueError(f"Missing or symbolic-link input: {source}")
        output = target / relative
        output.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, output)
        return output

    queue = [copy(runtime/name, name) for name in ["ArcEditor.exe", "ArcPlayer.exe", "ArcExportTool.exe"]]
    copy(runtime/"ArcPlayer.runtime.json", "ArcPlayer.runtime.json")
    queue.append(copy(runtime/"platforms/qwindows.dll", "platforms/qwindows.dll"))
    for directory in ["imageformats", "styles"]:
        for plugin in (installed/"Qt6/plugins"/directory).glob("*.dll"):
            queue.append(copy(plugin, Path(directory)/plugin.name))
    for shader in (runtime/"shaders").glob("*.bin"):
        copy(shader, Path("shaders")/shader.name)
    if not (target/"shaders/vs_sprite.bin").is_file():
        raise ValueError("Release shaders missing")

    available = {}
    for directory in [redist, installed/"bin", runtime]:
        for dll in directory.glob("*.dll"):
            available[dll.name.lower()] = dll
    dependencies, systems, copied = {}, set(), set()
    system32 = Path(os.environ["SystemRoot"]) / "System32"
    index = 0
    while index < len(queue):
        binary = queue[index]
        index += 1
        imports = pe_imports(binary)
        dependencies[binary.relative_to(destination).as_posix()] = imports
        for dll in imports:
            if dll.startswith(("api-ms-", "ext-ms-")):
                systems.add(dll)
                continue
            if dll in available:
                if dll not in copied:
                    if dll in {"ucrtbased.dll", "msvcp140d.dll", "vcruntime140d.dll", "vcruntime140_1d.dll"} or dll.startswith("qt6") and dll.endswith("d.dll"):
                        raise ValueError(f"Debug dependency cannot be shipped: {dll}")
                    queue.append(copy(available[dll], available[dll].name))
                    copied.add(dll)
            elif (system32/dll).is_file() and not dll.startswith(("msvcp", "vcruntime")):
                systems.add(dll)
            else:
                raise ValueError(f"Unresolved runtime dependency: {binary.name} -> {dll}")

    notice_count = 0
    for notice in sorted((installed/"share").glob("*/copyright")):
        copy(notice, Path("ThirdPartyNotices")/notice.parent.name/"copyright")
        metadata = notice.parent / "vcpkg.spdx.json"
        if metadata.is_file():
            copy(metadata, Path("ThirdPartyNotices")/notice.parent.name/metadata.name)
        notice_count += 1
    if not notice_count or not (target/"msvcp140.dll").is_file():
        raise ValueError("Bundled notices or MSVC app-local runtime missing")
    qt_source = stage_qt_sources(installed/"share", Path(os.environ.get("ARC_VCPKG_CACHE",repo/"build/vcpkg-cache")), destination)
    (target/"qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=.\n", encoding="utf-8")
    collect(repo,destination)
    shutil.copy2(destination/"docs/EDITOR_LANGUAGE.md", destination/"EDITOR_LANGUAGE.md")
    for name in json.loads((repo/"packaging/windows/templates.json").read_text("utf8")):
        rel = Path(name)
        if rel.is_absolute() or rel.drive or ".." in rel.parts or rel.parts[0]!="examples":
            raise ValueError(name)
        output = destination/rel
        if output.exists():
            raise ValueError(name)
        output.parent.mkdir(parents=True,exist_ok=True)
        source = absolute(repo/rel)
        if source.suffix==".md":
            output.write_bytes(links(sample_text(source.read_text("utf8")), name, name, {}).encode("utf8"))
        else:
            shutil.copy2(source,output)
    # These notices cover original bundled sample contents, not later user work.
    (destination/"examples/ArcEngineSamples.LICENSE.txt").write_text(
        "Original ArcEngine samples: MIT, except ModelSample Assets/Models (CC0).\n"
        "No license is assigned to later user additions or imported assets.\n\n"
        + (repo/"LICENSE").read_text(encoding="utf-8"), encoding="utf-8")
    (destination/"README.txt").write_text(
        "ArcEditor " + version["engineVersion"] + " / Windows x64 / Direct3D 11\n\n"
        + ("CANDIDATE VALIDATION BUILD: not an official release; performance and target-machine gates remain.\n" if candidate else "") +
        "Launch ArcEditor.lnk or Release/ArcEditor.exe. Open or create your own .arcproj.\n"
        "View > Language selects Simplified Chinese or English; restart to apply.\n"
        "The Release directory includes Player, export tool, shaders, Qt plugins and MSVC runtime.\n"
        "No Visual Studio, CMake, vcpkg, Python, API keys or build machine directories are required.\n"
        "Third-party notices are under Release/ThirdPartyNotices/<package>/copyright.\n"
        "This application dynamically uses Qt under its LGPL option; see that notice set and ThirdPartySources/qtbase.\n"
        "ArcEngine is MIT licensed; see LICENSE and NOTICE.md. User content retains its own terms.\n"
        "Start with docs/GETTING_STARTED.md; export/help: docs/EXPORT_AND_TROUBLESHOOTING.md.\n"
        "Four source templates are bundled under examples; blank 2D/3D templates are generated.\n",
        encoding="utf-8")
    files = [{"path": file.relative_to(destination).as_posix(), "bytes": file.stat().st_size,
              "sha256": hashlib.sha256(file.read_bytes()).hexdigest()}
             for file in sorted(destination.rglob("*")) if file.is_file()]
    manifest = {"formatVersion": 1, "engineVersion": version["engineVersion"], "configuration": "Release",
                "architecture": "x64", "releaseStatus": "candidate" if candidate else "unverified", "files": files, "dependencies": dependencies,
                "systemDependencies": sorted(systems), "qtSource": qt_source,
                "bytes": sum(file["bytes"] for file in files)}
    (destination/"package-manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(json.dumps({"payload": str(destination), "version": version["engineVersion"],
                      "files": len(files), "bytes": manifest["bytes"]}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", required=True)
    parser.add_argument("--destination", required=True)
    parser.add_argument("--candidate", action="store_true")
    args = parser.parse_args()
    try:
        stage(args.repo, args.destination, args.candidate)
    except (OSError, ValueError, KeyError, struct.error) as error:
        sys.exit(str(error))
