#!/usr/bin/env python3
"""server/check_core.py and server/run_server.py on Linux: the same scripts, with server.exe started by Wine.

    python3 wine.py check_core.py --bin DIR --core FILE --db FILE --game-dir DIR --steps N ...
    python3 wine.py run_server.py ...

No display, no window and no Wine settings of the user are used: Wine gets its own folder (WINEPREFIX, or
the folder wine in SP64_WORK). The Windows scripts are not changed.
"""
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import types

from paths import SRC, WORK

SERVER = SRC / 'sp64' / 'server'
PREFIX = WORK / 'wine'


def fail(text):
    sys.exit(f'wine: FAILED: {text}')


def windows_path(path):
    """Wine shows the whole file system as drive Z."""
    return 'Z:' + str(path).replace('/', '\\')


def program():
    for name in filter(None, (os.environ.get('SP64_WINE'), 'wine64', 'wine', '/usr/lib/wine/wine64')):
        found = shutil.which(name)
        if found:
            return found
    fail('Wine not found. Install the package wine64, or set SP64_WINE')


def environment():
    env = dict(os.environ)
    env.setdefault('WINEPREFIX', str(PREFIX))
    env.setdefault('WINEDEBUG', '-all')
    env['WINEDLLOVERRIDES'] = 'mscoree=;mshtml=;winemenubuilder.exe='  # no questions about Mono and Gecko
    env.pop('DISPLAY', None)
    env.pop('WAYLAND_DISPLAY', None)
    return env


def run(command, cap_bytes=None, timeout=None, log=print, env=None, **options):
    """jobcap.run() for Wine: start `server.exe --config server.cfg` and return the finished process."""
    full = environment()
    if env and env.get('PATH') != os.environ.get('PATH'):  # run_server puts --bin first if --core is elsewhere
        full['WINEPATH'] = windows_path(env['PATH'].split(os.pathsep)[0])
    Path(full['WINEPREFIX']).parent.mkdir(parents=True, exist_ok=True)
    config = Path(command[-1])
    paths = []
    lines = []
    for line in config.read_text(encoding='utf-8').splitlines():
        key, sep, value = line.partition('=')
        if sep and value.startswith('/') and not line.startswith('#'):
            paths.append(value)
            line = f'{key}={windows_path(value)}'
        lines.append(line)
    if os.environ.get('SP64_DB_KEEP_LOCK') == '1':
        lines.append('db_keep_lock=1')
    config.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    done = subprocess.run([program(), command[0], '--config', windows_path(config)], timeout=timeout, env=full, **options)
    report = config.parent / 'server-report.txt'
    if report.is_file():  # run_server.py looks for the paths that it wrote
        text = report.read_bytes()
        for path in sorted(paths, key=len, reverse=True):
            text = text.replace(windows_path(path).encode(), path.encode())
        report.write_bytes(text)
    done.jobcap_events = []
    return done


def module(name):
    path = SERVER / name
    spec = importlib.util.spec_from_file_location(path.stem, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def without_release_defaults():
    """run_server.py takes defaults from a release file with Windows paths. Here every path is given."""
    sys.path.insert(0, str(SERVER.parent / 'tools' / 'release'))
    import descriptor

    def load(*_):
        raise descriptor.DescriptorError('wine.py', 'game_dir', 'not used on this system')
    descriptor.load, descriptor.RELEASES_DIR = load, Path('/nonexistent')
    os.environ.pop(descriptor.ENV_TAG, None)


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ('check_core.py', 'run_server.py'):
        sys.exit(__doc__)
    name = sys.argv[1]
    if name == 'run_server.py':
        without_release_defaults()
    m = module(name)
    sys.argv = [str(SERVER / name), *sys.argv[2:]]
    if name == 'run_server.py':
        m.jobcap = types.SimpleNamespace(run=run)
        return m.main()

    def start(command, **options):
        command = list(map(str, command))
        at = command.index(str(SERVER / 'run_server.py'))
        if os.environ.get('SP64_SAVE_AS'):
            command += ['--save-out', os.environ['SP64_SAVE_AS']]
        return subprocess.run(command[:at] + [str(Path(__file__).resolve()), 'run_server.py'] + command[at + 1:], **options)
    m.subprocess = types.SimpleNamespace(run=start, STDOUT=subprocess.STDOUT)
    return m.main()


if __name__ == '__main__':
    sys.exit(main())
