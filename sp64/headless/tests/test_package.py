"""python3 -m unittest discover -s sp64/headless/tests"""
from contextlib import redirect_stderr
import hashlib
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import build_linux  # noqa: E402
import msvc  # noqa: E402
import package  # noqa: E402

PROJECT = '''<Project>
    <Content Include="DLL/CvGameCore_Expansion2.dll">
      <SubType>Lua</SubType>
      <ImportIntoVFS>False</ImportIntoVFS>
    </Content>
    <Content Include="DLL/CvGameCore_Expansion2.pdb">
      <SubType>Lua</SubType>
    </Content>
</Project>
'''
XML = '<Row Name="A" Value="{}"/>\r\n<Row Name="B" Value="{}"/>\r\n'


class Project(unittest.TestCase):
    def test_programs_follow_the_proxy_in_the_order_of_release_ps1(self):
        text = package.project_file(PROJECT.replace('\n', '\r\n'))
        names = package.re.findall('Include="DLL/([^"]+)"', text)
        self.assertEqual(names, ['CvGameCore_Expansion2.dll', *package.LISTED, 'CvGameCore_Expansion2.pdb'])
        self.assertEqual(text.count('<ImportIntoVFS>False'), 1 + len(package.LISTED))
        self.assertEqual(package.project_file(text), text)

    def test_the_list_is_the_one_of_release_ps1(self):
        script = (package.OWN / 'release.ps1').read_text(encoding='utf-16')
        block = script[script.index('$relFiles = @('):]
        listed = package.re.findall(r"'DLL/([^']+)'", block[:block.index('$block')])
        self.assertEqual(tuple(listed), package.LISTED)

    def test_project_without_the_proxy(self):
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            package.project_file('<Project/>')


