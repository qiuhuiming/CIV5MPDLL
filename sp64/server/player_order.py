"""Read the pending player menu or atomically answer it by sequence and 1-based option number."""
import argparse
import json
import os
from pathlib import Path
import sys
import tempfile
import time


def pending(run):
    # The host never publishes the next menu until the previous one was consumed.
    requests = run.glob('request-*.json')
    path = max(requests, default=None, key=lambda p: int(p.stem.split('-')[1]))
    if path is None:
        return None
    request = json.loads(path.read_bytes())
    if (run / f"reply-{request['seq']}.txt").exists():
        return None
    return request


def answer(run, seq, choice):
    menu = pending(run)
    if menu is None or menu['seq'] != seq:
        raise ValueError('no matching pending decision')
    if not 1 <= choice <= len(menu['options']):
        raise ValueError('option outside the current menu')
    reply(run, seq, choice)


def stop(run):
    """End the run in the current turn. The server saves the game as after the last turn."""
    menu = pending(run)
    if menu is None:
        raise ValueError('no pending decision, the game computes or has ended')
    reply(run, menu['seq'], 0)


def reply(run, seq, choice):
    with tempfile.NamedTemporaryFile(dir=run, delete=False) as f:
        f.write(str(choice).encode('ascii'))
    try:
        # Atomic and exclusive, including two controllers racing. rename() replaces the target except on Windows.
        (os.rename if os.name == 'nt' else os.link)(f.name, run / f'reply-{seq}.txt')
    finally:
        Path(f.name).unlink(missing_ok=True)


def lines(menu):
    """The options as text, without their numbers."""
    tiles = {(u['id'], t['x'], t['y']): words(t) for u in menu['state']['units'] for t in u['neighbors']}
    out = []
    for o in menu['options']:
        text = [o['kind']] + ([str(o['id'])] if 'x' in o or o['kind'] not in ('research', 'end') and 'id' in o else [])
        text += [o['type']] if 'type' in o else []
        text += [f"({o['x']},{o['y']})"] if 'x' in o else []
        text += [tiles[o['id'], o['x'], o['y']]] if o['kind'] in ('move', 'attack') else []
        text += [foes(o['enemies'])] if o.get('enemies') else []
        text += [f"{o['turns']} turns"] if 'turns' in o else []
        text += [f"reveals {o['fog']}"] if o.get('fog') else []
        text += ['can improve it'] if o.get('canImprove') else []
        out.append(' '.join(text))
    return out


def find(menu, wanted):
    """The number of the only option that starts with these words."""
    numbers = [i for i, s in enumerate(lines(menu), 1) if (s + ' ').startswith(wanted.strip() + ' ')]
    if len(numbers) != 1:
        raise ValueError(f'"{wanted}" is {"no" if not numbers else "more than one"} option of the menu seq {menu["seq"]}')
    return numbers[0]


def foes(enemies):
    return ', '.join(f"{e['type']} of {e['owner']} strength {e['combat']} damage {e['damage']}" for e in enemies)


def words(tile):
    if not tile['revealed']:
        return 'unknown'
    names = [tile[k].split('_', 1)[1] for k in ('terrain', 'feature', 'resource', 'improvement') if tile.get(k)]
    names += [k for k in ('hills', 'mountain', 'river', 'enemy') if tile.get(k)]
    names += [f"owner {tile['owner']}"] if tile.get('owner', -1) >= 0 else []
    names += [f"[{foes(tile['enemies'])}]"] if tile.get('enemies') else []
    return ' '.join(names) + ('' if tile['visible'] else ' (not in sight)')


def brief(menu):
    """The menu as short text. It leaves out only the land around units that need no order."""
    s = menu['state']
    out = [f"turn {s['turn']}  player {s['player']}  gold {s['gold']}  science {s['science']}  culture {s['culture']} of "
           f"{s['nextPolicyCost']}  faith {s['faith']}  happiness {s['happiness']}  research {s['tech'] or 'none'}"]
    out[0] += ''.join(f'  {k} {s[k]}' for k in ('freePolicies', 'freeTechs') if s[k])
    for c in s['cities']:
        out.append(f"city {c['id']} {c['name']} ({c['x']},{c['y']})  population {c['population']}  makes "
                   + (f"{c['production']}, {c['turns']} turns" if c['production'] else 'nothing')
                   + (f"  damage {c['damage']}" if c['damage'] else '') + ('  puppet' if c['puppet'] else ''))
    offered = {(o['id'], o['x'], o['y']) for o in menu['options'] if o['kind'] in ('move', 'attack')}
    for u in s['units']:
        out.append(f"unit {u['id']} {u['type']} ({u['x']},{u['y']})  moves {u['moves'] / s['moveDenominator']:g}  "
                   f"strength {u['combat']}" + (f"  damage {u['damage']}" if u['damage'] else '')
                   + (f"  {u['build']}" if u.get('build') else '') + ('  needs an order' if u['ready'] else '')
                   + f"  on {words(u['plot'])}")
        near = u['neighbors'] if u['ready'] and not s.get('leader') else []
        closed = [f"({t['x']},{t['y']}) {words(t)}" for t in near if (u['id'], t['x'], t['y']) not in offered]
        if closed:
            out.append('  no way to ' + ', '.join(closed))
    if s.get('leader'):
        q = s['leader']
        out.append(f"leader {q['id']} {q['civilization']} {q['question']}" + (f": {q['about']}" if q.get('about') else ''))
    out.append(f"seq {menu['seq']}, choose one:")
    out += [f'{i} {text}' for i, text in enumerate(lines(menu), 1)]
    return '\n'.join(out)


def wait(run, seconds):
    """The next menu, or None at the end of the game."""
    deadline = time.monotonic() + seconds
    while True:
        menu = pending(run)
        if menu:
            return menu
        if (run / 'server-report.txt').is_file():
            return None
        if time.monotonic() >= deadline:
            raise ValueError('no menu yet, check the launcher and retry without an order')
        time.sleep(0.05)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('folder', type=Path, help='session folder printed at launch')
    order = ap.add_mutually_exclusive_group()
    order.add_argument('--pick', nargs=2, type=int, metavar=('SEQ', 'CHOICE'))
    order.add_argument('--do', nargs='+', metavar='TEXT', help='options by the start of their text, one after another')
    order.add_argument('--stop', action='store_true', help='save the game in the current turn and end the run')
    ap.add_argument('--wait', type=float, default=15, help='seconds to wait for the next menu')
    ap.add_argument('--brief', action='store_true', help='print the menu as short text instead of JSON')
    args = ap.parse_args()
    run = args.folder / 'run'
    try:
        if args.pick:
            answer(run, *args.pick)
        if args.stop:
            stop(run)
        for i, text in enumerate(args.do or []):
            menu = wait(run, args.wait)
            if not menu:
                raise ValueError(f'the game has ended before "{text}"')
            try:
                choice = find(menu, text)
            except ValueError as exc:
                print(brief(menu) if args.brief else json.dumps(menu))
                raise ValueError(f'{exc}. Orders done before it: {i} of {len(args.do)}') from None
            answer(run, menu['seq'], choice)
        menu = wait(run, args.wait)
        if menu:
            print(brief(menu) if args.brief else json.dumps(menu))
        else:
            print(json.dumps({'finished': True, 'folder': str(args.folder)}))
        return 0
    except (OSError, ValueError) as exc:
        print(str(exc), file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
