"""Reads the game's bundles, stream bundles and loose Caffs, for the asset checks. Never writes to the game's files."""
import bisect
import collections
import ctypes as C
import itertools
import mmap
import os
import pickle
import re
import struct
from multiprocessing import Pool

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FOLDERS = [os.path.join(ROOT, 'assets'), os.path.join(ROOT, 'update')]
INDEX = os.path.join(ROOT, 'out', 'assets', 'check_index.pickle')
PACKED = 0x0FF512ED
JOBS = 4


def type_names():
    text = open(os.path.join(ROOT, 'src', 'core', 'asset_id.cpp'), encoding='utf8').read()
    return re.findall(r'^\s*\{"(\w+)", -?[\d.]+f?,', text[text.index('kAssetTypes[AssetType_Count]'):], re.M)[:88]


TYPES = type_names()


def type_of(aid):
    return TYPES[aid >> 24] if aid >> 24 < len(TYPES) else 'type%d' % (aid >> 24)


class Lzx:
    """Windows' own LZX decoder: each packed block is handed to it as a cabinet of one file."""

    def __init__(self):
        cab, crt = C.CDLL('cabinet.dll'), C.CDLL('msvcrt')
        crt.malloc.restype, crt.malloc.argtypes, crt.free.argtypes = C.c_void_p, [C.c_size_t], [C.c_void_p]
        handle, call = C.c_ssize_t, C.CFUNCTYPE
        self.at, self.next, self.source, self.out = {}, 1, b'', bytearray()

        def open_(name, flags, mode):
            self.at[self.next] = 0
            self.next += 1
            return self.next - 1

        def read(h, p, n):
            data = self.source[self.at[h]:self.at[h] + n]
            C.memmove(p, data, len(data))
            self.at[h] += len(data)
            return len(data)

        def write(h, p, n):
            self.out += C.string_at(p, n)
            return n

        def close(h):
            self.at.pop(h, None)
            return 0

        def seek(h, offset, whence):
            self.at[h] = offset + (0, self.at[h], len(self.source))[whence]
            return self.at[h]

        moves = call(C.c_uint, handle, C.c_void_p, C.c_uint)
        self.calls = [call(C.c_void_p, C.c_ulong)(crt.malloc), call(None, C.c_void_p)(crt.free),
                      call(handle, C.c_char_p, C.c_int, C.c_int)(open_), moves(read), moves(write),
                      call(C.c_int, handle)(close), call(C.c_long, handle, C.c_long, C.c_int)(seek)]
        self.notify = call(handle, C.c_int, C.c_void_p)(lambda kind, p: {2: 9999, 3: 1}.get(kind, 0))
        self.error = (C.c_int * 3)()
        cab.FDICreate.restype = C.c_void_p
        self.cab, self.context = cab, cab.FDICreate(*self.calls, C.c_int(-1), self.error)

    def unpack(self, frames, sizes, window):
        # An odd uncompressed run lacks the pad cabinets have, which the decoder reads at the start of the next frame.
        frames = [(b'\0' if i and len(frames[i - 1]) & 1 else b'') + f for i, f in enumerate(frames)]
        frames = [f + b'\0' if len(f) & 1 else f for f in frames]
        total = sum(sizes)
        body = b''.join(struct.pack('<IHH', 0, len(f), n) + f for f, n in zip(frames, sizes))
        file = struct.pack('<IIHHHH', total, 0, 0, 0, 0, 0x20) + b'a\0'
        folder = struct.pack('<IHH', 44 + len(file), len(frames), 3 | window << 8)
        self.source = (b'MSCF' + struct.pack('<IIIIIBBHHHHH', 0, 44 + len(file) + len(body), 0, 44, 0, 3, 1, 1, 1, 0, 0, 0)
                       + folder + file + body)
        self.out = bytearray()
        done = self.cab.FDICopy(C.c_void_p(self.context), b'a', b'', 0, self.notify, None, None)
        if not done or len(self.out) != total:
            raise ValueError('lzx error %d: %d of %d bytes' % (self.error[0], len(self.out), total))
        return bytes(self.out)


