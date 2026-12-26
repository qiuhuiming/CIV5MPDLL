"""Check SP major AI siege orders in one or more check_core.py --ai-logs runs."""
import argparse
from collections import Counter
from contextlib import closing
from pathlib import Path
import re
import sqlite3
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from check_core import summary_turn


PLAN = re.compile(r'Attacking city of .+ to (?:capture|damage), X: (\d+), Y: (\d+),\s*(.+)')
QUEUE = re.compile(r'Queued attack with .+, To X: (\d+), To Y: (\d+), From X:')
LAUNCH = re.compile(r'Made (initial|follow-on) (ranged )?attack with .+, vs\. target at X: (\d+), Y: (\d+)')


FRONT = re.compile(
    r'SP4 (Hold|Screen|Reserve|Garrison|Relieve|Defer|Suppress|Cover) x=(\d+) y=(\d+) unit=(-?\d+) '
    r'adjacent=(\d+) approaching=(\d+) fire=(\d+) cover=(\d+) damage=(\d+)'
)


PRESSURE = re.compile(
    r'SP5 (Attrition|Bombard|Rally|Resume) x=(\d+) y=(\d+) unit=(\d+) '
    r'tx=(\d+) ty=(\d+) hp=(-?\d+) remaining=(-?\d+)'
)


def check_pressure(message, key, pauses, used, counts, location):
    match = PRESSURE.fullmatch(message)
    if not match:
        raise ValueError(f'{location}: malformed siege action')
    action, x, y, unit, tx, ty, hp, remaining = match.groups()
    if (key, x, y) not in pauses:
        raise ValueError(f'{location}: {action} without a delay or suppression at this city')
    if ((x, y) == (tx, ty)) != (action in ('Bombard', 'Resume')):
        raise ValueError(f'{location}: incorrect target for {action}')
    # SP can report zero remaining city HP while ownership is unchanged.
    # A reserve may still approach, but the AI must not fire at that city.
    if (min(int(hp), int(remaining)) < 0 or (action == 'Bombard' and int(hp) <= 1)
            or (action == 'Resume' and int(remaining) < 1)):
        raise ValueError(f'{location}: invalid city health for {action}')
    if action in ('Bombard', 'Attrition'):
        if (key, unit) in used:
            raise ValueError(f'{location}: repeated supporting shot by processed unit {unit}')
        used.add((key, unit))
    counts[action] += 1


ASSESS = re.compile(
    r'SP6 (Commit|Contain) x=\d+ y=\d+ unit=-?\d+ value=(\d+) cost=(\d+) '
    r'recent=[012] cover=\d+ damage=\d+'
)
MANEUVER = re.compile(
    r'SP6 (Rotate|Withdraw) x=(\d+) y=(\d+) unit=(\d+) tx=(\d+) ty=(\d+) '
    r'relief=(-?\d+) hp=(\d+) danger=(\d+) safe=(\d+)'
)


def check_maneuver(message, key, assigned, counts, location):
    assessment = ASSESS.fullmatch(message)
    if assessment:
        action, value, cost = assessment.groups()
        if (action == 'Contain') != (int(cost) > int(value)):
            raise ValueError(f'{location}: siege assessment conflicts with cost')
        counts[action] += 1
        return
    match = MANEUVER.fullmatch(message)
    if not match:
        raise ValueError(f'{location}: malformed SP6 order')
    action, x, y, unit, tx, ty, relief, hp, danger, safe = match.groups()
    if (x, y) == (tx, ty) or int(danger) <= int(safe) or int(hp) > 100:
        raise ValueError(f'{location}: withdrawal without a safer destination')
    if (action == 'Rotate' and (int(relief) < 0 or int(hp) > 55)) or (action == 'Withdraw' and relief != '-1'):
        raise ValueError(f'{location}: invalid replacement for {action}')
    for uid in (unit, relief):
        if uid == '-1':
            continue
        if (key, uid) in assigned:
            raise ValueError(f'{location}: reassigned unit {uid} on the same turn')
        assigned.add((key, uid))
    counts[action] += 1


def check_front(message, key, posts, deferred, counts, location):
    match = FRONT.fullmatch(message)
    if not match:
        raise ValueError(f'{location}: malformed frontline decision')
    action, x, y, unit, adjacent, closing, fire, cover, _ = match.groups()
    if action == 'Defer':
        if not int(adjacent) or int(adjacent) + int(closing) + int(fire) <= int(cover) + 1:
            raise ValueError(f'{location}: unsupported reason for delaying an assault')
        # Both capture and damage passes may evaluate the same city more than once.
        deferred.add((key, x, y))
        return
    if int(unit) < 0:
        raise ValueError(f'{location}: no unit assigned to {action}')
    if action in ('Suppress', 'Cover'):
        counts[action] += 1
        return
    if (key, unit) in posts:
        raise ValueError(f'{location}: defender {unit} assigned twice this turn')
    posts.add((key, unit))
    counts[action] += 1


def ai_majors(run):
    # The log uses civilization short descriptions, not player IDs. Resolve them
    # from this run's database and exclude slot zero even during autoplay.
    path = (run / 'db' / 'Civ5DebugDatabase.db').resolve()
    with closing(sqlite3.connect(path.as_uri() + '?mode=ro&immutable=1', uri=True)) as db:
        names = dict(db.execute('SELECT Type, ShortDescription FROM Civilizations'))
    text = (run / 't000-summary.txt').read_text(encoding='utf-8')
    players = re.findall(r'^player\s+(\d+)\s+(\S+) .* major$', text, re.M)
    majors = {names[civ]: int(idx) for idx, civ in players}
    if len(majors) != len(players) or 0 not in majors.values():
        raise ValueError(f'{run}: missing or ambiguous major identities')
    return {name for name, slot in majors.items() if slot}


