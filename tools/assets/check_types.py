"""Runs src/assets/types/*.cpp, translated to Python as they stand, over every asset of the game.

    python tools/assets/check_types.py [type ...]           check those types, or all of them
    python tools/assets/check_types.py --show type [id]     print the JSON of one asset (the smallest, or the one of that id)
    python tools/assets/check_types.py --python type        print the translation

Each asset is read from the Xbox's bytes, built back in PC byte order and read again: the two readings must agree, and
every byte that isn't zero must belong to a field. Fields whose values look like another kind of value are listed.
"""
import collections
import glob
import json
import math
import os
import re
import struct
import sys
from multiprocessing import Pool

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bundles

SOURCES = os.path.join(bundles.ROOT, 'src', 'assets')


# ---- C++ to Python, for the plain subset the type files keep to.

TOKEN = re.compile(r'''\s*("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])'|0[xX][0-9a-fA-F]+[uU]?|\d+\.\d*(?:[eE][-+]?\d+)?f?|\d+[uU]?|\w+'''
                   r'''|::|->|\+\+|--|<<=|>>=|<<|>>|<=|>=|==|!=|&&|\|\||\+=|-=|\*=|/=|\|=|&=|.)''', re.S)
TYPES = {'uint8_t', 'int8_t', 'uint16_t', 'int16_t', 'uint32_t', 'int32_t', 'uint64_t', 'int64_t', 'float', 'bool', 'auto',
         'char', 'int', 'size_t', 'std', 'void', 'unsigned'}


