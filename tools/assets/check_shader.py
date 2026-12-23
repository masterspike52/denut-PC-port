"""Checks the pixelshader and vertexshader converter and loader over every asset of the two types.

    python tools/assets/check_shader.py               check them all
    python tools/assets/check_shader.py --show <id>   print one asset's JSON

src/assets/types/shader_record.h runs as it stands, translated by check_types.py. Every asset must also be in one of the
lists of src/render/shaders, which say which shader of ours stands for it.
"""
import collections
import glob
import json
import os
import struct
import sys
from multiprocessing import Pool

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bundles
import check_types

RECORD = os.path.join(bundles.ROOT, 'src', 'assets', 'types', 'shader_record.h')
LISTS = os.path.join(bundles.ROOT, 'src', 'render', 'shaders', '*.list')
KINDS = {'pixelshader': 0, 'vertexshader': 1}  # the flag for a vertex shader
STAGES = {'pixelshader': 'pixel', 'vertexshader': 'vertex'}
SHADER_SLOT = 0x0C  # D3DShaderCode::shaderAddress, which the loader fills


class Header:
    """What the converter gives the codec: the asset up to its microcode."""

    def __init__(self, data):
        self.data = data

    def region(self, index):
        return b'' if index else self.data

    def pointer(self, region, offset):
        return None


def visitor():
    space = dict(check_types.vars_of_casts(), record=check_types.record)
    exec(compile(check_types.translate([RECORD]), RECORD, 'exec'), space)
    return space['VisitShaderRecord']


