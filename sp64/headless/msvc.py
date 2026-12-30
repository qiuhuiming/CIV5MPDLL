#!/usr/bin/env python3
"""Microsoft's compiler, linker, shader compiler and manifest tool on ARM64 Linux: their own ARM64 programs, under Wine.

The Windows build uses them for parts that clang-cl cannot make or would make differently. fetch() downloads exactly
the build that the Windows VM has (cl.exe 19.44.35230) from Microsoft into the work folder, never into a repository or
an image. programs() writes small scripts with the Windows names, so that the build scripts can call them:

    python3 msvc.py run PROGRAM ARGS...     what such a script does: run a program with Linux paths in ARGS
"""
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import urllib.parse
import urllib.request
import zipfile

from paths import SRC, WORK

HOME = WORK / 'msvc'  # x86/ and arm64/ by target, sdk/
SDK86 = WORK / 'winsdk-x86'  # xwin, for the 32-bit programs with the current C++ library
SERVER = 'https://download.visualstudio.microsoft.com/download/pr/'
TOOLS = SERVER + '68398668-2749-47a9-a7be-0f777acfa4bf/{}/Microsoft.VC.14.44.17.14.Tools.HostARM64.Target{}.vsix'
COMPILERS = (('ARM64.base', '27fa4f89f7256e935c9888083bcad8683bfa9e221a09ae025c63e0f967df886f'),
             ('ARM64.Res.base.enu', '7d146e112ad4fa91aa4896b289d0d5c464446f904070dc82950562f7cae46a68'),
             ('X86.base', '36e80eba4e568b6220e4833beaaadbb6e57781f7694218cde850ecbf9477d25d'),
             ('X86.Res.base.enu', '3267eb757781ee83291b74dcaa39f229c64be7f0fc45623440a3441e9de35517'))
INSTALLERS = SERVER + '8d9439fc-b60d-44e9-88b6-bae33b111f88/Win11Sdk/Sept2026Servicing26100/WindowsSDK261009457/Installers/'
# the ARM64 half of "Windows SDK for Windows Store Apps Tools" 10.0.26100: the files have the names of the installer's table
TOOLS_CAB = ('b82881a61b7477bd4eb5de2cd5037fe2.cab', '64693fc4c21a0533ed03b24d05bebdb0889896c93fde75f578e8d358307e9cb2')
TOOLS_FILES = {'fil5fe3c984690b4b6183a5a4a777f4d96b': 'fxc.exe', 'fil535caf0510df46eac7eb644d32c36698': 'd3dcompiler_47.dll',
               'filce3c965d16fed007d71eaa391281a575': 'mt.exe', 'fil2efc2f4dfa8186653017e14a50cf8e01': 'midlrtmd.dll'}  # mt.exe needs it
# the C library of the same SDK. xwin takes another, older one, and shell_composite.dll contains it
UCRT_MSI = 'Universal CRT Headers Libraries and Sources-x86_en-us.msi'
UCRT_FILES = {UCRT_MSI: '34d30c0dd185017dda4f1442bd0a67233feccabe733d9270f0a00e70fc4a497b',
              '16ab2ea2187acffa6435e334796c8c89.cab': '9b49efdb7fe24454098c42ed8547fd64a0aa6962619e804aee4569056603317b',
              '6ee7bbee8435130a869cf971694fd9e2.cab': '1b75f12d004a8c92616da346228a695bfc9b60fa9dde41b70b34827dbdf8f133',
              '78fa3c824c2c48bd4a49ab5969adaaf7.cab': 'd4f4d76ef6f4c3cbe146c623ff9f0a7ee5ba42fab85b11a9736b84c5b1520d06',
              '7afc7b670accd8e3cc94cfffd516f5cb.cab': '73e568693e2f78aebc2aed1cf07eb2f7a241ea25ad7785d2014793cefa1cfd74',
              '96076045170fe5db6d5dcf14b6f6688e.cab': 'a1f598e2d2f3a88dfa26670c3b401eff22c07e1463ad7f4243e33dd47e149940',
              'a1e2a83aa8a71c48c742eeaff6e71928.cab': '16b0e2c193ca1f6ec10659081b492af23188c5389a167f5dd516e8d5190ef7b1',
              'b2f03f34ff83ec013b9e45c7cd8e8a73.cab': '9055eb364ff4d90354454c5a1e2f174aebb37a8710d79bbee90921071be38588',
              'beb5360d2daaa3167dea7ad16c28f996.cab': '1cc6dbdbd3635ca74e4397303bb8a4a43f26489626c8e4ff158b5a8f8faa9c05',
              'd95da93904819b1f7e68adb98b49a9c7.cab': 'ac61c185604455e0b9ca383ffb934166ae7d31d995f8612ad5f19b9309db2ba7',
              'eca0aa33de85194cd50ed6e0aae0156f.cab': '3486309241c13db31e35815c7ee4c594cefe677d3b0dad74f27ad8754339db38',
              'f9ff50431335056fb4fbac05b8268204.cab': '010e8f95a24715732467bb1d4f1c5450fa1b6d38b9a69dc6059655078fdc5d00'}
UCRT = HOME / 'ucrt'  # include/, lib/arm64/, lib/x86/
READY = HOME / 'cl-14.44.35230-sdk-10.0.26100.9457'


def download(url, sha256):
    with urllib.request.urlopen(url) as r:
        content = r.read()
    if hashlib.sha256(content).hexdigest() != sha256:
        raise RuntimeError(f'{url} has another checksum')
    return content


def ready():
    return READY.is_file() and (SDK86 / 'complete').is_file()


