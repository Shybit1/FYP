#!/usr/bin/env python3
"""Build a read-only offline research release; no mission or aircraft authority."""
import argparse
import hashlib
import html
import json
import math
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

import consolidated_research as base

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
ARCHIVES = HERE / 'final_archive'
MEMBERS = {
    'item3_original.zip': ('README_item3.md', 'item3_jitter_tradeoff.png', 'item3.py', 'item3_summary.json', 'gains_item3.json'),
    'item3_dependencies_original.zip': ('item2.py', 'latency_analysis.py', 'gains_item2.json', 'item3_heldout.json', 'item3_latency.json'),
}
VARIANTS = ('CJ', 'V1', 'V2', 'V3')
BUDGETS = ('high', 'low')
STAGES = ('harness_build', 'harness_execution', 'trajectory', 'runner_build', 'python_regression', 'frontend', 'native_config', 'native_build', 'native_tests')
LIMITS = [
    'Offline mission processing and independent synthetic research only. No physical-flight, external transport or deployment validation.',
    'The single-axis roll plant cannot supply the four motor command/response channels and three-axis body rates required by the classifier. No shared L4–L5 dynamic plant or ML-driven controller switching is demonstrated.',
    'The original E prototype substitutes an RLS-style detector for Layer 5; F requires missing residual PPO weights. Neither has archived complete validation here.',
    'Item 2 full held-out, latency and detection records are absent; reference rows A, C and SMC in the Item 3 summary are source-reported, not independently reconstructed.',
    'Effort and jitter caps are tuning penalties, not hard guarantees. Python timing is host-specific; the delay margins are discrete, seed-limited acceptance results.',
    'Some controller parameters reach search bounds. Original simulators may replace nonfinite commands with zero; absence of reported divergence is not a formal stability proof.',
    'The historical 72 m/s trajectory case was not reproduced. The Level 1 trajectory audit covers fixtures, not arbitrary missions or altitude-reference conversions.',
    'The health classifier has elevated false alarms under distribution shift; synthetic windows within episodes are correlated. It remains advisory-only.',
]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_archives():
    data, manifest = {}, {}
    for name, members in MEMBERS.items():
        path = ARCHIVES / name
        with zipfile.ZipFile(path) as z:
            require(len(z.namelist()) == len(members) and set(z.namelist()) == set(members), f'Unexpected archive inventory: {name}')
            require(z.testzip() is None, f'Invalid archive: {name}')
            manifest[name] = {'sha256': sha(path), 'members': {}}
            for member in members:
                raw = z.read(member)
                manifest[name]['members'][member] = hashlib.sha256(raw).hexdigest()
                if member.endswith('.json'):
                    data[member] = json.loads(raw)
    return data, manifest


def clean_json(value, path='', nonfinite=None):
    """Retain explicit strings for nonfinite values in derived export only."""
    if nonfinite is None:
        nonfinite = []
    if isinstance(value, float) and not math.isfinite(value):
        label = 'NaN' if math.isnan(value) else ('Infinity' if value > 0 else '-Infinity')
        nonfinite.append({'path': path, 'original_token': label})
        return label
    if isinstance(value, dict):
        return {k: clean_json(v, f'{path}/{k}', nonfinite) for k, v in value.items()}
    if isinstance(value, list):
        return [clean_json(v, f'{path}/{i}', nonfinite) for i, v in enumerate(value)]
    return value


