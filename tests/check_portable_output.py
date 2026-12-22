"""Windows Player output probes. Run via batch.py in the candidate source tree."""
import json
import os
from pathlib import Path
import shutil
import subprocess

root = Path(__file__).resolve().parents[1]
out = Path(os.environ["ARC_TEST_OUTPUT"])
runtime = Path(os.environ["ARC_TEST_BUILD"])/"bin"/os.environ["ARC_TEST_CONFIG"]
project = out/"fixture"
shutil.copytree(root/"examples/SampleGame", project, ignore=shutil.ignore_patterns(".arc"))
files = {"ARC_FRAME_PROFILE_FILE":"render.csv","ARC_RUNTIME_PROFILE_FILE":"runtime.csv",
         "ARC_RENDER_METRICS_FILE":"metrics.csv","ARC_PLAYER_PERFORMANCE_FILE":"performance.json"}
report = {}
for case in ("valid","invalid","existing","denied","recovery"):
    dest = (project/".arc"/case if case=="existing" else out/case)
    if case != "invalid":
        dest.mkdir(parents=True)
    if case == "denied":
        # Restrict only the new empty fixture. Never change the parent or existing files.
        subprocess.run(["icacls",dest,"/deny","*S-1-1-0:(WD)"],check=True)
    if case == "existing":
        for name in [*files.values(),"screenshots.jsonl"]:
            (dest/name).write_bytes(b"keep")
    env = {k:v for k,v in os.environ.items() if not k.startswith("ARC_SCREENSHOT_")}
    env.update({k:str(dest/v) for k,v in files.items()})
    env.update(ARC_FRAME_PROFILING="1", ARC_BENCHMARK_FRAMES="60",
               ARC_SCREENSHOT_DIR=str(dest),ARC_SCREENSHOT_FRAME="45", ARC_SCREENSHOT_VIEWS="0")
    with (out/(case+".log")).open("xb") as log:
        proc = subprocess.run([runtime/"ArcPlayer.exe","--project",project/"SampleGame.arcproj","--smoke-test"],
                              cwd=runtime,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=60)
    sizes = {p.name:p.stat().st_size for p in dest.glob("*")}
    report[case] = dict(exit=proc.returncode,files=sizes)
    print(case,report[case],flush=True)
    if case in ("valid","recovery"):
        assert proc.returncode==0
        for name in ("render.csv","runtime.csv","metrics.csv"):
            rows=(dest/name).read_text().splitlines()
            assert len(rows)>1 and "," in rows[0]
        assert json.loads((dest/"performance.json").read_bytes())["frames"]>0
        assert any(p.read_bytes().startswith(b"\x89PNG") for p in dest.glob("*.png"))
        assert all(json.loads(line)["status"]!="failed" for line in (dest/"screenshots.jsonl").read_text().splitlines())
    else:
        # Screenshot failure is signalled after the game exits successfully.
        assert proc.returncode==4
        if case=="existing":
            assert len(sizes)==5 and all((dest/p).read_bytes()==b"keep" for p in sizes)
        else:
            assert not sizes
(out/"portable.json").write_text(json.dumps(report,indent=2),encoding="utf8")