class Translator:
    def __init__(self, text):
        text = re.sub(r'//[^\n]*|/\*.*?\*/|^\s*#[^\n]*', ' ', text, flags=re.S | re.M)
        self.t = [m.group(1) for m in TOKEN.finditer(text) if m.group(1).strip()]
        self.i = 0
        self.out = []
        self.structs = {}

    def peek(self, n=0):
        return self.t[self.i + n] if self.i + n < len(self.t) else ''

    def take(self, want=None):
        token = self.peek()
        if want and token != want:
            raise SyntaxError('wanted %r at %r' % (want, ' '.join(self.t[max(0, self.i - 12):self.i + 6])))
        self.i += 1
        return token

    def line(self, depth, text):
        self.out.append('    ' * depth + text)

    def until(self, *ends):
        """Tokens up to one of the ends outside brackets; the end isn't taken."""
        start, level = self.i, 0
        while level or self.peek() not in ends:
            if not self.peek():
                raise SyntaxError('no %s' % (ends,))
            level += {'(': 1, '[': 1, '{': 1, ')': -1, ']': -1, '}': -1}.get(self.take(), 0)
        return self.t[start:self.i]

    def expr(self, tokens):
        level, question = 0, None
        for i, token in enumerate(tokens):
            level += {'(': 1, '[': 1, '{': 1, ')': -1, ']': -1, '}': -1}.get(token, 0)
            if token == '?' and not level:
                question, depth = i, 0
                for j in range(i + 1, len(tokens)):
                    level += {'(': 1, '[': 1, '{': 1, ')': -1, ']': -1, '}': -1}.get(tokens[j], 0)
                    depth += (tokens[j] == '?' and not level)
                    if tokens[j] == ':' and not level:
                        if not depth:
                            return '(%s if %s else %s)' % tuple(map(self.expr, (tokens[i + 1:j], tokens[:i], tokens[j + 1:])))
                        depth -= 1
        out, i = [], 0
        real = any(re.fullmatch(r'\d+\.\d*(e[-+]?\d+)?f?', x) for x in tokens)
        while i < len(tokens):
            token = tokens[i]
            if token in ('(', '[', '{'):
                level, j = 1, i + 1
                while level:
                    level += {'(': 1, '[': 1, '{': 1, ')': -1, ']': -1, '}': -1}.get(tokens[j], 0)
                    j += 1
                inner = tokens[i + 1:j - 1]
                parts, level, start = [], 0, 0
                for k, x in enumerate(inner):
                    level += {'(': 1, '[': 1, '{': 1, ')': -1, ']': -1, '}': -1}.get(x, 0)
                    if x == ',' and not level:
                        parts.append(inner[start:k])
                        start = k + 1
                if inner[start:]:
                    parts.append(inner[start:])
                body = ', '.join(self.expr(p) for p in parts)
                out.append({'(': '(%s)', '[': '[%s]', '{': '[%s]'}[token] % body)
                i = j
                continue
            if token == 'static_cast':
                j = tokens.index('>', i)
                out.append('cast_' + ''.join(tokens[i + 2:j]).replace('const', '').strip())
                i = j + 1
                continue
            if token == 'std' and tokens[i + 1] == '::':
                i += 2
                continue
            if re.fullmatch(r'0[xX][0-9a-fA-F]+[uU]|\d+[uU]', token):
                token = token[:-1]
            elif re.fullmatch(r'\d+\.\d*(e[-+]?\d+)?f', token):
                token = token[:-1]
            out.append({'&&': ' and ', '||': ' or ', '!': ' not ', 'true': 'True', 'false': 'False', 'nullptr': 'None',
                        '->': '.', '::': '.', '/': '/' if real else '//'}.get(token, token))
            i += 1
        text = ''
        for x in out:
            text += ' ' + x if text and (text[-1].isalnum() or text[-1] in '_"') and (x[0].isalnum() or x[0] in '_"') else x
        return text

    def statement(self, depth, step=None):
        token = self.peek()
        if token == '{':
            self.take()
            count = len(self.out)
            while self.peek() != '}':
                self.statement(depth, step)
            self.take()
            if len(self.out) == count:
                self.line(depth, 'pass')
        elif token == 'if':
            self.take()
            word = 'if'
            while True:
                self.take('(')
                condition = self.until(')')
                self.take()
                self.line(depth, '%s %s:' % (word, self.expr(condition)))
                self.statement(depth + 1, step)
                if self.peek() != 'else':
                    break
                self.take()
                if self.peek() == 'if':
                    self.take()
                    word = 'elif'
                    continue
                self.line(depth, 'else:')
                self.statement(depth + 1, step)
                break
        elif token == 'while':
            self.take()
            self.take('(')
            self.line(depth, 'while %s:' % self.expr(self.until(')')))
            self.take()
            self.statement(depth + 1)
        elif token == 'for':
            self.take()
            self.take('(')
            head = self.until(';', ':')
            if self.take() == ':':
                self.line(depth, 'for %s in %s:' % (head[-1], self.expr(self.until(')'))))
                self.take()
                self.statement(depth + 1)
                return
            self.simple(depth, head)
            self.line(depth, 'while %s:' % self.expr(self.until(';')))
            self.take()
            step = self.until(')')
            self.take()
            self.statement(depth + 1, step)
            self.simple(depth + 1, step)
        elif token in ('return', 'break', 'continue'):
            self.take()
            value = self.until(';')
            self.take()
            if token == 'continue' and step:
                self.simple(depth, step)
            self.line(depth, token + (' ' + self.expr(value) if value else ''))
        elif token == ';':
            self.take()
        else:
            tokens = self.until(';')
            self.take()
            self.simple(depth, tokens)

    def simple(self, depth, tokens):
        """A declaration, an assignment or a call."""
        for op in ('=', '+=', '-=', '*=', '/=', '|=', '&=', '<<=', '>>='):
            level = 0
            for i, token in enumerate(tokens):
                level += {'(': 1, '[': 1, '{': 1, ')': -1, ']': -1, '}': -1}.get(token, 0)
                if token == op and not level:
                    left = tokens[:i]
                    if left[-1] == ']' and left[0] in ('const', 'constexpr', 'static') + tuple(TYPES) + tuple(self.structs):
                        left = left[:left.index('[')]
                    declared = len(left) > 1 and left[-2] not in ('.', '->', '::') and left[-1] != ']'
                    name = left[-1] if declared else self.expr(left)
                    value = self.expr(tokens[i + 1:])
                    kind = next((x for x in left[:-1] if x in self.structs), None) if declared else None
                    if kind:
                        many = tokens[i - 1] == ']'
                        value = ('[%s(*x) for x in %s]' if many else '%s(*%s)') % (kind, value)
                    elif declared:
                        cast = next((x for x in left[:-1] if x.endswith('_t')), None)
                        if cast and tokens[i - 1] != ']':
                            value = 'cast_%s(%s)' % (cast, value)
                    self.line(depth, '%s %s %s' % (name, '//=' if op == '/=' else op, value))
                    return
        if tokens[0] in ('++', '--') or tokens[-1] in ('++', '--'):
            op = tokens[0] if tokens[0] in ('++', '--') else tokens[-1]
            self.line(depth, '%s %s= 1' % (self.expr([x for x in tokens if x != op]), op[0]))
        elif len(tokens) == 2 and tokens[0] in TYPES:
            self.line(depth, tokens[1] + ' = 0')
        elif tokens[0] == 'static_assert':
            pass
        else:
            self.line(depth, self.expr(tokens))

    def run(self):
        while self.peek():
            token = self.peek()
            if token == 'namespace':
                self.until('{')
                self.take()
            elif token in ('}', ';'):
                self.take()
            elif token == 'using' or token == 'static_assert':
                self.until(';')
                self.take()
            elif token == 'struct':
                self.take()
                name = self.take()
                self.take('{')
                fields = []
                while self.peek() != '}':
                    field = self.until(';')
                    self.take()
                    default = self.expr(field[field.index('=') + 1:]) if '=' in field else None
                    if '=' in field:
                        field = field[:field.index('=')]
                    field = field[:field.index(')')] if '(' in field and field[1] == '(' else field
                    fields.append((field[-1], default))
                self.take()
                self.take(';')
                self.structs[name] = fields
                self.line(0, '%s = record(%r, %r)' % (name, name, fields))
            else:
                start = self.i
                head = self.until(';', '=', '(')
                if self.peek() == '(':
                    self.take()
                    arguments = self.until(')')
                    self.take()
                    names = [a[-1] for a in split(arguments)]
                    if self.peek() == ';':
                        self.take()
                        continue
                    self.line(0, 'def %s(%s):' % (head[-1], ', '.join(names)))
                    self.statement(1)
                else:
                    self.i = start
                    self.simple(0, self.until(';'))
                    self.take()
        return '\n'.join(self.out) + '\n'


