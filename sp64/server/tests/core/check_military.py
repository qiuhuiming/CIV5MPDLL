"""Validate the default Tiny Continents run with military_roles.lua and --ai-logs."""
import argparse
import csv
from pathlib import Path


def verify_roles(run):
    path = run / 'Logs' / 'militarydecisions.csv'
    with path.open(encoding='utf-8-sig', newline='') as f:
        rows = list(csv.DictReader(f))
    fixture = next((r for r in rows if r['turn'] == '0' and r['player'] == '1'), None)
    if fixture is None:
        raise ValueError('missing the first AI decision on turn zero')
    expected = dict(land=10, melee=4, mobile=2, ranged=1, aa=3)
    counts = {k: int(fixture[k]) for k in expected}
    if counts != expected:
        raise ValueError(f'wrong land roles: {counts}, expected {expected}')
    for row in rows:
        land, committed, reserve, target = (int(row[k]) for k in ('land', 'committed', 'reserve', 'target'))
        if sum(int(row[k]) for k in ('melee', 'mobile', 'ranged', 'aa')) != land:
            raise ValueError(f'missing or double-counted land unit: {row}')
        raw = int(row['raw_target'])
        if not 0 <= committed <= land or not reserve <= target <= raw or raw <= reserve:
            raise ValueError(f'bad commitments, target or missing Smart AI strike force: {row}')
        if row['phase'] not in ('peace', 'prepare', 'war', 'recovery'):
            raise ValueError(f'missing SP military plan: {row}')
        if (row['phase'] == 'war') != (int(row['fronts']) > 0):
            raise ValueError(f'war status disagrees with active opponents: {row}')
        if row['phase'] == 'recovery' or int(row['cities']) == 0:
            if target != reserve:
                raise ValueError(f'unexpected discretionary force: {row}')
        if int(row['troop_limit']) and target > max(reserve, land + max(0, int(row['free_troops']))):
            raise ValueError(f'overcommitted troop pool: {row}')
        if int(row['manpower']) <= 0 and target > max(reserve, land):
            raise ValueError(f'expanding without manpower: {row}')
        flags = set(row['strategies'].split('|'))
        for role in ('MOBILE', 'RANGED'):
            if {f'MILITARYAISTRATEGY_NEED_{role}', f'MILITARYAISTRATEGY_ENOUGH_{role}'} <= flags:
                raise ValueError(f'conflicting role strategies: {row}')
        if land - committed < reserve:
            state = 3
        elif land < target:
            state = 2
        else:
            state = 1 if land < target * 5 // 4 else 0
        if int(row['land_state']) != state:
            raise ValueError(f'wrong defense state: {row}')
    return len(rows)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('folder', type=Path, help='folder from the successful check_core.py result')
    print('Military decisions checked:', verify_roles(ap.parse_args().folder / 'run'))
