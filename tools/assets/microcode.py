"""Runs the Xbox 360's shader microcode as the hardware would, one instruction after the other, straight from its words.

It shares nothing with install/shader_code.cpp, so that check_model.py doesn't repeat its mistakes. The World given to run()
has everything from outside the shader: constants, vertices, textures.
"""
import collections
import ctypes
import math
import struct

VECTOR = ('add mul max min seq sgt sge sne frc trunc floor mad cndeq cndge cndgt dp4 dp3 dp2add cube max4 setp_eq_push setp_ne_push '
          'setp_gt_push setp_ge_push kill_eq kill_gt kill_ge kill_ne dst maxa op30 op31').split()
SCALAR = ('adds adds_prev muls muls_prev muls_prev2 maxs mins seqs sgts sges snes frcs truncs floors exp logc log rcpc rcpf rcp rsqc '
          'rsqf rsq maxas maxasf subs subs_prev setp_eq setp_ne setp_gt setp_ge setp_inv setp_pop setp_clr setp_rstr kills_eq kills_gt '
          'kills_ge kills_ne kills_one sqrt op41 mulsc mulsc addsc addsc subsc subsc sin cos retain_prev').split()
FLOW = 'nop exec exece cexec cexece pexec pexece loop endloop call ret jmp alloc cexec_clean cexece_clean vfetche'.split()
EXECS = {1, 2, 3, 4, 5, 6, 13, 14}
NAN, INF = float('nan'), float('inf')
FLOAT_MAX = struct.unpack('>f', b'\x7f\x7f\xff\xff')[0]


def f32(x):
    return ctypes.c_float(x).value