def split(tokens):
    parts, start = [], 0
    for i, token in enumerate(tokens + [',']):
        if token == ',':
            if tokens[start:i]:
                parts.append(tokens[start:i])
            start = i + 1
    return parts


def record(name, fields):
    kind = collections.namedtuple(name, [f for f, _ in fields])
    count = sum(d is None for _, d in fields)
    kind.__new__.__defaults__ = tuple(None if d is None else eval(d, dict(vars_of_casts())) for _, d in fields[count:])
    return kind


def vars_of_casts():
    out = {'float': float, 'cast_float': float, 'cast_bool': bool, 'cast_int': int, 'cast_char': lambda x: x, 'string_view': str, 'string': str}
    for bits in (8, 16, 32, 64):
        out['cast_uint%d_t' % bits] = lambda x, m=(1 << bits) - 1: int(x) & m
        out['cast_int%d_t' % bits] = lambda x, b=bits: (int(x) + (1 << b - 1)) % (1 << b) - (1 << b - 1)
    out['cast_size_t'] = out['cast_uint64_t']
    return out


def source(path, seen):
    """A file with the headers of src/assets/types it includes in place of the #include lines, each once."""
    seen.add(path)
    def header(match):
        name = os.path.join(SOURCES, 'types', match.group(1))
        return '' if name in seen else source(name, seen)
    return re.sub(r'^#include "assets/types/(\w+\.h)"', header, open(path, encoding='utf8').read(), flags=re.M)


def translate(paths):
    """The files of one type as one module; each keeps its own unnamed namespace in C++, so here no name may repeat."""
    seen = set()
    code = Translator('\n'.join(source(path, seen) for path in paths)).run()
    names = collections.Counter(re.findall(r'^(?:def )?(\w+)(?=\(.*\):$| = )', code, re.M))
    twice = sorted(name for name, count in names.items() if count > 1)
    if twice:
        raise SystemExit('%s: more than one %s' % (os.path.basename(paths[0]), ', '.join(twice)))
    # The functions first: a table may name one that only a later file defines.
    blocks = re.findall(r'^\S.*\n(?: .*\n)*', code, re.M)
    return ''.join(sorted(blocks, key=lambda block: not block.startswith('def ')))


