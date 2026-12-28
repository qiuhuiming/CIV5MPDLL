#!/usr/bin/env python3
"""Compare two runs that were played with --setup turns.lua, turn by turn. Exit code 0 if they are the same game.

    python3 compare_runs.py RUN_A RUN_B     (the "folder" that check_core.py printed, or a Lua.log)
"""
from pathlib import Path
import sys


def lines(where):
    where = Path(where)
    log = where if where.is_file() else next((p for p in (where / 'run/Logs/Lua.log', where / 'Logs/Lua.log') if p.is_file()), None)
    if log is None:
        sys.exit(f'compare_runs: FAILED: no Lua.log in {where}')
    found = [s.partition('TURN ')[2] for s in log.read_text(encoding='utf-8', errors='replace').splitlines() if 'TURN ' in s]
    if not found:
        sys.exit(f'compare_runs: FAILED: no turns in {log}. Play with --setup {Path(__file__).parent / "turns.lua"}')
    return found


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    a, b = map(lines, sys.argv[1:])
    for i, (x, y) in enumerate(zip(a, b)):
        if x != y:
            print(f'FIRST DIFFERENCE after {i} equal lines\n  A: turn {x}\n  B: turn {y}')
            return 1
    if len(a) != len(b):
        print(f'one run is longer: {len(a)} and {len(b)} lines, the first {min(len(a), len(b))} are equal')
        return 1
    print(f'same game: {len(a)} lines, turn {a[0].split()[0]} to {a[-1].split()[0]}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
