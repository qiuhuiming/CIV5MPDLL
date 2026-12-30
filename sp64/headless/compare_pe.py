#!/usr/bin/env python3
"""Compare Windows programs (EXE, DLL): what the loader and other modules see of them, not the code bytes.

    compare_pe.py A B            two files, or two folders whose programs are compared by name

Prints every difference: machine, PE header, sections, exports with ordinals, imports, resources with the manifest and
version block, SafeSEH and the other fields of the load configuration, TLS, and version strings in the data. Exit code 0:
no difference except time stamps, sizes, addresses and the linker version, which are printed as notes. Needs only Python.
"""
import hashlib
from pathlib import Path
import re
import struct
import sys

DIRS = ('export', 'import', 'resource', 'exception', 'security', 'relocations', 'debug', 'architecture', 'globalptr', 'tls',
        'load config', 'bound import', 'import table', 'delay import', 'clr', 'reserved')
NOTES = ('linker version', 'image size', 'code size', 'section sizes', 'debug', 'image base file size')


class PE:
    def __init__(self, path):
        self.b = b = Path(path).read_bytes()
        pe = struct.unpack_from('<I', b, 60)[0]
        if b[:2] != b'MZ' or b[pe:pe + 4] != b'PE\0\0':
            raise ValueError(f'{path} is no Windows program')
        self.machine, count, self.stamp, _, _, size, self.flags = struct.unpack_from('<HHIIIHH', b, pe + 4)
        o = pe + 24
        self.magic, self.lmaj, self.lmin, self.code = struct.unpack_from('<HBBI', b, o)
        self.wide = self.magic == 0x20b
        self.entry = struct.unpack_from('<I', b, o + 16)[0]
        self.base = struct.unpack_from('<Q', b, o + 24)[0] if self.wide else struct.unpack_from('<I', b, o + 28)[0]
        self.align = struct.unpack_from('<II', b, o + 32)
        self.versions = struct.unpack_from('<HHHHHH', b, o + 40)
        self.image, self.headers, self.checksum, self.subsystem, self.characteristics = struct.unpack_from('<IIIHH', b, o + 56)
        self.stack = struct.unpack_from('<QQQQ' if self.wide else '<IIII', b, o + 72)
        d = o + (108 if self.wide else 92)
        self.dirs = [struct.unpack_from('<II', b, d + 4 + 8 * i) for i in range(struct.unpack_from('<I', b, d)[0])]
        self.sections = []
        for i in range(count):
            name, vsize, va, rsize, raw, _, _, _, _, flags = struct.unpack_from('<8sIIIIIIHHI', b, o + size + 40 * i)
            self.sections.append((name.rstrip(b'\0').decode('latin1'), vsize, va, rsize, raw, flags))

    def at(self, rva):
        for _, vsize, va, rsize, raw, _ in self.sections:
            if va <= rva < va + max(vsize, rsize):
                return raw + rva - va
        raise ValueError(f'address {rva:#x} is in no section')

    def text(self, rva):
        o = self.at(rva)
        return self.b[o:self.b.index(b'\0', o)].decode('latin1')

    def u32(self, rva):
        return struct.unpack_from('<I', self.b, self.at(rva))[0]

    def exports(self):
        rva, _ = self.dirs[0]
        if not rva:
            return []
        name, base, functions, names, at, an, ao = struct.unpack_from('<IIIIIII', self.b, self.at(rva) + 12)
        named = {struct.unpack_from('<H', self.b, self.at(ao + 2 * i))[0]: self.text(self.u32(an + 4 * i)) for i in range(names)}
        return [f'module {self.text(name)}'] + [f'{base + i} {named.get(i, "(no name)")}' for i in range(functions) if self.u32(at + 4 * i)]

    def imports(self, delay=False):
        rva, _ = self.dirs[13 if delay else 1]
        out, step = {}, 32 if delay else 20
        while rva and any(self.b[self.at(rva):self.at(rva) + step]):
            e = struct.unpack_from('<IIIIIIII' if delay else '<IIIII', self.b, self.at(rva))
            name, table = (e[1], e[4]) if delay else (e[3], e[0] or e[4])
            symbols, width = [], 8 if self.wide else 4
            while v := struct.unpack_from('<Q' if self.wide else '<I', self.b, self.at(table))[0]:
                symbols.append(f'#{v & 0xffff}' if v >> (8 * width - 1) else self.text((v & 0x7fffffff) + 2))
                table += width
            out.setdefault(self.text(name), []).extend(symbols)
            rva += step
        return {k: sorted(v) for k, v in out.items()}

    def resources(self):
        root, _ = self.dirs[2]
        out = {}

        def walk(rva, path):
            o = self.at(rva)
            named, ids = struct.unpack_from('<HH', self.b, o + 12)
            for i in range(named + ids):
                name, to = struct.unpack_from('<II', self.b, o + 16 + 8 * i)
                if to >> 31:
                    walk(root + (to & 0x7fffffff), path + (name,))
                else:
                    data, size = struct.unpack_from('<II', self.b, self.at(root + to))
                    out[path + (name,)] = self.b[self.at(data):self.at(data) + size]
        if root:
            walk(root, ())
        return out

    def load_config(self):
        rva, _ = self.dirs[10]
        if not rva:
            return None
        o, w = self.at(rva), 8 if self.wide else 4
        size = struct.unpack_from('<I', self.b, o)[0]
        out = {}
        if not self.wide:
            fields = {'security cookie': 60, 'SafeSEH table': 64, 'SafeSEH handlers': 68, 'guard check': 72, 'guard functions': 84, 'guard flags': 88}
        else:
            fields = {'security cookie': 88, 'guard check': 112, 'guard functions': 136, 'guard flags': 144}
        for name, at in fields.items():
            v = struct.unpack_from('<I' if name.endswith(('handlers', 'flags')) or w == 4 else '<Q', self.b, o + at)[0] if at < size else 0
            out[name] = v if name.endswith(('handlers', 'functions', 'flags')) else bool(v)
        return out

    def facts(self):
        """name -> value; a list or dict is compared entry by entry."""
        r = self.resources()
        manifest = {k: v.decode('utf-8', 'replace') for k, v in r.items() if k[0] == 24}
        squeeze = lambda t: re.sub(r'\s+', ' ', re.sub(r'<\?xml.*?\?>', '', t.replace("'", '"').lstrip('\ufeff'))).replace('> <', '><').strip()
        strings = {s.decode() for s in re.findall(rb'[A-Za-z0-9_.-]+_release_[0-9a-f]{8}_(?:Clean|Dirty)|No-Tag [0-9a-f]{9,} (?:Clean|Dirty|Copy)', self.b)}
        return {
            'machine': hex(self.machine), 'file flags': hex(self.flags), 'kind': 'PE32+' if self.wide else 'PE32',
            'image base': hex(self.base), 'alignment': self.align, 'system versions': self.versions, 'subsystem': self.subsystem,
            'characteristics': hex(self.characteristics), 'stack and heap': self.stack, 'has entry point': bool(self.entry),
            'sections': [f'{s[0]} {s[5]:#x}' for s in self.sections],
            'directories': [DIRS[i] for i, d in enumerate(self.dirs) if d[0]],
            'exports': self.exports(),
            'imports': [f'{d}: {s}' for d, v in self.imports().items() for s in v],
            'delayed imports': [f'{d}: {s}' for d, v in self.imports(True).items() for s in v],
            'resources': [f'type {k[0]} name {k[1]} language {k[2]}: ' + (squeeze(manifest[k]) if k in manifest else hashlib.sha256(v).hexdigest()[:16])
                          for k, v in sorted(r.items(), key=str)],
            'load configuration': self.load_config(), 'version strings': sorted(strings),
            'linker version': f'{self.lmaj}.{self.lmin}', 'checksum set': bool(self.checksum),
            'section sizes': {s[0]: s[1] for s in self.sections},
        }


