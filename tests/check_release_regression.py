"""Run all non-hidden Catch2 cases except the two directory-cleanup operations."""
import json
import os
from pathlib import Path
import subprocess
import sys
import xml.etree.ElementTree as ET

out = Path(os.environ["ARC_TEST_OUTPUT"])
exe = Path(os.environ["ARC_TEST_BUILD"])/"bin"/os.environ["ARC_TEST_CONFIG"]/"ArcTests.exe"
env = dict(os.environ,ARC_RETAIN_TEST_FIXTURES="1",QT_QPA_PLATFORM="windows")
excluded = ["Asset cache stores atomically and clears only its own directory",
            "Two projects isolate import database cache autosave and relocation"]
spec = "~[.]" + "".join('~"'+name+'"' for name in excluded)
def discover(filters):
    raw = subprocess.check_output([exe,*filters,"--list-tests","--reporter","json"],env=env,cwd=out)
    return {item["name"]:item["tags"] for item in json.loads(raw)["listings"]["tests"]}
all_tests = discover(["*"])
selected = discover([spec])
assert set(selected)=={n for n,t in all_tests.items() if n not in excluded and "." not in t}
assert all(n in all_tests for n in excluded)
assert not any(n.startswith(("AI DeepSeek live","AI WinHTTP","Stage9 isolated")) for n in selected)
(out/"excluded.json").write_text(json.dumps({n:t for n,t in all_tests.items() if n not in selected},indent=2),encoding="utf8")
print(len(all_tests),len(selected),flush=True)
# Each case that owns QApplication needs an independent process.
build = Path(os.environ["ARC_TEST_BUILD"])
ctest = next(line.split("=",1)[1] for line in (build/"CMakeCache.txt").read_text("utf8").splitlines()
             if line.startswith("CMAKE_CTEST_COMMAND:"))
names = out/"selected.txt"
names.write_text("\n".join(selected)+"\n",encoding="utf8")
report = out/"regression.xml"
proc = subprocess.run([ctest,"--test-dir",build,"-C",os.environ["ARC_TEST_CONFIG"],
                       "--tests-from-file",names,"--timeout","100","--output-on-failure",
                       "--output-junit",report,"--no-tests=error","-j","2"],env=env,cwd=out)
if report.exists():
    node=ET.parse(report)
    cases={c.get("name") for c in node.iter("testcase")}
    assert cases==set(selected), (set(selected)-cases,cases-set(selected))
    print(node.getroot().attrib)
    assert not list(node.iter("skipped"))
sys.exit(proc.returncode)
