"""Checks install/texture_layout.cpp's understanding of the Xbox's textures, over every texture, font and ddstexture.

    python tools/assets/check_texture.py [part/parts]       check them all, or one of so many parts that can run side by side
    python tools/assets/check_texture.py --png folder id... write the textures' levels as pictures

Every byte of a texture's pixels must belong to a level or be padding, the levels must fill their part exactly, and each
level must look like the one above it at half its size, which it only does when the tiling and the packed tail are right.
"""
import collections
import os
import struct
import sys
from multiprocessing import Pool

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bundles

FLAT, CUBE, VOLUME, FRAMES, ARRAY = 0, 2, 3, 4, 5
FOLLOWS = 0xFFFFFFFF  # a mip offset: the mips come after the base
PAGE = 4096
TYPES = ('texture', 'font', 'ddstexture')

# format & 0x3F: (texels across a block, its bytes), of 0x821D70A8 and word_82005200.
BLOCKS = {2: (1, 1), 6: (1, 4), 18: (4, 8), 19: (4, 16), 20: (4, 16), 49: (4, 16), 60: (4, 8)}
# kFormats, all that occur: {D3DFORMAT: DXGI_FORMAT}
FORMATS = {0x04900102: 65, 0x28000102: 61, 0x18280086: 87, 0x1A200186: 28, 0x1A200152: 71, 0x1A200153: 74, 0x1A200154: 77,
           0x1A200171: 83, 0x1A20017C: 49}
MAX_SIDE, MAX_SLICES = 8192, 512


class Bad(Exception):
    pass


def log2_up(value):
    return (value - 1).bit_length()


def align(value, to):
    return (value + to - 1) // to * to


def tiled_offset(x, y, width, size):
    """0x822DC370, in blocks."""
    shift = size.bit_length() - 1
    low = (((4 * y) & 0x18) + (x & 7)) << shift
    v = ((((width + 31) >> 5) * (y >> 5) + (x >> 5)) << (shift + 7)) + 2 * (((8 * y) & 8) + (low & ~15)) \
        + ((y & 8) << (shift + 3)) + (low & 15)
    return (4 * (2 * (((16 * y) & 0x100) + (v & ~0x1FF)) + (v & 0x1C0)) + ((8 * (((2 * y) & ~15) + x)) & 0xC0) + (v & 0x3F)) >> shift