def assess(data):
    item2 = data['gains_item2.json']
    item3 = data['gains_item3.json']
    expected = {f'{n}@{b}' for n in VARIANTS for b in BUDGETS}
    require(set(item2) == {f'{n}@{b}' for n in ('pid','A','B','C','smc','D1','D2') for b in BUDGETS}, 'Item 2 gains inventory')
    require(set(item3) == expected, 'Item 3 gains inventory')
    for record in [*item2.values(), *item3.values()]:
        require(all(isinstance(x, (int,float)) and math.isfinite(x) for x in record['params'].values()), 'Nonfinite gains')
    held = data['item3_heldout.json']
    lat = data['item3_latency.json']
    require(set(held) == set(lat) == expected, 'Item 3 evaluation inventory')
    runs = divergences = acceptable = sweep_runs = sweep_divergences = 0
    for key, scenarios in held.items():
        require(set(scenarios) == set(base.SCENARIOS), f'{key}: held-out scenarios')
        for record in scenarios.values():
            require(record['n'] == 20 and 0 <= record['diverged'] <= 20 and 0 <= record['n_ok'] <= 20-record['diverged'], 'Invalid held-out counts')
            runs += record['n']; divergences += record['diverged']; acceptable += record['n_ok']
        sweep = lat[key]
        require(set(sweep) == {'timing','delay_cmd','delay_sensor','noise','J','eff'}, 'Latency categories')
        for category, count in [('delay_cmd',16),('delay_sensor',16),('noise',4),('J',4),('eff',4)]:
            require(len(sweep[category]) == count, f'{key}/{category}: sweep inventory')
            for record in sweep[category].values():
                require(record['n'] == 5 and 0 <= record['diverged'] <= 5 and 0 <= record['n_ok'] <= 5-record['diverged'], 'Invalid sweep counts')
                sweep_runs += record['n']; sweep_divergences += record['diverged']
    summary = data['item3_summary.json']
    require(set(summary) == set(BUDGETS), 'Summary budget inventory')
    criteria = {}
    for budget in BUDGETS:
        rows = summary[budget]
        require(set(rows) == {'A','C','smc',*VARIANTS}, 'Summary configuration inventory')
        ref = rows['C']
        for variant in VARIANTS:
            row = rows[variant]
            detailed = held[f'{variant}@{budget}']
            require(math.isclose(row['gust5'], detailed['gust_big']['peak_err_3to3p5_deg'], rel_tol=1e-9), 'Gust summary mismatch')
            require(math.isclose(row['p99'], lat[f'{variant}@{budget}']['timing']['p99_us'], rel_tol=1e-9), 'Timing summary mismatch')
            criteria[f'{variant}@{budget}'] = {'jitter_half_C': row['jit3'] <= .5*ref['jit3'], 'gust_within_1_5_C': row['gust5'] <= 1.5*ref['gust5'], 'command_margin_24ms': row['cmdM'] >= 24, 'overshoot_at_most_5pct': row['osJd'] <= 5}
    return {'heldout_runs_reported': runs, 'heldout_divergences_reported': divergences, 'heldout_acceptable_reported': acceptable, 'sweep_runs_reported': sweep_runs, 'sweep_divergences_reported': sweep_divergences, 'criteria': criteria, 'all_four_criteria': [k for k,v in criteria.items() if all(v.values())]}


def collect():
    data, manifest = read_archives()
    assessment = assess(data)
    changes = []
    clean = clean_json(data, nonfinite=changes)
    result = {'schema':'fyp.final_offline_release.v1', 'authority':False, 'coupled_plant':False,
              'archive_manifest':manifest, 'base_research':base.collect(), 'extended_research':clean,
              'extended_assessment':assessment, 'derived_json_nonfinite_tokens':changes,
              'limitations':LIMITS, 'verification_scope':'Archive consistency checks; not full experiment reproduction.'}
    return result


