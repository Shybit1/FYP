#!/usr/bin/env python3
"""Read-only numerical audit of the recorded offline demo fixture, not a flight-safety proof."""
import argparse
import json
import math
from pathlib import Path


def number(x):
    if isinstance(x, bool) or not isinstance(x, (int, float)) or not math.isfinite(x):
        raise ValueError(f'Non-finite or non-numeric value: {x!r}')
    return x


def audit(document, descent_limit):
    results = []
    for name, scenario in document['scenarios'].items():
        l3 = scenario['layer3']
        points = l3.get('trajectory_points', [])
        if l3['status'] != 'GENERATED':
            if points:
                raise ValueError(f'{name}: unexpected trajectory for rejected/non-generated scenario')
            continue
        if len(points) != l3['point_count'] or len(points) < 2:
            raise ValueError(f'{name}: incomplete point sequence')
        times, alts, down, speeds, positions = [], [], [], [], []
        for p in points:
            times.append(number(p['time_from_start_s']))
            alts.append(number(p['altitude']))
            if p['altitude_reference'] != 'AGL':
                raise ValueError(f'{name}: fixture requires AGL; no reference conversion assumed')
            lat = number(p['position']['latitude'])
            lon = number(p['position']['longitude'])
            if not (-90 <= lat <= 90 and -180 <= lon <= 180):
                raise ValueError(f'{name}: invalid coordinate')
            positions.append((lat, lon))
            v = p['velocity']
            down.append(number(v['down']))
            speeds.append(math.hypot(number(v['east']), number(v['north'])))
        if times[0] != 0 or any(b <= a for a, b in zip(times, times[1:])):
            raise ValueError(f'{name}: invalid time ordering')
        observed = [(a-b)/(tb-ta) for a,b,ta,tb in zip(alts,alts[1:],times,times[1:])]
        max_down = max(0, *down, *observed)
        # Compare the interval average with its endpoint velocity envelope; this
        # does not assume instantaneous velocity is constant in general.
        mismatch = max(max(0, min(a,b)-v, v-max(a,b)) for a,b,v in zip(down,down[1:],observed))
        target = l3['resolved_targets'][-1]['geometry']
        endpoint_ok = (target['altitude_reference'] == 'AGL' and
                       abs(alts[-1] - number(target['altitude'])) <= 1e-6 and
                       abs(positions[-1][0] - number(target['latitude'])) <= 1e-7 and
                       abs(positions[-1][1] - number(target['longitude'])) <= 1e-7)
        results.append({'scenario':name,'points':len(points), 'duration_s':times[-1],
                        'max_descent_mps':max_down,'descent_limit_mps':descent_limit,
                        'vertical_velocity_interval_mismatch_mps':mismatch,
                        'max_reported_horizontal_speed_mps':max(speeds),
                        'endpoint_matches_fixture':endpoint_ok,
                        'pass':max_down <= descent_limit+1e-9 and mismatch <= 1e-6 and endpoint_ok})
    if not results:
        raise ValueError('No generated trajectories to audit')
    return {'scope':'recorded AGL waypoint fixture only; no general trajectory or flight certification',
            'results':results, 'pass':all(r['pass'] for r in results)}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('evidence', type=Path)
    p.add_argument('--descent-limit', type=float, required=True)
    args = p.parse_args()
    if not math.isfinite(args.descent_limit) or args.descent_limit <= 0:
        p.error('descent limit must be finite and positive')
    try:
        report = audit(json.loads(args.evidence.read_text()), args.descent_limit)
    except (KeyError, ValueError, TypeError, IndexError, OSError) as exc:
        print(json.dumps({'pass':False,'error':str(exc)}))
        return 1
    print(json.dumps(report, indent=2, allow_nan=False))
    return 0 if report['pass'] else 1

if __name__ == '__main__':
    raise SystemExit(main())