def verify_siege(run):
    start = summary_turn(run / 't000-summary.txt')
    end = summary_turn(run / 'final-summary.txt')  # May contain a partial AI turn.
    majors = ai_majors(run)
    counts = Counter()
    active = {}
    posts, deferred = set(), set()
    pauses, used = set(), set()
    assigned = set()
    path = run / 'Logs' / 'playertacticalailog.csv'
    with path.open(encoding='utf-8-sig', errors='replace') as log:
        for number, line in enumerate(log, 1):
            fields = line.rstrip().split(', ', 3)
            if len(fields) != 4 or fields[1] not in majors or not fields[0].isdigit():
                continue
            turn, actor, _, msg = fields
            if not start <= int(turn) < end:
                continue
            counts['rows'] += 1
            key = turn, actor
            if msg.startswith('SP6 '):
                check_maneuver(msg, key, assigned, counts, f'{path}:{number}')
                # The cost check can occur between an attack plan and its queue.
                continue
            if msg.startswith('SP4 '):
                check_front(msg, key, posts, deferred, counts, f'{path}:{number}')
                action, x, y, unit = FRONT.fullmatch(msg).groups()[:4]
                if action in ('Defer', 'Suppress'):
                    pauses.add((key, x, y))
                if action == 'Suppress':
                    used.add((key, unit))
                active.pop(key, None)
                continue
            if msg.startswith('SP5 '):
                check_pressure(msg, key, pauses, used, counts, f'{path}:{number}')
                active.pop(key, None)
                continue
            if msg.startswith('Attacking city of '):
                plan = PLAN.fullmatch(msg)
                if not plan:
                    raise ValueError(f'{path}:{number}: malformed city order')
                counts['plans'] += 1
                if plan[3] == actor:
                    counts['own'] += 1
                    if counts['own'] == 1:
                        print(f'{path}:{number}: turn {turn}, {actor} targets own city at {plan[1]}, {plan[2]}')
                    active.pop(key, None)
                else:
                    active[key] = (plan[1], plan[2]), False, ''
                continue
            if key not in active:
                continue
            if msg.startswith(('PlotCaptureCityMoves:', 'PlotDamageCityMoves:', 'City is at 1HP', 'Looking at damaging')):
                del active[key]
                continue
            # Only count a launch series preceded by a matching queue. The log
            # precedes mission dispatch, so this says nothing about hits or kills.
            tile, queued, sequence = active[key]
            attack = QUEUE.match(msg) or LAUNCH.fullmatch(msg)
            if not attack:
                continue
            if attack.groups()[-2:] != tile:
                del active[key]
            elif attack.re is QUEUE and not sequence:
                active[key] = tile, True, ''
            elif attack.re is LAUNCH and queued and (attack[1] == 'initial') == (not sequence):
                if not sequence:
                    counts['launched'] += 1
                if not attack[2] and sequence.startswith('R') and 'M' not in sequence:
                    counts['combined'] += 1
                active[key] = tile, True, sequence + ('R' if attack[2] else 'M')
            else:
                del active[key]
    if not counts['rows']:
        raise ValueError(f'{path}: no major AI records in completed turns')
    counts['deferrals'] = len(deferred)
    counts['transfers'] = counts['Reserve'] + counts['Relieve']
    return counts


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('folder', type=Path, nargs='+', help='folder from a successful check_core.py result')
    ap.add_argument('--require-combined', action='store_true', help='require a ranged then non-ranged launch series')
    ap.add_argument('--require-fronts', action='store_true',
                    help='require a transfer, recent garrison and counterattack decision across all runs')
    ap.add_argument('--require-pressure', action='store_true',
                    help='require attrition, bombardment and a reserve arrival after a pause across all runs')
    ap.add_argument('--require-maneuvers', action='store_true',
                    help='require containment, a viable assault, a rotation and a withdrawal across these runs')
    args = ap.parse_args()
    total = Counter()
    for folder in args.folder:
        try:
            counts = verify_siege(folder / 'run')
        except (ValueError, KeyError, OSError, sqlite3.Error) as error:
            ap.error(f'{folder}: {error}')
        fields = ['plans', 'own', 'launched', 'combined']
        if args.require_fronts:
            fields.extend(['transfers', 'Hold', 'Screen', 'Garrison', 'deferrals', 'Suppress', 'Cover'])
        if args.require_pressure:
            fields.extend(['Attrition', 'Bombard', 'Rally', 'Resume'])
        if args.require_maneuvers:
            fields.extend(['Commit', 'Contain', 'Rotate', 'Withdraw'])
        print(folder.name, ' '.join(f'{k}={counts[k]}' for k in fields))
        total.update(counts)
    if total['own']:
        raise SystemExit(f"Found {total['own']} attack plans targeting the acting player's own cities")
    if not total['launched']:
        raise SystemExit('No city plans with a logged attack launch across these runs')
    if args.require_combined and not total['combined']:
        raise SystemExit('No ranged then non-ranged siege launch series across these runs')
    if args.require_fronts:
        if not total['transfers'] or not total['Hold']:
            raise SystemExit('Need a reserve transfer and a recently acquired city garrison across these runs')
        if not total['deferrals'] and not total['Suppress']:
            raise SystemExit('No counterattack decision before a siege across these runs')
    if args.require_pressure and not all(total[k] for k in ('Attrition', 'Bombard', 'Rally')):
        raise SystemExit('Need attrition, bombardment and rally actions after a pause across these runs')
    if args.require_maneuvers and not all(total[k] for k in ('Contain', 'Commit', 'Rotate', 'Withdraw')):
        raise SystemExit('Need both assault decisions, a rotation and a withdrawal across these runs')
