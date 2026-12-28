#!/usr/bin/env python3
"""Make the snapshot of the plain game (base game, all DLC, Brave New World, no mods) from your own copy of the game.

    python3 make_snapshot.py --assets "<game>/Assets" --core "<user folder>/cache/Civ5CoreDatabase.db" --out DIR

Civ5CoreDatabase.db is the base game as the game itself compiled it, written at every start into the cache folder of
"Documents/My Games/Sid Meier's Civilization 5". The DLC and Brave New World come from the XML files. Writes game.db
and game-texts.db. The same input gives the same rows, so the files only have to be made again if the game changes.
"""
import argparse
from pathlib import Path
import shutil
import sys

from gamedb import DataError, GameDatabase, LANGUAGES, read_xml
from make_database import SNAPSHOT, SNAPSHOT_TEXTS, digest
import sqlite3717

# The packages of the complete edition. They load by priority, then by folder name.
PACKAGES = {'DLC_01', 'DLC_02', 'DLC_03', 'DLC_04', 'DLC_05', 'DLC_06', 'DLC_07', 'DLC_Deluxe', 'DLC_SP_Maps',
            'DLC_SP_Maps_2', 'DLC_SP_Maps_3', 'Expansion', 'Expansion2', 'Shared', 'Tablet'}
INACTIVE = 'Tablet'  # listed by the game, but its content belongs to another edition


def package_id(root):
    return root.findtext('GUID').strip('{}').replace('-', '').upper()


def package_files(package, assets):
    """Lower-case file name -> {language folder or '': path}. Brave New World has its own version of some DLC files."""
    found = {}
    folder = package.parent
    for root in (folder, assets / 'DLC' / 'Expansion2' / 'DLC' / folder.name):
        for p in sorted(root.rglob('*')):
            if p.is_file():
                parts = p.relative_to(root).parts
                language = parts[parts.index('Text') + 1].lower() if 'Text' in parts[:-2] else ''
                found.setdefault(p.name.lower(), {})[language] = p
    return found


def make(assets, core, out):
    assets, out = Path(assets), Path(out)
    for path, what in ((assets / 'Gameplay' / 'XML', 'the Assets folder of the game'), (Path(core), 'Civ5CoreDatabase.db')):
        if not path.exists():
            raise DataError(f'{path} not found. Give {what}')
    out.mkdir(parents=True, exist_ok=True)
    target, texts = out / SNAPSHOT, out / SNAPSHOT_TEXTS
    texts.unlink(missing_ok=True)
    shutil.copyfile(core, target)
    db = GameDatabase(target, texts)
    db.db.execute('COMMIT')
    db.db.execute('ATTACH ? AS Core', (str(core),))
    db.db.execute('BEGIN')
    db.create_texts()
    db.replace_texts = True
    wanted = {''} | {name.lower() for name in LANGUAGES}
    for p in sorted((assets / 'Gameplay' / 'XML').rglob('*.xml')):
        db.load(p, p.relative_to(assets).as_posix(), texts_only=True)
    packages = {p.parent.name: (p, read_xml(p)) for p in sorted((assets / 'DLC').glob('*/*.Civ5Pkg'))}
    if set(packages) != PACKAGES:
        raise DataError(f'{assets / "DLC"}: the complete edition without mod packs is needed. '
                        f'Missing: {sorted(PACKAGES - set(packages))}, unknown: {sorted(set(packages) - PACKAGES)}')
    for folder, (package, root) in sorted(packages.items()):
        guid = package_id(root)
        db.run(package.name, 'INSERT INTO DownloadableContent(PackageID, FriendlyNameKey, DescriptionKey, Version, '
                             'IsFiraxisContent, IsActive, IsBaseContentUpgrade) VALUES(?, ?, ?, ?, 1, ?, ?)',
               (guid, f'TXT_KEY_{guid}_NAME', f'TXT_KEY_{guid}_DESCRIPTION', int(root.findtext('Version')),
                int(folder != INACTIVE), int(root.findtext('Ownership') == 'FREE')))
    del packages[INACTIVE]
    for package, root in sorted(packages.values(), key=lambda p: int(p[1].findtext('Priority') or 0)):
        files = package_files(package, assets)
        for e in root.iter():
            if e.tag not in ('GameData', 'TextData'):
                continue
            versions = files.get((e.text or '').strip().lower())
            if not versions:
                db.errors.append(f'{package.name}: {e.text} not found')
                continue
            for language, path in versions.items():
                if language in wanted:
                    db.load(path, path.relative_to(assets).as_posix(), texts_only=e.tag == 'TextData')
        # New civilizations and leaders carry the id of the package they came with.
        for table in ('Civilizations', 'Leaders'):
            db.run(package.name, f'UPDATE {table} SET PackageID = ? WHERE PackageID IS NULL AND Type NOT IN '
                                 f'(SELECT Type FROM Core.{table})', (package_id(root),))
    db.run('snapshot', 'DELETE FROM ScannedFiles')  # paths and times of one installation
    # Brave New World brings the content of Gods & Kings again. The game reports these rows and keeps the first ones.
    twice = [e for e in db.errors if 'not unique\n' in e]
    db.errors = [e for e in db.errors if e not in twice]
    db.finish()
    return len(twice), target, texts


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--assets', type=Path, required=True, help='the Assets folder of the installed game')
    ap.add_argument('--core', type=Path, required=True, help='cache/Civ5CoreDatabase.db of the user folder')
    ap.add_argument('--out', type=Path, required=True)
    a = ap.parse_args()
    try:
        twice, *files = make(a.assets, a.core, a.out)
        print(f'{twice} rows that the game has twice were skipped, as in the game')
        for p in files:
            print(f'{digest(p)}  {p.stat().st_size:>10}  {p.name}')
    except (DataError, OSError, sqlite3717.Error) as e:
        sys.exit(f'make_snapshot: FAILED: {e}')


if __name__ == '__main__':
    main()
