"""Unit test of proxy/src/proxy_save_body.h (a loaded save's bytes are given back): built with the proxy's toolchain
(clang-cl -m32, the vendored VC9 headers) and run.

    python proxy/tests/save_body/test_save_body.py --scratch DIR
"""
import argparse
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[1] / 'src'
sys.path.insert(0, str(HERE.parents[1] / 'gen'))
import toolchain as tc  # noqa: E402


def build(out):
    out.mkdir(parents=True, exist_ok=True)
    exe = out / 'save_body_test.exe'
    cp = tc.run_in_env('x86', [tc.CLANG, '-m32', '/clang:-fms-compatibility-version=15.00', '/D_USE_DECLSPECS_FOR_SAL=1', '/MT',
                               '/O2', '/EHsc', '-Wno-everything', '-fuse-ld=lld', '/I' + str(SRC), str(HERE / 'save_body_test.cpp'),
                               '/Fe' + str(exe)], cwd=str(out))
    if cp.returncode:
        raise SystemExit('build failed:\n' + cp.stdout + cp.stderr)
    return exe


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--scratch', required=True, type=Path)
    a = ap.parse_args()
    return subprocess.run([str(build(a.scratch.resolve()))], timeout=120).returncode


if __name__ == '__main__':
    sys.exit(main())