def swap(data):
    return struct.pack('<%dI' % (len(data) // 4), *struct.unpack('>%dI' % (len(data) // 4), data))


def listed():
    """{asset id: [(stage, shader)]} from the lists."""
    out = collections.defaultdict(list)
    for path in glob.glob(LISTS):
        with open(path) as file:
            for line in file:
                parts = line.split()
                if len(parts) == 4 and parts[0] in ('vertex', 'pixel') and parts[3] != '-' and len(parts[3]) != 16:
                    for aid in parts[3].split(','):
                        out[int(aid, 16)].append((parts[0], '%s %s' % (parts[1], parts[2])))
    return out


def convert(kind, data, visit):
    """The JSON's data as install/converters/shader.cpp makes it."""
    flags, header, physical = struct.unpack_from('>3I', data)
    program = struct.unpack_from('>I', data, 0x18)[0]
    code = header + struct.unpack_from('>I', data, program)[0]
    end = header + physical
    if flags & 1 != KINDS[kind]:
        raise check_types.Problem('the other kind of shader')
    if any(data[end:]):
        raise check_types.Problem('something after the microcode')
    if (end - code) % 12:
        raise check_types.Problem('microcode that is not whole instructions')
    codec = check_types.Codec(Header(data[:code]))
    visit(codec, 0)
    loose = codec.unvisited()
    if loose:
        raise check_types.Problem('no field holds the byte at +0x%X' % loose[0])
    return codec.doc


def load(doc, size, visit):
    """The block as src/assets/loaders/shader.cpp builds it, before it adds which shader of ours it is."""
    codec = check_types.Codec(size, doc=doc)
    visit(codec, 0)
    return codec.blob


def check_loaded(doc, data, block):
    """The record is the Xbox's in PC order."""
    end = doc['headerSize'] + doc['program']['codeOffset']
    if any(data[SHADER_SLOT:SHADER_SLOT + 4]):
        raise check_types.Problem('a value at +0xC, which no asset had')
    want = bytearray(swap(data[:end]))
    if doc['definitionsOffset']:  # its lists hold pairs of 16-bit values, which swap one by one
        at = doc['definitionsOffset'] + 0x14
        for name in ('floats', 'words', 'masks'):
            for item in doc['definitions'][name]:
                want[at:at + 4] = want[at + 2:at + 4] + want[at:at + 2]
                at += 4 + (0 if not item['count'] else 4 if name == 'floats' else 4 * item['count'])
    if block[:end] != want or any(block[end:len(data)]):
        raise check_types.Problem('the loaded record differs')


def check_facts(doc, data, vertex):
    """What the fields mean, beyond adding up."""
    start = doc['headerSize'] + doc['program']['codeOffset']
    program = doc['program']
    if program['codeSize'] % 12 or doc['headerSize'] % 4:
        raise check_types.Problem('sizes that are not whole words')
    literals = 0
    if doc['definitionsOffset']:
        groups = 0
        for item in doc['definitions']['floats'][:-1]:
            if item['offset'] != literals or item['count'] % 16 or item['register'] >> 8 != 1 - vertex:
                raise check_types.Problem('odd literals')
            literals += item['count'] * 4
            for register in range(item['register'] & 255, (item['register'] & 255) + item['count'] // 4):
                groups |= 1 << 63 - register // 4
        if groups != doc['definitions']['registers'][0] << 32 | doc['definitions']['registers'][1]:
            raise check_types.Problem("the register bits don't agree with the lists")
    if literals != program['codeOffset']:
        raise check_types.Problem('%d bytes of literals before microcode at %d' % (literals, program['codeOffset']))
    if [x['register'] for x in program['interpolators']] != list(range(program['interpolatorCount'])):
        raise check_types.Problem('interpolators out of order')
    first = 0
    if vertex:
        for element in program['elements']:
            word = struct.unpack_from('>I', data, start + 12 * element['instruction'])[0]
            if word & 31:
                raise check_types.Problem("an element's instruction isn't a vertex fetch")
        exports = program['exports']
        for item in program['interpolators']:
            if item['firstExport'] != first:
                raise check_types.Problem("an interpolator's exports are elsewhere")
            while not exports[first]['last']:
                first += 1
            first += 1
        if first != len(exports) or any(12 * x['instruction'] >= program['codeSize'] for x in exports):
            raise check_types.Problem('exports left over')


def check(job):
    path, wanted, show = job
    visit = visitor()
    ours = listed()
    out = []
    for aid, make in bundles.assets_of(path):
        if aid not in wanted:
            continue
        wanted.discard(aid)
        kind, asset, problem = bundles.type_of(aid), make(), ''
        try:
            if asset.caff and set(asset.sizes) != {'.data'}:
                raise check_types.Problem('more than .data')
            doc = json.loads(json.dumps(convert(kind, asset.raw, visit)))
            if show:
                print(json.dumps({'data': doc, 'shader': ours[aid]}, indent=1))
            check_facts(doc, asset.raw, KINDS[kind])
            check_loaded(doc, asset.raw, load(doc, len(asset.raw), visit))
            if [stage for stage, _ in ours[aid]] != [STAGES[kind]]:
                raise check_types.Problem('no shader of ours, or several, stand for it')
        except (check_types.Problem, struct.error, KeyError, IndexError, ValueError) as e:
            problem = '%s: %s' % (type(e).__name__, e)
        out.append((kind, aid, problem))
    return out


def main(arguments):
    show = int(arguments[1], 16) if arguments[:1] == ['--show'] else 0
    jobs = []
    for path, ids in bundles.index().items():
        mine = {aid for aid in ids if bundles.type_of(aid) in KINDS and (not show or aid == show)}
        if mine:
            jobs.append((path, mine, show))
    if show:
        for job in jobs:
            check(job)
        return
    with Pool(bundles.JOBS) as pool:
        found = [x for part in pool.imap_unordered(check, jobs, 1) for x in part]
    for kind in KINDS:
        mine = [x for x in found if x[0] == kind]
        bad = [x for x in mine if x[2]]
        print('%s: %d assets, %d good' % (kind, len(mine), len(mine) - len(bad)))
        for x in bad[:5]:
            print('  %08x %s' % (x[1], x[2]))


if __name__ == '__main__':
    main(sys.argv[1:])
