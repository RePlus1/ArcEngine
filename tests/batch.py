"""Run repository test scripts in isolated batches or re-audit one exact run."""
import argparse
from collections import Counter
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import hashlib
import xml.etree.ElementTree as ET
import uuid

REPO = Path(__file__).resolve().parents[1]
BUILD = REPO/'build/windows-vcpkg'


def stamp():
    return datetime.now(timezone.utc).isoformat()


def write(path, data):
    temp = path.with_name(path.name+'.'+uuid.uuid4().hex)
    with temp.open('x', encoding='utf8') as f:
        json.dump(data, f, indent=2, ensure_ascii=False)
    temp.replace(path)


def load(path):
    return json.loads(path.read_bytes())


def component(value):
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,80}', value) or Path(value).is_reserved():
        raise ValueError(value)
    return value


def under(root, name):
    path = (root/name).resolve()
    if not path.is_relative_to(root.resolve()) or Path(name).is_absolute():
        raise ValueError(name)
    return path


def audit(folder):
    plan = load(folder/'run.json')
    if not plan['configs'] or any(c not in ('Debug','Release') for c in plan['configs']):
        raise ValueError('invalid configuration list')
    if (plan['task'], plan['run']) != (folder.parent.name, folder.name):
        raise ValueError('wrong batch')
    report = dict(related=plan.get("related",[]), task=plan['task'], run=plan['run'], configurations={}, errors=[])
    counts = Counter(passed=0, failed=0, skipped=0, incomplete=0)
    code = 0
    for config in plan['configs']:
        root = folder/component(config)
        try:
            m = load(root/'manifest.json')
            if any(m[k] != plan[k] for k in ('task','run','script','build')) or m['config'] != config:
                raise ValueError('wrong manifest identity')
            report['configurations'][config] = m
            code = code or m.get('exit', 0)
            if m['status'] not in ('passed', 'failed', 'skipped') or m['exit'] is None or not m['end']:
                raise ValueError('interrupted')
            if not m['artifacts'] or not any(a['path'] == m['case']+'/console.log' for a in m['artifacts']):
                raise ValueError('empty artifact list')
            for item in m['artifacts']:
                p = under(root, item['path'])
                if not p.is_file() or p.stat().st_size != item['bytes']:
                    raise ValueError('missing or truncated '+item['path'])
                if p.name == 'screenshots.jsonl':
                    import screenshots
                    seen = set()
                    for name,row in screenshots.entries(p.parent).items():
                        if row['path'] not in seen:
                            screenshots.read(p.parent/name)
                            seen.add(row['path'])
            for pattern in plan['require']:
                if '..' in Path(pattern).parts or Path(pattern).is_absolute() or ':' in pattern:
                    raise ValueError('invalid artifact pattern '+pattern)
                if not any(p.is_file() and p.stat().st_size for p in under(root,m['case']).glob(pattern)):
                    raise ValueError('missing required '+pattern)
            if m['exit'] and m['status']!='failed':
                raise ValueError('inconsistent exit code')
            counts.update(m.get('caseCounts', {m['status']:1}))
        except (OSError, ValueError, KeyError, TypeError, IndexError, SyntaxError, AttributeError) as exc:
            counts['incomplete'] += 1
            report['errors'].append(f'{config}: {exc}')
    report.update(counts=dict(counts), exit=code or (4 if report['errors'] or counts['failed'] else 0))
    write(folder/'summary.json', report)
    print(folder, counts, report['errors'], flush=True)
    return report['exit']


