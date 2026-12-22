"""Audit real staged/editor and game notices against installed bytes, not counts."""
import argparse
import os
import hashlib
import json
from pathlib import Path


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def audit(repo, editor, games):
    build = Path(os.environ.get("ARC_BUILD_DIR",repo/"build/windows-vcpkg"))
    config = dict(line.split("=",1) for line in (build/"CMakeCache.txt").read_text(encoding="utf8").splitlines() if "=" in line)
    share = Path(config["VCPKG_INSTALLED_DIR:PATH"])/config["VCPKG_TARGET_TRIPLET:STRING"]/"share"
    errors, packages = [], []
    manifest = json.loads((editor/"package-manifest.json").read_text(encoding="utf-8"))
    for entry in manifest["files"]:
        file = editor/entry["path"]
        if not file.is_file() or sha(file) != entry["sha256"]:
            errors.append(f"Editor manifest mismatch: {entry['path']}")
    if (editor/"LICENSE").read_bytes() != (repo/"LICENSE").read_bytes():
        errors.append("Editor MIT differs from repository LICENSE")
    for required in ["docs/GETTING_STARTED.md", "docs/EXPORT_AND_TROUBLESHOOTING.md", "NOTICE.md","docs/THIRD_PARTY_NOTICES.md","docs/Arc.lua","docs/LUA_EDITOR.md","docs/LUA_API.md","docs/lua_api.json","docs/DEPENDENCY_LICENSE_INVENTORY.json","EDITOR_LANGUAGE.md"]:
        if not (editor/required).is_file():
            errors.append(f"Missing documentation: {required}")
    for name, project in [("SampleGame", "SampleGame.arcproj"), ("SpatialSample", "SpatialSample.arcproj"),
                          ("ModelSample", "ModelSample.arcproj"), ("LogicGraphSample", "LogicGraphSample.arcproj")]:
        if not (editor/"examples"/name/project).is_file():
            errors.append(f"Missing bundled template: {name}")
    for entry in manifest["files"]:
        parts = Path(entry["path"]).parts
        if (".arc" in parts or Path(entry["path"]).name.lower() in {"editor.ini", "ai.json", "arctests.exe"}
                or Path(entry["path"]).suffix.lower() == ".pdb"):
            errors.append(f"Forbidden distributed file: {entry['path']}")
    for copyright_file in sorted(share.glob("*/copyright")):
        name = copyright_file.parent.name
        metadata_path = copyright_file.parent/"vcpkg.spdx.json"
        metadata = json.loads(metadata_path.read_text(encoding="utf-8")) if metadata_path.exists() else {}
        port = next((p for p in metadata.get("packages", []) if p["SPDXID"] == "SPDXRef-port"), {})
        recipe = Path(os.environ.get("ARC_VCPKG_CACHE",repo/"build/vcpkg-cache"))/"registries/git-trees"/port.get("downloadLocation", "").rsplit("@", 1)[-1]/"vcpkg.json"
        license_expression = "NOASSERTION; read preserved copyright text"
        if recipe.is_file():
            expected = next((f for f in metadata["files"]
                             if f["fileName"] == "./vcpkg.json" and f["SPDXID"].startswith("SPDXRef-port-file-")), None)
            if expected and any(c["algorithm"] == "SHA256" and c["checksumValue"] == sha(recipe) for c in expected["checksums"]):
                license_expression = json.loads(recipe.read_text(encoding="utf-8")).get("license", license_expression)
        locations = [editor/"Release/ThirdPartyNotices"/name/"copyright"]
        locations += [game/"ThirdPartyNotices"/(name+".txt") for game in games]
        for path in locations:
            if not path.is_file() or sha(path) != sha(copyright_file):
                errors.append(f"Notice missing/changed: {path}")
        packages.append({"name": name, "version": port.get("versionInfo", "unknown"),
                         "licenseExpressionFromMatchingPort": license_expression,
                         "copyrightSha256": sha(copyright_file), "source": port.get("downloadLocation"),
                         "upstreamSources": [p.get("downloadLocation") for p in metadata.get("packages", [])
                                             if p.get("SPDXID", "").startswith("SPDXRef-resource-")],
                         "copiesChecked": [str(p) for p in locations]})
    engine_license = (repo/"LICENSE").read_text(encoding="utf-8")
    for game in games:
        notice = game/"ThirdPartyNotices/ArcEngine-MIT.txt"
        if not notice.is_file() or notice.read_text(encoding="utf-8") != engine_license:
            errors.append(f"Missing/changed runtime MIT: {game}")
    model_notice = repo/"examples/ModelSample/Assets/Models/LICENSE.txt"
    if sha(model_notice) != sha(editor/"examples/ModelSample/Assets/Models/LICENSE.txt"):
        errors.append("Bundled original CC0 notice changed")
    source = editor/"ThirdPartySources/qtbase"
    provenance = json.loads((source/"source-provenance.json").read_text(encoding="utf-8"))
    archive = next(source.glob("*.tar.xz"))
    if hashlib.sha512(archive.read_bytes()).hexdigest() != provenance["sourceSha512"]:
        errors.append("Qt source archive mismatch")
    for name, checksum in provenance["portFilesVerified"].items():
        if sha(source/"vcpkg-port"/name) != checksum:
            errors.append(f"Qt source recipe mismatch: {name}")
    cache = (build/"CMakeCache.txt").read_text(encoding="utf-8")
    redist = Path(next(line.split("=", 1)[1] for line in cache.splitlines()
                       if line.startswith("ARC_WINDOWS_REDIST_DIRECTORY:")))
    runtime_files = []
    for binary in (editor/"Release").glob("*.dll"):
        if (redist/binary.name).is_file():
            if sha(binary) != sha(redist/binary.name):
                errors.append(f"MSVC redist hash mismatch: {binary.name}")
            runtime_files.append({"name": binary.name, "sha256": sha(binary), "source": str(redist/binary.name)})
    if not any(p["name"].lower() == "msvcp140.dll" for p in runtime_files):
        errors.append("MSVC runtime provenance missing")
    return {"passed": not errors, "errors": errors, "installedNoticeCount": len(packages),
            "packages": packages, "editorPayload": str(editor), "games": [str(p) for p in games],
            "editorManifestFilesVerified": len(manifest["files"]), "qtSourceVerified": not any("Qt source" in e for e in errors),
            "msvcRuntime": runtime_files, "legalComplianceCertification": False}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", type=Path, required=True)
    parser.add_argument("--editor-payload", type=Path, required=True)
    parser.add_argument("--game", type=Path, action="append", default=[])
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    result = audit(args.repo.resolve(), args.editor_payload.resolve(), [p.resolve() for p in args.game])
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2)+"\n", encoding="utf-8")
    print(f"Notice audit: {result['installedNoticeCount']} packages, passed={result['passed']}; {args.output}")
    raise SystemExit(0 if result["passed"] else 1)