def registry():
    """{type name: (visitor name, its files)} of record_types.cpp: the file of the visitor, then <that file>_*.cpp."""
    text = open(os.path.join(SOURCES, 'record_types.cpp'), encoding='utf8').read()
    visitors = dict(re.findall(r'\{"(\w+)", \d+, (\w+)\}', text))
    out = {}
    for path in sorted(glob.glob(os.path.join(SOURCES, 'types', '*.cpp'))):
        code = open(path, encoding='utf8').read()
        for name, visitor in visitors.items():
            if re.search(r'^void %s\(Codec& c, uint32_t at\)\s*\{' % visitor, code, re.M):
                out[name] = visitor, [path] + sorted(glob.glob(path[:-len('.cpp')] + '_*.cpp'))
    missing = set(visitors) - set(out)
    if missing:
        raise SystemExit('no visitor found for ' + ', '.join(sorted(missing)))
    return out


# ---- The codec, as src/assets/codec.cpp.

class Problem(Exception):
    pass


NONE = object()


class Codec:
    """doc None: reads the asset into self.doc. Otherwise builds self.blob from doc, little endian."""

    def __init__(self, asset, doc=None, little=False, seen=None, aid=0):
        self.asset, self.reading, self.order, self.seen = asset, doc is None, '<' if little else '>', seen
        self.path, self.aid = [], aid
        if self.reading:
            self.size = len(asset.region(0))
            self.visited = bytearray(self.size)
            self.doc = {}
            self.levels = [self.doc]
        else:
            self.size, self.blob, self.pointers = asset, bytearray(asset), []
            self.levels = [doc]

    def Reading(self): return self.reading
    def Id(self): return self.aid
    def Size(self): return self.size
    def Ok(self): return True
    def Fail(self, why): raise Problem('%s: %s' % ('.'.join(self.path) or 'the asset', why))

    def input(self, at, count):
        region, offset = at >> 28, at & 0xFFFFFFF
        data = self.asset.region(region)
        if offset + count > len(data):
            self.Fail('%d bytes at +0x%X of part %d run past its %d' % (count, offset, region, len(data)))
        if not region:
            self.visited[offset:offset + count] = b'\1' * count
        return data[offset:offset + count]

    def put(self, name, value):
        level = self.levels[-1]
        if name in level:
            self.Fail('"%s" twice in one record' % name)
        level[name] = value

    def get(self, name):
        if name not in self.levels[-1]:
            self.Fail('no "%s"' % name)
        return self.levels[-1][name]

    def word(self, name, at, code, kind, value=NONE):
        count = struct.calcsize(code)
        if self.reading:
            data = self.input(at, count)
            value = struct.unpack(self.order + code, data)[0]
            if self.seen is not None:
                self.seen['.'.join(self.path + [name]), kind].append(data if self.order == '>' else data[::-1])
            if kind == 'aid':
                return value, '0x%08x' % value if value else None
            if kind == 'f32' and not math.isfinite(value):
                return value, '0x' + data.hex()
            return value, value
        if kind == 'aid':
            value = int(value, 16) if value else 0
        elif isinstance(value, str):
            value = struct.unpack('>f', bytes.fromhex(value[2:]))[0]
        struct.pack_into('<' + code, self.blob, at, value)
        return value, None

    def scalar(self, name, at, code, kind):
        if self.reading:
            value, shown = self.word(name, at, code, kind)
            self.put(name, shown)
            return value
        return self.word(name, at, code, kind, self.get(name))[0]

    def scalars(self, name, at, count, code, kind):
        step = struct.calcsize(code)
        if self.reading:
            if count * step > len(self.asset.region(at >> 28)):
                self.Fail('"%s": %d values run past the part' % (name, count))
            self.put(name, [self.word(name, at + i * step, code, kind)[1] for i in range(count)])
            return
        values = self.get(name)
        if len(values) != count:
            self.Fail('"%s" holds %d values, not %d' % (name, len(values), count))
        for i, value in enumerate(values):
            self.word(name, at + i * step, code, kind, value)

    def Bits(self, name, at, shift, count):
        mask = (1 << count) - 1
        if self.reading:
            value = struct.unpack(self.order + 'I', self.input(at, 4))[0] >> shift & mask
            self.put(name, value)
            return value
        value = self.get(name)
        if not 0 <= value <= mask:
            self.Fail('"%s" doesn\'t fit %d bits' % (name, count))
        struct.pack_into('<I', self.blob, at, struct.unpack_from('<I', self.blob, at)[0] | value << shift)
        return value

    def U8(self, name, at): return self.scalar(name, at, 'B', 'u8')
    def I8(self, name, at): return self.scalar(name, at, 'b', 'i8')
    def U16(self, name, at): return self.scalar(name, at, 'H', 'u16')
    def I16(self, name, at): return self.scalar(name, at, 'h', 'i16')
    def U32(self, name, at): return self.scalar(name, at, 'I', 'u32')
    def I32(self, name, at): return self.scalar(name, at, 'i', 'i32')
    def F32(self, name, at): return self.scalar(name, at, 'f', 'f32')
    def Aid(self, name, at): return self.scalar(name, at, 'I', 'aid')
    def U8s(self, name, at, count): self.scalars(name, at, count, 'B', 'u8')
    def I8s(self, name, at, count): self.scalars(name, at, count, 'b', 'i8')
    def U16s(self, name, at, count): self.scalars(name, at, count, 'H', 'u16')
    def I16s(self, name, at, count): self.scalars(name, at, count, 'h', 'i16')
    def U32s(self, name, at, count): self.scalars(name, at, count, 'I', 'u32')
    def I32s(self, name, at, count): self.scalars(name, at, count, 'i', 'i32')
    def F32s(self, name, at, count): self.scalars(name, at, count, 'f', 'f32')
    def Aids(self, name, at, count): self.scalars(name, at, count, 'I', 'aid')

    def Text(self, name, at, count):
        if self.reading:
            data = bytes(self.input(at, count))
            text = data.split(b'\0')[0]
            clean = all(0x20 <= b < 0x7F for b in text) and not any(data[len(text):])
            if self.seen is not None:
                self.seen['.'.join(self.path + [name]), 'text' if clean else 'unclean text'].append(data)
            self.put(name, text.decode('latin1') if clean else {'bytes': data.hex()})
            return text.decode('latin1')
        value = self.get(name)
        data = bytes.fromhex(value['bytes']) if isinstance(value, dict) else value.encode('latin1')
        self.blob[at:at + len(data)] = data
        return data.split(b'\0')[0].decode('latin1')

    def Bytes(self, name, at, count):
        if self.reading:
            data = bytes(self.input(at, count))
            if self.seen is not None:
                self.seen['.'.join(self.path + [name]), 'bytes'].append(data[:64])
            self.put(name, data.hex())
        else:
            self.blob[at:at + count] = bytes.fromhex(self.get(name))

    def BeginRecord(self, name):
        if self.reading:
            self.put(name, {})
        self.levels.append(self.get(name))
        self.path.append(name)

    def EndRecord(self):
        self.levels.pop()
        self.path.pop()

    def BeginList(self, name):
        if self.reading:
            self.put(name, [])
        self.levels.append([self.get(name), 0])
        self.path.append(name)

    def BeginItem(self):
        items = self.levels[-1]
        if self.reading:
            items[0].append({})
        elif items[1] >= len(items[0]):
            self.Fail('the list ends after %d items' % len(items[0]))
        self.levels.append(items[0][items[1]])
        items[1] += 1

    def EndItem(self):
        self.levels.pop()

    def EndList(self):
        items, count = self.levels.pop()
        if len(items) != count:
            self.Fail('the list holds %d items, not %d' % (len(items), count))
        self.path.pop()

    def Record(self, name, at, visit):
        self.BeginRecord(name)
        visit(self, at)
        self.EndRecord()

    def List(self, name, at, count, stride, visit):
        if self.reading and count * stride > len(self.asset.region(at >> 28)):
            self.Fail('"%s": %d records of %d bytes run past the part' % (name, count, stride))
        self.BeginList(name)
        for i in range(count):
            self.BeginItem()
            visit(self, at + i * stride)
            self.EndItem()
        self.EndList()

    def pointer(self, name, slot, count):
        if self.reading:
            data = self.input(slot, 4)
            target = self.asset.pointer(slot >> 28, slot & 0xFFFFFFF)
            if not target:
                if any(data):
                    self.Fail('"%s" holds a value but isn\'t a pointer' % name)
                self.put(name, None)
                return 0
            if target == (0, 0):
                self.Fail('"%s" points at the asset\'s start' % name)
            return target[0] << 28 | target[1]
        if self.get(name) is None:
            return 0
        at = len(self.blob) + 15 & ~15
        self.blob.extend(bytes(at + count - len(self.blob)))
        struct.pack_into('<I', self.blob, slot, at)
        self.pointers.append(slot)
        return at

    def BeginPointer(self, name, slot, count): return self.pointer(name, slot, count)

    def PointerRecord(self, name, slot, count, visit):
        at = self.pointer(name, slot, count)
        if at:
            self.Record(name, at, visit)

    def PointerList(self, name, slot, count, stride, visit):
        at = self.pointer(name, slot, count * stride)
        if at:
            self.List(name, at, count, stride, visit)

    def pointed(self, name, slot, count, code, kind):
        at = self.pointer(name, slot, count * struct.calcsize(code))
        if at:
            self.scalars(name, at, count, code, kind)

    def PointerU8s(self, name, slot, count): self.pointed(name, slot, count, 'B', 'u8')
    def PointerU16s(self, name, slot, count): self.pointed(name, slot, count, 'H', 'u16')
    def PointerU32s(self, name, slot, count): self.pointed(name, slot, count, 'I', 'u32')
    def PointerF32s(self, name, slot, count): self.pointed(name, slot, count, 'f', 'f32')
    def PointerAids(self, name, slot, count): self.pointed(name, slot, count, 'I', 'aid')

    def PointerText(self, name, slot):
        if self.reading:
            at = self.pointer(name, slot, 0)
            if at:
                data = self.asset.region(at >> 28)
                offset = at & 0xFFFFFFF
                text = bytes(self.input(at, data.index(b'\0', offset) + 1 - offset))[:-1]
                if not all(0x20 <= b < 0x7F for b in text):
                    self.Fail('"%s" isn\'t plain text' % name)
                self.put(name, text.decode())
            return
        text = self.get(name)
        if text is not None:
            at = self.pointer(name, slot, len(text) + 1)
            self.blob[at:at + len(text)] = text.encode()

    def unvisited(self):
        data = self.asset.region(0)
        return [i for i in range(self.size) if not self.visited[i] and data[i]]


