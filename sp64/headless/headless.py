#!/usr/bin/env python3
"""Change the DLL or its SQL, build, and play headless games on Linux. No Windows, no display, no installed game.

    headless.py prepare --accept-license       once: check the programs, download the Windows headers, set up Wine
    headless.py build [--what core|server|all]  server.exe and the game core of the checkout
    headless.py package [--settings DIR]        the complete mod for the game on Windows on ARM (README.md: The package)
    headless.py database [--mod DIR ...]        the game database from the SQL and XML of the checkout and more mods
    headless.py play --steps N [...]            play and check a game, prints one line of JSON, exit code 0 if it passed
 and with --player external:
                                                play the human side: the game waits, this returns with the first menu
    headless.py order FOLDER [--pick SEQ CHOICE | --do TEXT ... | --stop]
                                                read the menu, choose, or save and end such a game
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
import re
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.request

from paths import OUT, OWN, SRC, TOOLS, WORK

PACKAGES = ('python3 git ca-certificates gcc libc6-dev cmake ninja-build clang-19 clang-tools-19 lld-19 llvm-19 wine wine64')
XWIN = 'https://github.com/Jake-Shadle/xwin/releases/download/0.10.0/xwin-0.10.0-{}-unknown-linux-musl.tar.gz'
XWIN_SHA256 = {'x86_64': 'd870eb4b2f390878af6da1ccd3cf321d22fcb72720984853b4be732ae597fc88',
               'aarch64': '6d56d28537a86f37aa3d041318898f25ee3100c6b6ec332ad873c28faf37be23'}
PROTOBUF = ('https://github.com/protocolbuffers/protobuf/releases/download/v2.5.0/protobuf-2.5.0.tar.gz',
            'c55aa3dc538e6fd5eaf732f4eb6b98bdcb7cedb5b91d3b5bdcf29c98c293f58e')  # source, for ARM64 only
SDK = WORK / 'winsdk'
BIN = OUT / 'build' / 'server' / 'bin'
CORE = OUT / 'build' / 'core' / 'CvGameCore_Expansion2.dll'
DATABASE = OUT / 'play.db'
RESULT, PROCESS = 'result.txt', 'process.txt'  # in the folder of a game with --player external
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


def download(url, sha256):
    with urllib.request.urlopen(url) as r:
        content = r.read()
    if hashlib.sha256(content).hexdigest() != sha256:
        fail(f'{url} has another checksum')
    return content


def download_headers():
    """The Windows SDK and the C++ library, from Microsoft's servers, with the tool xwin."""
    if (SDK / 'complete').is_file():
        return
    machine = platform.machine()
    if machine not in XWIN_SHA256:
        fail(f'no xwin for {machine}')
    archive = download(XWIN.format(machine), XWIN_SHA256[machine])
    tool = WORK / 'tools' / 'xwin'
    with tarfile.open(fileobj=io.BytesIO(archive)) as t:
        member = next(m for m in t.getmembers() if m.name.endswith('/xwin'))
        tool.write_bytes(t.extractfile(member).read())
    tool.chmod(0o755)
    cache = WORK / 'tools' / 'xwin-cache'
    log = WORK / 'xwin.log'
    with log.open('wb') as out:
        r = subprocess.run([tool, '--accept-license', '--arch', platform.machine(), '--cache-dir', cache, 'splat', '--output', SDK],
                           stdout=out, stderr=subprocess.STDOUT)
    if r.returncode:
        fail(f'xwin, see {log}')
    shutil.rmtree(cache, ignore_errors=True)
    (SDK / 'complete').write_text('xwin 0.10.0\n')


def programs(a):
    """Everything that a build needs."""
    if platform.system() != 'Linux' or platform.machine() not in XWIN_SHA256:
        fail(f'{platform.system()} {platform.machine()}: this needs Linux on x86-64 or ARM64')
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
    if build_linux.ARM64 and not build_linux.PROTOBUF.is_file():
        build_linux.PROTOBUF.write_bytes(download(*PROTOBUF))
    r = subprocess.run([wine.program(), 'wineboot', '-i'], env=wine.environment(), stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, timeout=300)
    system = Path(wine.environment()['WINEPREFIX']) / 'drive_c' / 'windows' / 'system32'
    if r.returncode or not all((system / n).is_file() for n in ('kernel32.dll', 'ucrtbase.dll', 'vcruntime140.dll')):
        fail('Wine did not set up its folder. Run it by hand: WINEPREFIX=/tmp/w wine wineboot -i')


def prepare(a):
    programs(a)
    check_data(data())
    print(f'headless: ready. Checkout {SRC}, data {data()}, work folder {OUT}')


