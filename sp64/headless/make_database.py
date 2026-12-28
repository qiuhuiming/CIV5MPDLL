#!/usr/bin/env python3
"""Build the gameplay database of a set of mods: the snapshot of the plain game plus the SQL and XML of each mod.

    python3 make_database.py --data DIR --out FILE.db [--mod DIR ...] [--sql FILE ...]

The mod of this checkout, (1) CIV5MPDLL, always comes first. --mod adds others in the order the game would activate them
(first Super Power, then Barbarian King). A mod is a project folder with a .civ5proj or a packed mod with a .modinfo. Its
OnModActivated / UpdateDatabase actions run in the listed order. --sql runs extra files at the end, for example the
settings of a test. Any error stops the build with the file, the line and the statement, and no database is written.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys

from gamedb import DataError, GameDatabase, read_xml
from paths import SRC
import sqlite3717

DLL_MOD = SRC / '(1) CIV5MPDLL'
SNAPSHOT, SNAPSHOT_TEXTS = 'game.db', 'game-texts.db'


def find_file(root, name):
    """The file `name` below `root`, without regard to upper and lower case, as on Windows. None if it is missing."""
    path = Path(root)
    for part in name.replace('\\', '/').split('/'):
        if (path / part).exists():
            path /= part
            continue
        path = next((p for p in (path.iterdir() if path.is_dir() else ()) if p.name.lower() == part.lower()), None)
        if path is None:
            return None
    return path if path.is_file() else None


class Mod:
    def __init__(self, folder):
        self.folder = Path(folder).resolve()
        files = [p for s in ('.modinfo', '.civ5proj') for p in sorted(self.folder.glob('*' + s))
                 if not p.name.endswith('.release.civ5proj')]
        if not files:
            inner = [p.parent.name for p in self.folder.glob('*/*.civ5proj')]
            raise DataError(f'{self.folder}: no .civ5proj or .modinfo here'
                            + (f' (did you mean the folder "{inner[0]}" in it?)' if inner else ''))
        root = read_xml(files[0])
        if files[0].suffix == '.modinfo':
            self.id, self.version = root.get('id').lower(), int(root.get('version'))
            self.name = root.findtext('Properties/Name')
            self.needs = [(m.get('id').lower(), int(m.get('minversion', 0)), m.get('title'))
                          for m in root.findall('Dependencies/Mod')]
            self.actions = [e.text for e in root.findall('Actions/OnModActivated/UpdateDatabase')]
        else:
            self.id, self.version = root.findtext('.//Guid').lower(), int(root.findtext('.//ModVersion'))
            self.name = root.findtext('.//PropertyGroup/Name')
            self.needs = [(a.findtext('Id').lower(), int(a.findtext('MinVersion') or 0), a.findtext('Name'))
                          for a in root.findall('.//ModDependencies/Association') if a.findtext('Type') == 'Mod']
            self.actions = [a.findtext('FileName') for a in root.findall('.//ModActions/Action')
                            if a.findtext('Set') == 'OnModActivated' and a.findtext('Type') == 'UpdateDatabase']


def check_order(mods):
    seen = {}
    for m in mods:
        if m.id in seen:
            raise DataError(f'{m.name} is given twice')
        for need, version, name in m.needs:
            if need not in seen:
                raise DataError(f'{m.name} needs {name}, which has to come before it')
            if seen[need].version < version:
                raise DataError(f'{m.name} needs {name} version {version}, this one has {seen[need].version}')
        seen[m.id] = m


def digest(path):
    with Path(path).open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def build(data, out, folders=(DLL_MOD,), sql=()):
    """Write `out` and its texts `out`.texts. Returns a summary for the log."""
    out, data = Path(out).resolve(), Path(data)
    for name in (SNAPSHOT, SNAPSHOT_TEXTS):
        if not (data / name).is_file():
            raise DataError(f'{data / name} is missing. See "The files of the game" in {Path(__file__).parent / "README.md"}')
    mods = [Mod(f) for f in folders]
    check_order(mods)
    out.parent.mkdir(parents=True, exist_ok=True)
    texts = out.with_name(out.name + '.texts')
    work = [out.with_name(out.name + '.part'), texts.with_name(texts.name + '.part')]
    for source, target in zip((SNAPSHOT, SNAPSHOT_TEXTS), work):
        shutil.copyfile(data / source, target)
    summary = []
    try:
        db = GameDatabase(*work)
        for m in mods:
            before = db.statements
            for name in m.actions:
                path = find_file(m.folder, name)
                if path is None:
                    db.errors.append(f'{m.name}: {name} is listed in the project but does not exist')
                else:
                    db.load(path, f'{m.name}/{name}')
            summary.append({'mod': m.name, 'version': m.version, 'files': len(m.actions), 'statements': db.statements - before})
        for path in sql:
            db.load(path, str(path))
        db.finish()
        for source, target in zip(work, (out, texts)):
            os.replace(source, target)
    finally:
        for w in work:
            w.unlink(missing_ok=True)
    return {'database': str(out), 'sha256': digest(out), 'texts': str(texts), 'mods': summary,
            'sql': [str(p) for p in sql]}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--data', type=Path, required=True, help='folder with the files of the game (game.db, game-texts.db)')
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--dll-mod', type=Path, default=DLL_MOD, help='another (1) CIV5MPDLL than the one of this checkout')
    ap.add_argument('--mod', type=Path, action='append', default=[], help='another mod after this one, repeatable, in order')
    ap.add_argument('--sql', type=Path, action='append', default=[], help='extra .sql or .xml after all mods, repeatable')
    a = ap.parse_args()
    try:
        print(json.dumps(build(a.data, a.out, [a.dll_mod, *a.mod], a.sql), indent=1, ensure_ascii=False))
    except (DataError, OSError, sqlite3717.Error) as e:
        sys.exit(f'make_database: FAILED: {e}')


if __name__ == '__main__':
    main()