class Built:
    """A built record as an asset to read again."""

    def __init__(self, blob, pointers, size):
        self.blob, self.slots, self.size = bytes(blob), set(pointers), size

    def region(self, index):
        return self.blob if index else self.blob[:self.size]

    def pointer(self, region, offset):
        if offset not in self.slots:
            return None
        return 1, struct.unpack_from('<I', self.blob, offset)[0]


# ---- The checks.

def visitor_of(entry):
    name, paths = entry
    space = dict(vars_of_casts(), record=record)
    exec(compile(translate(paths), paths[0], 'exec'), space)
    return space[name]


def check(job):
    path, wanted, entries = job
    visitors = {name: visitor_of(entry) for name, entry in entries.items()}
    results = []
    for aid, make in bundles.assets_of(path):
        name = bundles.type_of(aid)
        if name not in visitors or aid not in wanted:
            continue
        wanted.discard(aid)
        seen, problem = collections.defaultdict(list), ''
        try:
            asset = make()
            first = Codec(asset, seen=seen, aid=aid)
            visitors[name](first, 0)
            loose = first.unvisited()
            if loose:
                raise Problem('%d bytes no field holds, the first at +0x%X (0x%02x) of 0x%X' % (len(loose), loose[0], asset.region(0)[loose[0]], first.size))
            build = Codec(first.size, doc=json.loads(json.dumps(first.doc)), aid=aid)
            visitors[name](build, 0)
            again = Codec(Built(build.blob, build.pointers, first.size), little=True, aid=aid)
            visitors[name](again, 0)
            if json.dumps(again.doc) != json.dumps(first.doc):
                raise Problem('the built record reads back differently')
        except Problem as e:
            problem = str(e)
        except (struct.error, IndexError, KeyError, ValueError, TypeError, OverflowError) as e:
            problem = '%s: %s' % (type(e).__name__, e)
        facts = {}
        for key, values in seen.items():
            facts[key] = (len(values), collections.Counter(values).most_common(40))
        results.append((name, aid, len(asset.raw), problem, facts))
    return results


