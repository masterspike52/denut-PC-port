"""Checks the model converter and loader over every model of the game.

    python tools/assets/check_model.py [part/parts]       check them all, or one of so many parts that can run side by side
    python tools/assets/check_model.py --copies [part/parts]  compare the copies of the models that several files hold
    python tools/assets/check_model.py --show <id>        print one model's JSON
    python tools/assets/check_model.py --png folder id... draw models from the .glb's accessors

src/assets/types/model.cpp and model_graph.cpp run as they stand, translated by check_types.py, on a codec that does what
src/assets/model_codec.cpp does. The rest does what install/converters/model.cpp and src/assets/loaders/model.cpp do, but
for what stands for the shaders, as install/shader_material.cpp and shader_vertex.cpp have no copy here.
"""
import collections
import glob
import hashlib
import json
import math
import os
import struct
import sys
import zlib
from multiprocessing import Pool

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bundles
import check_texture
import check_types
import microcode
from check_types import Problem

TYPES = os.path.join(check_types.SOURCES, 'types')
FILES = [os.path.join(TYPES, name) for name in ('model.cpp', 'model_graph.cpp', 'shader_record.h')]
PART_ALIGNMENT = 32
PIXEL_BYTES, VERTEX_BYTES = 0x28, 0x368
INSTRUCTION_BYTES = 12
WATER_VERTEX_BYTES = 12


def align(value, to):
    return (value + to - 1) // to * to


def u32(data, at):
    return struct.unpack_from('>I', data, at)[0]


# ---- The model as one image: what install/converters/model.cpp hands the codec.

class Image:
    """Region 0 alone; the words at the slots hold places in it."""

    def __init__(self, data, slots):
        self.data, self.slots = data, slots

    def region(self, index):
        return b'' if index else self.data

    def pointer(self, region, offset):
        return (0, self.slots[offset]) if not region and offset in self.slots else None

    def in_texture(self, slot):  # the codec's own calls visit a texture's pointers
        return any(at <= slot < at + size for at, _, size in self.textures)


class Shader:
    def __init__(self, vertex, header, code, at):
        self.vertex, self.header, self.code, self.at, self.objects = vertex, header, code, at, []


def model_image(asset):
    caff = asset.caff
    symbol = check_texture.symbol_of(asset)
    parts = caff.parts[symbol]
    if set(parts) - {'.data', '.stream', '.gpu'}:
        raise Problem('a part named ' + ' '.join(parts))
    image = Image(bytearray(), {})
    links = caff.link()
    places = []  # (section, at, end, place)
    image.sizes = {}

    def add(data):
        image.data.extend(bytes(align(len(image.data), PART_ALIGNMENT) - len(image.data)))
        at = len(image.data)
        image.data.extend(data)
        return at

    def add_symbol(s):
        at = add(caff.section(s.section)[s.at:s.at + s.size])
        places.append((s.section, s.at, s.at + s.size, at))
        return at

    image.at = {}
    for name in ('.data', '.stream', '.gpu'):
        part = parts.get(name)
        image.at[name] = add_symbol(part) if part else align(len(image.data), PART_ALIGNMENT)
        image.sizes[name] = part.size if part else 0
    own = list(places)

    def place_of(target):
        for section, at, end, place in places:
            if section == target[0] and at <= target[1] < end:
                return target[1] - at + place
        return None

    def raw(place):  # where a place of the image came from
        for section, at, end, start in own:
            if start <= place < start + end - at:
                return section, at + place - start
        raise Problem('a place outside the model')

    def follow(place):
        target = links.get(raw(place))
        return None if target is None else place_of(target)

    # The shaders, whose literals and microcode the bundle keeps apart.
    chunks = follow(0)
    graph = next((follow(chunks + 8 * i + 4) for i in range(u32(image.data, 4)) if u32(image.data, chunks + 8 * i) == 30), None)
    resources = follow(follow(graph) + 0xFC)
    image.shaders, code_places = [], {}
    known = {}
    for vertex, slots, codes, count in ((0, 0x00, 0x04, 0x08), (1, 0x0C, 0x10, 0x14)):
        count = u32(image.data, resources + count)
        slots, codes = follow(resources + slots), follow(resources + codes)
        for i in range(count):
            # The slot is the address of a pointer to the shader's object.
            shader = follow(follow(slots + 4 * i))
            code = links.get(raw(codes + 4 * i))
            header_at = shader + (VERTEX_BYTES if vertex else PIXEL_BYTES)
            if any(image.data[shader:header_at]):
                raise Problem('a shader object that is not empty')
            flags, header_bytes, code_bytes = struct.unpack_from('>3I', image.data, header_at)
            if flags & 1 != vertex:
                raise Problem('a shader of the other kind')
            section = caff.section(code[0])
            header = bytes(image.data[header_at:header_at + header_bytes])
            body = bytes(section[code[1]:code[1] + code_bytes])
            if len(header) != header_bytes or len(body) != code_bytes:
                raise Problem('a shader cut short')
            key = header, body
            if key not in known:
                known[key] = Shader(vertex, header, body, add(body))
                image.shaders.append(known[key])
            known[key].objects.append(header_at)
            code_places[raw(codes + 4 * i)] = known[key].at

    # What's left of the model's pointers lead to its textures and to texts that the whole bundle shares.
    slots = sorted(slot for slot in links if any(s == slot[0] and at <= slot[1] < end for s, at, end, _ in own))
    texts, image.textures, image.pixels = [], [], {}
    for slot in slots:
        target = links[slot]
        place = place_of(slot)
        inside = place_of(target)
        if inside is None and slot in code_places:
            inside = code_places[slot]
        if inside is None and bytes(caff.section(target[0])[target[1]:target[1] + 8]) == b'texture\0':
            s = next(x for x in caff.symbols if x.section == target[0] and x.at <= target[1] < x.at + x.size)
            if s.at != target[1]:
                raise Problem('a texture inside something else')
            inside = add_symbol(s)
            image.textures.append((inside, target, s.size))
            for offset in range(s.size):
                link = links.get((s.section, s.at + offset))
                if link is None:
                    continue
                if s.at <= link[1] < s.at + s.size and link[0] == s.section:
                    image.slots[inside + offset] = inside + link[1] - s.at
                else:
                    image.pixels[inside + offset] = link
        if inside is None:
            texts.append((place, target))
        else:
            image.slots[place] = inside
    image.size = align(len(image.data), PART_ALIGNMENT)
    image.data.extend(bytes(image.size - len(image.data)))
    known = {}
    for place, target in texts:
        if target not in known:
            section = caff.section(target[0])
            known[target] = len(image.data)
            image.data.extend(section[target[1]:section.index(b'\0', target[1]) + 1])
        image.slots[place] = known[target]
    for slot, target in image.slots.items():
        struct.pack_into('>I', image.data, slot, target)
    image.data = bytes(image.data)
    return image


# ---- The codec, as src/assets/model_codec.cpp.

class Text(str):
    def starts_with(self, start):
        return self.startswith(start)


