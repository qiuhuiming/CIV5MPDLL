"""python3 -m unittest discover -s sp64/headless/tests"""
import io
from contextlib import redirect_stderr, redirect_stdout
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import build_linux  # noqa: E402
import compare_runs  # noqa: E402
import gamedb  # noqa: E402
import headless  # noqa: E402
import mac  # noqa: E402
import make_database  # noqa: E402
import sqlite3717  # noqa: E402
import wine  # noqa: E402


class Sql(unittest.TestCase):
    def split(self, text):
        return list(gamedb.split_sql(text))

    def test_lines_and_comments(self):
        self.assertEqual(self.split("-- a; b\nSELECT 1;\n\n/* x;\n */ SELECT ';--';\n-- end"),
                         [(2, 'SELECT 1;'), (5, "SELECT ';--';")])

    def test_trigger_is_one_statement(self):
        trigger = 'CREATE TRIGGER t AFTER INSERT ON a BEGIN UPDATE a SET x = 1; DELETE FROM b; END;'
        self.assertEqual(self.split(trigger + '\nSELECT 2'), [(1, trigger), (2, 'SELECT 2')])

    def test_values_as_the_game_stores_them(self):
        self.assertEqual([gamedb.cell(v) for v in ('', 'NULL', 'true', 'False', '0.1', '12', 'A b')],
                         [None, None, 1, 0, 0.1, '12', 'A b'])
        self.assertEqual(gamedb.cell_of_update('0.1'), 0.10000000149011612)


