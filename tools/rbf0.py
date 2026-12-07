# Copyright 2026 The rage9re Authors
# SPDX-License-Identifier: GPL-3.0-only

"""Decode the RBF0 binary XML resources (RAGE fwui UI data) found by the census.

usage: rbf0.py <archive.rpf> <files.tsv> <out_dir>

Format (refined from PercyStar src/tex.rs decode_rbf0 against the package's own bytes):
  "RBF0", then u16 tokens.
  0xFFFB  header, followed by u16 (version 1). Without it (older files) types 1 and 4 are u32 and f32.
  0xFFFF  end of the current element
  0xFFFD  text node: u32 length + bytes (NUL-terminated)
  else    name index = token & 0xFFF, value type = token >> 12. An index equal to the number of names so far
          introduces a new name (u16 length + bytes).
  type 0  element: u32 (seen 0) + u16 attribute count. That many following scalar records are its
          attributes; later scalar records are child values, written as <name value=".."/>.
  types   1 i64, 2 true (no bytes), 3 false (no bytes), 4 f64, 5 vec3 (3 x f32), 6 string (u16 length).
"""
import collections
import os
import struct
import sys
import zlib
from xml.sax.saxutils import escape, quoteattr


class Bad(Exception):
    pass


def chain(f, at):
    out = b''
    while True:
        f.seek(at)
        raw = f.read(65536 + 4096)
        d = zlib.decompressobj()
        plain = d.decompress(raw)
        out += plain
        if len(plain) < 65536:
            return out
        at = (at + len(raw) - len(d.unused_data) + 15) & ~15


def decode(data, stats=None):
    if data[:4] != b'RBF0':
        return None
    pos, n, names, stack, root = 4, len(data), [], [], []
    # Files with the 0xFFFB header (version 1) store i64/f64 scalars; files without it store u32/f32.
    wide = data[4:6] == bytes((0xFB, 0xFF))

    def u16():
        nonlocal pos
        if pos + 2 > n:
            raise Bad('truncated')
        v = struct.unpack_from('<H', data, pos)[0]
        pos += 2
        return v

    def close():
        tag, attrs, kids, _ = stack.pop()
        a = ''.join(' %s=%s' % (k, quoteattr(v)) for k, v in attrs)
        line = '<%s%s/>' % (tag, a) if not kids else '<%s%s>%s</%s>' % (tag, a, ''.join(kids), tag)
        (stack[-1][2] if stack else root).append(line)

    while pos < n:
        t = u16()
        if t == 0xFFFB:
            pos += 2
            continue
        if t == 0xFFFF:
            if not stack:
                raise Bad('end without element at %x' % (pos - 2))
            close()
            continue
        if t == 0xFFFD:
            length = struct.unpack_from('<I', data, pos)[0]
            pos += 4
            if pos + length > n:
                raise Bad('text past end')
            raw = data[pos:pos + length]
            pos += length
            if stack:
                stack[-1][2].append(escape(raw.rstrip(bytes(1)).decode('utf-8', 'replace')))
            continue
        index, kind = t & 0xFFF, t >> 12
        if index == len(names):
            length = u16()
            names.append(data[pos:pos + length].decode('utf-8', 'replace'))
            pos += length
        elif index > len(names):
            raise Bad('name index %d of %d at %x' % (index, len(names), pos - 2))
        name = names[index]
        if kind == 0:
            if pos + 6 > n:
                raise Bad('truncated element')
            unknown, count = struct.unpack_from('<IH', data, pos)
            pos += 6
            if stats is not None and unknown:
                stats['element_u32_nonzero'] += 1
            stack.append([name, [], [], count])
            continue
        if kind == 1:
            v = str(struct.unpack_from('<q' if wide else '<I', data, pos)[0])
            pos += 8 if wide else 4
        elif kind == 2:
            v = 'true'
        elif kind == 3:
            v = 'false'
        elif kind == 4:
            v = '%.9g' % struct.unpack_from('<d' if wide else '<f', data, pos)[0]
            pos += 8 if wide else 4
        elif kind == 5:
            v = '%g,%g,%g' % struct.unpack_from('<3f', data, pos)
            pos += 12
        elif kind == 6:
            length = u16()
            v = data[pos:pos + length].decode('utf-8', 'replace')
            pos += length
        else:
            raise Bad('value type %d at %x' % (kind, pos - 2))
        if pos > n:
            raise Bad('value past end')
        if stats is not None:
            stats['type%d' % kind] += 1
        if not stack:
            raise Bad('value outside an element')
        top = stack[-1]
        if top[3] > 0:
            top[1].append((name, v))
            top[3] -= 1
        else:
            top[2].append('<%s value=%s/>' % (name, quoteattr(v)))
    if stack:
        raise Bad('%d elements open at the end' % len(stack))
    return '\n'.join(root)


def main():
    archive, tsv, out = sys.argv[1:4]
    os.makedirs(out, exist_ok=True)
    roots, stats, fails, index = collections.Counter(), collections.Counter(), [], []
    with open(archive, 'rb') as f:
        for line in open(tsv, encoding='utf-8'):
            c = line.rstrip('\n').split('\t')
            if len(c) < 6 or c[5] != 'rbf0':
                continue
            off = int(c[0], 16)
            try:
                xml = decode(chain(f, off), stats)
            except Bad as e:
                stats['bad'] += 1
                fails.append('%x %s' % (off, e))
                xml = None
            if not xml:
                index.append((off, '?', '', ''))
                continue
            root = xml[1:min(i for i in (xml.find(' '), xml.find('>'), xml.find('/')) if i > 0)]
            ident = ''
            if xml.find('<Id>') >= 0:
                ident = xml[xml.find('<Id>') + 4:xml.find('</Id>')]
            roots[root] += 1
            open(os.path.join(out, '%x_%s.xml' % (off, root)), 'w', encoding='utf-8').write(xml)
            index.append((off, root, ident, xml[:160].replace('\n', ' ')))
    with open(os.path.join(out, 'index.tsv'), 'w', encoding='utf-8') as w:
        w.write('offset\troot\tid\thead\n')
        for row in index:
            w.write('%x\t%s\t%s\t%s\n' % row)
    print(sum(roots.values()), 'decoded of', len(index), dict(stats))
    print('\n'.join(fails[:10]))
    for r, k in roots.most_common(30):
        print('%5d %s' % (k, r))


if __name__ == '__main__':
    main()
