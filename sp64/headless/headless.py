#!/usr/bin/env python3
"""Change the DLL or its SQL, build, and play headless games on Linux. No Windows, no display, no installed game.

    headless.py prepare --accept-license       once: check the programs, download the Windows headers, set up Wine
    headless.py build [--what core|server|all]  server.exe and the game core of the checkout
    headless.py database [--mod DIR ...]        the game database from the SQL and XML of the checkout and more mods
    headless.py play --steps N [...]            play and check a game, prints one line of JSON, exit code 0 if it passed
    headless.py compare RUN_A RUN_B             the first turn in which two runs with --setup turns.lua differ

It works on the checkout in SP64_SRC (default: its own), reads the files of the game from SP64_DATA and keeps
everything that it makes in SP64_WORK (default: ~/sp64-headless). README.md in this folder is the guide.
"""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tarfile
import urllib.request

from paths import SRC, TOOLS, WORK

PACKAGES = ('python3 git ca-certificates gcc libc6-dev cmake ninja-build clang-19 clang-tools-19 lld-19 llvm-19 wine wine64')
XWIN = 'https://github.com/Jake-Shadle/xwin/releases/download/0.10.0/xwin-0.10.0-{}-unknown-linux-musl.tar.gz'
XWIN_SHA256 = {'x86_64': 'd870eb4b2f390878af6da1ccd3cf321d22fcb72720984853b4be732ae597fc88',
               'aarch64': '6d56d28537a86f37aa3d041318898f25ee3100c6b6ec332ad873c28faf37be23'}
SDK = WORK / 'winsdk'
BIN = WORK / 'build' / 'server' / 'bin'
CORE = WORK / 'build' / 'core' / 'CvGameCore_Expansion2.dll'
DATABASE = WORK / 'play.db'
NO_DATA = f'''the files of the game are missing. SP64_DATA must name a folder with
  game/game.db, game/game-texts.db   the database of the plain game
  assets/Assets/...                  the Lua files and .Civ5Pkg files of the game
They belong to the publisher of the game and are not part of this repository. Somebody with an own copy of the game can
make them, see "The files of the game" in {TOOLS / "README.md"}'''


def fail(text):
    sys.exit(f'headless: FAILED: {text}')


def data():
    folder = os.environ.get('SP64_DATA')
    if not folder or not (Path(folder) / 'game' / 'game.db').is_file() or not (Path(folder) / 'assets' / 'Assets').is_dir():
        fail((f'SP64_DATA={folder}: ' if folder else 'SP64_DATA is not set: ') + NO_DATA)
    return Path(folder).resolve()


def check_data(folder):
    listed = folder / 'SHA256SUMS'
    if not listed.is_file():
        print(f'headless: note: no {listed}, the files are not checked')
        return
    for line in listed.read_text(encoding='utf-8').splitlines():
        want, name = line.split(maxsplit=1)
        with (folder / name.lstrip('*')).open('rb') as f:
            if hashlib.file_digest(f, 'sha256').hexdigest() != want:
                fail(f'{folder / name} is damaged (SHA-256)')


def download_headers():
    """The Windows SDK and the C++ library, from Microsoft's servers, with the tool xwin."""
    if (SDK / 'complete').is_file():
        return
    machine = platform.machine()
    if machine not in XWIN_SHA256:
        fail(f'no xwin for {machine}')
    with urllib.request.urlopen(XWIN.format(machine)) as r:
        archive = r.read()
    if hashlib.sha256(archive).hexdigest() != XWIN_SHA256[machine]:
        fail('the download of xwin has another checksum')
    tool = WORK / 'tools' / 'xwin'
    with tarfile.open(fileobj=io.BytesIO(archive)) as t:
        member = next(m for m in t.getmembers() if m.name.endswith('/xwin'))
        tool.write_bytes(t.extractfile(member).read())
    tool.chmod(0o755)
    cache = WORK / 'tools' / 'xwin-cache'
    log = WORK / 'xwin.log'
    with log.open('wb') as out:
        r = subprocess.run([tool, '--accept-license', '--arch', 'x86_64', '--cache-dir', cache, 'splat', '--output', SDK],
                           stdout=out, stderr=subprocess.STDOUT)
    if r.returncode:
        fail(f'xwin, see {log}')
    shutil.rmtree(cache, ignore_errors=True)
    (SDK / 'complete').write_text('xwin 0.10.0\n')


def prepare(a):
    if platform.system() != 'Linux' or platform.machine() != 'x86_64':
        fail(f'{platform.system()} {platform.machine()}: this needs Linux on x86-64. See "Other machines" in the README')
    if sys.version_info < (3, 11):
        fail('Python 3.11 or newer is needed')
    import build_linux
    import sqlite3717
    import wine
    missing = [p for p in ('git', 'cmake', 'ninja') if not shutil.which(p)]
    if missing:
        fail(f'{", ".join(missing)} not found. On Ubuntu 24.04: sudo apt-get install -y {PACKAGES}')
    build_linux.llvm_bin()
    wine.program()
    (WORK / 'tools').mkdir(parents=True, exist_ok=True)
    print(f'headless: SQLite 3.7.17: {sqlite3717.build()}', flush=True)
    if not (SDK / 'complete').is_file():
        if not a.accept_license:
            fail('the Windows headers and libraries are downloaded from Microsoft under their license '
                 '(https://go.microsoft.com/fwlink/?LinkId=2086102). Read it and add --accept-license')
        print('headless: downloading the Windows headers and libraries, about 650 MB on disk', flush=True)
        download_headers()
    r = subprocess.run([wine.program(), 'wineboot', '-i'], env=wine.environment(), stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, timeout=300)
    system = Path(wine.environment()['WINEPREFIX']) / 'drive_c' / 'windows' / 'system32'
    if r.returncode or not all((system / n).is_file() for n in ('kernel32.dll', 'ucrtbase.dll', 'vcruntime140.dll')):
        fail('Wine did not set up its folder. Run it by hand: WINEPREFIX=/tmp/w wine wineboot -i')
    check_data(data())
    print(f'headless: ready. Checkout {SRC}, data {data()}, work folder {WORK}')