def looks(kind, values, ids):
    """What a field's values look like when it isn't what the field says."""
    words = [(v, n) for v, n in values if any(v)]
    total = sum(n for _, n in words)
    if not total or len(values[0][0]) != 4 or kind not in ('u32', 'i32', 'f32', 'aid'):
        return ''
    def share(test):
        return sum(n for v, n in words if test(v)) / total
    def is_float(v):
        return 1e-4 < abs(struct.unpack('>f', v)[0]) < 1e6
    if kind != 'aid' and share(lambda v: v.hex() in ids) > 0.9:
        return 'asset ids'
    if share(lambda v: all(0x20 <= b < 0x7F for b in v)) > 0.9:
        return 'text'
    if kind in ('u32', 'i32') and share(is_float) > 0.9:
        return 'floats'
    if kind == 'f32' and share(lambda v: v[0] == 0 or struct.unpack('>f', v)[0] != struct.unpack('>f', v)[0] or v.hex() == 'ffffffff') > 0.5:
        return 'whole numbers'
    if kind == 'aid' and share(lambda v: v.hex() in ids) < 0.1:
        return 'not asset ids'
    if kind in ('u32', 'i32') and share(lambda v: not v[3] and not v[2] and v[1] | v[0]) > 0.9:
        return 'two halves or bytes'
    return ''


