#!/usr/bin/env python3
"""Build and run the C++ rule tests in this folder (every *.cpp that includes an SP*.h rule header).

They need no game and no Windows, only a C++ compiler: clang++ or g++ from PATH, or the one in CXX.

    python3 run_rules.py [name ...]     all tests, or those named (war_exit or war_exit.cpp)

Exit code 0 = all passed.
"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent


def main():
    compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
    if not compiler:
        sys.exit("run_rules: no C++ compiler found (set CXX)")
    tests = sorted(HERE.glob("*.cpp"))
    if len(sys.argv) > 1:
        wanted = [name if name.endswith(".cpp") else name + ".cpp" for name in sys.argv[1:]]
        missing = set(wanted) - {test.name for test in tests}
        if missing:
            sys.exit("run_rules: no such test: " + ", ".join(sorted(missing)))
        tests = [test for test in tests if test.name in wanted]
    failed = []
    with tempfile.TemporaryDirectory(prefix="sp-rules-") as folder:
        for test in tests:
            program = pathlib.Path(folder) / (test.stem + ".exe")
            # The tests are asserts, so NDEBUG must stay undefined whatever the caller's flags are
            build = [compiler, "-std=c++17", "-O1", "-g", "-Wall", "-UNDEBUG", str(test), "-o", str(program)]
            result = subprocess.run(build, capture_output=True, text=True)
            step = "build"
            if result.returncode == 0:
                step = "run"
                try:
                    result = subprocess.run([str(program)], capture_output=True, text=True, timeout=60)
                except subprocess.TimeoutExpired:
                    result = subprocess.CompletedProcess([], 1, "", "no end after 60 s")
            if result.returncode:
                failed.append(test.name)
            print(("ok      " if not result.returncode else "FAILED  ") + test.name + ("" if not result.returncode else " (" + step + ")"))
            if result.stdout or result.stderr:
                print(result.stdout + result.stderr)
    print("%d of %d rule tests passed" % (len(tests) - len(failed), len(tests)))
    return 1 if failed or not tests else 0


if __name__ == "__main__":
    sys.exit(main())