def build(a):
    if not (SDK / 'complete').is_file():
        fail('the Windows headers are missing. Run "headless.py prepare --accept-license" first')
    log = OUT / f'build-{a.what}.log'
    print(f'headless: building {a.what} of {SRC}, log {log}', flush=True)
    command = [sys.executable, TOOLS / 'build_linux.py', '--sdk', SDK, '--out', OUT / 'build', '--what', a.what,
               '--config', a.config, '--jobs', str(a.jobs)]
    with log.open('wb') as out:
        r = subprocess.run(command, stdout=out, stderr=subprocess.STDOUT)
    if r.returncode:
        text = log.read_text(errors='replace')
        details = OUT / 'build' / 'core' / 'compile.log'
        if 'compile.log' in text and details.is_file():
            text += details.read_text(errors='replace')
        errors = [s for s in text.splitlines() if ' error: ' in s or 'error LNK' in s or 'lld-link: error' in s]
        print('\n'.join(errors[:20] or text.splitlines()[-20:]))
        fail(f'the build, {len(errors)} error(s), see {log}')
    for p in ([BIN / 'server.exe'] if a.what != 'core' else []) + ([CORE] if a.what != 'server' else []):
        print(f'{p}  {p.stat().st_size}')


def package(a):
    import package as steps
    if not (SDK / 'complete').is_file():
        programs(a)
    return steps.main(a)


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
    if a.player and a.save:
        fail('--save does not go with --player: such a game always saves itself at its end, see "checkpoint" in the result')
    for path, how in ((a.bin / 'server.exe', 'build'), (a.core, 'build'), (a.db, 'database')):
        if not path.is_file():
            fail(f'{path} is missing. Run "headless.py {how}" first')
    runs = OUT / 'runs'
    runs.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    if a.sp_lua:
        if not (a.sp_lua / 'Gameplay' / 'Lua').is_dir():
            fail(f'{a.sp_lua} has no Gameplay/Lua: --sp-lua wants the project folder of Super Power')
        env['SP64_SP_MOD'] = str(a.sp_lua.resolve())  # on drive Z:, as the folder of the run
        more = ['--setup', OWN / 'sp64' / 'server' / 'tests' / 'core' / 'sp_rules.lua', *more]
    if a.player:
        more = ['--player', a.player, *more]
    if a.save:
        env['SP64_SAVE_AS'] = a.save
    command = [sys.executable, TOOLS / 'wine.py', 'check_core.py', '--bin', a.bin, '--core', a.core, '--db', a.db,
               '--game-dir', data() / 'assets', '--runs', runs, *more]
    if a.player == 'external':
        return start_external(command, env, runs)
    r = subprocess.run(command, env=env, capture_output=True, text=True)
    sys.stderr.write(r.stderr)
    print(r.stdout, end='')
    if a.save and r.returncode == 0:
        print(Path(json.loads(r.stdout)['folder']) / 'run' / f'{a.save}.Civ5Save')
    return r.returncode


def start_external(command, env, runs):
    """Leave the game running in the background, so that every order can be a command of its own."""
    if '--timeout' not in command:
        command += ['--timeout', str(7 * 24 * 3600)]  # it also counts the time in which the player thinks
    with tempfile.NamedTemporaryFile(dir=runs, prefix='external-', suffix='.txt', delete=False) as out:
        game = subprocess.Popen(list(map(str, command)), env=env, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                                start_new_session=True)
    while True:
        text = Path(out.name).read_text(encoding='utf-8')
        found = re.search(r'^Player session: (.+)\n', text, re.M)
        if found:
            break
        if game.poll() is not None:
            fail(f'the game did not start:\n{text}')
        time.sleep(0.1)
    folder = Path(found[1])
    os.replace(out.name, folder / RESULT)
    (folder / PROCESS).write_text(str(game.pid))
    print(f'headless: the game waits for orders in {folder}', file=sys.stderr, flush=True)
    return order(argparse.Namespace(folder=folder, pick=None, do=None, stop=False, wait=120, json=False))


def order(a):
    """server/player_order.py, and the result at the end of the game."""
    result = a.folder / RESULT
    if not result.is_file():
        fail(f'{a.folder} is not the folder of a game with --player external')
    command = [sys.executable, OWN / 'sp64' / 'server' / 'player_order.py', a.folder, '--wait', str(a.wait)] + ([] if a.json else ['--brief'])
    command += ['--pick', *map(str, a.pick)] if a.pick else ['--do', *a.do] if a.do else ['--stop'] if a.stop else []
    r = subprocess.run(list(map(str, command)), capture_output=True, text=True)
    process = int((a.folder / PROCESS).read_text())
    if r.stdout and '"finished": true' not in r.stdout:
        print(r.stdout, end='')
        sys.stderr.write(r.stderr)  # an order of --do that is not in the menu
        return r.returncode
    deadline = time.monotonic() + (60 if r.returncode == 0 else 0)
    while True:
        last = result.read_text(encoding='utf-8').splitlines()[-1:]
        if last and last[0].startswith('{'):  # the game has ended: the line of JSON of check_core.py
            print(last[0])
            return 0 if json.loads(last[0])['ok'] else 1
        if time.monotonic() > deadline:
            break
        time.sleep(0.1)
    sys.stderr.write(r.stderr or f'the game has ended without a result, see {a.folder}\n')
    if a.stop:
        try:
            os.killpg(process, signal.SIGKILL)
            print('headless: the game was ended without a save', file=sys.stderr)
        except ProcessLookupError:
            pass
    return 1


