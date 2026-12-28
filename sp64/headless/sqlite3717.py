"""SQLite 3.7.17, the version inside the game, for Python on any system.

`INSERT ... SELECT` without ORDER BY stores rows in the order that the query planner picks, and the game reads some
tables in that order. Python's own SQLite is newer and gives another order for ten tables, so it cannot be used here.
The source is the archive that the repository already carries. A C compiler (cc, clang or gcc) builds it once.
"""
import ctypes as C
import hashlib
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import zipfile

from paths import OWN, WORK

ARCHIVE = OWN / 'deps' / 'sqlite-amalgamation-3071700.zip'
CACHE = WORK / 'tools'
SOURCE = 'sqlite-amalgamation-3071700/sqlite3.c'
SOURCE_ID = b'2013-05-20 00:56:22 118a3b35693b134d56ebd780123b7fd6f1497668'
# The options of the library in the game, see sp64/tools/x64-dll/cvgamedatabase/build_db.py.
DEFINES = ('SQLITE_THREADSAFE=1', 'SQLITE_TEMP_STORE=2', 'SQLITE_OMIT_TCL_VARIABLE', 'SQLITE_OMIT_PROGRESS_CALLBACK',
           'SQLITE_OMIT_DEPRECATED', 'SQLITE_OMIT_AUTOINIT', 'SQLITE_OMIT_AUTHORIZATION')
ROW, DONE = 100, 101
INTEGER, FLOAT, TEXT, BLOB, NULL = 1, 2, 3, 4, 5
TRANSIENT = C.c_void_p(-1)


class Error(Exception):
    """An error message of SQLite."""


def build():
    """Path of the shared library, compiled on the first call."""
    if not ARCHIVE.is_file():
        raise Error(f'{ARCHIVE} is missing')
    key = hashlib.sha256(ARCHIVE.read_bytes() + repr((DEFINES, sys.platform, platform.machine())).encode()).hexdigest()[:12]
    library = CACHE / f'sqlite-3.7.17-{key}{".dll" if os.name == "nt" else ".so"}'
    if library.is_file():
        return library
    compiler = next(filter(None, map(shutil.which, filter(None, (os.environ.get('CC'), 'cc', 'clang', 'gcc')))), None)
    if compiler is None:
        raise Error('no C compiler found. SQLite 3.7.17 is compiled once from deps/: install clang or gcc, or set CC')
    CACHE.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=CACHE) as tmp:
        source, made = Path(tmp) / 'sqlite3.c', Path(tmp) / library.name
        with zipfile.ZipFile(ARCHIVE) as z:
            source.write_bytes(z.read(SOURCE))
        defines = ['-D' + d for d in DEFINES]
        if os.name == 'nt':
            defines.append('-DSQLITE_API=__declspec(dllexport)')
        else:
            defines += ['-fPIC', '-lpthread', '-ldl']
        r = subprocess.run([compiler, '-O2', '-w', '-shared', str(source), '-o', str(made), *defines],
                           capture_output=True, text=True)
        if r.returncode:
            raise Error(f'{compiler} could not build SQLite 3.7.17:\n{r.stderr[-3000:]}')
        os.replace(made, library)
    return library


_library = None


def library():
    global _library
    if _library is None:
        lib = C.CDLL(str(build()))
        pointer, text, number = C.c_void_p, C.c_char_p, C.c_int
        for name, result, arguments in (
                ('initialize', number, []), ('sourceid', text, []), ('open', number, [text, C.POINTER(pointer)]),
                ('close', number, [pointer]), ('errmsg', text, [pointer]), ('complete', number, [text]),
                ('prepare_v2', number, [pointer, text, number, C.POINTER(pointer), C.POINTER(text)]),
                ('step', number, [pointer]), ('finalize', number, [pointer]), ('column_count', number, [pointer]),
                ('column_type', number, [pointer, number]), ('column_int64', C.c_int64, [pointer, number]),
                ('column_double', C.c_double, [pointer, number]), ('column_blob', pointer, [pointer, number]),
                ('column_bytes', number, [pointer, number]), ('bind_null', number, [pointer, number]),
                ('bind_int64', number, [pointer, number, C.c_int64]), ('bind_double', number, [pointer, number, C.c_double]),
                ('bind_text', number, [pointer, number, text, number, pointer]),
                ('bind_parameter_count', number, [pointer])):
            f = getattr(lib, 'sqlite3_' + name)
            f.restype, f.argtypes = result, arguments
        if lib.sqlite3_sourceid() != SOURCE_ID:
            raise Error(f'this is not SQLite 3.7.17: {lib.sqlite3_sourceid()}')
        lib.sqlite3_initialize()
        _library = lib
    return _library


def complete(sql):
    return bool(library().sqlite3_complete(sql.encode()))


class Connection:
    def __init__(self, path):
        self.lib, self.handle = library(), C.c_void_p()
        if self.lib.sqlite3_open(str(path).encode(), C.byref(self.handle)):
            raise Error(f'{path}: {self.message()}')

    def message(self):
        return self.lib.sqlite3_errmsg(self.handle).decode('utf-8', 'replace')

    def close(self):
        if self.handle and self.lib.sqlite3_close(self.handle):
            raise Error(self.message())
        self.handle = None

    def execute(self, sql, values=()):
        """Run one statement and return its rows."""
        lib, statement = self.lib, C.c_void_p()
        if lib.sqlite3_prepare_v2(self.handle, sql.encode(), -1, C.byref(statement), None):
            raise Error(self.message())
        if not statement:
            return []
        try:
            if lib.sqlite3_bind_parameter_count(statement) != len(values):
                raise Error(f'{lib.sqlite3_bind_parameter_count(statement)} parameters, but {len(values)} values')
            for i, v in enumerate(values, 1):
                if v is None:
                    lib.sqlite3_bind_null(statement, i)
                elif isinstance(v, int):
                    lib.sqlite3_bind_int64(statement, i, v)
                elif isinstance(v, float):
                    lib.sqlite3_bind_double(statement, i, v)
                else:
                    data = v.encode()
                    lib.sqlite3_bind_text(statement, i, data, len(data), TRANSIENT)
            rows = []
            while (code := lib.sqlite3_step(statement)) == ROW:
                rows.append(tuple(self._column(statement, i) for i in range(lib.sqlite3_column_count(statement))))
            if code != DONE:
                raise Error(self.message())
            return rows
        finally:
            lib.sqlite3_finalize(statement)

    def _column(self, statement, i):
        kind = self.lib.sqlite3_column_type(statement, i)
        if kind == NULL:
            return None
        if kind == INTEGER:
            return self.lib.sqlite3_column_int64(statement, i)
        if kind == FLOAT:
            return self.lib.sqlite3_column_double(statement, i)
        data = C.string_at(self.lib.sqlite3_column_blob(statement, i) or b'', self.lib.sqlite3_column_bytes(statement, i))
        return data if kind == BLOB else data.decode('utf-8', 'replace')
