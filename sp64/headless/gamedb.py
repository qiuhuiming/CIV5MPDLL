"""Load Civilization V's XML and SQL files into SQLite the way the game does.

The rules below were taken from databases that the game itself had written (see README.md, "How exact is the database").
It needs Python and a C compiler, on any system, without Windows, Wine or the game.
"""
import re
import struct
from pathlib import Path
from xml.etree import ElementTree

import sqlite3717

# The languages of the text snapshot. A mod may write the others too: their views exist and start empty.
LANGUAGES = ('en_US', 'zh_CN', 'zh_Hant_HK')
OTHER_LANGUAGES = ('de_DE', 'es_ES', 'fr_FR', 'it_IT', 'ja_JP', 'ko_KR', 'pl_PL', 'ru_RU')


class DataError(Exception):
    """A mistake in a data file. The text names the file and the statement."""


def quoted(name):
    return '"' + name.replace('"', '""') + '"'


def short(text, limit=300):
    text = ' '.join(text.split())
    return text if len(text) <= limit else text[:limit] + ' ...'


def read_xml(path):
    data = Path(path).read_bytes().removeprefix(b'\xef\xbb\xbf')
    root = ElementTree.fromstring(data)
    for e in root.iter():
        if isinstance(e.tag, str):
            e.tag = e.tag.rpartition('}')[2]
    return root


def split_sql(text):
    """Yield (line, statement) for each statement of an SQL script. Statements without content are left out."""
    start = scan = 0
    line = 1
    token = re.compile(r"""--[^\n]*|/\*.*?(?:\*/|\Z)|'(?:[^']|'')*(?:'|\Z)|"(?:[^"]|"")*(?:"|\Z)|\[[^\]]*(?:\]|\Z)|`[^`]*(?:`|\Z)|;""", re.S)
    content = False
    while True:
        m = token.search(text, scan)
        end = m.end() if m else len(text)
        content = content or bool(text[scan:m.start() if m else end].strip())
        scan = end
        if m and not m[0].startswith(('--', '/*', ';')):
            content = True
        if m and m[0] != ';':
            continue
        if m and content and not sqlite3717.complete(text[start:end]):
            continue  # a semicolon inside CREATE TRIGGER ... BEGIN ... END
        if content:
            lead = re.match(r'(?:\s+|--[^\n]*|/\*.*?\*/)*', text[start:end], re.S).end()
            yield line + text.count('\n', start, start + lead), text[start + lead:end]
        if not m:
            return
        line += text.count('\n', start, end)
        start, content = end, False


def cell(text):
    """The value the game stores for an element's text or an attribute."""
    text = (text or '').strip()
    if text == '' or text == 'NULL':
        return None
    if text.lower() in ('true', 'false'):
        return int(text.lower() == 'true')
    if re.fullmatch(r'[+-]?\d*\.\d+', text):
        return float(text)
    return text


def cell_of_update(text):
    """<Set> and <Where> bind a fraction as a 32-bit float: 0.1 is stored as 0.10000000149011612."""
    value = cell(text)
    return struct.unpack('f', struct.pack('f', value))[0] if isinstance(value, float) else value


def cells(element, convert=cell):
    """Column and value of each attribute and child element."""
    pairs = [(k, convert(v)) for k, v in element.attrib.items()]
    return pairs + [(c.tag, convert(c.text)) for c in element if isinstance(c.tag, str)]


