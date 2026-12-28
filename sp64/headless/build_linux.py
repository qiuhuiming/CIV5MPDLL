#!/usr/bin/env python3
"""Build server.exe and the x64 game core on Linux with clang-cl, lld-link and the Windows headers from xwin.

    python3 build_linux.py [--what core|server|all] [--config fast|release] [--jobs N]

Usually called by headless.py. It builds the checkout SP64_SRC, or its own.

The build itself is tools/x64-dll/build.py and server/build_server.py, unchanged, so flags and source lists stay in one
place. This file only supplies what Windows gives them: the programs under their Windows names, the environment that
vcvars64.bat would set, and file names with slashes. Everything goes below --out, which must be outside the
checkout.
"""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import time

from paths import SRC, WORK

REPO, SP64 = SRC, SRC / 'sp64'
PROGRAMS = ('clang-cl', 'lld-link', 'llvm-lib', 'llvm-mt', 'llvm-rc', 'llvm-profdata')


def fail(text):
    sys.exit(f'build_linux: FAILED: {text}')


def llvm_bin():
    for folder in (os.environ.get('SP64_LLVM'), '/usr/lib/llvm-19/bin'):
        if folder and (Path(folder) / 'clang-cl').exists():
            return Path(folder)
    found = shutil.which('clang-cl')
    if found:
        return Path(found).resolve().parent
    fail('clang-cl not found. Install clang-19, clang-tools-19, lld-19 and llvm-19, or set SP64_LLVM to the bin folder of LLVM 19')


def case_overlay(roots, target):
    """A clang file overlay that finds the files below `roots` without regard to upper and lower case."""
    def entry(folder):
        out = []
        for p in sorted(folder.iterdir()):
            if p.is_dir():
                out.append({'type': 'directory', 'name': p.name, 'contents': entry(p)})
            elif p.suffix.lower() in ('.h', '.hpp', '.inl', '.inc', '.c', '.cpp', ''):
                out.append({'type': 'file', 'name': p.name, 'external-contents': str(p)})
        return out
    target.write_text(json.dumps({'version': 0, 'case-sensitive': 'false', 'overlay-relative': 'false', 'roots': [
        {'type': 'directory', 'name': str(r), 'contents': entry(r)} for r in roots if r.is_dir()]}))


def programs(out, sdk):
    """clang-cl.exe, lld-link.exe, ... as small scripts, since the build asks for these names."""
    real, folder, overlay = llvm_bin(), out / 'tools', out / 'tools' / 'case.yaml'
    folder.mkdir(parents=True, exist_ok=True)
    case_overlay([REPO / d for d in ('CvWorldBuilderMap', 'CvGameCoreDLLUtil', 'CvLocalization', 'CvGameDatabase',
                                     'FirePlace', 'ThirdPartyLibs', 'CvGameCoreDLL_Expansion2')]
                 + [SP64 / 'interfaces', sdk / 'sdk' / 'include' / 'um', sdk / 'sdk' / 'include' / 'shared'], overlay)
    for name in PROGRAMS:
        if not (real / name).exists():
            continue
        extra = f'-Xclang -ivfsoverlay -Xclang {overlay} ' if name == 'clang-cl' else ''
        script = folder / (name + '.exe')
        script.write_text(f'#!/bin/sh\nexec {real / name} {extra}"$@"\n')
        script.chmod(0o755)
    return folder


def windows_env(sdk, tools):
    """What vcvars64.bat sets. clang-cl and lld-link read INCLUDE and LIB on every system."""
    include = [sdk / 'crt' / 'include'] + [sdk / 'sdk' / 'include' / d for d in ('ucrt', 'um', 'shared', 'winrt')]
    lib = [sdk / 'crt' / 'lib' / 'x86_64'] + [sdk / 'sdk' / 'lib' / d / 'x86_64' for d in ('um', 'ucrt')]
    for p in include[:4] + lib:
        if not p.is_dir():
            fail(f'{p} not found: --sdk must be the output folder of "xwin splat"')
    env = dict(os.environ, INCLUDE=';'.join(map(str, include)), LIB=';'.join(map(str, lib)), VP_LLVM_BIN=str(tools))
    env['PATH'] = f'{tools}:{env["PATH"]}'
    return env


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    sys.modules[name] = m
    spec.loader.exec_module(m)
    return m