def build(a):
    if not (SDK / 'complete').is_file():
        fail('the Windows headers are missing. Run "headless.py prepare --accept-license" first')
    log = WORK / f'build-{a.what}.log'
    print(f'headless: building {a.what} of {SRC}, log {log}', flush=True)
    command = [sys.executable, TOOLS / 'build_linux.py', '--sdk', SDK, '--out', WORK / 'build', '--what', a.what,
               '--config', a.config, '--jobs', str(a.jobs)]
    with log.open('wb') as out:
        r = subprocess.run(command, stdout=out, stderr=subprocess.STDOUT)
    if r.returncode:
        text = log.read_text(errors='replace')
        details = WORK / 'build' / 'core' / 'compile.log'
        if 'compile.log' in text and details.is_file():
            text += details.read_text(errors='replace')
        errors = [s for s in text.splitlines() if ' error: ' in s or 'error LNK' in s or 'lld-link: error' in s]
        print('\n'.join(errors[:20] or text.splitlines()[-20:]))
        fail(f'the build, {len(errors)} error(s), see {log}')
    for p in ([BIN / 'server.exe'] if a.what != 'core' else []) + ([CORE] if a.what != 'server' else []):
        print(f'{p}  {p.stat().st_size}')


def database(a):
    import make_database
    import sqlite3717
    from gamedb import DataError
    try:
        result = make_database.build(data() / 'game', a.out, [make_database.DLL_MOD, *a.mod], a.sql)
    except (DataError, sqlite3717.Error, OSError) as e:
        fail(f'the database: {e}')
    print(json.dumps(result, indent=1, ensure_ascii=False))


def play(a, more):
    for path, how in ((a.bin / 'server.exe', 'build'), (a.core, 'build'), (a.db, 'database')):
        if not path.is_file():
            fail(f'{path} is missing. Run "headless.py {how}" first')
    runs = WORK / 'runs'
    env = dict(os.environ)
    if a.save:
        env['SP64_SAVE_AS'] = a.save
    command = [sys.executable, TOOLS / 'wine.py', 'check_core.py', '--bin', a.bin, '--core', a.core, '--db', a.db,
               '--game-dir', data() / 'assets', '--runs', runs, *more]
    r = subprocess.run(command, env=env, capture_output=True, text=True)
    sys.stderr.write(r.stderr)
    print(r.stdout, end='')
    if a.save and r.returncode == 0:
        print(Path(json.loads(r.stdout)['folder']) / 'run' / f'{a.save}.Civ5Save')
    return r.returncode


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='command', required=True)
    p = sub.add_parser('prepare')
    p.add_argument('--accept-license', action='store_true', help="accept Microsoft's license for the headers")
    p = sub.add_parser('build')
    p.add_argument('--what', choices=['core', 'server', 'all'], default='all')
    p.add_argument('--config', choices=['fast', 'release'], default='fast',
                   help='release optimizes over the whole program at the link and needs about 13 GB of memory')
    p.add_argument('--jobs', type=int, default=os.cpu_count())
    p = sub.add_parser('database')
    p.add_argument('--mod', type=Path, action='append', default=[], help='another mod after the DLL mod, repeatable, in order')
    p.add_argument('--sql', type=Path, action='append', default=[], help='an extra .sql file after all mods, repeatable')
    p.add_argument('--out', type=Path, default=DATABASE)
    p = sub.add_parser('play', description='All other options go to server/check_core.py: --steps N, --load SAVE, '
                                           '--spec FILE, --setup FILE.lua, --check FILE.lua, --timeout SECONDS')
    p.add_argument('--db', type=Path, default=DATABASE)
    p.add_argument('--core', type=Path, default=CORE)
    p.add_argument('--bin', type=Path, default=BIN)
    p.add_argument('--save', metavar='NAME', help='write NAME.Civ5Save after the last turn')
    p = sub.add_parser('compare')
    p.add_argument('runs', nargs=2)
    a, more = ap.parse_known_args()
    if more and a.command != 'play':
        ap.error(f'unknown: {" ".join(more)}')
    if not (SRC / 'sp64' / 'server' / 'check_core.py').is_file():
        fail(f'{SRC} is not a checkout of CIV5MPDLL with sp64/server (SP64_SRC)')
    WORK.mkdir(parents=True, exist_ok=True)
    if a.command == 'play':
        return play(a, more)
    if a.command == 'compare':
        return subprocess.run([sys.executable, TOOLS / 'compare_runs.py', *a.runs]).returncode
    return {'prepare': prepare, 'build': build, 'database': database}[a.command](a)


if __name__ == '__main__':
    sys.exit(main())
