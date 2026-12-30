#!/usr/bin/env python3
"""Build the complete mod (1) CIV5MPDLL for Windows on ARM: every program, the lists that bind them, and the .modinfo.

Called by "headless.py package", in the Linux container. It does what build_sp64_arm64.cmd and release.ps1 -Pack do on
Windows, with the same build scripts, and installs nothing.
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
from xml.etree import ElementTree

from compare_pe import PE
from paths import OUT, OWN, SRC, TOOLS

MOD = '(1) CIV5MPDLL'
FALLBACK = 'CvGameCore_Expansion2_x86.openfires.dll'
WORKBENCH = OUT / 'package'
PROXY, SERVER = WORKBENCH / 'proxy' / 'out' / 'bin', WORKBENCH / 'arm64' / 'server' / 'bin'
FILES = {  # in the folder DLL of the mod <- what the builds make
    'CvGameCore_Expansion2.dll': PROXY / 'CvGameCore_Expansion2.dll',
    'CvGameCore_Expansion2.pdb': PROXY / 'CvGameCore_Expansion2.pdb',
    FALLBACK: WORKBENCH / 'core' / 'out' / 'CvGameCore_Expansion2.dll',
    'shell_composite.dll': WORKBENCH / 'composite' / 'bin' / 'shell_composite.dll',
    'shell_composite.ini': SRC / 'sp64' / 'shell' / 'composite' / 'shell_composite.ini',
    'sp64helper.exe': PROXY / 'sp64helper.exe',
    'SP64/CvGameCore_Expansion2_x64.dll': WORKBENCH / 'arm64' / 'core' / 'CvGameCore_Expansion2.dll',
    'SP64/CvGameCore_Expansion2_x64.pdb': WORKBENCH / 'arm64' / 'core' / 'CvGameCore_Expansion2.pdb',
    'SP64/CvGameDatabase_x64.dll': SERVER / 'CvGameDatabase_x64.dll',
    'SP64/CvLocalization_x64.dll': SERVER / 'CvLocalization_x64.dll',
    'SP64/lua51_x64.dll': SERVER / 'lua51_x64.dll',
    'SP64/release-options.txt': SRC / 'sp64' / 'options' / 'release-options.txt',
    'SP64/server.exe': SERVER / 'server.exe',
    'SP64/server.pdb': SERVER / 'server.pdb',
}
UNLISTED = {'SP64/CvGameCore_Expansion2_x64.pdb', 'SP64/server.pdb'}  # in the folder, not in the .modinfo
LISTED = (FALLBACK, 'shell_composite.dll', 'shell_composite.ini', 'shell_composite.sha256', 'sp64helper.exe', 'sp64proxy.ini',
          *('SP64/' + n for n in ('CvGameCore_Expansion2_x64.dll', 'CvGameDatabase_x64.dll', 'CvLocalization_x64.dll', 'lua51_x64.dll',
                                  'purity.tsv', 'release-options.txt', 'server.exe')))  # added to the project, in the order of release.ps1
RELEASE_INI = f'mode=off\r\nfallback_dll={FALLBACK}\r\nx64_dir=SP64\r\nloc_db=none\r\ndll_log_level=low\r\n'  # as release.ps1 writes it
OPTION = re.compile(rb'(Name="([^"]+)"\s+Value=")([^"]*)(")')


def fail(text):
    sys.exit(f'package: FAILED: {text}')


def git(*args):
    return subprocess.run(['git', '-C', str(SRC), *args], capture_output=True, check=True).stdout


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build(jobs):
    """All programs. Returns the seconds of each step."""
    times = {}

    def step(name, script, *args):
        start, log = time.perf_counter(), WORKBENCH / f'{name}.log'
        with log.open('wb') as out:
            r = subprocess.run([sys.executable, TOOLS / script, *map(str, args), '--jobs', str(jobs)], stdout=out, stderr=subprocess.STDOUT)
        times[name] = round(time.perf_counter() - start, 1)
        if r.returncode:
            print('\n'.join(log.read_text(errors='replace').splitlines()[-25:]))
            raise RuntimeError(f'{name}, see {log}')
        print(f'package: {name}: {times[name]} s', flush=True)
    try:
        with ThreadPoolExecutor() as pool:  # most of the ARM64 step is one link on one processor, so the others go beside it
            for r in [pool.submit(step, 'fallback core', 'build_x86.py', 'core'), pool.submit(step, 'composite', 'build_x86.py', 'composite'),
                      pool.submit(step, 'ARM64 core and server', 'build_linux.py', '--msvc', '--config', 'release', '--out', WORKBENCH / 'arm64')]:
                r.result()
        step('proxy and helper', 'build_x86.py', 'proxy')  # it needs the code that the build of the server generates
    except RuntimeError as e:
        fail(e)
    return times


def options(data):
    return {m[2].decode(): m[3].decode() for m in OPTION.finditer(data)}


def carry(old, project, dll):
    """The settings of a package that is in use: what its owner has changed against the source of that package. Returns what was taken."""
    if not (old / 'DLL' / 'SP64' / 'purity.tsv').is_file():
        fail(f'{old} is no package of this mod')
    found = re.search(r'^derived_from\t\S+\t([0-9a-f]{40})$', (old / 'DLL' / 'SP64' / 'purity.tsv').read_text(), re.M)
    commit = found and found[1]
    if not commit or subprocess.run(['git', '-C', str(SRC), 'cat-file', '-e', commit], capture_output=True).returncode:
        fail(f'the source of {old} ({commit}) is not in {SRC}: without it nobody can tell a setting of the owner from an old default')
    taken, plain = [], lambda data: data.replace(b'\r\n', b'\n')
    before = lambda path: git('show', f'{commit}:{path.relative_to(SRC).as_posix()}')
    shutil.copyfile(old / 'DLL' / 'sp64proxy.ini', dll / 'sp64proxy.ini')
    taken.append('DLL/sp64proxy.ini: the whole file')
    for name in ('shell_composite.ini', 'SP64/release-options.txt'):
        mine, was, now = (old / 'DLL' / name).read_bytes(), before(FILES[name]), FILES[name].read_bytes()
        if plain(mine) == plain(was) and plain(was) != plain(now):
            continue  # the owner had the default, and the default is another one now
        (dll / name).write_bytes(mine)
        if plain(mine) != plain(now):
            taken.append(f'DLL/{name}: the whole file' + ('. ATTENTION: the source has changed it too, compare them' if plain(was) != plain(now) else ''))
    name = 'CustomModOptions.xml'
    mine, was, now = options((old / name).read_bytes()), options(before(SRC / MOD / name)), (project / name).read_bytes()
    for option, value in mine.items():
        if value == was.get(option) or option not in options(now):
            continue
        now = OPTION.sub(lambda m: m[1] + value.encode() + m[4] if m[2].decode() == option else m[0], now)
        taken.append(f'{name}: {option} = {value}')
    (project / name).write_bytes(now)
    return taken


def project_file(text):
    """The project with the entries of the programs. release.ps1 inserts the same."""
    text = text.replace('\r\n', '\n')
    entry = re.search(r'    <Content Include="DLL/CvGameCore_Expansion2\.dll">.*?</Content>\n', text, re.S)
    if not entry:
        fail('the project does not list DLL/CvGameCore_Expansion2.dll')
    more = [entry[0].replace('DLL/CvGameCore_Expansion2.dll', f'DLL/{n}') for n in LISTED if f'"DLL/{n}"' not in text]
    return text.replace(entry[0], entry[0] + ''.join(more))


def check(mod):
    """Is this a package that the game can load? Reads only."""
    dll = mod / 'DLL'
    root = ElementTree.parse(mod / f'{mod.name}.modinfo').getroot()
    listed = {f.text: f.get('md5') for f in root.findall('Files/File')}
    present = {p.relative_to(mod).as_posix() for p in mod.rglob('*') if p.is_file()} - {f'{mod.name}.modinfo'}
    if present - listed.keys() != {f'DLL/{n}' for n in UNLISTED} or listed.keys() - present:
        fail(f'files and .modinfo differ: {sorted(present ^ listed.keys())}')
    wrong = [n for n, md5 in listed.items() if hashlib.md5((mod / n).read_bytes()).hexdigest().upper() != md5]
    if wrong:
        fail(f'wrong checksums in the .modinfo: {wrong}')
    for p in dll.rglob('*'):
        if p.suffix in ('.dll', '.exe') and PE(p).machine != (0xaa64 if p.parent.name == 'SP64' else 0x14c):
            fail(f'{p.name} is for another processor')
    for name in ('CvGameCore_Expansion2.dll', FALLBACK):  # both live in the process of the game with its C++ library
        modules = [m.upper() for m in PE(dll / name).imports()]
        if 'MSVCR90.DLL' not in modules or any(m.startswith(('VCRUNTIME', 'UCRTBASE', 'API-MS-WIN-CRT', 'MSVCP1')) for m in modules):
            fail(f'{name} uses another C++ library than the game: {modules}')
    for name in ('CvGameCore_Expansion2.dll', FALLBACK, 'SP64/CvGameCore_Expansion2_x64.dll'):
        if not any(e.endswith(' DllGetGameContext') for e in PE(dll / name).exports()):
            fail(f'{name} does not export DllGetGameContext')
    purity = (dll / 'SP64' / 'purity.tsv').read_text()
    if f'dll_sha256\t{sha256(dll / "SP64" / "CvGameCore_Expansion2_x64.dll")}\n' not in purity:
        fail('purity.tsv belongs to another core')
    if subprocess.run([sys.executable, '-B', SRC / 'sp64' / 'proxy' / 'tools' / 'shell_manifest.py', 'check', dll]).returncode:
        fail('shell_composite.sha256')
    return len(listed)


def assemble(builder, settings):
    """The mod from the results of build(). Returns its folder and the settings that were taken over."""
    project, dll = WORKBENCH / 'project' / MOD, WORKBENCH / 'project' / MOD / 'DLL'
    shutil.rmtree(project.parent, ignore_errors=True)
    for name in git('ls-files', '-z', '--', MOD).decode().split('\0'):  # nothing that only lies around in the checkout
        if name and (SRC / name).is_file():
            target = project.parent / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(SRC / name, target)
    (dll / 'SP64').mkdir(parents=True, exist_ok=True)
    for name, source in FILES.items():
        if not source.is_file():
            fail(f'{source} is missing')
        shutil.copyfile(source, dll / name)
    (dll / 'sp64proxy.ini').write_bytes(RELEASE_INI.encode())
    taken = carry(settings.resolve(), project, dll) if settings else []
    tools, core = SRC / 'sp64' / 'proxy' / 'tools', dll / 'SP64' / 'CvGameCore_Expansion2_x64.dll'
    subprocess.run([sys.executable, '-I', tools / 'derive_purity.py', '--src', SRC, '--dll', core, '--out', WORKBENCH / 'purity',
                    '--commit', git('rev-parse', 'HEAD').decode().strip()], check=True)
    shutil.copyfile(WORKBENCH / 'purity' / 'purity.tsv', dll / 'SP64' / 'purity.tsv')
    subprocess.run([sys.executable, '-B', tools / 'shell_manifest.py', 'write', '--proxy', dll / 'CvGameCore_Expansion2.dll',
                    '--composite', dll / 'shell_composite.dll', '--out', dll / 'shell_composite.sha256'], check=True)
    file = project / f'{MOD}.civ5proj'
    file.write_text(project_file(file.read_text(encoding='utf-8-sig')), encoding='utf-8')
    mods = WORKBENCH / 'MODS'
    shutil.rmtree(mods, ignore_errors=True)
    subprocess.run([sys.executable, '-B', '-X', 'utf8', '-m', 'civ5_mod_builder', '--from', file, '--to', mods], cwd=builder, check=True,
                   stdout=subprocess.DEVNULL)
    mod, = mods.iterdir()
    info = mod / f'{mod.name}.modinfo'
    info.write_bytes(info.read_bytes().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n'))  # as the builder writes it on Windows
    for name in UNLISTED:
        shutil.copyfile(dll / name, mod / 'DLL' / name)
    return mod, taken


def find_builder(given):
    """The project civ5_mod_builder (Python). Its place is the folder that also holds the checkouts."""
    folders = [given] if given else [p / 'vscode-civ5-mod-builder' for p in (*SRC.parents, *OWN.parents)]
    for f in folders:
        if (f / 'civ5_mod_builder' / '__main__.py').is_file():
            return f.resolve()
    fail('civ5_mod_builder not found: git clone https://github.com/qiuhuiming/vscode-civ5-mod-builder next to the checkout, or --builder DIR')


def main(a):
    import build_linux
    import msvc
    if not build_linux.ARM64:
        fail('it makes a package for Windows on ARM and needs ARM64 Linux')
    builder = find_builder(a.builder)
    start = time.perf_counter()
    if not msvc.ready():
        if not a.accept_license:
            fail('a package needs more programs from Microsoft: the compiler, the shader compiler and libraries, under the licenses of the Build Tools '
                 '(https://go.microsoft.com/fwlink/?LinkId=2179911) and of the Windows SDK. Read them and add --accept-license')
        print('package: downloading the compiler and libraries of Microsoft, once', flush=True)
        msvc.fetch()
    WORKBENCH.mkdir(parents=True, exist_ok=True)
    commit, dirty = git('rev-parse', 'HEAD').decode().strip(), bool(git('status', '--porcelain', '--untracked-files=no').strip())
    print(f'package: {SRC} {commit}{", with uncommitted changes" if dirty else ""}', flush=True)
    times = build(a.jobs)
    mod, taken = assemble(builder, a.settings)
    count = check(mod)
    if git('rev-parse', 'HEAD').decode().strip() != commit:
        fail('the checkout has moved to another commit during the build')
    for line in taken:
        print(f'package: setting taken over: {line}')
    times['total'] = round(time.perf_counter() - start, 1)
    (WORKBENCH / 'package.json').write_text(json.dumps({
        'commit': commit, 'uncommitted changes': dirty, 'seconds': times, 'settings taken over': taken,
        'sha256': {p.relative_to(mod).as_posix(): sha256(p) for p in sorted(mod.rglob('*')) if p.is_file()}}, ensure_ascii=False, indent=1) + '\n')
    print(f'package: {count} files listed and checked, {times["total"]} s\n{mod}')
    return 0