class ModelCodec(check_types.Codec):
    def __init__(self, source, kinds, doc=None, little=False, seen=None):
        super().__init__(source, doc=doc, little=little, seen=seen)
        self.kinds = {name: (i, name, visit, unit) for i, (name, visit, unit) in enumerate(kinds)}
        self.queue, self.counts, self.plain, self.slots, self.texts, self.links = [], {}, [], set(), {}, []
        self.text_ranges = set()

    def kind(self, name):
        if name not in self.kinds:
            self.Fail('no kind "%s"' % name)
        return self.kinds[name]

    def VisitObjects(self, name, first):
        self.BeginList(name)
        if self.reading:
            self.reach(0, first, 1)
            i = 0
            while i < len(self.queue):
                self.visit(*self.queue[i])
                i += 1
            self.visit_plain()
        else:
            for item in self.levels[-1][0]:
                self.BeginItem()
                self.path[-1] = item['type']
                self.kind(item['type'])[2](self, int(item['at'], 16), item['count'])
                self.EndItem()
        self.EndList()

    def Skip(self, at, count):
        self.input(at, count)

    def Peek(self, at):
        if not self.reading or at + 4 > len(self.asset.region(0)):
            return 0
        return struct.unpack_from(self.order + 'I', self.asset.region(0), at)[0]

    def reach(self, at, name, count):
        kind = self.kind(name)
        if kind[3]:
            self.plain.append((kind[0], at, count, kind))
        elif (at, name) not in self.counts:
            self.counts[at, name] = count
            self.queue.append((kind, at, count))
        elif self.counts[at, name] != count:
            self.Fail('the %s at +0x%X has both %d items and %d' % (name, at, self.counts[at, name], count))

    def visit(self, kind, at, count):
        self.BeginItem()
        self.path[-1] = kind[1]
        self.levels[-1].update({'at': '0x%08x' % at, 'type': kind[1], 'count': count})
        kind[2](self, at, count)
        self.EndItem()

    def visit_plain(self):
        self.plain.sort(key=lambda x: x[:2])
        i = 0
        while i < len(self.plain):
            _, at, count, kind = self.plain[i]
            i += 1
            while i < len(self.plain) and self.plain[i][3] is kind and self.plain[i][1] < at + count * kind[3]:
                offset = self.plain[i][1] - at
                if offset % kind[3]:
                    self.Fail('two %s overlap out of step at +0x%X' % (kind[1], self.plain[i][1]))
                count = max(count, offset // kind[3] + self.plain[i][2])
                i += 1
            self.visit(kind, at, count)

    def check_link(self, name, slot):
        if self.reading:
            target = self.asset.pointer(0, slot)
            word = self.input(slot, 4)
            if (target is not None) != any(word):
                self.Fail('"%s" at +0x%X isn\'t a pointer, or points at the asset\'s start' % (name, slot))
            if target:
                self.slots.add(slot)
                self.links.append((slot, target[1], '.'.join(self.path + [name])))
            return target[1] if target else 0
        at = struct.unpack_from('<I', self.blob, slot)[0]
        if at >= self.size:
            self.Fail('"%s" at +0x%X points past the record' % (name, slot))
        if at:
            self.pointers.append(slot)
        return at

    def word(self, name, at, code, kind, value=check_types.NONE):
        value, shown = super().word(name, at, code, kind, value)
        if self.reading and kind == 'f32' and isinstance(shown, str):  # one that isn't finite is shown by its bits
            shown = '0x%08x' % struct.unpack_from(self.order + 'I', self.asset.region(0), at)[0]
        return value, shown

    def Link(self, name, slot):
        seen, self.seen = self.seen, None
        self.Aid(name, slot)
        self.seen = seen
        return self.check_link(name, slot)

    def Object(self, name, slot, kind, count):
        at = self.Link(name, slot)
        if at and count and self.reading:
            self.reach(at, kind, count)
        return at

    def Objects(self, name, at, count, kind):
        self.Links(name, at, count)
        for i in range(count):
            target = self.Peek(at + 4 * i)
            if target:
                self.reach(target, kind, 1)

    def Links(self, name, at, count):
        seen, self.seen = self.seen, None
        self.Aids(name, at, count)
        self.seen = seen
        for i in range(count):
            self.check_link(name, at + 4 * i)

    def Name(self, name, slot):
        if self.reading:
            self.PointerText(name, slot)
            target = self.asset.pointer(0, slot)
            if not target:
                return Text()
            self.slots.add(slot)
            text = self.levels[-1][name]
            self.text_ranges.add((target[1], target[1] + len(text) + 1))
            return Text(text)
        text = self.get(name)
        if text is None:
            return Text()
        if text in self.texts:
            struct.pack_into('<I', self.blob, slot, self.texts[text])
            self.pointers.append(slot)
        else:
            self.PointerText(name, slot)
            self.texts[text] = struct.unpack_from('<I', self.blob, slot)[0]
        return Text(text)

    def scalars(self, name, at, count, code, kind):
        """As Codec's, but many at once, for speed."""
        if count < 32 or self.seen is not None and count < 256:
            return super().scalars(name, at, count, code, kind)
        step = struct.calcsize(code)
        if not self.reading:
            values = self.get(name)
            if len(values) != count:
                self.Fail('"%s" holds %d values, not %d' % (name, len(values), count))
            if kind == 'aid' or any(isinstance(v, str) for v in values):
                return super().scalars(name, at, count, code, kind)
            struct.pack_into('<%d%s' % (count, code), self.blob, at, *values)
            return
        if at + count * step > len(self.asset.region(0)):
            self.Fail('"%s": %d values run past the part' % (name, count))
        values = list(struct.unpack(self.order + '%d%s' % (count, code), self.input(at, count * step)))
        if kind == 'aid':
            values = ['0x%08x' % v if v else None for v in values]
        elif kind == 'f32':
            values = [v if math.isfinite(v) else '0x%08x' % struct.unpack_from(self.order + 'I', self.asset.region(0), at + 4 * i)[0] for i, v in enumerate(values)]
        self.put(name, values)


def visitors():
    space = dict(check_types.vars_of_casts(), record=check_types.record)
    exec(compile(check_types.translate(FILES), FILES[0], 'exec'), space)
    return space


SPACE = {}


def space():
    if not SPACE:
        SPACE.update(visitors())
    return SPACE


# ---- The converter.

def swap32(data):
    return np.frombuffer(data, '>u4').astype('<u4').tobytes()


def swap16(data):
    return np.frombuffer(data, '>u2').astype('<u2').tobytes()


def shader_document(shader):
    """The JSON of a shader's record."""
    code_at = len(shader.header) + u32(shader.header, u32(shader.header, 0x18))
    whole = shader.header + shader.code
    if (len(whole) - code_at) % INSTRUCTION_BYTES:
        raise Problem('microcode that is not whole instructions')
    codec = check_types.Codec(Image(whole[:code_at], {}))
    space()['VisitShaderRecord'](codec, 0)
    loose = codec.unvisited()
    if loose:
        raise Problem("no field holds a shader's byte at +0x%X" % loose[0])
    return codec.doc


def gpu_ranges(codec, image):
    """The buffers of the .gpu part: [(place, bytes, 'vertices', 'indices' or 'water')], in order and apart."""
    found = {}
    for item in codec.doc['objects']:
        if item['type'] == 'LevelWaterGrid':
            own = [(x['vertices'], x['vertexCount'] * WATER_VERTEX_BYTES, 'water') for x in item['items'] if x['vertices']]
        else:
            kind = {'RenderResourcesVertexBuffer': 'vertices', 'RenderResourcesIndexBuffer': 'indices'}.get(item['type'])
            own = [(x['baseOffset'], x['length'], kind) for x in item['items']] if kind else []
        for at, size, kind in own:
            if size and found.setdefault(int(at, 16), (size, kind)) != (size, kind):
                raise Problem('a buffer that could be read in two ways')
    start, end = image.at['.gpu'], image.at['.gpu'] + image.sizes['.gpu']
    ranges = [(at, size, kind) for at, (size, kind) in sorted(found.items())]
    last = start
    for at, size, _ in ranges:
        if at < last or at + size > end or size % 2:
            raise Problem('the buffer at +0x%X of 0x%X bytes overlaps another or leaves .gpu' % (at, size))
        if any(image.data[last:at]):
            raise Problem('.gpu bytes before +0x%X are in no buffer' % at)
        last = at + size
    if any(image.data[last:end]):
        raise Problem('.gpu bytes from +0x%X on are in no buffer' % last)
    return ranges


# ---- The vertices, as install/model_vertices.cpp.

HALF2, HALF4, FLOAT3, SHORT4, BYTE4, TENS = 31, 32, 57, 26, 6, 7  # the formats of vertex fetches
FORMAT_BYTES = {HALF2: 4, HALF4: 8, FLOAT3: 12, SHORT4: 8, BYTE4: 4, TENS: 4}
PAIRS = HALF2, HALF4, SHORT4  # what Direct3D 11 reads as 16-bit values; the rest are 32-bit words
# (components, whether they're signed and integers), as every shader fetches them; floats have both set.
KINDS = {HALF2: (2, (1, 1)), HALF4: (4, (1, 1)), FLOAT3: (3, (1, 1)), SHORT4: (4, (1, 1)), BYTE4: (4, (0, 0)), TENS: (4, (1, 0))}
OP_DRAW, OP_DRAW_TARGETS, OP_END = 0x2E, 0x2F, 0x1D


class Fetch:
    def __init__(self, words, declared):
        first, second, third = words
        self.declared = declared  # by the shader's element table
        self.stream = 95 - ((first >> 20 & 31) * 3 + (first >> 25 & 3))
        self.kind, self.swizzle, self.sign = second >> 16 & 63, second & 0xFFF, (second >> 12 & 1, second >> 13 & 1)
        self.stride, self.offset = (third & 0xFF) * 4, ((third << 1 & 0xFFFFFFFF) >> 9) * 4


def shader_fetches(shader):
    """All vertex fetches the microcode runs, not only its declared elements."""
    code, out = microcode.Container(shader.header + shader.code), []
    if not code.bound:
        raise Problem('a shader that no vertex layout was bound to')
    for low, high in code.flow:
        for i in range(low >> 12 & 7) if high >> 12 in microcode.EXECS else ():
            at = (low & 0xFFF) + i
            if low >> 16 + 2 * i & 1 and not code.instruction(at)[0] & 31:
                out.append(Fetch(code.instruction(at), at in code.elements))
    return out


class Vertices:
    """What every vertex buffer holds: strides {its header: bytes}, layouts {its header: {offset: format}} and fetches {its
    header: {(offset, format, swizzle)}}. The draw items and the state program's draws both say which shader reads which buffers."""

    def __init__(self, image):
        self.image, self.strides, self.layouts, self.fetches = image, {}, collections.defaultdict(dict), collections.defaultdict(set)
        self.elsewhere = collections.defaultdict(set)  # {(stream, format, stride): the shaders that read it}
        word = lambda at: u32(image.data, at)
        half = lambda at: word(at) >> 16
        self.shaders = {at - VERTEX_BYTES: shader_fetches(shader) for shader in image.shaders if shader.vertex for at in shader.objects}
        chunks = {word(word(0) + 8 * i): word(word(0) + 8 * i + 4) for i in range(word(4))}
        graph, passes = word(chunks[30]), chunks[10]
        resources = word(graph + 0xFC)
        self.buffers = {}
        for i in range(word(resources + 0x2C)):
            at = word(resources + 0x24) + 12 * i
            self.buffers[word(word(at))] = word(at + 4), word(at + 8)
        for i in range(8):
            for j in range(word(passes + 8 * i + 4)):
                entry = word(passes + 8 * i) + 0x10 * j
                for k in range(word(entry + 8)):
                    item = word(entry + 0x0C) + 0x20 * k
                    first, extra, shader = word(item), word(item + 4), word(word(item + 8))
                    self.draw(shader, (word(first), word(first + 4)), word(extra + 4),
                              [(word(extra + 0x10 + 8 * n), word(extra + 0x14 + 8 * n)) for n in range(word(extra))])
        items = {header: dict(layout) for header, layout in self.layouts.items()}
        self.elsewhere_in_items = set(self.elsewhere)
        at = word(word(graph + 0xEC)) if word(graph + 0xEC) else 0
        while at:
            size, op = half(at), word(at) >> 8 & 0xFF
            if op in (OP_DRAW, OP_DRAW_TARGETS):
                table = word(at + 8)
                rows = [(word(table + 16 * n + 4), word(table + 16 * n)) for n in range(half(at + 0x0C) if op == OP_DRAW else half(at + 0x1C) + 1)]
                # A stream without a buffer gets one while the game runs, but no shader reads it.
                if not rows or op == OP_DRAW and any(header for header, _ in rows[1:]):
                    raise Problem('a draw with streams of another kind')
                targets = rows[1:] if op == OP_DRAW_TARGETS else []
                self.draw(word(at + (0x14 if op == OP_DRAW else 0x24)), rows[0], half(at + 0x1A), targets)
            if op != OP_END and not size:
                raise Problem('a state program without an end')
            at = at + size if op != OP_END else 0
        # Only the state program's draws read these.
        self.only_program = {header: sorted(set(layout) - set(items.get(header, ()))) for header, layout in self.layouts.items()
                             if set(layout) - set(items.get(header, ()))}
        self.at = {}  # the header of the buffer at a place
        for header, (at, size) in self.buffers.items():
            if size:
                self.check(header, size)
                if self.at.setdefault(at, header) != header:
                    raise Problem('two vertex buffers in one place')

    def draw(self, shader, first, used, targets):
        """Stream 0 is the first buffer; each of the used streams after it can be any of the targets."""
        count = used if targets else 0
        if shader not in self.shaders:
            raise Problem('a draw with an unknown shader')
        fetches = self.shaders[shader]
        # What's not declared and in another stream reads what isn't in the model, such as the instance's bone matrices.
        for fetch in fetches:
            if fetch.stream > count:
                if fetch.declared:
                    raise Problem('a shader that reads a stream nothing sets')
                self.elsewhere[fetch.stream, fetch.kind, fetch.stride].add(shader)
        self.read(first, [x for x in fetches if x.stream == 0])
        for target in targets:
            self.read(target, [x for x in fetches if 0 < x.stream <= count])

    def read(self, buffer, fetches):
        header, stride = buffer
        if header not in self.buffers:
            raise Problem('a draw with an unknown vertex buffer')
        if not stride or self.strides.setdefault(header, stride) != stride:
            raise Problem('a vertex buffer with two strides or none')
        for fetch in fetches:
            components, sign = KINDS.get(fetch.kind, (0, None))
            if fetch.sign != sign or any(components <= fetch.swizzle >> 3 * i & 7 < 4 for i in range(4)):
                raise Problem('a vertex fetch of another kind')
            if fetch.stride != stride:
                raise Problem('a shader with another stride than its vertex buffer')
            if self.layouts[header].setdefault(fetch.offset, fetch.kind) != fetch.kind:
                raise Problem('two formats for the same vertex data')
            self.fetches[header].add((fetch.offset, fetch.kind, fetch.swizzle))

    def check(self, header, size):
        """A byte that nothing reads could be part of a 16-bit value, so there must be none."""
        end = 0
        for offset, kind in sorted(self.layouts[header].items()):
            if offset != end:
                raise Problem('a vertex buffer with bytes that no shader reads, or that two values share')
            end += FORMAT_BYTES[kind]
        if not end or end != self.strides[header] or size % end:
            raise Problem('a vertex buffer with bytes that no shader reads')

    def pc(self, header):
        """The buffer for Direct3D 11: 16-bit values little-endian each and in the same order, all else as 32-bit words."""
        at, size = self.buffers[header]
        order = []
        for offset, kind in sorted(self.layouts[header].items()):
            unit = 2 if kind in PAIRS else 4
            order += [i ^ (unit - 1) for i in range(offset, offset + FORMAT_BYTES[kind])]
        return np.frombuffer(self.image.data, 'u1', size, at).reshape(-1, self.strides[header])[:, order].tobytes()


def fetched_by_xbox(raw, kind, swizzle):
    """What a fetch gives, as bits: the words swapped by 32 bits, their components from the low end, then the swizzle."""
    words = raw.copy().view('>u4').astype('u8')
    parts = {TENS: (10, 10, 10, 2), BYTE4: (8,) * 4}.get(kind, (16, 16) if kind in PAIRS else (32,))
    lanes, shift = [], 0
    for column in range(words.shape[1]):
        shift = 0
        for bits in parts:
            lanes.append(words[:, column] >> np.uint64(shift) & np.uint64((1 << bits) - 1))
            shift += bits
    return [('constant', swizzle >> 3 * i & 7) if swizzle >> 3 * i & 7 > 3 else lanes[swizzle >> 3 * i & 7] for i in range(4)]


def fetched_by_pc(raw, kind, swizzle):
    """The same with Direct3D 11's formats, whose components follow each other in memory, and the swizzle that
    install/shader_code.h reads from a fetch: with the halves of its pairs exchanged for 16-bit values."""
    if kind == TENS:  # R10G10B10A2, a little-endian word with x at its low end
        word = raw.copy().view('<u4')[:, 0].astype('u8')
        lanes = [word & np.uint64(1023), word >> np.uint64(10) & np.uint64(1023), word >> np.uint64(20) & np.uint64(1023), word >> np.uint64(30)]
    else:
        values = raw.copy().view({FLOAT3: '<u4', BYTE4: 'u1'}.get(kind, '<u2')).astype('u8')
        lanes = [values[:, i] for i in range(values.shape[1])]
    lane = [swizzle >> 3 * i & 7 for i in range(4)]
    return [('constant', x) if x > 3 else lanes[x ^ 1 if kind in PAIRS else x] for x in lane]


def check_fetches(vertices, blob, facts):
    """Every fetch of every vertex must give on the PC, from the loaded buffer, what it gave on the Xbox."""
    for header, fetches in vertices.fetches.items():
        (at, size), stride = vertices.buffers[header], vertices.strides[header]
        xbox, pc = (np.frombuffer(bytes(data[at:at + size]), 'u1').reshape(-1, stride) for data in (vertices.image.data, blob))
        for offset, kind, swizzle in fetches:
            end = offset + FORMAT_BYTES[kind]
            for a, b in zip(fetched_by_xbox(xbox[:, offset:end], kind, swizzle), fetched_by_pc(pc[:, offset:end], kind, swizzle)):
                if a != b if isinstance(a, tuple) or isinstance(b, tuple) else (a != b).any():
                    raise Problem('a fetch of format %d at %d that differs from the Xbox\'s' % (kind, offset))
            facts['fetches compared'] += 1
            facts['values fetched'] += 4 * len(xbox)
    facts['vertex buffers'] += len(vertices.fetches)
    facts['vertex buffers with values only the state program reads'] += len(vertices.only_program)
    for key in vertices.elsewhere:
        facts['reading stream %d of format %d with stride %d from elsewhere%s' % (*key, '' if key in vertices.elsewhere_in_items else ' in the state program')] += 1


# ---- The .glb's meshes, which are only for viewing: the loader reads the views alone.

BYTE, SHORT, FLOAT = 5121, 5123, 5126  # glTF's component types
VERTICES, INDICES = 34962, 34963
NO_OBJECT = 0xFFFFFFFF


class Glb:
    """As install/glb.h."""

    def __init__(self):
        self.data, self.views, self.accessors = bytearray(), [], []

    def add_view(self, data, target=0, stride=0):
        view = {'buffer': 0, 'byteOffset': len(self.data), 'byteLength': len(data)}
        if stride:
            view['byteStride'] = stride
        if target:
            view['target'] = target
        self.data.extend(data)
        self.data.extend(bytes(-len(self.data) % 4))
        self.views.append(view)
        return len(self.views) - 1

    def add_accessor(self, view, offset, component, count, width, normalized=False, bounds=None):
        accessor = {'bufferView': view, 'byteOffset': offset, 'componentType': component, 'count': count,
                    'type': {1: 'SCALAR', 2: 'VEC2', 3: 'VEC3', 4: 'VEC4', 16: 'MAT4'}[width]}
        if normalized:
            accessor['normalized'] = True
        if bounds is not None:
            accessor.update(min=[float(x) for x in bounds.min(0)], max=[float(x) for x in bounds.max(0)])
        self.accessors.append(accessor)
        return len(self.accessors) - 1

    def add(self, values, target=0, bounds=False):
        component = {'f': FLOAT, 'u': SHORT}[values.dtype.kind]
        return self.add_accessor(self.add_view(values.tobytes(), target), 0, component, len(values), values.shape[1], False,
                                 values if bounds else None)


class Meshes:
    def __init__(self, image, vertices, glb, views):
        self.image, self.vertices, self.glb, self.views = image, vertices, glb, views  # views: {the place of a buffer: its view}
        chunks = self.word(0)
        self.chunks = {self.word(chunks + 8 * i): self.word(chunks + 8 * i + 4) for i in range(self.word(4))}
        self.graph, self.passes = self.word(self.chunks[30]), self.chunks[10]
        resources = self.word(self.graph + 0xFC)
        self.index_buffers = self.read_index_buffers(resources)
        self.names, self.far = self.read_objects()
        self.materials = self.read_materials()
        self.bones = self.read_bones()

    def word(self, at):
        return u32(self.image.data, at)

    def text(self, at):
        return self.image.data[at:self.image.data.index(b'\0', at)].decode('ascii')

    def read_index_buffers(self, resources):
        out = {}
        for i in range(self.word(resources + 0x34)):
            item = self.word(resources + 0x30) + 16 * i
            if self.word(item + 0x0C) != 1:
                raise Problem('an index buffer that is not of 16 bits')
            out[self.word(item)] = self.word(item + 4), self.word(item + 8)
        return out

    def read_objects(self):
        """Every object's name, and those that are only drawn from further away than the first level."""
        names, near, far = {}, set(), set()
        objects = self.word(self.graph + 0x28)
        for i in range(self.word(objects) if objects else 0):
            at = self.word(objects + 4) + 0x50 * i
            names[self.word(at + 8)] = self.text(self.word(at + 4)) if self.word(at + 4) else ''
        for i in range(self.word(self.graph + 0x140)):
            group = self.word(self.graph + 0x144) + 0x14 * i
            for level in range(self.word(group)):
                entry = self.word(group + 4) + 0x10 * level
                for k in range(self.word(entry + 8)):
                    (far if level else near).add(self.word(self.word(self.word(entry + 0x0C) + 4 * k) + 8))
        return names, far - near

    def read_materials(self):
        """{the place of a shader's textures in the instance data: the name of its property}"""
        out = {}
        properties = self.word(self.graph + 0x20)
        for i in range(self.word(properties) if properties else 0):
            at = self.word(properties + 4) + 0x0C * i
            name = self.text(self.word(at)) if self.word(at) else ''
            if name.startswith('shader_'):
                shader = self.word(at + 8)
                for k in range(self.word(shader + 4)):
                    out[self.word(self.word(shader) + 8 * k)] = name
        return out

    def read_bones(self):
        skeleton = self.word(self.graph + 0x104)
        count = self.word(skeleton + 0x18) & 0xFFFF if skeleton else 0
        names = {}
        properties = self.word(skeleton + 0x20) if count else 0
        for i in range(self.word(properties) if properties else 0):
            at = self.word(properties + 4) + 0x0C * i
            names[self.word(at + 8)] = self.text(self.word(at))
        out = []
        for i in range(count):
            values = struct.unpack_from('>6f16xH', self.image.data, self.word(skeleton + 0x2C) + 0x34 * i)
            if values[6] != 0xFFFF and values[6] >= i:
                raise Problem('a bone before its parent')
            out.append((names.get(i, ''), values[:3], values[3:6], values[6]))
        return out

    def draws(self):
        """{(vertex buffer, index buffer): [the ids of the objects it needs, the index count, its material]}"""
        out = {}
        for i in range(8):
            for j in range(self.word(self.passes + 8 * i + 4)):
                entry = self.word(self.passes + 8 * i) + 0x10 * j
                ids = [self.word(self.word(entry + 4) + 4 * k) for k in range(self.word(entry))]
                for k in range(self.word(entry + 8)):
                    item = self.word(entry + 0x0C) + 0x20 * k
                    stream, textures, index = [self.word(item + at) for at in (0x00, 0x18, 0x1C)]
                    draw = out.setdefault((self.word(stream), self.word(index)), [ids, self.word(index + 4), None])
                    if draw[1] != self.word(index + 4):
                        raise Problem('an index buffer with two counts')
                    slot = self.word(textures + 4)
                    if slot and draw[2] is None:
                        draw[2] = self.materials.get(self.word(slot))
        return out

    def attributes(self, buffer):
        """What each value is follows from its format and order: the shaders' usages say so for models without bones, and
        the ones with bones have the same order but usages that are off by one."""
        at, size = self.vertices.buffers[buffer]
        stride, view = self.vertices.strides[buffer], self.views[at]
        count = size // stride
        raw = np.frombuffer(self.image.data, 'u1', size, at).reshape(count, stride)
        column = lambda offset, kind, parts: raw[:, offset:offset + np.dtype(kind).itemsize * parts].copy().view(kind)
        out, weights_at, joints, tens, sets, colours = {}, None, None, 0, 0, 0
        for offset, kind in sorted(self.vertices.layouts[buffer].items()):
            if kind in (HALF4, FLOAT3):
                if offset or 'POSITION' in out:
                    raise Problem('a second position')
                values = column(offset, '>f2' if kind == HALF4 else '>f4', 3).astype('<f4')
                if not np.isfinite(values).all():
                    raise Problem('a position that is not finite')
                out['POSITION'] = self.glb.add(values, VERTICES, True) if kind == HALF4 else \
                    self.glb.add_accessor(view, offset, FLOAT, count, 3, bounds=values)
            elif kind == SHORT4:
                joints, weights_at = column(offset, '>u2', 4).astype('<u2'), offset + FORMAT_BYTES[kind]
            elif kind == BYTE4 and offset == weights_at:
                unused = column(offset, 'u1', 4)[:, ::-1] == 0
                if (joints[~unused] >= len(self.bones)).any():
                    raise Problem('a vertex of a bone that is not there')
                joints[unused] = 0
                out['JOINTS_0'] = self.glb.add(joints, VERTICES)
                out['WEIGHTS_0'] = self.glb.add_accessor(view, offset, BYTE, count, 4, True)
            elif kind == BYTE4:
                out['COLOR_%d' % colours] = self.glb.add_accessor(view, offset, BYTE, count, 4, True)
                colours += 1
            elif kind == TENS:
                if not tens:  # the binormal and the tangent come after it
                    word = column(offset, '>u4', 1).astype('i8')
                    values = np.concatenate([((word >> shift & 1023) ^ 512) - 512 for shift in (0, 10, 20)], 1).astype('<f4')
                    length = np.sqrt((values * values).sum(1, keepdims=True))
                    values = np.where(length > 0, values / np.where(length > 0, length, 1), np.array([0, 0, 1], '<f4'))
                    out['NORMAL'] = self.glb.add(values.astype('<f4'), VERTICES)
                tens += 1
            else:
                out['TEXCOORD_%d' % sets] = self.glb.add(column(offset, '>f2', 2).astype('<f4'), VERTICES)
                sets += 1
        if 'POSITION' not in out:
            raise Problem('vertices without a position')
        return out, count

    def indices(self, buffer, count, vertices):
        """The first instance's: a graph drawn in batches has each index once per instance, times their count."""
        at, size = self.index_buffers[buffer]
        instances = self.word(self.passes + 0x84)
        if count * instances * 2 != size:
            raise Problem('an index buffer of another size')
        values = np.frombuffer(self.image.data, '>u2', count, at)
        if (values % instances).any() or (values // instances >= vertices).any():
            raise Problem('an index past its vertices')
        if instances == 1:
            return self.glb.add_accessor(self.views[at], 0, SHORT, count, 1)
        return self.glb.add((values // instances).astype('<u2').reshape(-1, 1), INDICES)

    def document(self, draws, name):
        nodes, meshes, materials, scenes = [], [], [], [[], []]
        if self.bones:
            nodes.append({'name': name, 'children': []})
            scenes[0].append(0)
            scenes[1].append(0)
            for bone, offset, _, _ in self.bones:
                nodes.append({'name': bone, 'translation': list(offset), 'children': []})
            for i, (_, _, _, parent) in enumerate(self.bones):
                nodes[0 if parent == 0xFFFF else 1 + parent]['children'].append(1 + i)
        cache, groups = {}, {}
        for (buffer, index), (ids, count, material) in draws.items():
            if not count:
                continue
            if buffer not in cache:
                cache[buffer] = self.attributes(buffer)
            attributes, vertices = cache[buffer]
            primitive = {'attributes': attributes, 'indices': self.indices(index, count, vertices)}
            if material:
                if material not in materials:
                    materials.append(material)
                primitive['material'] = materials.index(material)
            last = ids[-1] if ids else NO_OBJECT
            far = any(i in self.far for i in ids)
            key = last, 'JOINTS_0' in attributes, far
            if key not in groups:
                groups[key] = len(meshes)
                own = self.names.get(last) or name
                meshes.append({'name': own, 'primitives': []})
                node = {'name': own, 'mesh': groups[key]}
                if key[1]:
                    node['skin'] = 0
                for scene in scenes[1:] if far else scenes:
                    scene.append(len(nodes))
                nodes.append(node)
            meshes[groups[key]]['primitives'].append(primitive)
        out = {'asset': {'version': '2.0', 'generator': 'denut_install'}, 'scene': 0,
               'scenes': [{'name': 'near', 'nodes': scenes[0]}]}
        if scenes[1] != scenes[0]:
            out['scenes'].append({'name': 'all', 'nodes': scenes[1]})
        for node in nodes:
            if not node.get('children', True):
                del node['children']
        for scene in out['scenes']:
            if not scene['nodes']:
                del scene['nodes']
        for key, value in (('nodes', nodes), ('meshes', meshes), ('materials', [{'name': m} for m in materials])):
            if value:
                out[key] = value
        if self.bones:
            matrices = np.array([[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1] for _, _, (x, y, z), _ in self.bones], '<f4')
            out['skins'] = [{'inverseBindMatrices': self.glb.add(matrices), 'skeleton': 0,
                             'joints': list(range(1, 1 + len(self.bones)))}]
        return out


def write_glb(image, vertices, ranges, views, name):
    """(the glTF document, the binary chunk)"""
    glb, places = Glb(), {}
    meshes = Meshes(image, vertices, glb, places)
    draws = meshes.draws()
    strides = {at: vertices.strides[header] for at, header in vertices.at.items()}
    for i, data in enumerate(views):
        at = ranges[i][0] if i < len(ranges) else 0
        if i < len(ranges) and ranges[i][2] == 'indices':
            places[at] = glb.add_view(data, INDICES)
        elif at in strides:
            places[at] = glb.add_view(data, VERTICES, strides[at])
        else:
            glb.add_view(data)
    document = meshes.document(draws, name)
    document.update(accessors=glb.accessors, bufferViews=glb.views, buffers=[{'byteLength': len(glb.data)}])
    for key, left_out in (('accessors', not glb.accessors), ('bufferViews', not glb.views), ('buffers', not glb.data)):
        if left_out:  # glTF has no empty lists
            del document[key]
    return document, bytes(glb.data)


def convert(asset, seen=None):
    """(the .json, (the .glb's document, its binary chunk), the image, the reading codec)"""
    image = model_image(asset)
    codec = ModelCodec(image, space()['kKinds'], seen=seen)
    codec.VisitObjects('objects', 'ModelAsset')
    for shader in image.shaders:
        codec.Skip(shader.at, len(shader.code))
        for at in shader.objects:
            codec.Skip(at, len(shader.header))
    buffers = gpu_ranges(codec, image)
    codec.Skip(image.at['.gpu'], image.sizes['.gpu'])
    loose = codec.unvisited()
    if loose:
        raise Problem('no field holds %d bytes, the first at +0x%X of 0x%X' % (len(loose), loose[0], image.sizes['.data']))
    lost = [slot for slot in set(image.slots) - codec.slots if not image.in_texture(slot)]
    if lost:
        raise Problem('%d pointers were not visited, the first at +0x%X' % (len(lost), min(lost)))
    for _, target, _ in image.textures:
        texture_pixels(asset, target)
    document = {'asset': '0x%08x' % asset.aid, 'type': 'model', 'size': image.sizes['.data'], 'gpuSize': image.sizes['.gpu'], 'recordSize': image.size,
                'data': {'objects': codec.doc['objects']}, 'buffers': [], 'shaders': []}
    views, vertices = [], Vertices(image)
    image.vertices = vertices
    for at, size, kind in buffers:
        document['buffers'].append({'at': '0x%08x' % at, 'view': len(views)})
        if kind == 'vertices':
            views.append(vertices.pc(vertices.at[at]))
        else:  # a water grid's vertices are floats
            views.append((swap16 if kind == 'indices' else swap32)(bytes(image.data[at:at + size])))
    for shader in image.shaders:
        document['shaders'].append({'objects': ['0x%08x' % at for at in shader.objects], 'at': '0x%08x' % shader.at,
                                    'data': shader_document(shader)})
    return document, write_glb(image, vertices, buffers, views, '0x%08x' % asset.aid), image, codec


def texture_pixels(asset, target):
    """(section, offset, bytes) of the pixels of a texture record, as install/texture_files.cpp finds them: a mip pointer
    elsewhere is only fine for a texture whose levels are all in its base."""
    data = asset.region(target[0])
    record = data[target[1]:target[1] + 0x54]
    links = asset.caff.link()
    kind, levels = u32(record, 0x1C), record[0x30]
    width, height = struct.unpack_from('>HH', record, 0x24)
    if kind not in (check_texture.FLAT, check_texture.CUBE):
        try:
            return check_texture.textures_of(asset, *target)[2]
        except check_texture.Bad as e:
            raise Problem('a texture: %s' % e)
    try:
        layout = check_texture.Layout(u32(record, 0x18), width, height, 6 if kind else 1, kind == check_texture.CUBE, levels)
    except check_texture.Bad as e:
        raise Problem('a texture: %s' % e)
    base, mips = links.get((target[0], target[1] + 0x28)), links.get((target[0], target[1] + 0x2C))
    if not base or not mips and u32(record, 0x2C) != 0xFFFFFFFF or mips and layout.mip_size and mips != base:
        raise Problem('a texture whose pixels are in an unknown place')
    size = layout.mip_size if mips and layout.mip_size else layout.base_size if not layout.mip_size else align(layout.base_size, 4096) + layout.mip_size
    if base[1] + size > len(asset.region(base[0])):
        raise Problem("a texture whose pixels run past their section")
    return base[0], base[1], size


# ---- The loader.

def load(document, glb):
    """The block as src/assets/loaders/model.cpp builds it, without the textures' pixels: its bytes and its pointers."""
    views = [glb[1][view['byteOffset']:view['byteOffset'] + view['byteLength']] for view in glb[0].get('bufferViews', ())]
    codec = ModelCodec(document['recordSize'], space()['kKinds'], doc=document['data'])
    codec.VisitObjects('objects', 'ModelAsset')
    blob = codec.blob
    for buffer in document['buffers']:
        at = int(buffer['at'], 16)
        blob[at:at + len(views[buffer['view']])] = views[buffer['view']]
    for shader in document['shaders']:
        data = shader['data']
        header, code_at = data['headerSize'], data['headerSize'] + data['program']['codeOffset']
        record = check_types.Codec(code_at, doc=data)
        space()['VisitShaderRecord'](record, 0)
        at = int(shader['at'], 16)
        for place in shader['objects']:
            place = int(place, 16)
            blob[place:place + header] = record.blob[:header]
        literals = record.blob[header:]
        blob[at:at + len(literals)] = literals
    return blob, codec.pointers


# ---- The checks.

def accessor(glb, index):
    """An accessor's values, checked against its view as a viewer would."""
    own = glb[0]['accessors'][index]
    view = glb[0]['bufferViews'][own['bufferView']]
    kind, width = {BYTE: 'u1', SHORT: '<u2', FLOAT: '<f4'}[own['componentType']], {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[own['type']]
    bytes_ = np.dtype(kind).itemsize * width
    stride = view.get('byteStride', bytes_)
    if own['byteOffset'] + stride * (own['count'] - 1) + bytes_ > view['byteLength'] or own['count'] < 1 or view['byteOffset'] % 4:
        raise Problem('an accessor past its view')
    raw = np.frombuffer(glb[1], 'u1', view['byteLength'], view['byteOffset'])
    at = own['byteOffset'] + stride * np.arange(own['count'])[:, None] + np.arange(bytes_)
    values = raw[at].copy().view(kind)
    if 'min' in own and ((values.min(0) != np.array(own['min'], 'f4')).any() or (values.max(0) != np.array(own['max'], 'f4')).any()):
        raise Problem('an accessor with other bounds')
    return values / 255 if own.get('normalized') else values


def check_glb(glb, facts):
    document = json.loads(json.dumps(glb[0], allow_nan=False))
    if any(view['byteStride'] % 4 or not 4 <= view['byteStride'] <= 252 for view in document.get('bufferViews', ()) if 'byteStride' in view):
        raise Problem("a view's stride that glTF doesn't allow")
    parents = collections.Counter(child for node in document.get('nodes', ()) for child in node.get('children', ()))
    if any(n > 1 for n in parents.values()) or any(node in parents for scene in document['scenes'] for node in scene.get('nodes', ())):
        raise Problem('a node with two parents')
    # A bone's place is the sum of its offsets, so nothing in the bind pose turns.
    for skin in document.get('skins', ()):
        matrices, at = accessor(glb, skin['inverseBindMatrices']), {}
        for joint, matrix in zip(skin['joints'], matrices):
            parent = next((i for i in range(joint) if joint in document['nodes'][i].get('children', ())), 0)
            at[joint] = np.array(document['nodes'][joint]['translation']) + at.get(parent, 0)
            facts['bones'] += 1
            facts['bones out of place'] += bool(np.abs(at[joint] + matrix[12:15]).max() > 1e-3 * max(1, np.abs(at[joint]).max()))
    for mesh in document.get('meshes', ()):
        facts['meshes'] += 1
        for primitive in mesh['primitives']:
            values = {name: accessor(glb, i) for name, i in primitive['attributes'].items()}
            index = accessor(glb, primitive['indices'])
            count = len(values['POSITION'])
            facts['primitives'] += 1
            facts['triangles'] += len(index) // 3
            facts['named materials'] += 'material' in primitive
            if len(index) % 3 or index.max() >= count or any(len(v) != count for v in values.values()):
                raise Problem('a primitive whose accessors do not fit each other')
            if 'NORMAL' in values:
                length = np.linalg.norm(values['NORMAL'], axis=1)
                facts['normals not of length 1'] += int((np.abs(length - 1) > 1e-3).sum())
            if 'JOINTS_0' in values:
                if values['JOINTS_0'].max() >= len(document['skins'][0]['joints']):
                    raise Problem('a joint that is not there')
                facts['vertices whose weights are not 1'] += int((np.abs(values['WEIGHTS_0'].sum(1) - 1) > 0.01).sum())
            for name, v in values.items():
                if not np.isfinite(v).all():
                    facts['not finite in ' + name] += 1


def check_built(document, glb, image, codec, facts):
    blob, pointers = load(document, glb)
    check_fetches(image.vertices, blob, facts)
    if len(set(pointers)) != len(pointers):
        raise Problem('a pointer that would be moved twice')
    size = image.size
    built = Image(blob, {slot: struct.unpack_from('<I', blob, slot)[0] for slot in pointers})
    again = ModelCodec(built, space()['kKinds'], little=True)
    again.VisitObjects('objects', 'ModelAsset')
    if json.dumps(again.doc['objects']) != json.dumps(codec.doc['objects']):
        raise Problem('the built record reads back differently')
    kept = {p for p in pointers if p < size}
    if codec.slots - kept or not all(map(image.in_texture, kept - codec.slots)):
        raise Problem('other pointers')
    for shader in image.shaders:
        literals = u32(shader.header, u32(shader.header, 0x18))
        if swap32(bytes(blob[shader.at:shader.at + literals])) != shader.code[:literals] or any(blob[shader.at + literals:shader.at + len(shader.code)]):
            raise Problem("a shader's literals differ, or there's something where its microcode was")
    # A link must lead to something that's there after loading: texts move.
    texts = sorted(codec.text_ranges)
    for slot, target, path in codec.links:
        for start, end in texts:
            if start <= target < end:
                raise Problem('%s at +0x%X leads to a text' % (path, slot))


def check(job):
    path, wanted = job
    results = []
    for aid, make in bundles.assets_of(path):
        if aid not in wanted:
            continue
        wanted.discard(aid)
        problem, seen, facts = '', collections.defaultdict(list), collections.Counter()
        try:
            asset = make()
            document, glb, image, codec = convert(asset, seen)
            document = json.loads(json.dumps(document))
            check_built(document, glb, image, codec, facts)
            check_glb(glb, facts)
            facts.update(models=1, objects=len(document['data']['objects']), buffers=len(document['buffers']), shaders=len(document['shaders']),
                         textures=len(image.textures), pointers=len(image.slots), json=len(json.dumps(document)),
                         exact=sum(v['byteLength'] for v in glb[0].get('bufferViews', ())[:len(document['buffers'])]),
                         glb=len(glb[1]))
        except Problem as e:
            problem = str(e)
        except (struct.error, IndexError, KeyError, ValueError, TypeError, OverflowError, StopIteration) as e:
            line = e.__traceback__
            while line.tb_next:
                line = line.tb_next
            problem = '%s: %s in line %d' % (type(e).__name__, e, line.tb_lineno)
        fields = {key: collections.Counter(values).most_common(12) for key, values in seen.items()}
        results.append((aid, len(asset.raw), problem, facts, fields))
    return results


def image_hash(asset):
    """Of everything a model's files are made from, which no longer has the offsets of the bundle it was in."""
    image = model_image(asset)
    out = hashlib.sha256(image.data)
    out.update(repr((sorted(image.slots.items()), image.sizes, [(s.at, s.vertex, s.objects) for s in image.shaders])).encode())
    for at, target, size in image.textures:
        section, start, length = texture_pixels(asset, target)
        pixels = asset.region(section)[start:start + length]
        out.update(repr((at, size, length)).encode())
        out.update(used_pixels(asset, target, pixels))
    return out.hexdigest()


def used_pixels(asset, target, pixels):
    """The pixels, but only the used blocks if all levels are in the base: past those can be the bundle's next asset."""
    record = asset.region(target[0])[target[1]:target[1] + 0x54]
    if u32(record, 0x1C) != check_texture.FLAT:
        return pixels
    layout = check_texture.Layout(u32(record, 0x18), *struct.unpack_from('>HH', record, 0x24), 1, False, record[0x30])
    if layout.mip_size:
        return pixels
    levels = check_texture.read_levels(layout, np.frombuffer(bytes(pixels), 'u1'), None)
    return b''.join(levels[key].tobytes() for key in sorted(levels))


def hash_copies(job):
    path, wanted = job
    out = []
    for aid, make in bundles.assets_of(path):
        if aid in wanted:
            try:
                out.append((aid, image_hash(make()), path))
            except Problem as e:
                out.append((aid, 'problem: %s' % e, path))
    return out


def models_of(path):
    return path, {aid for aid, _ in bundles.assets_of(path) if is_model(aid)}


def check_copies(part, parts):
    files = [os.path.join(d, f) for folder in bundles.FOLDERS for d, _, names in os.walk(folder) for f in names]
    files = [f for f in files if os.path.getsize(f) > 120 and '.' not in os.path.basename(f)]
    with Pool(bundles.JOBS) as pool:
        held = dict(pool.imap_unordered(models_of, files, 4))
        count = collections.Counter(aid for ids in held.values() for aid in ids)
        jobs = [(path, {a for a in ids if count[a] > 1 and a % parts == part - 1}) for path, ids in held.items()]
        found = collections.defaultdict(list)
        for done in pool.imap_unordered(hash_copies, [job for job in jobs if job[1]], 1):
            for aid, value, path in done:
                found[aid].append((value, path))
    print('%d models, %d of them in several files' % (len(count), sum(n > 1 for n in count.values())))
    differ = {aid: copies for aid, copies in found.items() if len({value for value, _ in copies}) > 1}
    print('%d copies of %d models compared; %d models with copies that differ, %d copies with problems' % (
        sum(map(len, found.values())), len(found), len(differ), sum(v.startswith('problem') for c in found.values() for v, _ in c)))
    for aid, copies in list(differ.items())[:12]:
        groups = collections.defaultdict(list)
        for value, path in copies:
            groups[value[:40]].append(os.path.relpath(path, bundles.ROOT))
        print('  %08x' % aid, {k: v[:3] for k, v in groups.items()})


def is_model(aid):
    return bundles.type_of(aid) in ('model', 'modelextras', 'accessorymodel')


def split_jobs(part, parts, most=24):
    for path, ids in bundles.index().items():
        ids = [a for a in ids if is_model(a) and a % parts == part - 1]
        for i in range(0, len(ids), most):
            yield path, set(ids[i:i + most])


def report(results):
    bad = [r for r in results if r[2]]
    print('%d models, %d with problems' % (len(results), len(bad)))
    import re
    shape = lambda text: re.sub(r'0x[0-9A-Fa-f]+|\d+', '#', text)
    for why, count in collections.Counter(shape(r[2]) for r in bad).most_common(16):
        example = min((r for r in bad if shape(r[2]) == why), key=lambda r: r[1])
        print('    %5d  0x%08x: %s' % (count, example[0], example[2]))
    total = collections.Counter()
    fields = collections.defaultdict(collections.Counter)
    for r in results:
        total += r[3]
        for key, common in r[4].items():
            fields[key].update(dict(common))
    print('  ' + ', '.join('%d %s' % (n, name) for name, n in total.items()))
    ids = {'%08x' % a for aids in bundles.index().values() for a in aids}
    for (path, kind), values in sorted(fields.items()):
        guess = 'unclean' if kind == 'unclean text' else check_types.looks(kind, values.most_common(), ids)
        if guess:
            examples = ' '.join(v[:16].hex() for v, _ in values.most_common(4) if any(v))
            print('      ? %s (%s) looks like %s: %s' % (path, kind, guess, examples))


def model(aid):
    for path, ids in split_jobs(1, 1):
        for a, make in bundles.assets_of(path) if aid in ids else ():
            if a == aid:
                return make()


def draw(glb, size=640):
    """The near scene from the front, the side and halfway, lit along the view; samples of every triangle into a depth buffer."""
    document = glb[0]
    parts = []
    for node in document['scenes'][0].get('nodes', ()):
        for primitive in document['meshes'][document['nodes'][node]['mesh']]['primitives'] if 'mesh' in document['nodes'][node] else ():
            index = accessor(glb, primitive['indices']).astype(int).reshape(-1, 3)
            points = accessor(glb, primitive['attributes']['POSITION'])[index]
            normals = accessor(glb, primitive['attributes']['NORMAL'])[index] if 'NORMAL' in primitive['attributes'] else \
                np.repeat(np.cross(points[:, 1] - points[:, 0], points[:, 2] - points[:, 0])[:, None], 3, 1)
            hue = primitive.get('material', -1) * 2.399
            parts.append((points, normals, np.tile(0.75 + 0.25 * np.cos([hue, hue + 2.1, hue + 4.2]), (len(index), 1))))
    if not parts:
        return None
    points, normals, colours = [np.concatenate(x) for x in zip(*parts)]
    low, high = np.percentile(points.reshape(-1, 3), 0.5, axis=0), np.percentile(points.reshape(-1, 3), 99.5, axis=0)
    out = np.full((size, size * 3, 3), 32, 'u1')
    for view, turn in enumerate((0.0, math.pi / 2, math.pi / 5)):
        c, s, tilt = math.cos(turn), math.sin(turn), 0.35 if view == 2 else 0.0
        spin = np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]]) @ np.eye(3)
        spin = np.array([[1, 0, 0], [0, math.cos(tilt), -math.sin(tilt)], [0, math.sin(tilt), math.cos(tilt)]]) @ spin
        p, n = (points - (low + high) / 2) @ spin.T, normals @ spin.T
        scale = size * 0.9 / max(np.linalg.norm(high - low), 1e-6)
        x, y = p[..., 0] * scale + size / 2, size / 2 - p[..., 1] * scale
        # Front faces turn anticlockwise, as glTF has them; the others are left out.
        area = (x[:, 1] - x[:, 0]) * (y[:, 2] - y[:, 0]) - (x[:, 2] - x[:, 0]) * (y[:, 1] - y[:, 0])
        depth, picture = np.full(size * size, -np.inf), np.full((size * size, 3), 32.0)
        edge = np.maximum(np.ptp(x, axis=1), np.ptp(y, axis=1))
        steps = np.clip(np.ceil(edge * 1.5), 1, 400).astype(int)
        for step in np.unique(steps):
            own = np.nonzero((steps == step) & (area < 0))[0]
            a, b_ = np.meshgrid(np.arange(step + 1), np.arange(step + 1))
            a, b_ = a[a + b_ <= step] / step, b_[a + b_ <= step] / step
            weights = np.stack([1 - a - b_, a, b_])
            for chunk in np.array_split(own, max(1, len(own) * len(a) // 2000000 + 1)):
                if not len(chunk):
                    continue
                px, py, pz = (x[chunk] @ weights).astype(int).ravel(), (y[chunk] @ weights).astype(int).ravel(), (p[chunk, :, 2] @ weights).ravel()
                light = (n[chunk, :, 2] @ weights).ravel()
                shade = 40 + 200 * np.clip(light, 0, 1)[:, None] * np.repeat(colours[chunk], len(a), 0)
                inside = (px >= 0) & (px < size) & (py >= 0) & (py < size)
                at, z, shade = (py * size + px)[inside], pz[inside], shade[inside]
                order = np.argsort(z, kind='stable')
                at, z, shade = at[order], z[order], shade[order]
                last = np.zeros(size * size, int) - 1
                last[at] = np.arange(len(at))  # the nearest comes last
                hit = np.nonzero(last >= 0)[0]
                hit = hit[z[last[hit]] > depth[hit]]
                depth[hit], picture[hit] = z[last[hit]], shade[last[hit]]
        out[:, view * size:(view + 1) * size] = np.clip(picture, 0, 255).reshape(size, size, 3)
    return out


def write_png(path, picture):
    rows = b''.join(b'\0' + row.tobytes() for row in picture)
    chunk = lambda name, data: struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    with open(path, 'wb') as out:
        out.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', picture.shape[1], picture.shape[0], 8, 2, 0, 0, 0)) +
                  chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def main(arguments):
    if arguments[:1] == ['--show']:
        print(json.dumps(convert(model(int(arguments[1], 16)))[0], indent=1))
        return
    if arguments[:1] == ['--png']:
        for aid in arguments[2:]:
            picture = draw(convert(model(int(aid, 16)))[1])
            if picture is not None:
                write_png(os.path.join(arguments[1], aid + '.png'), picture)
        return
    copies = arguments[:1] == ['--copies']
    rest = arguments[copies:]
    part, parts = map(int, rest[0].split('/')) if rest else (1, 1)
    if copies:
        check_copies(part, parts)
        return
    with Pool(bundles.JOBS) as pool:
        report([r for done in pool.imap_unordered(check, list(split_jobs(part, parts)), 1) for r in done])


if __name__ == '__main__':
    main(sys.argv[1:])