def compare(a, b):
    """[(name, what differs, is it only a note)]"""
    x, y, out = PE(a).facts(), PE(b).facts(), []
    for k in x:
        if x[k] == y[k]:
            continue
        if isinstance(x[k], list) and isinstance(y[k], list):
            less, more = [i for i in x[k] if i not in y[k]], [i for i in y[k] if i not in x[k]]
            text = f'only A: {less}; only B: {more}' if less or more else 'another order'
        else:
            text = f'{x[k]} | {y[k]}'
        out.append((k, text, k in NOTES))
    return out


def main():
    a, b = map(Path, sys.argv[1:3])
    pairs = [(a, b)]
    if a.is_dir():
        find = lambda d: {p.relative_to(d).as_posix(): p for p in d.rglob('*') if p.suffix.lower() in ('.dll', '.exe')}
        x, y = find(a), find(b)
        for n in sorted(x.keys() ^ y.keys()):
            print(f'{n}: only in {"A" if n in x else "B"}')
        pairs = [(x[n], y[n]) for n in sorted(x.keys() & y.keys())]
        bad = x.keys() != y.keys()
    else:
        bad = False
    for p, q in pairs:
        same = p.read_bytes() == q.read_bytes()
        print(f'== {p.name}: {"identical files" if same else f"{p.stat().st_size} | {q.stat().st_size} bytes"}')
        f = PE(p).facts()
        print(f'   {f["machine"]}, {len(f["exports"])} export lines, {len(f["imports"])} imports of {len(PE(p).imports())} modules, versions {f["version strings"]}')
        for k, text, note in compare(p, q):
            print(f'   {"note" if note else "DIFFERENT"}: {k}: {text}')
            bad |= not note
    return int(bad)


if __name__ == '__main__':
    sys.exit(main())