def adapt(b, env):
    """Give the loaded build.py the names and the environment of this machine."""
    slashes = lambda s: s.replace('\\', '/')
    b.INCLUDE_DIRS[:] = map(slashes, b.INCLUDE_DIRS)
    b.DEF_FILE, b.PCH_CPP = slashes(b.DEF_FILE), slashes(b.PCH_CPP)
    sources, compile_one = b.read_cpp_list, b.compile_one
    b.read_cpp_list = lambda src: [slashes(c) for c in sources(src)]
    b.load_vcvars_env = lambda log, cache: dict(env)
    b.process_peaks = lambda process: {}

    def compile_(env_, base, src, out, cpp, pch_mode):
        if not cpp.endswith('/CvGame.cpp'):
            return compile_one(env_, base, src, out, cpp, pch_mode)
        # On Windows MSVC compiles this file, because clang-cl /O2 leaves a trap in its constructor. Without
        # optimization there is no trap.
        obj = b.obj_path(out, cpp)
        obj.parent.mkdir(parents=True, exist_ok=True)
        plain = [x for x in base if x not in ('/Ox', '/Ob2', '/O2', '-flto')] + ['/Od']
        command = [str(b.CLANG_CL), *plain, *b.objname_args(obj, out), cpp, f'/Fo{obj}', '/Y-']  # the precompiled header has other options
        start = time.perf_counter()
        r = subprocess.run(command, capture_output=True, text=True, errors='replace', env=env_, cwd=str(src))
        return cpp, r.returncode, r.stdout + r.stderr, time.perf_counter() - start, command
    b.compile_one = compile_


def unpack_deps(out):
    """The prebuilt x64 libraries that the repository carries."""
    archive, folder = REPO / 'deps' / 'vp64build-rel.tar.gz', out / 'vp64build-rel'
    if not (folder / 'build_all.json').is_file():
        if not archive.is_file():
            fail(f'{archive} is missing')
        with tarfile.open(archive) as t:
            t.extractall(out, filter='data')
    return folder


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--sdk', type=Path, default=WORK / 'winsdk', help='output folder of "xwin splat"')
    ap.add_argument('--out', type=Path, default=WORK / 'build')
    ap.add_argument('--what', choices=['core', 'server', 'all'], default='all')
    ap.add_argument('--config', choices=['fast', 'release'], default='fast')
    ap.add_argument('--jobs', type=int, default=os.cpu_count())
    a = ap.parse_args()
    out = a.out.resolve()
    if out == REPO or REPO in out.parents:
        fail('--out must be outside the checkout')
    out.mkdir(parents=True, exist_ok=True)
    tools = programs(out, a.sdk.resolve())
    env = windows_env(a.sdk.resolve(), tools)
    os.environ.update({k: env[k] for k in ('INCLUDE', 'LIB', 'PATH', 'VP_LLVM_BIN')}, SP64_LLVM_BIN=str(tools),
                      C5_EXE_TABLES=str(REPO / 'exe-tables'))
    deps = unpack_deps(out)
    if a.what != 'core':
        s = module('build_server', SP64 / 'server' / 'build_server.py')
        adapt(s.x64build, env)
        s.gen_ifaces.IFACES[:] = [(e, host, iface, [(h.replace('\\', '/'), c) for h, c in chain])
                                  for e, host, iface, chain in s.gen_ifaces.IFACES]

        def render(folder, say):
            """The renderer is linked into server.exe. A headless run never starts it."""
            build = folder / 'render'
            generated = build / 'gen-exebuild'
            shutil.copytree(folder / 'gen-exebuild', generated, dirs_exist_ok=True)
            for command in (
                    ['cmake', '-G', 'Ninja', '-S', SP64 / 'render', '-B', build, '-DCMAKE_BUILD_TYPE=Release',
                     f'-DCMAKE_TOOLCHAIN_FILE={SP64 / "render" / "cmake" / "clang-cl-x64.cmake"}',
                     f'-DC5R_EXEBUILD_GEN={generated}'],
                    ['cmake', '--build', build, '--target', 'c5render', '--parallel', str(a.jobs)]):
                r = subprocess.run(list(map(str, command)), capture_output=True, text=True, env=env)
                say(r.stdout + r.stderr, echo=r.returncode != 0)
                if r.returncode:
                    s.fail('the renderer library, see above')
            return build / 'c5render.lib'
        s.build_c5render = render
        sys.argv = ['build_server.py', '--src', str(SP64 / 'interfaces'), '--out', str(out / 'server'), '--deps', str(deps),
                    '--config', 'release', '--unlocked', '--offline', '--no-proxy', '--jobs', str(a.jobs),
                    '--zlib-tarball', str(REPO / 'deps' / 'zlib-1.2.3.tar.gz')]
        s.main()
    if a.what != 'server':
        b = module('x64build', SP64 / 'tools' / 'x64-dll' / 'build.py')
        adapt(b, env)
        sys.argv = ['build.py', '--src', str(REPO), '--unlocked', '--config', a.config, '--out', str(out / 'core'),
                    '--stubs', str(deps / 'stubs'), '--jobs', str(a.jobs)]
        b.main()


if __name__ == '__main__':
    main()