def run(args):
    root = args.root.resolve()/component(args.task)
    if root == REPO or root.is_relative_to(REPO) and root.relative_to(REPO).parts[0].casefold() in {
        'include','src','tests','docs','examples','packaging','scripts','assets','.git'
    }:
        raise ValueError('use a result root outside source, examples and long-term archives')
    if any(root.is_relative_to(args.build.resolve()/part) for part in
           ('bin','lib','exports','packages','CMakeFiles','vcpkg_installed')):
        raise ValueError('cannot write evidence into runtime, packages or build inputs')
    if args.audit:
        return audit(root/component(args.audit))
    if not args.script:
        raise ValueError('supply a test script or --audit RUN')
    script = under(REPO, args.script)
    if not script.is_file() or script.suffix not in ('.py','.ps1'):
        raise ValueError(script)
    configs = list(dict.fromkeys(args.config or ['Debug','Release']))
    for pattern in args.require:
        if Path(pattern).is_absolute() or '..' in Path(pattern).parts or ':' in pattern:
            raise ValueError(pattern)
    run_id = time.strftime('%Y%m%d-%H%M%S-')+uuid.uuid4().hex[:8]
    folder = root/run_id
    folder.mkdir(parents=True)
    print(folder, flush=True)
    cache = args.build/'CMakeCache.txt'
    plan = dict(cacheSha256=hashlib.sha256(cache.read_bytes()).hexdigest(), task=args.task, run=run_id, configs=configs, script=script.relative_to(REPO).as_posix(),
                build=str(args.build.resolve()), require=args.require, related=args.related)
    write(folder/'run.json', plan)
    interrupted = False
    for config in configs:
        base = folder/config
        case = script.stem+'-'+uuid.uuid4().hex[:6]
        out = base/case
        out.mkdir(parents=True)
        m = dict(plan, config=config, case=case, start=stamp(), end=None, exit=None,
                 status='incomplete', skipped=[], artifacts=[])
        write(base/'manifest.json', m)
        env = {k:v for k,v in os.environ.items() if not k.startswith('ARC_SCREENSHOT_')}
        env.update(PYTHONDONTWRITEBYTECODE='1', ARC_TEST_OUTPUT=str(out), ARC_TEST_TASK=args.task, ARC_TEST_RUN=run_id,
                   ARC_TEST_ROOT=str(root.parent), ARC_TEST_CONFIG=config, ARC_TEST_BUILD=plan['build'])
        cmd = [sys.executable] if script.suffix == '.py' else ['pwsh','-NoProfile','-File']
        cmd += [str(script)]+[v.replace('{config}',config).replace('{out}',str(out)).replace('{build}',plan['build']) for v in args.params]
        if script.name in ('Run-FrameProfiler.ps1','Run-Lighting.ps1') and script.parent == REPO/'tests':
            m['skipped'] = ['Asset cache stores atomically and clears only its own directory',
                            'Two projects isolate import database cache autosave and relocation']
        with (out/'console.log').open('xb') as log:
            try:
                result = subprocess.run(cmd, cwd=REPO, env=env, stdout=log, stderr=subprocess.STDOUT)
                m.update(exit=result.returncode, status='failed' if result.returncode else 'passed')
            except (KeyboardInterrupt, OSError) as exc:
                log.write(str(exc).encode())
                interrupted = True
        for p in out.rglob('*'):
            # Raw fixtures and package payloads remain at their original locations.
            if any(part.lower() in ('.arc','assets','package','vcpkg_installed','cmakefiles','_deps') for part in p.relative_to(out).parts[:-1]):
                continue
            if p.is_file() and p.suffix.lower() in ('.log','.txt','.json','.jsonl','.csv','.xml','.png','.bmp','.jpg','.zip','.html','.tsv','.err','.md','.yaml','.dmp'):
                m['artifacts'].append(dict(path=p.relative_to(base).as_posix(), bytes=p.stat().st_size))
        m['caseCounts'] = dict(passed=0, failed=0, skipped=0, incomplete=0)
        for item in m['artifacts']:
            if item['path'].lower().endswith('.xml'):
                try:
                    node = ET.parse(base/item['path']).find('OverallResultsCases')
                    if node is not None:
                        for result,key in [('passed','successes'),('failed','failures'),('skipped','skips')]:
                            m['caseCounts'][result] += int(node.get(key,0))
                except ET.ParseError:
                    m['status']='incomplete'
        if not sum(m['caseCounts'].values()):
            m['caseCounts'][m['status']] += 1
        if m['status']=='failed' and not m['caseCounts']['failed']:
            m['caseCounts']['failed'] += 1
        m['caseCounts']['skipped'] += len(m['skipped'])
        m.update(end=stamp())
        write(base/'manifest.json', m)
        if interrupted:
            break
    return audit(folder)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--task', required=True)
    parser.add_argument('--related', action='append', default=[])
    parser.add_argument('--build', type=Path, default=BUILD)
    parser.add_argument('--root', type=Path)
    parser.add_argument('--config', action='append', choices=['Debug','Release'])
    parser.add_argument('--require', action='append', default=[])
    parser.add_argument('--audit')
    parser.add_argument('script', nargs='?')
    parser.add_argument('params', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    args.root = args.root or args.build/'test-results'
    sys.exit(run(args))