class Layout:
    """0x82255DC0 and 0x821D7140 for a texture of one format, without a border."""

    def __init__(self, format, width, height, slices, cube, levels):
        if format not in FORMATS:
            raise Bad('format 0x%X' % format)
        if not (0 < width <= MAX_SIDE and 0 < height <= MAX_SIDE and 0 < slices <= MAX_SLICES and levels) or cube and width != height:
            raise Bad('%dx%dx%d with %d levels' % (width, height, slices, levels))
        if levels > log2_up(max(width, height)) + 1:
            raise Bad('%d levels in %dx%d' % (levels, width, height))
        self.format, self.width, self.height, self.slices, self.levels = format, width, height, slices, levels
        self.texels, self.size = BLOCKS[format & 0x3F]
        self.tiled, self.endian = format >> 8 & 1, format >> 6 & 3
        self.logs = log2_up(width), log2_up(height)
        self.packed = levels > 1
        self.tail = max(min(self.logs) - 4, 0) if self.packed else levels
        self.many = slices > 1
        self.mip_slices = 6 if cube else align(slices, 4) if self.many else 1
        column, rows = self.surface(0)
        size = column * rows * self.size
        self.base_size = (align(size, PAGE) if self.tiled or self.many else size) * slices
        self.mip_size = self.mip_slices * sum(self.surface_size(i) for i in range(1, min(levels - 1, self.tail) + 1))

    def surface(self, level):
        """The blocks across and down the memory of a level: the tail's for every level in it."""
        level = min(level, self.tail)
        if level or self.packed and min(self.logs) <= 4:
            width, height = (max(1 << log >> level, 1) for log in self.logs)
        else:
            width, height = self.width, self.height
        width, height = align(width, self.texels) // self.texels, align(height, self.texels) // self.texels
        across = 32 if self.tiled else max(32, 256 // self.size)
        down = 1 if not self.tiled and not self.packed and not self.many else 32
        return align(width, across), align(height, down)

    def surface_size(self, level):
        columns, rows = self.surface(level)
        return align(columns * rows * self.size, PAGE)

    def tail_offset(self, level):
        """0x8263DD48: a level's texel in the tail."""
        if not self.packed or level < self.tail:
            return 0, 0
        i = level - self.tail
        logs = [max(log - self.tail, 0) for log in self.logs]
        axis = 1 if logs[1] < logs[0] else 0
        at = [0, 0]
        if i < 3:
            at[axis] = 16 >> i
        else:
            at[axis ^ 1] = (1 << logs[axis ^ 1]) >> (i - 2)
            if at[axis ^ 1] < 4:
                raise Bad('level %d is on another slice of the tail' % level)
        return tuple(at)

    def place(self, level, slice):
        """(whether it's in the base, where its surface starts there)"""
        level = min(level, self.tail)
        if not level:
            return True, slice * (self.base_size // self.slices)
        before = sum(self.surface_size(i) for i in range(1, level))
        return False, self.mip_slices * before + slice * self.surface_size(level)

    def blocks_of(self, level):
        width, height = max(self.width >> level, 1), max(self.height >> level, 1)
        return align(width, self.texels) // self.texels, align(height, self.texels) // self.texels

    cache = {}

    def indices(self, level):
        """The place of each of a level's blocks on its surface, in blocks."""
        pitch, _ = self.surface(level)
        across, down = self.blocks_of(level)
        x0, y0 = (v // self.texels for v in self.tail_offset(level))
        key = self.tiled, pitch, across, down, x0, y0, self.size
        if key not in self.cache:
            if len(self.cache) > 300:
                self.cache.clear()
            y, x = np.mgrid[y0:y0 + down, x0:x0 + across]
            self.cache[key] = tiled_offset(x, y, pitch, self.size) if self.tiled else y * pitch + x
        return self.cache[key]


def swap(data, endian):
    if endian == 0:
        return data
    if endian == 1:
        return data.reshape(-1, 2)[:, ::-1].reshape(-1)
    if endian == 2:
        return data.reshape(-1, 4)[:, ::-1].reshape(-1)
    raise Bad('endian %d' % endian)


def read_levels(layout, base, mips, used=None):
    """{(level, slice): the level's blocks, in PC byte order}; the levels of a part that's None are left out."""
    out = {}
    for level in range(layout.levels):
        for slice in range(layout.slices):
            in_base, at = layout.place(level, slice)
            data = base if in_base else mips
            if data is None:
                continue
            size = align(layout.surface_size(level), 1) if layout.surface_size(level) <= len(data) - at else len(data) - at
            blocks = data[at:at + size // layout.size * layout.size].reshape(-1, layout.size)
            index = layout.indices(level)
            if index.max() >= len(blocks):
                raise Bad('level %d runs past its data' % level)
            if used is not None:
                mask = used[0 if in_base else 1]
                mask[at // layout.size + index] += 1
            out[level, slice] = swap(blocks[index].reshape(-1), layout.endian).reshape(index.shape + (layout.size,))
    return out


# ---- Decoding, to look at them.

def palette565(c0, c1, three):
    def rgb(c):
        r, g, b = c >> 11 & 31, c >> 5 & 63, c & 31
        return np.stack([r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2], -1).astype(np.int32)
    a, b = rgb(c0), rgb(c1)
    four = np.stack([a, b, (2 * a + b) // 3, (a + 2 * b) // 3], -2)
    if not three:
        return four, None
    other = np.stack([a, b, (a + b) // 2, 0 * a], -2)
    punch = c0 <= c1
    return np.where(punch[..., None, None], other, four), punch


def color_block(b, three):
    b = b.astype(np.uint32)
    c0, c1 = b[..., 0] | b[..., 1] << 8, b[..., 2] | b[..., 3] << 8
    bits = b[..., 4] | b[..., 5] << 8 | b[..., 6] << 16 | b[..., 7] << 24
    pal, punch = palette565(c0, c1, three)
    index = bits[..., None] >> (2 * np.arange(16, dtype=np.uint32)) & 3
    rgb = np.take_along_axis(pal, index[..., None].astype(np.int64), -2)
    alpha = np.full(index.shape, 255) if punch is None else np.where(punch[..., None] & (index == 3), 0, 255)
    return rgb, alpha


def alpha_block(b):
    b = b.astype(np.int64)
    a, c = b[..., 0], b[..., 1]
    bits = sum(b[..., 2 + i] << (8 * i) for i in range(6))
    eight = [a, c] + [((7 - i) * a + i * c) // 7 for i in range(1, 7)]
    six = [a, c] + [((5 - i) * a + i * c) // 5 for i in range(1, 5)] + [0 * a, 0 * a + 255]
    pal = np.where((a > c)[..., None], np.stack(eight, -1), np.stack(six, -1))
    return np.take_along_axis(pal, bits[..., None] >> (3 * np.arange(16)) & 7, -1)


def ctx1_block(b):
    """0x827E6110: two big-endian (red, green) pairs, then two bits a texel, the thirds rounded."""
    b = b.astype(np.int64)
    c0, c1 = np.stack([b[..., 1], b[..., 0]], -1), np.stack([b[..., 3], b[..., 2]], -1)
    pal = np.stack([c0, c1, (2 * c0 + c1 + 1) // 3, (c0 + 2 * c1 + 1) // 3], -2)
    bits = b[..., 4] | b[..., 5] << 8 | b[..., 6] << 16 | b[..., 7] << 24
    index = bits[..., None] >> (2 * np.arange(16)) & 3
    return np.take_along_axis(pal, index[..., None], -2)


def rgba(format, blocks):
    """The texels of a level as rows of (r, g, b, a)."""
    kind = format & 0x3F
    down, across = blocks.shape[:2]
    if kind == 2:
        alpha = blocks[..., 0].astype(np.int32)
        return np.stack([alpha, alpha, alpha, 0 * alpha + 255], -1)
    if kind == 6:
        order = [2, 1, 0, 3] if format >> 18 & 7 == 2 else [0, 1, 2, 3]
        return blocks[..., order].astype(np.int32)
    if kind == 18:
        rgb, alpha = color_block(blocks, True)
    elif kind == 19:
        rgb, _ = color_block(blocks[..., 8:], False)
        alpha = np.stack([blocks[..., i // 2] >> (4 * (i & 1)) & 15 for i in range(16)], -1).astype(np.int32) * 17
    elif kind == 20:
        rgb, _ = color_block(blocks[..., 8:], False)
        alpha = alpha_block(blocks[..., :8])
    else:
        pair = ctx1_block(blocks) if kind == 60 else np.stack([alpha_block(blocks[..., :8]), alpha_block(blocks[..., 8:])], -1)
        n = pair / 127.5 - 1
        z = np.sqrt(np.clip(1 - (n ** 2).sum(-1, keepdims=True), 0, 1))
        rgb, alpha = np.concatenate([pair, (z * 127.5 + 127.5).astype(np.int64)], -1), np.full(pair.shape[:-1], 255)
    texels = np.concatenate([rgb, alpha[..., None]], -1).reshape(down, across, 4, 4, 4)
    return texels.transpose(0, 2, 1, 3, 4).reshape(down * 4, across * 4, 4).astype(np.int32)


def image(layout, level, blocks):
    width, height = max(layout.width >> level, 1), max(layout.height >> level, 1)
    return rgba(layout.format, blocks)[:height, :width]


# ---- The record.

def textures_of(asset, region, at):
    """The textures of the record there: [(layout, base or None, mips or None)], and the bytes of its pixels."""
    data = asset.region(region)
    record = data[at:at + 0x54]
    word = lambda offset: struct.unpack_from('>I', record, offset)[0]
    format, kind, levels = word(0x18), word(0x1C), record[0x30]
    width, height = struct.unpack_from('>HH', record, 0x24)
    if record[:0x18] != b'texture\00004.05.05.0032'.ljust(0x18, b'\0'):
        raise Bad('its name or version')
    if any(record[0x20:0x24]) or any(record[0x31:0x34]):
        raise Bad('a gap that isn\'t zero')
    count = word(0x38) if kind != FLAT and kind != CUBE else 0

    def link(slot_region, slot):
        return asset.pointer(slot_region, slot), struct.unpack_from('>I', asset.region(slot_region), slot)[0]

    parts = []
    if kind in (FLAT, CUBE, ARRAY):
        slices = {FLAT: 1, CUBE: 6, ARRAY: count}[kind]
        if kind == CUBE and width != height:
            raise Bad('a cube that isn\'t square')
        parts.append((Layout(format, width, height, slices, kind == CUBE, levels), link(region, at + 0x28), link(region, at + 0x2C)))
    elif kind == FRAMES:
        lists = [asset.pointer(region, at + slot) for slot in (0x34, 0x3C, 0x40, 0x44, 0x48, 0x4C)]
        if None in lists:
            raise Bad('a list that\'s missing')
        for i in range(count):
            w, h, n = (struct.unpack_from('>I', asset.region(r), o + 4 * i)[0] for r, o in lists[3:])
            parts.append((Layout(format, w, h, 1, False, n), link(lists[1][0], lists[1][1] + 4 * i), link(lists[2][0], lists[2][1] + 4 * i)))
        if asset.pointer(region, at + 0x28) != parts[0][1][0]:
            raise Bad('baseData isn\'t the first frame\'s base')
        if (width, height, levels) != (parts[0][0].width, parts[0][0].height, parts[0][0].levels):
            raise Bad('its size isn\'t the first frame\'s')
    else:
        raise Bad('kind %d' % kind)

    out, ranges = [], []
    for layout, (base, _), (mips, offset) in parts:
        if not base:
            raise Bad('no base')
        pixels = asset.region(base[0])
        take = lambda start, size: np.frombuffer(bytes(pixels[start:start + size]), np.uint8)
        if mips and mips != base:
            raise Bad('mips of their own at %s' % (mips,))
        if not mips and offset != FOLLOWS:
            raise Bad('a mip offset of 0x%X' % offset)
        if not mips or not layout.mip_size:
            size = align(layout.base_size, PAGE) if layout.mip_size else layout.base_size
            out.append((layout, take(base[1], layout.base_size), take(base[1] + size, layout.mip_size)))
            size += layout.mip_size
        else:
            out.append((layout, None, take(base[1], layout.mip_size)))
            size = layout.mip_size
        ranges.append((base[0], base[1], size))
    for a, b in zip(ranges, ranges[1:]):
        if a[0] != b[0] or a[1] + a[2] != b[1]:
            raise Bad('its frames don\'t follow each other')
    return kind, out, (ranges[0][0], ranges[0][1], sum(size for _, _, size in ranges))


def half(texels):
    height, width = texels.shape[:2]
    texels = texels[:max(height & ~1, 1), :max(width & ~1, 1)].astype(np.float32)
    if height > 1:
        texels = (texels[::2] + texels[1::2]) / 2
    if width > 1:
        texels = (texels[:, ::2] + texels[:, 1::2]) / 2
    return texels


def look_alike(layout, levels):
    """The mean difference of each level from the one above, against that from the same level turned upside down."""
    out = []
    for level in range(1, layout.levels):
        if (level - 1, 0) not in levels or max(layout.width, layout.height) >> level > 128:
            continue
        for slice in range(min(layout.slices, 6)):
            above = half(image(layout, level - 1, levels[level - 1, slice]))
            own = image(layout, level, levels[level, slice]).astype(np.float32)
            if above.shape != own.shape:
                continue
            spread = float(np.abs(own - own.mean((0, 1))).mean())
            out.append((level - layout.tail, max(own.shape[:2]), float(np.abs(above - own).mean()), spread))
    return out


def check_dds(asset):
    data = asset.region(0)
    head = struct.unpack_from('<4s7I44x8I5I', data)
    flags, height, width, depth, mips, fourcc = head[2], head[3], head[4], max(head[6], 1), max(head[7], 1), head[10]
    if head[0] != b'DDS ' or head[1] != 124 or fourcc != struct.unpack('<I', b'DXT1')[0]:
        raise Bad('not a DXT1 DDS file')
    size = sum(max(width >> i, 4) // 4 * (max(height >> i, 4) // 4) * 8 * max(depth >> i, 1) for i in range(mips))
    if align(128 + size, 64) != len(data):
        raise Bad('%d bytes for %d' % (len(data), 128 + size))
    if any(data[128 + size:]):
        raise Bad('its padding isn\'t zero')
    return 'dds %dx%dx%d, %d levels' % (width, height, depth, mips)


def check(job):
    path, wanted = job
    out = []
    for aid, make in bundles.assets_of(path):
        if aid not in wanted:
            continue
        wanted.discard(aid)
        name, problem, facts = bundles.type_of(aid), '', {}
        try:
            asset = make()
            if name == 'ddstexture':
                facts['shape'] = check_dds(asset)
            else:
                region, at = asset.pointer(0, 0x30) if name == 'font' else (0, 0)
                kind, textures, (section, start, size) = textures_of(asset, region, at)
                # A font's pixels are a symbol of their own in .gpu, with the word frameBaseData points at after them.
                own = next(s for s in asset.caff.symbols if s.section == section and s.at <= start < s.at + s.size)
                if name == 'texture' and own != asset.caff.parts[symbol_of(asset)].get('.texturegpu'):
                    raise Bad('its pixels aren\'t its .texturegpu part')
                facts['slack'] = own.at + own.size - start - size
                if start != own.at or facts['slack'] not in ((0,) if name == 'texture' else (4,)):
                    raise Bad('its pixels take 0x%X+0x%X of 0x%X+0x%X' % (start, size, own.at, own.size))
                stray, alike = 0, []
                for layout, base, mips in textures:
                    used = [np.zeros((0 if x is None else len(x)) // layout.size, np.uint8) for x in (base, mips)]
                    levels = read_levels(layout, base, mips, used)
                    for data, mask in zip((base, mips), used):
                        if data is not None and len(mask):
                            if mask.max() > 1:
                                raise Bad('two levels share a block')
                            stray += int(data[:len(mask) * layout.size].reshape(-1, layout.size)[mask == 0].any(-1).sum())
                    alike += look_alike(layout, levels)
                first = textures[0][0]
                whole = 'whole' if textures[0][1] is not None else 'mips only'
                facts.update(stray=stray, alike=alike, dims=[(t[0].width, t[0].height) for t in textures],
                             shape='kind %d, format 0x%08X, %s%s' % (kind, first.format, whole, '' if first.packed else ', one level'))
        except Bad as e:
            problem = str(e)
        out.append((name, aid, problem, facts))
    return out


def symbol_of(asset):
    return next(s.id for s in asset.caff.symbols if s.section == asset.own.section and s.at == asset.own.at and s.size == asset.own.size)


def jobs_for(test):
    for path, ids in bundles.index().items():
        wanted = {a for a in ids if test(a)}
        if wanted:
            yield path, wanted


def write_pngs(folder, ids):
    from PIL import Image
    os.makedirs(folder, exist_ok=True)
    for path, wanted in jobs_for(lambda a: a in ids):
        for aid, make in bundles.assets_of(path):
            if aid not in wanted:
                continue
            wanted.discard(aid)
            asset = make()
            _, textures, _ = textures_of(asset, *(asset.pointer(0, 0x30) if bundles.type_of(aid) == 'font' else (0, 0)))
            rows = []
            for layout, base, mips in textures[:4]:
                levels = read_levels(layout, base, mips)
                for slice in range(min(layout.slices, 6)):
                    rows.append([image(layout, level, levels[level, slice]) for level in range(layout.levels) if (level, slice) in levels])
            sheet = np.zeros((sum(r[0].shape[0] + 4 for r in rows), max(sum(i.shape[1] + 4 for i in r) for r in rows), 4), np.uint8)
            sheet[...] = (90, 0, 90, 255)
            y = 0
            for row in rows:
                x = 0
                for i in row:
                    # The colour over a grey chequer where it's see-through.
                    grey = ((np.add.outer(np.arange(i.shape[0]) // 8, np.arange(i.shape[1]) // 8) & 1) * 60 + 100)[..., None]
                    a = i[..., 3:] / 255
                    sheet[y:y + i.shape[0], x:x + i.shape[1], :3] = i[..., :3] * a + grey * (1 - a)
                    x += i.shape[1] + 4
                y += row[0].shape[0] + 4
            Image.fromarray(sheet[..., :3]).save(os.path.join(folder, '%08x.png' % aid))
            print('%08x' % aid, sheet.shape)


def main(arguments):
    if arguments[:1] == ['--png']:
        write_pngs(arguments[1], {int(a, 16) for a in arguments[2:]})
        return
    part, parts = map(int, arguments[0].split('/')) if arguments else (1, 1)
    jobs = list(jobs_for(lambda a: bundles.type_of(a) in TYPES and a % parts == part - 1))
    with Pool(bundles.JOBS) as pool:
        results = [r for done in pool.imap_unordered(check, jobs) for r in done]
    for name in TYPES:
        mine = [r for r in results if r[0] == name]
        print('%-10s %5d assets, %d with problems' % (name, len(mine), sum(bool(r[2]) for r in mine)))
        for why, count in collections.Counter(r[2] for r in mine if r[2]).most_common(12):
            print('    %5d %s, as %s' % (count, why, ' '.join('%08x' % r[1] for r in mine if r[2] == why)[:27]))
    shapes = collections.defaultdict(list)
    for _, aid, problem, facts in results:
        if not problem:
            shapes[facts['shape']].append((aid, facts))
    for shape, found in sorted(shapes.items()):
        alike = [a for _, f in found for a in f.get('alike', ()) if a[1] >= 4]
        flat = lambda rows: '%.1f of %.1f' % (np.mean([r[2] for r in rows]), np.mean([r[3] for r in rows])) if rows else '-'
        print('%5d %s; %d with stray bytes; off from the level above: %s, in the tail %s; as %s' % (
            len(found), shape, sum(bool(f.get('stray')) for _, f in found), flat([a for a in alike if a[0] < 0]),
            flat([a for a in alike if a[0] >= 0]), ' '.join('%08x' % a for a, _ in found[:3])))
    odd = sorted(((d[0] % 4 or d[1] % 4), d, aid) for _, aid, p, f in results if not p for d in f.get('dims', ()) if d[0] % 4 or d[1] % 4)
    print('sizes that aren\'t whole blocks:', len(odd), ['%dx%d %08x' % (*d, aid) for _, d, aid in odd[:8]])
    worst = sorted(((a[2] / (a[3] + 1), a, '%08x' % aid) for _, aid, p, f in results if not p for a in f.get('alike', ()) if a[1] >= 8), reverse=True)
    print('the least alike:', worst[:12])


if __name__ == '__main__':
    main(sys.argv[1:])