class Databases(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.data = self.tmp / 'data'
        self.data.mkdir()
        db = gamedb.GameDatabase(self.data / 'game.db', self.data / 'game-texts.db')
        db.create_texts()
        db.run('', "CREATE TABLE Units(ID INTEGER PRIMARY KEY, Type TEXT UNIQUE, Cost INTEGER DEFAULT 0, Rate REAL)")
        db.run('', "INSERT INTO Units(Type, Cost) VALUES('UNIT_A', 5)")
        db.finish()

    def mod(self, name, guid, files, needs=()):
        folder = self.tmp / name
        folder.mkdir()
        for file, text in files.items():
            (folder / file).write_text(text, encoding='utf-8')
        actions = ''.join(f'<Action><Set>OnModActivated</Set><Type>UpdateDatabase</Type><FileName>{f}</FileName></Action>' for f in files)
        needed = ''.join(f'<Association><Type>Mod</Type><Name>x</Name><Id>{i}</Id><MinVersion>{v}</MinVersion></Association>'
                         for i, v in needs)
        (folder / f'{name}.civ5proj').write_text(
            '<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003"><PropertyGroup>'
            f'<Guid>{guid}</Guid><Name>{name}</Name><ModVersion>2</ModVersion><ModDependencies>{needed}</ModDependencies>'
            f'<ModActions>{actions}</ModActions></PropertyGroup></Project>', encoding='utf-8')
        return folder

    def build(self, *mods, sql=()):
        out = self.tmp / 'play.db'
        make_database.build(self.data, out, mods, sql)
        c = sqlite3717.Connection(out)
        self.addCleanup(c.close)
        return c

    def test_sql_xml_and_texts(self):
        c = self.build(self.mod('one', 'AA', {'a.sql': "UPDATE Units SET Cost = 7;", 'b.xml': '''<GameData>
            <Table name="New"><Column name="Type" type="text" notnull="true"/><Column name="N" type="integer" default="-1"/></Table>
            <Units><Row><Type>UNIT_B</Type><Cost>3</Cost></Row><Update><Where Type="UNIT_A"/><Set Rate="0.1"/></Update></Units>
            <Language_en_US><Row Tag="T"><Text>Hi</Text></Row></Language_en_US></GameData>'''}))
        self.assertEqual(c.execute('SELECT Type, Cost, Rate FROM Units'),
                         [('UNIT_A', 7, 0.10000000149011612), ('UNIT_B', 3, None)])
        self.assertEqual(c.execute("SELECT sql FROM sqlite_master WHERE name = 'New'"),
                         [("CREATE TABLE New ('Type' text not null , 'N' integer default '-1' )",)])

    def test_mistake_names_file_and_line_and_keeps_the_old_database(self):
        self.build(self.mod('good', 'AA', {'a.sql': 'SELECT 1;'}))
        before = (self.tmp / 'play.db').read_bytes()
        bad = self.mod('bad', 'BB', {'a.sql': "SELECT 1;\n\nUPDATE Unitz SET Cost = 1;\nINSERT INTO Units(Type) VALUES('UNIT_A');"})
        with self.assertRaises(gamedb.DataError) as e:
            self.build(bad)
        self.assertIn('bad/a.sql:3: no such table: Unitz', str(e.exception))
        self.assertIn('bad/a.sql:4: column Type is not unique', str(e.exception))
        self.assertEqual((self.tmp / 'play.db').read_bytes(), before)
        self.assertEqual(list(self.tmp.glob('*.part')), [])

    def test_order_and_versions_of_mods(self):
        one, two = self.mod('one', 'AA', {}), self.mod('two', 'BB', {}, [('aa', 2)])
        self.build(one, two)
        for mods in ((two,), (two, one), (one, self.mod('three', 'CC', {}, [('aa', 3)]))):
            with self.assertRaises(gamedb.DataError):
                self.build(*mods)

    def test_missing_file(self):
        folder = self.mod('one', 'AA', {'a.sql': ''})
        (folder / 'a.sql').unlink()
        with self.assertRaisesRegex(gamedb.DataError, 'does not exist'):
            self.build(folder)


class Runs(unittest.TestCase):
    def compare(self, a, b):
        with tempfile.TemporaryDirectory() as d:
            files = [Path(d) / 'a.log', Path(d) / 'b.log']
            for f, lines in zip(files, (a, b)):
                f.write_text(''.join(f'Main: TURN {x}\n' for x in lines))
            out = io.StringIO()
            with mock.patch.object(sys, 'argv', ['x', *map(str, files)]), redirect_stdout(out):
                return compare_runs.main(), out.getvalue()

    def test_compare(self):
        self.assertEqual(self.compare(['0 a', '1 b'], ['0 a', '1 b'])[0], 0)
        code, text = self.compare(['0 a', '1 b'], ['0 a', '1 c'])
        self.assertEqual((code, 'after 1 equal lines' in text), (1, True))
        self.assertEqual(self.compare(['0 a'], ['0 a', '1 c'])[0], 1)

    def test_wine_gets_windows_paths_and_no_display(self):
        self.assertEqual(wine.windows_path('/a/b c'), 'Z:\\a\\b c')
        with mock.patch.dict(os.environ, DISPLAY=':0'):
            self.assertNotIn('DISPLAY', wine.environment())

    def test_only_a_switch_keeps_the_lock_of_the_database(self):
        for value, last in (('1', 'db_keep_lock=1'), ('0', 'db=Z:\\r\\a.db'), ('', 'db=Z:\\r\\a.db')):
            with tempfile.TemporaryDirectory() as d, mock.patch.dict(os.environ, SP64_DB_KEEP_LOCK=value, WINEPREFIX=f'{d}/wine'), \
                    mock.patch.object(wine, 'program', lambda: 'wine'), mock.patch.object(subprocess, 'run'):
                config = Path(d) / 'server.cfg'
                config.write_text('turns=1\ndb=/r/a.db\n')
                wine.run(['server.exe', '--config', str(config)])
                self.assertEqual(config.read_text().splitlines()[-1], last)


class Compiler(unittest.TestCase):
    def test_sources_below_users_are_no_option(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp).resolve()
            fake = tmp / 'llvm' / 'clang-cl'
            fake.parent.mkdir()
            fake.write_text('#!/bin/sh\nfor a; do echo "$a"; done\n')
            fake.chmod(0o755)
            with mock.patch.object(build_linux, 'llvm_bin', lambda: fake.parent), mock.patch.object(build_linux, 'case_overlay'):
                folder = build_linux.programs(tmp / 'out', tmp / 'sdk')

            def seen(*args):
                return subprocess.run([folder / 'clang-cl.exe', *args], capture_output=True, text=True).stdout.splitlines()[4:]
            self.assertEqual(seen('/c', '/Users/a b/x.cpp', '/Users/y.c', '/Fo/Users/x.obj', 'Lua/z.cpp'),
                             ['/c', '/Tp/Users/a b/x.cpp', '/Tc/Users/y.c', '/Fo/Users/x.obj', 'Lua/z.cpp'])
            self.assertEqual(seen('/c', '--', '/Users/x.cpp'), ['/c', '--', '/Users/x.cpp'])


class ExternalPlayer(unittest.TestCase):
    def order(self, result, server=(0, '{"finished": true}'), **options):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / headless.RESULT).write_text(result)
            (folder / headless.PROCESS).write_text('999999')
            done = types.SimpleNamespace(returncode=server[0], stdout=server[1], stderr='no menu yet\n')
            out = io.StringIO()
            with mock.patch.object(subprocess, 'run', return_value=done), redirect_stdout(out), redirect_stderr(io.StringIO()):
                code = headless.order(types.SimpleNamespace(folder=folder, wait=1, **{'pick': None, 'do': None, 'stop': False, 'json': False, **options}))
            return code, out.getvalue()

    def test_result_at_the_end(self):
        head = 'Player session: x\n'
        self.assertEqual(self.order(head + '{"ok": true}\n'), (0, '{"ok": true}\n'))
        self.assertEqual(self.order(head + '{"ok": false}\n'), (1, '{"ok": false}\n'))
        self.assertEqual(self.order(head + '{"ok": false}\n', (1, '')), (1, '{"ok": false}\n'))  # it ended before the first menu

    def test_menu_and_no_menu(self):
        self.assertEqual(self.order('', (0, '{"seq": 1}\n')), (0, '{"seq": 1}\n'))
        self.assertEqual(self.order('', (1, '')), (1, ''))
        self.assertEqual(self.order('', (1, 'turn 3\n')), (1, 'turn 3\n'))  # --do with a wrong text


class Mac(unittest.TestCase):
    def test_one_folder_per_checkout(self):
        folders = set()
        for path in ('/Users/a/one/CIV5MPDLL', '/Users/a/two/CIV5MPDLL'):
            with mock.patch.object(mac, 'SRC', Path(path)):
                folders.add(mac.checkout_folder())
        self.assertEqual(len(folders), 2)


if __name__ == '__main__':
    unittest.main()