def fetch():
    """Everything that a package needs and headless games do not. About 190 MB, and the x86 libraries through xwin."""
    if not READY.is_file():
        shutil.rmtree(HOME, ignore_errors=True)
        for name, sha256 in COMPILERS:
            with zipfile.ZipFile(io.BytesIO(download(TOOLS.format(sha256, name), sha256))) as z:
                for n in z.namelist():
                    found = re.search(r'/bin/Hostarm64/(.+[^/])$', n, re.I)
                    if found:
                        target = HOME / found[1]
                        target.parent.mkdir(parents=True, exist_ok=True)
                        target.write_bytes(z.read(n))
        if not shutil.which('cabextract') or not shutil.which('msiextract'):
            for command in (['apt-get', 'update'], ['apt-get', 'install', '-y', '--no-install-recommends', 'cabextract', 'msitools']):
                subprocess.run(command, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        sdk, raw = HOME / 'sdk', HOME / 'raw'
        raw.mkdir()
        for name, sha256 in (TOOLS_CAB, *UCRT_FILES.items()):
            (raw / name).write_bytes(download(INSTALLERS + urllib.parse.quote(name), sha256))
        subprocess.run(['cabextract', '-q', '-d', sdk, *(x for n in TOOLS_FILES for x in ('-F', n)), raw / TOOLS_CAB[0]], check=True,
                       stderr=subprocess.DEVNULL)
        for old, new in TOOLS_FILES.items():
            (sdk / old).rename(sdk / new)
        subprocess.run(['msiextract', '-C', raw, UCRT_MSI], cwd=raw, check=True, stdout=subprocess.DEVNULL)
        (UCRT / 'lib').mkdir(parents=True)
        kit = raw / 'Program Files' / 'Windows Kits' / '10'
        (kit / 'Include' / '10.0.26100.0' / 'ucrt').rename(UCRT / 'include')
        for target in ('arm64', 'x86'):
            (kit / 'Lib' / '10.0.26100.0' / 'ucrt' / target).rename(UCRT / 'lib' / target)
        shutil.rmtree(raw)
        READY.touch()
    if not (SDK86 / 'complete').is_file():
        cache = WORK / 'tools' / 'xwin-cache-x86'
        with (WORK / 'xwin-x86.log').open('wb') as out:
            subprocess.run([WORK / 'tools' / 'xwin', '--accept-license', '--arch', 'x86', '--cache-dir', cache, 'splat', '--output', SDK86],
                           stdout=out, stderr=subprocess.STDOUT, check=True)
        shutil.rmtree(cache, ignore_errors=True)
        (SDK86 / 'complete').write_text('xwin 0.10.0\n')


def windows(text):
    """An argument or a list of folders with Linux paths, as a program under Wine wants it: drive Z is the whole system."""
    path = r'/((?:Users|home|work|tmp|usr)/[^;]*)'
    convert = lambda m: m[1] + 'Z:\\' + m[2].replace('/', '\\')
    if text.startswith(('/Users/', '/home/', '/work/', '/tmp/', '/usr/')):
        return re.sub('(^|;)' + path, convert, text)
    return re.sub('^([/-][A-Za-z]+[:=]?)' + path, convert, text)  # /I/work/x, -outputresource:/work/x;#2


def run(program, arguments):
    import wine
    env = wine.environment()
    env['WINEDLLOVERRIDES'] += ';d3dcompiler_47=n'
    env.pop('SOURCE_DATE_EPOCH', None)
    env.update({k: windows(env[k]) for k in ('INCLUDE', 'LIB') if k in env}, VSLANG='1033', TMP='Z:\\tmp', TEMP='Z:\\tmp')
    if Path(program).name == 'cl.exe':
        # debug information in the object. A .pdb would need the program mspdbsrv, and would go to the read-only checkout
        arguments = [f'/d1trimfile:{windows(str(SRC))}\\', *('/Z7' if a == '/Zi' else a for a in arguments if a != '/FS' and not a.startswith('/Fd'))]
    r = subprocess.run([wine.program(), program, *map(windows, arguments)], env=env, capture_output=True, stdin=subprocess.DEVNULL)
    noise = (b'wine32', b'multiarch', b'apt-get', b'XDG_RUNTIME_DIR')
    for stream, data in ((sys.stdout, r.stdout), (sys.stderr, r.stderr)):
        stream.buffer.write(b''.join(line for line in data.replace(b'\r\n', b'\n').splitlines(True) if not any(n in line for n in noise)))
    return r.returncode


def programs(folder, llvm):
    """The scripts. Returns the environment that tells the build scripts where they are."""
    def script(path, line):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(f'#!/bin/sh\n{line}\n')
        path.chmod(0o755)
        return path
    for target in ('x86', 'arm64'):
        for name in ('cl.exe', 'link.exe', 'lib.exe'):
            script(folder / 'msvc' / 'bin' / 'Hostarm64' / target / name, f'exec python3 {Path(__file__).resolve()} run {HOME / target / name} "$@"')
    for name in ('fxc.exe', 'mt.exe'):
        script(folder / name, f'exec python3 {Path(__file__).resolve()} run {HOME / "sdk" / name} "$@"')
    # llvm-rc takes a source below /Users of a Mac for an option. Its result is the same as that of rc.exe
    script(folder / 'rc.exe', f'for a; do shift; [ -f "$a" ] && a=$(realpath --relative-to=. "$a"); set -- "$@" "$a"; done\nexec {llvm / "llvm-rc"} "$@"')
    return {'VCToolsInstallDir': str(folder / 'msvc'), 'SP64_RC': str(folder / 'rc.exe'), 'SP64_MT': str(folder / 'mt.exe')}


if __name__ == '__main__':
    if sys.argv[1:2] != ['run']:
        sys.exit(__doc__)
    sys.exit(run(sys.argv[2], sys.argv[3:]))