class Packed:
    """A 0FF512ED file's contents, unpacked block by block as they're asked for (0x826F5C90, 0x826F6378)."""
    lzx = None

    def __init__(self, raw):
        flags = struct.unpack('>I', raw[12:16])[0]
        count, width = flags >> 6 & 0xFFFF, (20, 32)[flags >> 22 & 3]
        self.raw, self.window, self.block, self.count = raw, (flags & 15) + 15, 0x8000 << (flags >> 4 & 3), count
        table = (count * width + 7) // 8
        bits = int.from_bytes(raw[16:16 + table], 'big')
        self.sizes = [bits >> (table * 8 - (i + 1) * width) & ((1 << width) - 1) for i in range(count)]
        self.head = 16 + (count * width + 31) // 32 * 4
        self.starts = [0] + list(itertools.accumulate(self.sizes))
        self.size = self.starts[-1] if count else len(raw) - 16
        self.blocks = {}

    def unpacked(self, index):
        if index not in self.blocks:
            data = self.raw[index * self.block or self.head:(index + 1) * self.block]
            size = self.sizes[index]
            if data[:2] == b'\0\0':
                self.blocks[index] = bytes(data[2:2 + size])
            else:
                Packed.lzx = Packed.lzx or Lzx()
                frames, at = [], 0
                sizes = [min(0x8000, size - i) for i in range(0, size, 0x8000)]
                for _ in sizes:
                    n = struct.unpack_from('>H', data, at)[0]
                    frames.append(bytes(data[at + 2:at + 2 + n]))
                    at += 2 + n
                self.blocks[index] = Packed.lzx.unpack(frames, sizes, self.window)
        return self.blocks[index]

    def __getitem__(self, key):
        start, end, _ = key.indices(self.size)
        if not self.count:
            return self.raw[16 + start:16 + end]
        out = []
        index = bisect.bisect_right(self.starts, start) - 1
        while start < end:
            part = self.unpacked(index)[start - self.starts[index]:][:end - start]
            out.append(part)
            start += len(part)
            index += 1
        return b''.join(out)


def open_file(path):
    with open(path, 'rb') as f:
        data = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    return Packed(data) if data[:4] == struct.pack('>I', PACKED) else data


Section = collections.namedtuple('Section', 'name at size symbol')
Symbol = collections.namedtuple('Symbol', 'id at size section')  # section is 1-based