def main():
    if sys.platform == 'darwin' and sys.argv[1:] and not {'-h', '--help'} & set(sys.argv):
        import mac
        return mac.main(PACKAGES)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='command', required=True)
    p = sub.add_parser('prepare')
    p.add_argument('--accept-license', action='store_true', help="accept Microsoft's license for the headers")
    p = sub.add_parser('build')
    p.add_argument('--what', choices=['core', 'server', 'all'], default='all')
    p.add_argument('--config', choices=['fast', 'release'], default='fast',
                   help='release optimizes over the whole program at the link and needs about 13 GB of memory')
    p.add_argument('--jobs', type=int, default=int(os.environ.get('SP64_CORES') or os.cpu_count()))
    p = sub.add_parser('package', description='The complete mod (1) CIV5MPDLL for Windows on ARM. Installs nothing')
    p.add_argument('--settings', type=Path, metavar='DIR', help='a package of this mod that is in use: keep what its owner has set in it')
    p.add_argument('--builder', type=Path, metavar='DIR', help='checkout of vscode-civ5-mod-builder, default: next to the checkout')
    p.add_argument('--accept-license', action='store_true', help="accept Microsoft's licenses for the downloads of the first time")
    p.add_argument('--jobs', type=int, default=int(os.environ.get('SP64_CORES') or os.cpu_count()))
    p = sub.add_parser('database')
    p.add_argument('--mod', type=Path, action='append', default=[], help='another mod after the DLL mod, repeatable, in order')
    p.add_argument('--sql', type=Path, action='append', default=[], help='an extra .sql file after all mods, repeatable')
    p.add_argument('--out', type=Path, default=DATABASE)
    p = sub.add_parser('play', description='All other options go to server/check_core.py: --steps N, --load SAVE, '
                                           '--spec FILE, --setup FILE.lua, --check FILE.lua, --timeout SECONDS')
    p.add_argument('--db', type=Path, default=DATABASE)
    p.add_argument('--core', type=Path, default=CORE)
    p.add_argument('--bin', type=Path, default=BIN)
    p.add_argument('--player', choices=['external', 'opening'], help='play the human side: with orders from outside, or a small sample')
    p.add_argument('--sp-lua', type=Path, metavar='DIR', help='also run the gameplay Lua of this project folder of Super Power')
    p.add_argument('--save', metavar='NAME', help='write NAME.Civ5Save after the last turn')
    p = sub.add_parser('order', description='Without an option: show the open menu again')
    p.add_argument('folder', type=Path, help='the folder that "play --player external" printed')
    group = p.add_mutually_exclusive_group()
    group.add_argument('--pick', nargs=2, type=int, metavar=('SEQ', 'CHOICE'), help='seq of the menu, number of the option from 1')
    group.add_argument('--do', nargs='+', metavar='TEXT', help='options by the start of their text, one after another')
    group.add_argument('--stop', action='store_true', help='save the game in this turn and end it')
    p.add_argument('--wait', type=float, default=60, help='seconds to wait for the next menu')
    p.add_argument('--json', action='store_true', help='the whole menu as JSON, also the land around every unit')
    p = sub.add_parser('compare')
    p.add_argument('runs', nargs=2)
    a, more = ap.parse_known_args()
    if more and a.command != 'play':
        ap.error(f'unknown: {" ".join(more)}')
    if not (SRC / 'sp64' / 'server' / 'check_core.py').is_file():
        fail(f'{SRC} is not a checkout of CIV5MPDLL with sp64/server (SP64_SRC)')
    for folder in (WORK, OUT):
        folder.mkdir(parents=True, exist_ok=True)
    if a.command == 'play':
        return play(a, more)
    if a.command == 'compare':
        return subprocess.run([sys.executable, TOOLS / 'compare_runs.py', *a.runs]).returncode
    return {'prepare': prepare, 'build': build, 'package': package, 'database': database, 'order': order}[a.command](a)


if __name__ == '__main__':
    sys.exit(main())
