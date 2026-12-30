"""headless.py on a Mac: the same command, run in a Linux container of OrbStack or Docker Desktop.

One container serves all checkouts, so its processor limit holds for everything that runs at the same time. The home
folder is mounted read-only under its own path. So every path means the same on both sides, also the one in the .git file
of a linked worktree. SP64_WORK (default ~/sp64-headless) is writable and gets one folder per checkout with its build, its
database and its runs. The Windows headers and Wine stay in a volume, because they need a file system that knows
upper and lower case. Neither they nor files of the game get into the image.
"""
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys

from paths import SRC, TOOLS, WORK

NAME = os.environ.get('SP64_CONTAINER') or 'sp64-headless'  # another name is a container and a volume of its own
HOME = Path.home().resolve()
# Never an emulated system. On ARM64 the Wine 9.0 of Ubuntu 24.04 crashes at its start, Wine 10.0 of Debian 13 works.
PLATFORM, SYSTEM = ('linux/arm64', 'debian:trixie') if platform.machine() == 'arm64' else ('linux/amd64', 'ubuntu:24.04')
CORES = os.environ.get('SP64_CORES') or '4'


def fail(text):
    sys.exit(f'headless: FAILED: {text}')


def docker(*args, **options):
    return subprocess.run(['docker', *map(str, args)], text=True, **options)


def checkout_folder():
    """One folder per checkout: two worktrees must not play with each other's core."""
    return WORK / f'{SRC.name}-{hashlib.sha256(str(SRC).encode()).hexdigest()[:4]}'


def start(packages):
    """Make sure that the container runs with the wanted limit. Everything is made only once."""
    if not shutil.which('docker'):
        fail('docker not found. Install OrbStack: brew install orbstack')
    if docker('info', capture_output=True).returncode:
        if not shutil.which('orbctl') or subprocess.run(['orbctl', 'start'], stdout=sys.stderr).returncode:
            fail('docker does not answer. Start OrbStack or Docker Desktop')
    recipe = (f'FROM {SYSTEM}\nRUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y '
              f'--no-install-recommends {packages} && rm -rf /var/lib/apt/lists/*\n')
    options = ['--platform', PLATFORM, '--init', '-v', f'{HOME}:{HOME}:ro', '-v', f'{WORK}:{WORK}', '-v', f'{NAME}:/work']
    image = f'{NAME}:{hashlib.sha256((recipe + repr(options)).encode()).hexdigest()[:12]}'
    r = docker('container', 'inspect', NAME, capture_output=True)
    state = json.loads(r.stdout)[0] if r.returncode == 0 else None
    if state and state['Config']['Image'] != image:
        if state['State']['Running'] and '.py' in docker('top', NAME, capture_output=True).stdout:
            fail(f'the container {NAME} must be made again, but something runs in it. Wait for it, or: docker rm -f {NAME}')
        docker('rm', '-f', NAME, check=True, stdout=subprocess.DEVNULL)
        state = None
    if not state:
        if docker('image', 'inspect', image, capture_output=True).returncode:
            print('headless: making the Linux image, once', file=sys.stderr, flush=True)
            if docker('build', '-q', '--platform', PLATFORM, '-t', image, '-', input=recipe, stdout=sys.stderr).returncode:
                fail('docker build')
        WORK.mkdir(parents=True, exist_ok=True)
        r = docker('run', '-d', '--name', NAME, '--cpus', CORES, *options, image, 'sleep', 'infinity', stdout=subprocess.DEVNULL)
        if r.returncode:
            fail('docker run')
        return
    if state['HostConfig']['NanoCpus'] != float(CORES) * 1e9:
        docker('update', '--cpus', CORES, NAME, check=True, stdout=subprocess.DEVNULL)
    if not state['State']['Running']:
        docker('start', NAME, check=True, stdout=subprocess.DEVNULL)


def main(packages):
    cwd, data = Path.cwd().resolve(), Path(os.environ.get('SP64_DATA') or WORK / 'data').resolve()
    for path in (SRC, TOOLS, WORK, data):
        if HOME not in path.parents:
            fail(f'{path} is outside {HOME}, the container does not see it')
    start(packages)
    env = {k: v for k, v in os.environ.items() if k.startswith('SP64_')}
    env.update(SP64_SRC=SRC, SP64_WORK='/work', SP64_OUT=checkout_folder(), SP64_CORES=CORES, PYTHONUTF8='1',
               PYTHONDONTWRITEBYTECODE='1', SP64_DATA=data,
               SP64_DB_KEEP_LOCK=os.environ.get('SP64_DB_KEEP_LOCK') or '1',  # fewer requests to the shared folder
               # the files belong to the user of the Mac, and their times and numbers differ in the container
               GIT_OPTIONAL_LOCKS='0', GIT_CONFIG_COUNT='2', GIT_CONFIG_KEY_0='safe.directory', GIT_CONFIG_VALUE_0='*',
               GIT_CONFIG_KEY_1='core.checkStat', GIT_CONFIG_VALUE_1='minimal')
    return docker('exec', *(x for k, v in env.items() for x in ('-e', f'{k}={v}')), '-w', cwd if cwd.is_relative_to(HOME) else HOME, NAME,
                  'python3', TOOLS / 'headless.py', *sys.argv[1:]).returncode
