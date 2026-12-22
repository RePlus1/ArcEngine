"""Invoke via tests/batch.py --task BE-008 --require lua.xml tests/run_lua_contract.py."""
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
out = Path(os.environ["ARC_TEST_OUTPUT"])
runtime = Path(os.environ["ARC_TEST_BUILD"]) / "bin" / os.environ["ARC_TEST_CONFIG"]
receipt = out / "project.txt"
env = dict(os.environ, ARC_RETAIN_TEST_FIXTURES="1", ARC_LUA_CONTRACT_PROJECT=str(receipt))
subprocess.run([sys.executable, "-B", root / "scripts/lua_api.py", "--check"], cwd=root, env=env, check=True)
subprocess.run([sys.executable, "-B", root / "tests/lua/check_contract.py"], cwd=root, env=env, check=True)
exe = runtime / "ArcTests.exe"
tests = ("[lua-contract],Logic graph events branch*,Logic graph errors identify*,"
         "[scripting][scene-settings],[scripting][api],[scripting][communication],[scripting][entity-destroy],"
         "[scripting][lifecycle],[scripting][tasks],[scripting][safety],[scripting][reload],[scripting][diagnostics]")
result = subprocess.run([exe, tests, "--reporter", "xml", "--out", out / "lua.xml"],
                        cwd=root, env=env)
if result.returncode:
    sys.exit(result.returncode)

project, peer = receipt.read_text(encoding="utf-8").splitlines()
env.pop("ARC_LUA_CONTRACT_PROJECT")
env["ARC_BENCHMARK_FRAMES"] = "12"


def run(label, command, child_env):
    info = subprocess.STARTUPINFO()
    info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow = 0
    with (out / (label + ".log")).open("xb") as log:
        proc = subprocess.run(command, cwd=out, env=child_env, stdout=log, stderr=subprocess.STDOUT,
                              startupinfo=info, creationflags=subprocess.CREATE_NO_WINDOW, timeout=90)
    if proc.returncode:
        sys.exit(proc.returncode)
    if command[0].name == "ArcPlayer.exe":
        marker = "BE008 render and IBL passed " + peer
        paths = [out / (label + ".log"), command[0].parent / "Logs/Player.log"]
        for path in paths:
            if path.is_file():
                lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
                if any(marker in line for line in lines):
                    print(label, marker)
                    return
        raise RuntimeError(label + " missing script marker")


run("player", [runtime/"ArcPlayer.exe", "--project", project, "--smoke-test"], env)
if os.environ["ARC_TEST_CONFIG"] == "Release":
    package = out / "package"
    export = runtime / "ArcExportTool.exe"
    run("export", [export, "--project", project, "--runtime", runtime, "--output", package], env)
    run("verify", [export, "--verify", package], env)
    windows = os.environ["SystemRoot"]
    run("standalone", [package/"ArcPlayer.exe", "--smoke-test"],
        dict(env, PATH=windows+"\\System32;"+windows))
    run("verify-after", [export, "--verify", package], env)