class GameDatabase:
    """The gameplay database with the texts attached as schema `Texts`."""

    def __init__(self, path, texts):
        self.path, self.texts = Path(path), Path(texts)
        self.db = sqlite3717.Connection(self.path)
        self.db.execute('ATTACH ? AS Texts', (str(self.texts),))
        for p in ('synchronous=OFF', 'Texts.synchronous=OFF', 'journal_mode=MEMORY', 'Texts.journal_mode=MEMORY',
                  'foreign_keys=OFF'):
            self.db.execute('PRAGMA ' + p)
        self.errors = []
        self.statements = 0
        self.replace_texts = False  # the game merges the texts of its packages: a later one replaces an earlier one
        self.db.execute('BEGIN')

    def create_texts(self):
        """LocalizedText and the Language_* views of the game's localization schema."""
        self.db.execute('CREATE TABLE Texts.LocalizedText(Language TEXT, Tag TEXT, Text TEXT, Gender TEXT, '
                        'Plurality TEXT, PRIMARY KEY(Language, Tag))')
        for language in LANGUAGES + OTHER_LANGUAGES:
            name = 'Language_' + language
            self.db.execute(f"CREATE VIEW Texts.{name} AS SELECT Tag, Text, Gender, Plurality FROM LocalizedText "
                            f"WHERE Language = '{language}'")
            for event, action in (
                    ('INSERT', f"INSERT INTO LocalizedText VALUES('{language}', NEW.Tag, NEW.Text, NEW.Gender, NEW.Plurality)"),
                    ('UPDATE', 'UPDATE LocalizedText SET Text = NEW.Text, Gender = NEW.Gender, Plurality = NEW.Plurality '
                               f"WHERE Language = '{language}' AND Tag = NEW.Tag"),
                    ('DELETE', f"DELETE FROM LocalizedText WHERE Language = '{language}' AND Tag = OLD.Tag")):
                self.db.execute(f'CREATE TRIGGER Texts.{name}_{event.lower()} INSTEAD OF {event} ON {name} '
                                f'BEGIN {action}; END')

    def run(self, place, sql, values=()):
        self.statements += 1
        try:
            self.db.execute(sql, values)
        except sqlite3717.Error as e:
            shown = f'{short(sql)} {list(values)}' if values else short(sql)
            self.errors.append(f'{place}: {e}\n    {shown}')

    def load(self, path, name=None, texts_only=False):
        """Run one .sql or .xml file. Errors are collected, so one run shows all of them."""
        name = name or str(path)
        if Path(path).suffix.lower() == '.sql':
            text = Path(path).read_bytes().removeprefix(b'\xef\xbb\xbf').decode('utf-8', 'replace')
            for line, sql in split_sql(text):
                self.run(f'{name}:{line}', sql)
            return
        try:
            root = read_xml(path)
        except ElementTree.ParseError as e:
            self.errors.append(f'{name}: not well-formed XML: {e}')
            return
        for table in root:
            if not isinstance(table.tag, str):
                continue
            is_text = table.tag.lower().startswith('language_')
            if texts_only and not is_text:
                continue
            if table.tag == 'Table':
                self.create_table(name, table)
            elif table.tag == 'Index':
                columns = ', '.join(quoted(c.get('name')) for c in table.findall('Column'))
                unique = 'UNIQUE ' if table.get('unique') == 'true' else ''
                self.run(name, f"CREATE {unique}INDEX {quoted(table.get('name'))} ON {quoted(table.get('table'))}({columns})")
            else:
                self.rows(name, table)

    def create_table(self, name, table):
        """CREATE TABLE in the words the game uses, so that sqlite_master compares equal."""
        columns, foreign = [], []
        for c in table.findall('Column'):
            a = c.attrib
            sql = f"'{a['name']}' {a.get('type', '')} "
            for flag, words in (('primarykey', 'primary key '), ('autoincrement', 'autoincrement '),
                                ('notnull', 'not null '), ('unique', 'unique ')):
                if a.get(flag, '').lower() == 'true':
                    sql += words
            if 'default' in a:
                v = a['default']
                v = {'true': '1', 'false': '0', 'null': 'NULL'}.get(v.lower(), v)
                if v == 'NULL' or re.fullmatch(r'\d+(\.\d+)?', v):
                    sql += f'default {v} '
                elif v:  # an empty default means none
                    sql += "default '%s' " % v.replace("'", "''")
            columns.append(sql)
            if 'reference' in a:
                foreign.append(f" foreign key ({a['name']}) references {a['reference']}")
        self.run(name, f"CREATE TABLE {table.get('name')} ({', '.join(columns + [f.strip() for f in foreign])})")

    def rows(self, name, table):
        target = quoted(table.tag)
        for row in table:
            if not isinstance(row.tag, str):
                continue
            place = f'{name} <{table.tag}>'
            if row.tag in ('Row', 'Replace', 'InsertOrAbort'):
                pairs = cells(row)
                replace = row.tag == 'Replace' or (self.replace_texts and table.tag.lower().startswith('language_'))
                verb = 'INSERT OR REPLACE' if replace else 'INSERT'
                if not pairs:
                    self.run(place, f'{verb} INTO {target} DEFAULT VALUES')
                    continue
                self.run(place, f"{verb} INTO {target}({', '.join(quoted(k) for k, _ in pairs)}) "
                                f"VALUES({', '.join('?' * len(pairs))})", [v for _, v in pairs])
            elif row.tag == 'Update':
                new = [p for e in row.findall('Set') for p in cells(e, cell_of_update)]
                old = [p for e in row.findall('Where') for p in cells(e, cell_of_update)]
                if not new:
                    self.errors.append(f'{place}: <Update> without <Set>')
                    continue
                sql = f"UPDATE {target} SET {', '.join(quoted(k) + ' = ?' for k, _ in new)}"
                if old:
                    sql += f" WHERE {' AND '.join(quoted(k) + ' = ?' for k, _ in old)}"
                self.run(place, sql, [v for _, v in new + old])
            elif row.tag == 'Delete':
                old = cells(row)
                sql = f'DELETE FROM {target}'
                if old:
                    sql += f" WHERE {' AND '.join(quoted(k) + ' = ?' for k, _ in old)}"
                self.run(place, sql, [v for _, v in old])
            else:
                self.errors.append(f'{place}: unknown element <{row.tag}>')

    def finish(self):
        """Commit, or raise DataError with every mistake that was found."""
        if self.errors:
            self.db.execute('ROLLBACK')
            self.db.close()
            raise DataError(f'{len(self.errors)} error(s) in the data files:\n  ' + '\n  '.join(self.errors[:20]))
        self.db.execute('COMMIT')
        for schema in ('main', 'Texts'):
            if self.db.execute(f'PRAGMA {schema}.quick_check') != [('ok',)]:
                raise DataError(f'{schema}: the database is damaged')
        self.db.close()