class Settings(unittest.TestCase):
    """carry(): what the owner has changed stays, an old default does not."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.src = Path(tmp.name).resolve() / 'src'
        self.files = {n: self.src / n for n in ('shell_composite.ini', 'SP64/release-options.txt')}
        self.source(XML.format(0, 1), 'shell 1\n', 'options 1\n')
        self.git('init', '-q')
        self.old, self.dll = self.src.parent / 'old', self.src.parent / 'project' / 'DLL'
        (self.old / 'DLL' / 'SP64').mkdir(parents=True)
        (self.dll / 'SP64').mkdir(parents=True)
        self.commit = self.save()
        self.used(XML.format(5, 1), 'shell 1\r\n', 'options 1\n')
        for p in (mock.patch.object(package, 'SRC', self.src), mock.patch.dict(package.FILES, self.files)):
            p.start()
            self.addCleanup(p.stop)

    def git(self, *args):
        return subprocess.run(['git', '-C', self.src, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'core.autocrlf=false', *args],
                              check=True, capture_output=True, text=True).stdout.strip()

    def save(self):
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'x')
        return self.git('rev-parse', 'HEAD')

    def source(self, xml, shell, options):
        for name, text in ((f'{package.MOD}/CustomModOptions.xml', xml), ('shell_composite.ini', shell), ('SP64/release-options.txt', options)):
            (self.src / name).parent.mkdir(parents=True, exist_ok=True)
            (self.src / name).write_bytes(text.encode())

    def used(self, xml, shell, options):
        (self.old / 'CustomModOptions.xml').write_bytes(xml.encode())
        for name, text in (('shell_composite.ini', shell), ('SP64/release-options.txt', options), ('sp64proxy.ini', 'mode=on\n'),
                           ('SP64/purity.tsv', f'derived_from\taudit\t{self.commit}\n')):
            (self.old / 'DLL' / name).write_bytes(text.encode())

    def carry(self):
        for name, path in self.files.items():
            (self.dll / name).write_bytes(path.read_bytes())
        (self.dll.parent / 'CustomModOptions.xml').write_bytes((self.src / package.MOD / 'CustomModOptions.xml').read_bytes())
        taken = package.carry(self.old, self.dll.parent, self.dll)
        return taken, (self.dll.parent / 'CustomModOptions.xml').read_text(), {n: (self.dll / n).read_text() for n in (*self.files, 'sp64proxy.ini')}

    def test_changed_value_and_ini(self):
        taken, xml, files = self.carry()
        self.assertEqual(xml, XML.format(5, 1).replace('\r\n', '\n'))
        self.assertEqual(files['sp64proxy.ini'], 'mode=on\n')
        self.assertEqual(taken, ['DLL/sp64proxy.ini: the whole file', 'CustomModOptions.xml: A = 5'])

    def test_a_new_default_wins_over_an_old_default(self):
        self.source(XML.format(0, 2), 'shell 2\n', 'options 1\n')
        self.save()
        taken, xml, files = self.carry()
        self.assertEqual(xml, XML.format(5, 2).replace('\r\n', '\n'))
        self.assertEqual(files['shell_composite.ini'], 'shell 2\n')
        self.assertEqual(len(taken), 2)

    def test_changed_on_both_sides_is_said(self):
        self.source(XML.format(0, 1), 'shell 1\n', 'options 2\n')
        self.save()
        self.used(XML.format(0, 1), 'shell 1\n', 'options mine\n')
        taken, _, files = self.carry()
        self.assertEqual(files['SP64/release-options.txt'], 'options mine\n')
        self.assertTrue(any('ATTENTION' in t for t in taken))

    def test_unknown_source(self):
        self.commit = '0' * 40
        self.used(XML.format(5, 1), 's', 'o')
        with self.assertRaises(SystemExit):
            self.carry()


class Check(unittest.TestCase):
    def test_wrong_checksum_and_missing_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            mod = Path(tmp) / 'M (v 1)'
            (mod / 'DLL' / 'SP64').mkdir(parents=True)
            for n in ('a.txt', *('DLL/' + n for n in package.UNLISTED)):
                (mod / n).write_bytes(b'x')
            info = mod / 'M (v 1).modinfo'
            info.write_text('<Mod><Files><File md5="00">a.txt</File></Files></Mod>')
            with self.assertRaisesRegex(SystemExit, 'checksums'):
                package.check(mod)
            md5 = hashlib.md5(b'x').hexdigest().upper()
            info.write_text(f'<Mod><Files><File md5="{md5}">a.txt</File><File md5="{md5}">b.txt</File></Files></Mod>')
            with self.assertRaisesRegex(SystemExit, 'b.txt'):
                package.check(mod)


class Microsoft(unittest.TestCase):
    def test_paths_for_wine(self):
        self.assertEqual([msvc.windows(a) for a in ('/I/work/a b', '/work/x;/work/y', '-outputresource:/work/x.dll;#2', '/O2', '/Tpsrc/a.cpp')],
                         ['/IZ:\\work\\a b', 'Z:\\work\\x;Z:\\work\\y', '-outputresource:Z:\\work\\x.dll;#2', '/O2', '/Tpsrc/a.cpp'])


class Processor(unittest.TestCase):
    def scripts(self, **options):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            (out / 'clang-cl').touch()
            with mock.patch.object(build_linux, 'llvm_bin', lambda: out):
                folder = build_linux.programs(out, None, **options)
            return (folder / 'clang-cl.exe').read_text(), (folder / 'case.yaml').read_text()

    def test_32_bit_programs_get_the_processor_that_clang_takes_on_windows(self):
        script, _ = self.scripts(target='i386-pc-windows-msvc')
        self.assertIn('/clang:-march=pentium4 /clang:-mtune=generic', script)
        self.assertNotIn('-march', self.scripts()[0])

    def test_a_package_keeps_the_names_of_the_build(self):
        script, overlay = self.scripts(trim=Path('/work/out'))
        self.assertIn('-fmacro-prefix-map=/work/out/=', script)
        self.assertIn('"use-external-names": "false"', overlay)
        self.assertIn('"use-external-names": "true"', self.scripts()[1])


if __name__ == '__main__':
    unittest.main()