class Container:
    """A shader's header, literals and microcode words."""

    def __init__(self, data):
        half = lambda at: struct.unpack_from('>H', data, at)[0]
        word = lambda at: struct.unpack_from('>I', data, at)[0]
        self.flags, self.header, _ = struct.unpack_from('>3I', data)
        self.vertex, self.bound = self.flags & 1, bool(self.flags & 0x40)
        program = word(0x18)
        offset, size = word(program), word(program + 4)
        self.words = struct.unpack_from('>%dI' % (size // 4), data, self.header + offset)
        self.literals, self.loops, self.elements = {}, {}, {}
        at = word(0x14)
        if at:
            at += 0x14
            while half(at + 2):
                first, count, where = half(at) & 255, half(at + 2), word(at + 4)
                for i in range(count // 4):
                    self.literals[first + i] = struct.unpack_from('>4f', data, self.header + where + 16 * i)
                at += 8
            at += 4
            while half(at + 2):
                for i in range(half(at + 2)):
                    self.loops[(half(at) - 0x2320) // 4 + i] = word(at + 4 + 4 * i)
                at += 4 + 4 * half(at + 2)
        count = word(program + 0x14) >> 5 & 31
        self.generated = self.generates_position = 0
        if self.vertex:
            skip, elements, _ = struct.unpack_from('>3I', data, program + 0x18)
            at = program + 0x24 + 4 * skip
            for x in struct.unpack_from('>%dI' % elements, data, at):
                self.elements[x & 0xFFF] = x >> 12 & 15, x >> 16 & 15
            at += 4 * elements
        else:
            self.generated, self.generates_position = word(program + 0xC) >> 8 & 255, word(program + 0xC) >> 1 & 1
            at = program + 0x20
        # (usage, index), the register or export, the mask
        self.interpolators = [((x >> 4 & 15, x & 15), x >> 8 & 15, x >> 12 & 15) for x in struct.unpack_from('>%dI' % count, data, at)]
        self.flow = []
        end = len(self.words) // 3
        for i in range(end):
            if i >= end:
                break
            a, b, c = self.words[3 * i:3 * i + 3]
            for pair in ((a, b & 0xFFFF), (b >> 16 | (c & 0xFFFF) << 16, c >> 16)):
                self.flow.append(pair)
                if pair[1] >> 12 in EXECS and pair[0] >> 12 & 7:
                    end = min(end, pair[0] & 0xFFF)

    def instruction(self, at):
        return self.words[3 * at:3 * at + 3]


def signed(x, bits):
    return x - (1 << bits) if x >> bits - 1 else x


# ---- Arithmetic.

def mul(a, b):
    return 0.0 if a == 0 or b == 0 else f32(a * b)


def add(a, b):
    return f32(a + b)


def saturate(x):
    return 0.0 if not x > 0 else 1.0 if x > 1 else x


def whole(x, how):
    return x if math.isinf(x) or math.isnan(x) else math.copysign(float(how(x)), x)


def fraction(x):
    return NAN if math.isinf(x) or math.isnan(x) else f32(x - math.floor(x))


def reciprocal(x):
    return NAN if x != x else math.copysign(INF, x) if x == 0 else f32(1 / x)


def root(x):
    return NAN if x != x or x < 0 else x if x == 0 or x == INF else f32(math.sqrt(x))


def reciprocal_root(x):
    return NAN if x != x or x < 0 else math.copysign(INF, x) if x == 0 else 0.0 if x == INF else f32(1 / math.sqrt(x))


def power_of_two(x):
    return NAN if x != x else INF if x >= 128 else 0.0 if x < -160 else f32(2.0 ** x)


def logarithm(x):
    return NAN if x != x or x < 0 else -INF if x == 0 else INF if x == INF else f32(math.log2(x))


def clamped(x):
    return math.copysign(FLOAT_MAX, x) if math.isinf(x) else x


def dropped(x):
    return math.copysign(0.0, x) if math.isinf(x) else x


def turn(x, function):
    return NAN if math.isinf(x) or math.isnan(x) else f32(function(x))


def cube(v):
    """The face an operand pair zzxy, yxzz selects: its T, S, twice the major axis and its number, by D3D's face table."""
    x, y, z = v
    faces = [(x, 0, -y, -z), (-x, 1, -y, z), (y, 2, z, x), (-y, 3, -z, x), (z, 4, -y, x), (-z, 5, -y, -x)]
    if abs(z) >= abs(x) and abs(z) >= abs(y):
        major, face, t, s = faces[5] if z < 0 else faces[4]
    elif abs(y) >= abs(x):
        major, face, t, s = faces[3] if y < 0 else faces[2]
    else:
        major, face, t, s = faces[1] if x < 0 else faces[0]
    return t, s, f32(2 * (major if face % 2 == 0 else -major)), float(face)


def cube_direction(s, t, face):
    """The direction whose cube() gave s and t, after the division by |z| and the 1.5 every shader adds."""
    s, t = f32(f32(s * 2) - 3), f32(f32(t * 2) - 3)
    if not 0 <= face < 6:
        face = 5 if face >= 5 else 0
    return ((1.0, -t, -s), (-1.0, -t, s), (s, 1.0, t), (s, -1.0, -t), (s, -t, 1.0), (-s, -t, -1.0))[int(face)]


COMPARE = {'eq': lambda a, b: a == b, 'gt': lambda a, b: a > b, 'ge': lambda a, b: a >= b, 'ne': lambda a, b: a != b}


class Problem(Exception):
    pass


class Run:
    """One vertex or pixel."""

    def __init__(self, code, world):
        self.code, self.world = code, world
        self.r = collections.defaultdict(lambda: [0.0] * 4)
        self.predicate = False
        self.previous, self.a0, self.lod = 0.0, 0, 0.0
        self.exports, self.killed = {}, False
        self.memory, self.memory_open = [], False
        self.full = None
        for number, value in world.registers(code).items():
            self.r[number] = list(value)

    def go(self):
        code, at, loops, steps = self.code, 0, [], 0
        while at < len(code.flow):
            low, high = code.flow[at]
            op = high >> 12
            steps += 1
            if steps > 5000:
                raise Problem('it never ends')
            if op in EXECS:
                wanted = bool(high >> 10 & 1)
                if op in (1, 2):
                    runs = True
                elif op in (5, 6):
                    runs = self.predicate == wanted
                else:
                    runs = self.world.bools[high >> 2 & 255] == wanted
                if runs:
                    for i in range(low >> 12 & 7):
                        words = code.instruction((low & 0xFFF) + i)
                        if low >> 16 + 2 * i & 1:
                            self.fetch(words, (low & 0xFFF) + i)
                        else:
                            self.alu(words)
                    if op in (2, 4, 6, 14):
                        break
            elif op == 7:
                count = code.loops[low >> 16 & 31] & 255
                if count:
                    loops.append(count)
                else:
                    at = low & 0x1FFF
                    continue
            elif op == 8:
                loops[-1] -= 1
                if loops[-1]:
                    at = low & 0x1FFF
                    continue
                loops.pop()
            elif op == 11:
                wanted = bool(high >> 10 & 1)
                if low >> 13 & 1 or (self.predicate if low >> 14 & 1 else self.world.bools[high >> 2 & 255]) == wanted:
                    at = low & 0x1FFF
                    continue
            elif op == 12:
                self.finish_memory()
                self.memory_open = high >> 9 & 3 == 3
            elif op:
                raise Problem('control flow ' + FLOW[op])
            at += 1
        self.finish_memory()
        return self

    # ---- ALU.

    def constant(self, number, relative):
        if relative:
            return self.world.constant(self.a0 + number)
        return self.code.literals.get(number) or self.world.constant(number)

    def operand(self, words, which, constants_before):
        first, second, third = words
        number, swizzle = third >> 16 - 8 * which & 255, second >> 16 - 8 * which & 255
        if third >> 31 - which & 1:
            value, absolute = self.r[number & 63], number >> 7
        else:
            value, absolute = self.constant(number, second >> (30 if constants_before else 31) & 1), first >> 7 & 1
        value = [value[(swizzle >> 2 * lane) + lane & 3] for lane in range(4)]
        if absolute:
            value = [abs(x) for x in value]
        return [-x for x in value] if second >> 26 - which & 1 else value

    def alu(self, words):
        first, second, third = words
        if second >> 28 & 1 and self.predicate != bool(second >> 27 & 1):
            return
        is_constant = [not third >> 31 - i & 1 for i in range(3)]
        operands = [self.operand(words, i, any(is_constant[:i])) for i in range(3)]
        scalar_op = SCALAR[first >> 26]
        a, b = operands[2][3], operands[2][0]
        if scalar_op in ('mulsc', 'addsc', 'subsc'):
            constant = self.constant(third & 255, second >> (30 if any(is_constant[:2]) else 31) & 1)
            a = constant[(second >> 6) + 3 & 3]
            b = self.r[(second & 0x3C) + (first >> 26 & 1) + 2 * (third >> 29 & 1)][second & 3]
            if first >> 7 & 1:
                a, b = abs(a), abs(b)
            if second >> 24 & 1:
                a, b = -a, -b
        exports, vector_mask, scalar_mask = first >> 15 & 1, first >> 16 & 15, first >> 20 & 15
        predicate, a0 = self.predicate, self.a0
        vector, predicate, a0 = self.vector(VECTOR[third >> 24 & 31], operands, predicate, a0)
        scalar, predicate, a0 = self.scalar(scalar_op, a, b, predicate, a0)
        if first >> 24 & 1:
            vector = [saturate(x) for x in vector]
        if first >> 25 & 1:
            scalar = saturate(scalar)
        self.predicate, self.a0, self.previous = predicate, a0, scalar
        if not exports:
            for lane in range(4):
                if vector_mask >> lane & 1:
                    self.r[first & 63][lane] = vector[lane]
                if scalar_mask >> lane & 1:
                    self.r[first >> 8 & 63][lane] = scalar
            return
        to = self.exports.setdefault(first & 63, {})
        for lane in range(4):
            if vector_mask & scalar_mask & 1 << lane:
                to[lane] = 1.0
            elif vector_mask >> lane & 1:
                to[lane] = vector[lane]
            elif scalar_mask >> lane & 1:
                to[lane] = scalar
            elif first >> 14 & 1:
                to[lane] = 0.0

    def vector(self, op, operands, predicate, a0):
        a, b, c = operands
        each = range(4)
        if op == 'add':
            out = [add(a[i], b[i]) for i in each]
        elif op == 'mul':
            out = [mul(a[i], b[i]) for i in each]
        elif op == 'mad':
            out = [add(mul(a[i], b[i]), c[i]) for i in each]
        elif op == 'max':
            out = [a[i] if a[i] >= b[i] else b[i] for i in each]
        elif op == 'min':
            out = [a[i] if a[i] < b[i] else b[i] for i in each]
        elif op in ('seq', 'sgt', 'sge', 'sne'):
            out = [float(COMPARE[op[1:]](a[i], b[i])) for i in each]
        elif op == 'frc':
            out = [fraction(x) for x in a]
        elif op == 'trunc':
            out = [whole(x, math.trunc) for x in a]
        elif op == 'floor':
            out = [whole(x, math.floor) for x in a]
        elif op in ('cndeq', 'cndge', 'cndgt'):
            out = [b[i] if COMPARE[op[3:]](a[i], 0) else c[i] for i in each]
        elif op == 'dp4':
            out = [add(add(add(mul(a[3], b[3]), mul(a[2], b[2])), mul(a[1], b[1])), mul(a[0], b[0]))] * 4
        elif op == 'dp3':
            out = [add(add(mul(a[2], b[2]), mul(a[1], b[1])), mul(a[0], b[0]))] * 4
        elif op == 'dp2add':
            out = [add(add(mul(a[1], b[1]), c[0]), mul(a[0], b[0]))] * 4
        elif op == 'cube':
            z, _, x, y = a
            same = lambda p, q: p == q or p != p and q != q
            if not all(map(same, (a[1], b[0], b[1], b[2], b[3]), (z, y, x, z, z))):
                raise Problem('a cube with other operands')
            out = list(cube((x, y, z)))
        elif op == 'max4':
            best = a[0]
            for x in a[1:]:
                best = best if best >= x else x
            out = [best] * 4
        elif op.startswith('setp'):
            predicate = a[3] == 0 and COMPARE[op[5:7]](b[3], 0)
            out = [0.0 if predicate else add(a[0], 1)] * 4
        elif op.startswith('kill'):
            hit = any(COMPARE[op[5:]](a[i], b[i]) for i in each)
            self.killed |= hit
            out = [float(hit)] * 4
        elif op == 'maxa':
            a0 = self.address(a[3], 0.5)
            out = [a[i] if a[i] >= b[i] else b[i] for i in each]
        else:
            raise Problem(op)
        return out, predicate, a0

    @staticmethod
    def address(x, half):
        x = whole(add(x, half), math.floor) if half else whole(x, math.floor)
        return int(x) if -256 <= x <= 255 else -256

    def scalar(self, op, a, b, predicate, a0):
        previous = self.previous
        if op in ('adds', 'addsc'):
            out = add(a, b)
        elif op == 'adds_prev':
            out = add(a, previous)
        elif op in ('muls', 'mulsc'):
            out = mul(a, b)
        elif op == 'muls_prev':
            out = mul(a, previous)
        elif op in ('subs', 'subsc'):
            out = add(a, -b)
        elif op == 'subs_prev':
            out = add(a, -previous)
        elif op in ('maxs', 'maxas', 'maxasf'):
            out = a if a >= b else b
            if op != 'maxs':
                a0 = self.address(a, 0.5 if op == 'maxas' else 0)
        elif op == 'mins':
            out = a if a < b else b
        elif op in ('sgts', 'sges', 'snes'):
            out = float(COMPARE[op[1:3]](a, 0))
        elif op == 'frcs':
            out = fraction(a)
        elif op == 'truncs':
            out = whole(a, math.trunc)
        elif op == 'floors':
            out = whole(a, math.floor)
        elif op == 'exp':
            out = power_of_two(a)
        elif op == 'log':
            out = logarithm(a)
        elif op == 'logc':
            out = logarithm(a)
            out = -FLOAT_MAX if out == -INF else out
        elif op[:3] == 'rcp':
            out = {'': float, 'c': clamped, 'f': dropped}[op[3:]](reciprocal(a))
        elif op[:3] == 'rsq':
            out = {'': float, 'c': clamped, 'f': dropped}[op[3:]](reciprocal_root(a))
        elif op == 'sqrt':
            out = root(a)
        elif op == 'sin':
            out = turn(a, math.sin)
        elif op == 'cos':
            out = turn(a, math.cos)
        elif op in ('setp_eq', 'setp_ne', 'setp_gt', 'setp_ge'):
            predicate = COMPARE[op[5:]](a, 0)
            out = 0.0 if predicate else 1.0
        elif op == 'setp_inv':
            predicate = a == 1
            out = 0.0 if a == 1 else 1.0 if a == 0 else a
        elif op == 'setp_pop':
            predicate = a <= 1
            out = 0.0 if predicate else add(a, -1)
        elif op in ('kills_eq', 'kills_gt', 'kills_ne', 'kills_one'):
            hit = a == 1 if op == 'kills_one' else COMPARE[op[6:]](a, 0)
            self.killed |= hit
            out = float(hit)
        elif op == 'retain_prev':
            out = previous
        else:
            raise Problem(op)
        return out, predicate, a0

    # ---- Fetches.

    def fetch(self, words, at):
        first, second, third = words
        if second >> 31 and self.predicate != bool(third >> 31):
            return
        kind = first & 31
        source = self.r[first >> 5 & 63]
        if kind == 0:
            value = self.vertex_fetch(words, at, source[first >> 30])
        elif kind == 24:
            self.lod = source[first >> 26 & 3]
            return
        else:
            value = self.texture_fetch(words, kind, [source[first >> 26 + 2 * i & 3] for i in range(3)])
        to = self.r[first >> 12 & 63]
        for lane in range(4):
            x = second >> 3 * lane & 7
            if x < 4:
                to[lane] = value[x]
            elif x < 6:
                to[lane] = float(x == 5)

    def vertex_fetch(self, words, at, index):
        first, second, third = words
        if not second >> 30 & 1:
            whole_index = 0 if index != index else max(-1 << 31, min((1 << 31) - 1, index if math.isinf(index) else math.floor(index)))
            self.full = whole_index, whole_index * 4 * (third & 255), 95 - 3 * (first >> 20 & 31) - (first >> 25 & 3)
        vertex, base, stream = self.full
        if at in self.code.elements and not self.code.bound:
            return self.world.element(self.code.elements[at], vertex)
        base += 4 * signed(third >> 8 & 0x7FFFFF, 23)
        form, is_signed, whole_numbers = second >> 16 & 63, second >> 12 & 1, second >> 13 & 1
        word = lambda i, kind: self.world.word(stream, base + 4 * i & 0xFFFFFFFF, kind)
        real = lambda x: struct.unpack('<f', struct.pack('<I', x))[0]
        if form in (36, 37, 57, 38):
            return [real(word(i, 'float')) for i in range({36: 1, 37: 2, 57: 3, 38: 4}[form])]
        if form == 33:
            return [f32(word(0, 'number'))]
        if form in (31, 32):
            return [struct.unpack('<e', struct.pack('<H', word(i, 'halves') >> s & 0xFFFF))[0] for i in range(form - 30) for s in (0, 16)]
        if form in (25, 26) and whole_numbers:
            out = [word(i, 'shorts') >> s & 0xFFFF for i in range(form - 24) for s in (0, 16)]
            return [float(signed(x, 16) if is_signed else x) for x in out]
        if form == 6 and not is_signed:
            return [f32((word(0, 'bytes') >> s & 255) / (1 if whole_numbers else 255)) for s in (0, 8, 16, 24)]
        if form == 7 and is_signed and not whole_numbers:
            x = word(0, 'tens')
            return [max(-1.0, f32(signed(x >> s & 1023, 10) / 511)) for s in (0, 10, 20)] + [max(-1.0, float(signed(x >> 30, 2)))]
        raise Problem('vertex format %d' % form)

    def texture_fetch(self, words, kind, source):
        first, second, third = words
        constant, dimension = first >> 20 & 31, third >> 14 & 3
        offsets = [signed(third >> 16 + 5 * i & 31, 5) / 2 for i in range(3)]
        filters = tuple(second >> s & m for s, m in ((12, 3), (14, 3), (16, 3), (18, 7), (24, 3), (26, 3)))
        if dimension == 3:
            coordinates = cube_direction(*source)
        else:
            coordinates = []
            for x, offset, size in zip(source, offsets, self.world.sizes(constant, dimension)):
                coordinates.append(f32(add(x, offset) / size if first >> 25 & 1 else x + offset / size))
        lod = 'computed' if second >> 28 & 1 else self.lod if second >> 29 & 1 else 0.0
        if kind == 17:
            return [self.world.computed_lod(constant, dimension, filters, coordinates)]
        if kind != 1:
            raise Problem('texture fetch %d' % kind)
        return self.world.texture(constant, dimension, filters, coordinates, lod)

    # ---- Memory export.

    def finish_memory(self):
        """What an export wrote, as (stream constant, byte offset, dword in PC order)."""
        if self.memory_open:
            address = self.exports.pop(32)
            index = struct.unpack('<I', struct.pack('<f', address[1]))[0] & 0x7FFFFF
            form, count = (struct.unpack('<I', struct.pack('<f', address[i]))[0] & 0x7FFFFF for i in (2, 3))
            form = form >> 8 & 63
            for number in range(33, 38):
                value = self.exports.pop(number, None)
                if value is None or index + number - 33 >= count:
                    continue
                value = [value.get(i, 0.0) for i in range(4)]
                if form in (36, 37, 38):
                    dwords = [struct.unpack('<I', struct.pack('<f', x))[0] for x in value[:form - 35 if form < 38 else 4]]
                elif form == 32: # the hardware's x is the low half of a dword, which 8in32 puts second in memory
                    half = [to_half(x) for x in value]
                    dwords = [half[i + 1] | half[i] << 16 for i in (0, 2)]
                elif form == 6:
                    dwords = [sum(int(f32(f32(saturate(x) * 255) + 0.5)) << 8 * i for i, x in enumerate(value))]
                else:
                    raise Problem('export format %d' % form)
                for i, x in enumerate(dwords):
                    self.memory.append((address[0], (index + number - 33) * 4 * len(dwords) + 4 * i, x))
        self.memory_open = False


def to_half(x):
    """The nearest half towards zero, as D3D converts."""
    if x != x:
        return 0x7E00
    sign, x = (0x8000 if math.copysign(1, x) < 0 else 0), abs(x)
    if x == INF:
        return sign | 0x7C00
    if x >= 65504:
        return sign | 0x7BFF
    if x < 2.0 ** -14:
        return sign | int(x * 2.0 ** 24)
    exponent = math.frexp(x)[1] - 1
    return sign | exponent + 15 << 10 | int((x / 2.0 ** exponent - 1) * 1024)


# ---- What occurs, and that nothing set is passed over in silence.

ALWAYS = 'an exec: yield, serialize and vertex cache bits (timing)'


def survey(code):
    """(what occurs, the set bits that no check knows a meaning for, the ones left out on purpose)"""
    seen, unknown, left_out = collections.Counter(), collections.Counter(), collections.Counter()

    def expect_zero(name, value):
        if value:
            unknown['%s: %x' % (name, value)] += 1

    stage = 'vs' if code.vertex else 'ps'
    previous_from = None
    for low, high in code.flow:
        op = high >> 12
        seen['flow ' + FLOW[op]] += 1
        if op not in EXECS:
            if op in (7, 8):
                expect_zero('loop', (low & 0xFFE0E000) | (high & 0xFFF))
            elif op == 11:
                expect_zero('jump', (low & 0xFFFF8000) | (high & 0x803))
                seen['flow jmp on ' + ('nothing' if low >> 13 & 1 else 'the predicate' if low >> 14 & 1 else 'a bool')] += 1
            elif op == 12:
                expect_zero('alloc', (low & 0xFFFFFFF8) | (high & 0x8FF))
                seen['flow alloc %d %s' % (high >> 9 & 3, stage)] += 1
                left_out['an allocation\'s size, and bit 8'] += bool(low & 7 or high & 0x100)
            else:
                expect_zero(FLOW[op], low | high & 0xFFF)
            continue
        count = low >> 12 & 7
        expect_zero('exec', high & (0xDFC if op < 3 else 0x9FC if op in (5, 6) else 0x800))
        expect_zero('exec, fetches past the count', (low >> 16 & 0xFFF) >> 2 * count & 0x555)
        left_out['an exec\'s yield, serialize and vertex cache bits (timing)'] += bool(low & 0xFAAA8000 or high & 3)
        left_out['the clean or not of a predicate (timing)'] += bool(op in (13, 14) or op in (5, 6) and high >> 9 & 1)
        for i in range(count):
            first, second, third = code.instruction((low & 0xFFF) + i)
            if not low >> 16 + 2 * i & 1:
                vector, scalar = VECTOR[third >> 24 & 31], SCALAR[first >> 26]
                exports, vector_mask, scalar_mask = first >> 15 & 1, first >> 16 & 15, first >> 20 & 15
                if vector_mask or vector.startswith(('setp', 'kill', 'maxa')):
                    seen['vector ' + vector] += 1
                if scalar_mask or scalar != 'retain_prev':
                    seen['scalar ' + scalar] += 1
                if exports:
                    seen['export %s %d' % (stage, first & 63)] += 1
                    left_out['an export\'s second target field'] += bool(first >> 8 & 63)
                    expect_zero('alu, relative export', first >> 6 & 1)
                else:
                    expect_zero('alu, relative target', first >> 6 & 1 | first >> 14 & 1)
                registers = [third >> 16 - 8 * k & 255 for k in range(3) if third >> 31 - k & 1 and not (k == 2 and 'sc' == scalar[-2:])]
                expect_zero('alu, relative register', any(x & 0x40 for x in registers))
                constants = [k for k in range(3) if not third >> 31 - k & 1 or k == 2 and scalar[-2:] == 'sc']
                expect_zero('alu, relative to aL', second >> 30 and not second >> 29 & 1)
                expect_zero('alu, relative without constants', (second >> 31 and not constants) or (second >> 30 & 1 and len(constants) < 2))
                if second >> 30:
                    seen['relative constants %d%d of %d' % (second >> 31, second >> 30 & 1, len(constants))] += 1
                    # With no other constant there, bit 31 can only be the *sc's own; bit 30 would say otherwise.
                    expect_zero('alu, a *sc whose relative bit is the second', scalar[-2:] == 'sc' and constants == [2] and second >> 30 & 1)
                    for order, k in enumerate(constants):
                        number = third >> 16 - 8 * k & 255
                        if second >> (30 if order else 31) & 1 and number in code.literals:
                            unknown['alu, an array of literals'] += 1
                expect_zero('alu, condition without predicate', second >> 27 & 3 == 1)
                if first >> 7 & 1 and not constants:
                    left_out['an absolute constant where there is none'] += 1
                if scalar in ('adds_prev', 'muls_prev', 'subs_prev') or scalar == 'retain_prev' and scalar_mask:
                    seen['previous scalar of ' + str(previous_from)] += 1
                if scalar != 'retain_prev':
                    previous_from = scalar + (' (saturated)' if first >> 25 & 1 else '')
            elif first & 31 == 0:
                seen['vertex fetch format %d%s%s%s%s' % (second >> 16 & 63, ' signed' * (second >> 12 & 1), ' integer' * (second >> 13 & 1),
                     ' mini' * (second >> 30 & 1), ' bound' if code.bound else '' if (low & 0xFFF) + i in code.elements else ' loose')] += 1
                expect_zero('vertex fetch', first & 0x40800 | second & 0x3FC0C000)
                left_out['a vertex fetch\'s prefetch count and bit 19 (always set)'] += bool(first >> 27 & 7 or first >> 19 & 1)
                expect_zero('vertex fetch, bit 19 clear', not first >> 19 & 1)
            else:
                seen['texture fetch %d %s %s%s%s' % (first & 31, ('1D', '2D', '3D', 'cube')[third >> 14 & 3], stage,
                     ' predicated' * (second >> 31), ' computed LOD' * (second >> 28 & 1))] += 1
                expect_zero('texture fetch', first & 0x40800 | third & 0x3FFF)
                expect_zero('texture fetch, second LOD', second >> 30 & 1)
                left_out['a texture fetch\'s only valid pixels'] += first >> 19 & 1
                left_out['a texture fetch\'s arbitrary filter: %d' % (second >> 21 & 7)] += 1
                for name, shift, mask, keep in (('mag', 12, 3, 3), ('min', 14, 3, 3), ('mip', 16, 3, 3), ('anisotropy', 18, 7, 7),
                                                ('volume mag', 24, 3, 3), ('volume min', 26, 3, 3)):
                    if second >> shift & mask != keep and first & 31 != 24:
                        seen['texture filter %s %d' % (name, second >> shift & mask)] += 1
                offsets = [third >> 16 + 5 * k & 31 for k in range(3)]
                if any(offsets):
                    seen['texture offset ' + ('of half texels' if any(x & 1 for x in offsets) else 'of whole texels')] += 1
                if first >> 25 & 1:
                    seen['texture unnormalized'] += 1
    return seen, unknown, +left_out
