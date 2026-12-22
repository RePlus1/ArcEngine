"""Run with batch.py. Deliver viewport events in-process without moving the desktop pointer."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import xml.etree.ElementTree as ET

out = Path(os.environ["ARC_TEST_OUTPUT"])
runtime = Path(os.environ["ARC_TEST_BUILD"])/"bin"/os.environ["ARC_TEST_CONFIG"]
exe = runtime/"ArcTests.exe"
env = dict(os.environ, QT_QPA_PLATFORM="windows")
env.pop("ARC_LOGIC_GRAPH_CAPTURE_DIR", None)
results = {"sha256":hashlib.sha256(exe.read_bytes()).hexdigest(),"runs":[]}
for i in range(3):
    for label, spec in (("original","Logic graph native editor creates connects moves saves and reopens graph nodes"),
                        ("events","[canvas-events]")):
        report = out/f"{label}-{i}.xml"
        print(report.name, flush=True)
        proc = subprocess.run([exe, spec, "--reporter", "xml", "--out", report],
                              cwd=out, env=env, timeout=45)
        if proc.returncode:
            sys.exit(proc.returncode)
        tree = ET.parse(report)
        assert tree.find("OverallResultsCases").get("successes")=="1"
        results["runs"].append(dict(name=report.name,assertions=int(tree.find("OverallResults").get("successes"))))
(out/"canvas.json").write_text(json.dumps(results,indent=2),encoding="utf8")