def render(data, guide=False):
    esc = lambda x: html.escape(str(x))
    rows = []
    for budget in BUDGETS:
        for name, r in data['extended_research']['item3_summary.json'][budget].items():
            key = f'{name}@{budget}'
            checks = data['extended_assessment']['criteria'].get(key)
            status = f'{sum(checks.values())}/4' if checks else 'Reference only'
            rows.append('<tr><td>'+esc(budget)+'</td><td>'+esc(name)+'</td>'+''.join(f'<td>{r[k]:.3f}</td>' for k in ('jit3','gust5','cmdM','senM','osJd','p99'))+'<td>'+esc(status)+'</td></tr>')
    a = data['extended_assessment']
    section = '<section><h2>Extended hybrid, jitter and latency study</h2><p>Archived results, not fresh measurements. Reference rows A, C and SMC lack their full Item 2 result files.</p>'
    section += f'<p>{a["heldout_runs_reported"]:,} held-out runs reported; {a["heldout_divergences_reported"]} reported divergences; {a["sweep_runs_reported"]:,} sweep runs reported. {len(a["all_four_criteria"])} variant/budget pairs meet all four criteria.</p>'
    section += '<div class="scroll"><table><thead><tr><th>Budget</th><th>Configuration</th><th>Jitter ×3 (mN·m)</th><th>Large gust (°)</th><th>Cmd margin (ms)</th><th>Sensor margin (ms)</th><th>Overshoot (%)</th><th>P99 (µs)</th><th>Criteria met</th></tr></thead><tbody>'+''.join(rows)+'</tbody></table></div>'
    section += '<p>Criteria: jitter ≤ half of C, gust peak ≤ 1.5× C, command-delay margin ≥ 24 ms and overshoot ≤ 5%.</p></section>'
    section += '<section><h2>Release scope and evidence limits</h2><ul>'+''.join('<li>'+esc(x)+'</li>' for x in LIMITS)+'</ul></section>'
    nav = '<p><a href="/guide.html">Mission assurance studio</a> · <a href="/research.html">Fresh offline trace viewer</a></p>' if guide else '<p><a href="evidence.json">Full evidence JSON</a> · <a href="manifest.json">Archive SHA-256 manifest</a> · <a href="item3_jitter_tradeoff.png">Original jitter comparison plot</a></p>'
    page = base.render(data['base_research'])
    return page.replace('<h1>Level 2 · Offline research evidence</h1>', '<h1>Final engineering release · Offline research</h1>'+nav,1).replace('</html>', section+'</html>',1)


def unpack(destination):
    destination.mkdir(parents=True, exist_ok=False)
    read_archives()
    for archive, members in MEMBERS.items():
        with zipfile.ZipFile(ARCHIVES/archive) as z:
            for member in members:
                (destination/member).write_bytes(z.read(member))
    for name in ('compare_all.py','gains_r3.json','ppo3_weights.npz'):
        shutil.copy2(base.ARCHIVE/'round3'/name, destination/name)
    shutil.copy2(base.ROOT/'layer4/pid_vs_indi.py', destination/'pid_vs_indi.py')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--verify-functional', action='store_true', help='Also run existing functional research tests')
    parser.add_argument('--unpack', type=Path, help='Create separate workspace for original experimental sources')
    args = parser.parse_args()
    data = collect()
    if args.verify_functional:
        subprocess.run([sys.executable, str(HERE/'test_functional_research.py')], check=True, cwd=REPO)
    if args.unpack:
        unpack(args.unpack)
    args.output_dir.mkdir(parents=True, exist_ok=False)
    (args.output_dir/'index.html').write_text(render(data), encoding='utf-8')
    (args.output_dir/'evidence.json').write_text(json.dumps(data, indent=2, allow_nan=False), encoding='utf-8')
    (args.output_dir/'manifest.json').write_text(json.dumps(data['archive_manifest'],indent=2,allow_nan=False), encoding='utf-8')
    with zipfile.ZipFile(ARCHIVES/'item3_original.zip') as z:
        (args.output_dir/'item3_jitter_tradeoff.png').write_bytes(z.read('item3_jitter_tradeoff.png'))
    print('Final release archive checks: PASS')
    print('Extended held-out runs reported:',data['extended_assessment']['heldout_runs_reported'])
    print('Evidence dashboard:',args.output_dir/'index.html')

if __name__ == '__main__':
    main()