def main(arguments):
    entries = registry()
    if arguments[:1] == ['--python']:
        print(translate(entries[arguments[1]][1]))
        return
    index = bundles.index()
    if arguments[:1] == ['--show']:
        name = arguments[1]
        aid = int(arguments[2], 16) if len(arguments) > 2 else None
        best = None
        for path, aids in index.items():
            wanted = {a for a in aids if bundles.type_of(a) == name and aid in (None, a)}
            for a, make in bundles.assets_of(path) if wanted else ():
                if a in wanted:
                    asset = make()
                    if best is None or len(asset.raw) < len(best.raw):
                        best = asset
            if best and aid:
                break
        codec = Codec(best, aid=best.aid)
        print('0x%08x, %d bytes' % (best.aid, len(best.raw)))
        try:
            visitor_of(entries[name])(codec, 0)
        except Problem as e:
            print(e)
        print(json.dumps(codec.doc, indent=1))
        return

    names = arguments or sorted(entries)
    unknown = [n for n in names if n not in entries]
    if unknown:
        raise SystemExit('not in record_types.cpp: ' + ', '.join(unknown))
    chosen = {n: entries[n] for n in names}
    jobs = []
    for path, aids in index.items():
        wanted = {a for a in aids if bundles.type_of(a) in chosen}
        if wanted:
            jobs.append((path, wanted, chosen))
    ids = {'%08x' % a for aids in index.values() for a in aids}
    with Pool(bundles.JOBS) as pool:
        results = [r for part in pool.imap_unordered(check, jobs) for r in part]
    for name in names:
        mine = [r for r in results if r[0] == name]
        bad = [r for r in mine if r[3]]
        print('%-22s %5d assets, %d with problems' % (name, len(mine), len(bad)))
        for (why, count) in collections.Counter(re.sub(r'0x[0-9A-Fa-f]+|\d+', '#', r[3]) for r in bad).most_common(8):
            example = min((r for r in bad if re.sub(r'0x[0-9A-Fa-f]+|\d+', '#', r[3]) == why), key=lambda r: r[2])
            print('    %5d  0x%08x: %s' % (count, example[1], example[3]))
        fields = collections.defaultdict(collections.Counter)
        for r in mine:
            for key, (_, common) in r[4].items():
                fields[key].update(dict(common))
        for (path, kind), values in sorted(fields.items()):
            guess = 'unclean' if kind == 'unclean text' else looks(kind, values.most_common(), ids)
            if guess:
                examples = ' '.join(v[:16].hex() for v, _ in values.most_common(4) if any(v))
                print('      ? %s (%s) looks like %s: %s' % (path, kind, guess, examples))


if __name__ == '__main__':
    main(sys.argv[1:])
