"""Retain installed notice provenance and cached Qt source, without downloads/builds."""
import hashlib
import json
from pathlib import Path
import shutil


def stage_qt_sources(share, cache, destination):
    metadata = json.loads((share/"qtbase/vcpkg.spdx.json").read_text(encoding="utf-8"))
    resource = json.loads((share/"qtbase/vcpkg-spdx-resources.json").read_text(encoding="utf-8"))["packages"][0]
    archive = cache/"downloads"/resource["packageFileName"]
    expected = next(c["checksumValue"] for c in resource["checksums"] if c["algorithm"] == "SHA512")
    if not archive.is_file() or hashlib.sha512(archive.read_bytes()).hexdigest() != expected:
        raise ValueError("Matching cached Qt source archive required; no download is attempted")
    expected_files = {}
    port_members = {r["relatedSpdxElement"] for r in metadata["relationships"]
                    if r["spdxElementId"] == "SPDXRef-port" and r["relationshipType"] == "CONTAINS"}
    for entry in metadata["files"]:
        name = entry["fileName"].removeprefix("./")
        if entry["SPDXID"] in port_members:
            if Path(name).is_absolute() or ".." in Path(name).parts:
                raise ValueError("Unsafe Qt port source path in SPDX")
            checks = [c["checksumValue"] for c in entry["checksums"] if c["algorithm"] == "SHA256"]
            if checks:
                expected_files[name] = checks[0]
    if "portfile.cmake" not in expected_files or "vcpkg.json" not in expected_files:
        raise ValueError("Installed SPDX does not identify the Qt port recipe")
    recipe = None
    for candidate in (cache/"registries/git-trees").iterdir():
        manifest = candidate/"vcpkg.json"
        if not manifest.is_file() or json.loads(manifest.read_text(encoding="utf-8")).get("name") != "qtbase":
            continue
        if all((candidate/name).is_file() and hashlib.sha256((candidate/name).read_bytes()).hexdigest() == checksum
               for name, checksum in expected_files.items()):
            recipe = candidate
            break
    if recipe is None:
        raise ValueError("Cached Qt port recipe does not match installed SPDX; no source substitute is allowed")
    target = destination/"ThirdPartySources/qtbase"
    target.mkdir(parents=True)
    shutil.copy2(archive, target/archive.name)
    for name in sorted(expected_files):
        file = recipe/name
        if file.is_file():
            if file.is_symlink():
                raise ValueError(f"Symbolic source recipe input: {file}")
            output = target/"vcpkg-port"/file.relative_to(recipe)
            output.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(file, output)
    for package in ["qtbase", "vcpkg-cmake", "vcpkg-cmake-config"]:
        for helper in (share/package).glob("*.cmake"):
            output = target/"build-helpers"/package/helper.name
            output.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(helper, output)
    provenance = {"sourceUrl": resource["downloadLocation"], "sourceSha512": expected,
                  "installedPackage": metadata["name"], "portFilesVerified": expected_files,
                  "method": "Cached upstream source plus exact installed-port recipe/patches and CMake helpers; no download, extraction or dependency rebuild"}
    (target/"source-provenance.json").write_text(json.dumps(provenance, indent=2)+"\n", encoding="utf-8")
    (target/"README.txt").write_text(
        "ArcEditor dynamically uses Qt Core/Gui/Widgets and the packaged Qt plugins.\n"
        "The Qt LGPL license and third-party notices are in Release/ThirdPartyNotices/qtbase/copyright.\n"
        "This folder contains the matching upstream source archive, the installed vcpkg port and patches,\n"
        "and its installed CMake helpers. Version and checksums are in source-provenance.json.\n"
        "Apply the portfile's patches/settings to the archive to reconstruct the port source.\n"
        "The source archive already contains Qt's bundled third-party sources and license texts.\n"
        "You may replace/relink the Qt DLLs/plugins with compatible modified builds and debug those changes.\n"
        "Keep module ABI, architecture and plugin configuration compatible; no signature lock is applied.\n"
        "Build prerequisites/tools are not shipped; do not run dependency builds in the prepared workspace\n"
        "without its owner's permission. Read docs/THIRD_PARTY_NOTICES.md for distribution checks.\n",
        encoding="utf-8")
    return provenance