class Caff:
    def __init__(self, data, start=0):
        header = data[start:start + 120]
        self.data = data
        words = struct.unpack('>13I', header[0x14:0x48])
        named, count, relocations = words[2], words[3], (words[6:8], words[10:12])
        sections, names_size = header[0x49], struct.unpack('>I', header[0x4C:0x50])[0]
        info_size, fixup_size = struct.unpack('>I', header[0x60:0x64])[0], struct.unpack('>I', header[0x74:0x78])[0]
        at = start + 120
        info, fixups = data[at:at + info_size], data[at + info_size:at + info_size + fixup_size]
        at += info_size + fixup_size
        names = info[33 * sections:33 * sections + names_size]
        self.sections = []
        for i in range(sections):
            name, _, symbol, size, _, _, _, _, stored = struct.unpack('>IB7I', info[33 * i:33 * i + 33])
            if stored != size:
                raise ValueError('a packed section')
            self.sections.append(Section(names[name:names.index(b'\0', name)].decode(), at, size, symbol))
            at += size
        self.end = at
        at = 33 * sections + names_size
        size = struct.unpack_from('>I', info, at)[0]
        at += 4 + (4 * named + size if size else 0)
        at += 4 + struct.unpack_from('>I', info, at)[0]
        self.symbols = [Symbol(*struct.unpack_from('>3IB', info, at + 14 * i)) for i in range(count)]
        self.own_symbol = next((self.symbols[s.symbol - 1].id for s in self.sections if s.symbol), 0)
        self.parts = collections.defaultdict(dict)
        for symbol in self.symbols:
            self.parts[symbol.id][self.sections[symbol.section - 1].name] = symbol
        self.links = {}  # (section, offset) -> (section, offset) of every pointer
        words = struct.unpack('>%dI' % (len(fixups) // 4), fixups[:len(fixups) // 4 * 4])
        at = 0
        self.records = []
        for records, offsets in relocations:
            tables, slots = words[at:at + 3 * records], words[at + 3 * records:at + 3 * records + offsets]
            at += 3 * records + offsets
            used = 0
            for i in range(records):
                source, target, n = tables[3 * i:3 * i + 3]
                self.records.append((self.symbols[source - 1], self.symbols[target - 1], slots[used:used + n]))
                used += n
        self.loaded = {}

    def section(self, index):
        if index not in self.loaded:
            s = self.sections[index - 1]
            self.loaded[index] = self.data[s.at:s.at + s.size]
        return self.loaded[index]

    def link(self):
        if not self.links:
            for source, target, slots in self.records:
                data = self.section(source.section)
                for slot in slots:
                    value = struct.unpack_from('>I', data, source.at + slot)[0]
                    self.links[source.section, source.at + slot] = target.section, target.at + value
        return self.links

    def bundle(self):
        """[(asset id, symbol id)] of a bundle, None for any other Caff (0x82290508, 0x829FF110)."""
        last = self.symbols[-1]
        if last.size < 24:
            return None
        base = self.sections[last.section - 1].at + last.at
        version, _, entries, count, _, _ = struct.unpack('>f5I', self.data[base:base + 24])
        if not (0 < version < 1e4 and 0 < count and entries + 8 * count <= last.size):
            return None
        words = struct.unpack('>%dI' % (2 * count), self.data[base + entries:base + entries + 8 * count])
        skip = self.own_symbol
        entries = [(aid, symbol + (1 if skip and symbol >= skip else 0)) for aid, symbol in zip(words[::2], words[1::2])]
        # A loctext's text can pass for a bundle's header, but not for the symbols of its Caff.
        return entries if all(symbol in self.parts for _, symbol in entries) else None


class Asset:
    """An asset's parts as the codec sees them: part 0 is its own .data, part n its Caff's section n."""

    def __init__(self, aid, caff=None, symbol=0, raw=b''):
        self.aid, self.caff, self.raw = aid, caff, raw
        if caff:
            own = caff.parts[symbol]['.data']
            self.own = own
            self.sizes = {name: part.size for name, part in caff.parts[symbol].items()}
            self.raw = bytes(caff.section(own.section)[own.at:own.at + own.size])

    def region(self, index):
        return self.caff.section(index) if index else self.raw

    def pointer(self, region, offset):
        if not self.caff:
            return None
        own = self.own
        slot = (region, offset) if region else (own.section, own.at + offset)
        target = self.caff.link().get(slot)
        if target and target[0] == own.section and own.at <= target[1] < own.at + own.size:
            return 0, target[1] - own.at
        return target


def assets_of(path):
    """Yields (asset id, function making its Asset) for everything in a file."""
    data = open_file(path)
    if data[:4] == b'CAFF':
        caff = Caff(data)
        entries = caff.bundle()
        if entries is None:
            parts = os.path.relpath(path, ROOT).split(os.sep)
            name = parts[-1] if parts[1] == 'loctext' else ''.join(parts[2:])
            entries = [(int(name, 16), caff.symbols[0].id)]
        for aid, symbol in entries:
            yield aid, lambda aid=aid, symbol=symbol: Asset(aid, caff, symbol)
    elif len(data[:20]) == 20 and struct.unpack('>I', data[4:8])[0] == 12:
        count, _, dependencies = struct.unpack('>3I', data[8:20])
        base = 20 + 4 * dependencies
        for i in range(count):
            aid, at, size = struct.unpack('>3I', data[base + 12 * i:base + 12 * i + 12])
            if not aid:  # one stream bundle has an empty entry without an id
                continue
            if data[at:at + 4] == b'CAFF':
                def make(aid=aid, at=at):
                    caff = Caff(data, at)
                    return Asset(aid, caff, caff.symbols[0].id)
            else:
                def make(aid=aid, at=at, size=size):
                    return Asset(aid, raw=bytes(data[at:at + size]))
            yield aid, make


def _ids(path):
    return path, [aid for aid, _ in assets_of(path)]


def index():
    """{path: [asset id, ...]}, each asset under one file; loctext is under each language's."""
    if not os.path.exists(INDEX):
        files = [os.path.join(d, f) for folder in FOLDERS for d, _, names in os.walk(folder) for f in names]
        files = [f for f in files if os.path.getsize(f) > 120 and '.' not in os.path.basename(f)]
        with Pool(JOBS) as pool:
            found = pool.map(_ids, sorted(files, key=os.path.getsize, reverse=True), 1)
        seen, out = set(), {}
        for path, ids in sorted(found, key=lambda x: x[0]):
            texts = 'loctext' in path
            mine = [aid for aid in dict.fromkeys(ids) if texts or aid not in seen]
            seen.update(mine)
            if mine:
                out[path] = mine
        os.makedirs(os.path.dirname(INDEX), exist_ok=True)
        with open('%s.%d' % (INDEX, os.getpid()), 'wb') as f:
            pickle.dump(out, f)
        os.replace(f.name, INDEX)
    with open(INDEX, 'rb') as f:
        return pickle.load(f)
