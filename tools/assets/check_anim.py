"""Checks src/assets/types/anim_record.h and install/converters/anim.cpp against every anim of the game.

    python tools/assets/check_anim.py                      decode every anim fully and compare its .glb with the game's pose
    python tools/assets/check_anim.py --copies             compare each anim's copies in all the bundles that hold it
    python tools/assets/check_anim.py --glb id file        write one anim's .glb
    python tools/assets/check_anim.py --picture id file    draw one anim's .glb, a few keys side by side, as a .png

The record is read, built back in PC byte order and read again, as check_types.py does it; the streams are decoded from
the built record's values the way src/game/anim_clip.cpp reads them.
"""
import collections
import hashlib
import json
import math
import os
import struct
import sys
from multiprocessing import Pool

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bundles
import check_types
from check_types import Problem

HEADER = os.path.join(check_types.SOURCES, 'types', 'anim_record.h')
VERSION = '19.12.06.0036'
NO_BONE = 0xFFFF
SELF_MIRROR = 0xEEEE


def visitor():
    space = dict(check_types.vars_of_casts(), record=check_types.record)
    exec(compile(check_types.translate([HEADER]), HEADER, 'exec'), space)
    return space['VisitAnimRecord']


class Reader(check_types.Codec):
    """Notes each range it reads, to find fields that lie over each other. Names are in the bundle's string pool, where
    one can be the end of another."""

    def __init__(self, asset):
        self.ranges, self.text = set(), False
        super().__init__(asset)

    def input(self, at, count):
        if not self.text:
            need(at >> 28 == 0, 'something other than a name outside the asset')
            self.ranges.add((at, count))
        return super().input(at, count)

    def PointerText(self, name, slot):
        self.ranges.add((slot, 4))
        self.text = True
        super().PointerText(name, slot)
        self.text = False


def need(test, why):
    if not test:
        raise Problem(why)


# ---- The record.

def read_record(visit, asset):
    codec = Reader(asset)
    visit(codec, 0)
    loose = codec.unvisited()
    need(not loose, '%d bytes no field holds, the first at +0x%X' % (len(loose), loose[0] if loose else 0))
    end = 0
    for at, count in sorted(codec.ranges):
        need(at >= end, 'two fields hold the byte at +0x%X' % at)
        end = at + count
    build = check_types.Codec(codec.size, doc=json.loads(json.dumps(codec.doc)))
    visit(build, 0)
    again = check_types.Codec(check_types.Built(build.blob, build.pointers, codec.size), little=True)
    visit(again, 0)
    need(json.dumps(again.doc) == json.dumps(codec.doc), 'the built record reads back differently')
    return again.doc


def key_count(count, rate):
    return math.ceil((count - 1) * rate + 1)


def check_record(doc):
    bones, skeleton = doc['boneCount'], doc['skeleton']
    need(doc['version'] == VERSION, 'another version')
    need(skeleton['boneCount'] == bones and len(skeleton['bones']) == bones, 'the skeleton has other bones')
    need(skeleton['boneProperties']['propertyCount'] == bones, 'the skeleton has other names')
    need(doc['valuesPerBone'] == 10 and doc['switchCount'] == 0, 'other value counts')
    depths = [d['depthEnd'] for d in doc['depthRemap']]
    need(depths == sorted(depths) and depths[-1] == bones, 'the depth remap is out of order')
    chain = []
    for i, bone in enumerate(skeleton['bones']):
        parent = bone['parent']
        need(parent == NO_BONE or parent < i, 'a bone comes before its parent')
        chain.append(0 if parent == NO_BONE else chain[parent] + 1)
        need(bone['mirrorBone'] in (NO_BONE, SELF_MIRROR) or bone['mirrorBone'] < bones, 'a mirror bone that is none')
    root = doc['rootRecord']
    if root:
        need(root['keyRate'] == doc['keyRate'], "the root's rate isn't the animation's")
        need(all(abs(v) <= 6.2832 for v in root['angles']) and not root['angles'][3], 'angles holds no angles')
        need(root['keys'] is None or all(abs(v) < 1e4 for v in root['keys']), 'a wild root')


# ---- The BITSTREAM codecs.

def take(words, keys, stride, at, width):
    """One value of every key: bits are numbered from the low end of each word."""
    bit = np.arange(keys, dtype=np.uint64) * np.uint64(stride * 8) + np.uint64(at)
    word = (bit >> np.uint64(5)).astype(np.int64)
    pair = words[word] | words[word + 1] << np.uint64(32)
    return pair >> (bit & np.uint64(31)) & np.uint64((1 << width) - 1)


def decode(header, bones, notes):
    """[key, item, float] of a block, as AnimBitstream_Prime and Bitstream_CacheKeys leave it in the cache."""
    values, floats = header['valuesPerItem'], header['cachedFloatsPerItem']
    items, keys = header['itemCount'], header['keyCount']
    wide = header['isWide']
    need(header['unk00'] == 1.0 and floats == (12 if bones else values), 'another layout')
    stream = header['bases'] or {'bases': [], 'keys': []}
    bases, widths = stream['bases'], header['widths'] or []
    if not wide:
        widths = [nibble for byte in widths for nibble in (byte & 15, byte >> 4)]
    # Past its last word the built record reads zeros, kAnimReadAheadBytes of them.
    words = np.array(stream['keys'] + [0] * 4, dtype=np.uint64)
    controls = iter(header['controlBytes'])
    out = np.zeros((keys, items, floats))
    base = width = bit = 0
    used = []
    for item in range(items):
        for group in range(0, values, 9):
            record = list(next(controls).values())
            kind = record[0] & 3
            runs = {0: record[0]}
            if kind & 2:
                runs[3] = record[1]
            if kind & 1:
                runs[6] = record[-1]
            for i in range(9):
                value, control = group + i, runs.get(i // 3 * 3, 0)
                present, constant = control & 0x80 >> i % 3, control & 0x10 >> i % 3
                if value >= values:
                    need(not present, 'a control bit past the values')
                    continue
                slot = value + (value >= 3) + (value >= 6) if bones else value
                if not present:
                    out[:, item, slot] = header['defaults'][value]
                    continue
                number = bases[base]
                base += 1
                if not constant:
                    used.append(widths[width] + 1)
                    number = take(words, keys, header['bytesPerKey'], bit, used[-1]).astype(np.float64) + number
                    bit += used[-1]
                    width += 1
                out[:, item, slot] = number * header['scales'][value]
    need(next(controls, None) is None, 'control bytes left over')
    size = 4 if wide else 2
    need(header['baseBytes'] == (base * size + 3) // 4 * 4 and not any(bases[base:]), 'base values left over')
    width_bytes = width if wide else (width + 1) // 2
    need(header['keyBitsOffset'] == (width_bytes + 3) // 4 * 4 and not any(widths[width:]), 'widths left over')
    stride = header['bytesPerKey']
    if (bit + 7) // 8 != stride:
        # The exporter gave the last values neither a width nor bits; the decoders read a bit of the next key for each.
        while used and used[-1] == 1 and (sum(used) + 7) // 8 > stride:
            used.pop()
        need((sum(used) + 7) // 8 == stride, "a key's bytes left over")
        notes['anims with bits past their keys'] += 1
        notes['most bits past a key'] = max(notes['most bits past a key'], bit - stride * 8)
    elif bit % 8:
        need(not take(words, keys, stride, bit, 8 - bit % 8).any(), 'bits left over in a key')
    if stride * keys % 4:
        need(not int(words[stride * keys // 4]) >> stride * keys % 4 * 8, 'bits left over after the keys')
    need(len(stream['keys']) == (stride * keys + 3) // 4, 'words left over after the keys')
    if bones:
        rest = 1.0 - (out[:, :, :3] ** 2).sum(2)
        notes['longest x, y, z of a rotation'] = max(notes['longest x, y, z of a rotation'], math.sqrt(1 - rest.min()))
        need(rest.min() > -1e-3, 'a rotation longer than 1')
        out[:, :, 3] = np.sqrt(np.maximum(rest, 0.0))
    return out


def check_blocks(doc, notes):
    count = key_count(doc['keyCount'], doc['keyRate'])
    pose = None
    for name, bones in (('boneBlock', True), ('channelBlock', False), ('switchBlock', False)):
        block = doc[name]
        name_key = block['codecName']
        codec = name_key['bytes'] if isinstance(name_key, dict) else name_key.encode().hex()
        codec = bytes.fromhex(codec).split(b'\0')[0].decode()
        need(codec.startswith('QUAT_') == bones, 'a codec for something else')
        notes[codec + (' without keys' if block['header'] is None else '')] += 1
        header = block['header']
        if header is None:
            continue
        need(header['isWide'] == codec.endswith('32'), "a codec that isn't its header's")
        need(header['keyCount'] == count, 'another key count')
        if bones:
            need(header['valuesPerItem'] == 9 and header['itemCount'] == doc['boneCount'], 'other bones')
        else:
            channels = doc['floatChannelCount'] + doc['extraChannelCount']
            need(header['itemCount'] == 1 and header['valuesPerItem'] == channels, 'other channels')
        out = decode(header, bones, notes)
        if bones:
            pose = out
            lengths = np.sqrt((out[:, :, :4] ** 2).sum(2))
            need(abs(lengths - 1).max() < 1e-3, 'a rotation of another length')
            need(abs(out[:, :, 4:7]).max() < 1000 and out[:, :, 8:11].min() > 0 and out.max() < 1000, 'a wild pose')
            turns = abs((out[1:, :, :4] * out[:-1, :, :4]).sum(2))
            notes['bone turns between keys'] += turns.size
            notes['bone turns over 90 degrees'] += int((turns < math.sqrt(0.5)).sum())
        else:
            need(abs(out).max() < 1e5, 'a wild channel')
    return pose


# ---- The .glb, as install/converters/anim.cpp writes it.

class Glb:
    def __init__(self):
        self.data, self.views, self.accessors = bytearray(), [], []

    def add(self, values, kind, component=5126, bounds=False, target=None):
        code = {5126: '<f4', 5123: '<u2'}[component]
        array = np.asarray(values, dtype=code)
        view = {'buffer': 0, 'byteOffset': len(self.data), 'byteLength': array.nbytes}
        if target:
            view['target'] = target
        width = {'SCALAR': 1, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[kind]
        accessor = {'bufferView': len(self.views), 'componentType': component, 'count': array.size // width, 'type': kind}
        if bounds:
            rows = array.reshape(-1, width)
            accessor['min'], accessor['max'] = rows.min(0).tolist(), rows.max(0).tolist()
        self.data += array.tobytes()
        self.data += bytes(-len(self.data) % 4)
        self.views.append(view)
        self.accessors.append(accessor)
        return len(self.accessors) - 1

    def finish(self, document):
        document['accessors'], document['bufferViews'] = self.accessors, self.views
        document['buffers'] = [{'byteLength': len(self.data)}]
        text = json.dumps(document).encode()
        text += b' ' * (-len(text) % 4)
        return (struct.pack('<4sII', b'glTF', 2, 28 + len(text) + len(self.data)) + struct.pack('<I4s', len(text), b'JSON')
                + text + struct.pack('<I4s', len(self.data), b'BIN\0') + self.data)


def key_times(doc):
    count, length, rate = doc['keyCount'], doc['length'], doc['keyRate']
    frame = length / (count - 1) if count > 1 else 0.0
    if not 0.0 < frame <= 1.0:  # a few have no length that makes sense
        frame = 1 / 30
    step = int(1 / rate + 0.5)
    return [min(k * step, count - 1) * frame for k in range(key_count(count, rate))]


def continuous(rotations):
    out = rotations / np.sqrt((rotations ** 2).sum(-1, keepdims=True))
    for k in range(1, len(out)):
        if (out[k] * out[k - 1]).sum() < 0:
            out[k] = -out[k]
    return out


def euler(angles):
    """Euler_ToQuaternion of order 0."""
    (si, sj, sk), (ci, cj, ck) = np.sin(angles.T / 2), np.cos(angles.T / 2)
    return np.stack([ck * si * cj - sk * ci * sj, sk * si * cj + ck * ci * sj, sk * ci * cj - ck * si * sj,
                     sk * si * sj + ck * ci * cj], 1)


def root_motion(doc):
    root = doc['rootRecord']
    if root is None or root['keys'] is None:
        return None, None
    moves = [root[k] != 0 for k in ('translationAnimated0', 'translationAnimated1', 'translationAnimated2')]
    turns = [root[k] != 0 for k in ('rotationAnimated0', 'rotationAnimated1', 'rotationAnimated2')]
    quat = root['usesQuaternion'] and any(turns)
    keys = key_count(doc['keyCount'], root['keyRate'])
    data = np.array(root['keys'], dtype=np.float64).reshape(keys, -1)
    translation, angles = np.zeros((keys, 3)), np.zeros((keys, 3))
    at = 0
    for i in range(3):
        if moves[i]:
            translation[:, i] = data[:, at]
            at += 1
    if quat:
        return translation, continuous(data[:, at:at + 4])
    for i in range(3):
        if turns[i]:
            angles[:, i] = data[:, at]
            at += 1
    return translation, continuous(euler(angles))


def compensated(doc):
    """Per bone, whether its matrix undoes its parent's scale (Pose::undoParentScaleBits)."""
    bits = doc['undoParentScaleBits']
    return [bone['parent'] != NO_BONE and bits is not None and bool(bits[i >> 3] >> 7 - (i & 7) & 1)
            for i, bone in enumerate(doc['skeleton']['bones'])]


BONES_NODE = 2


def make_glb(aid, doc, pose):
    glb = Glb()
    bones = doc['skeleton']['bones']
    names = [p['name'] for p in doc['skeleton']['boneProperties']['properties']]
    offsets = np.array([b['parentOffset'] for b in bones], dtype=np.float64)
    places = np.array([b['position'] for b in bones], dtype=np.float64)
    nodes = [{'name': '0x%08x' % aid}, {'name': 'bones', 'mesh': 0, 'skin': 0}]
    for i in range(len(bones)):
        nodes.append({'name': names[i], 'translation': offsets[i].tolist()})
    channels, samplers = [], []
    times = key_times(doc)
    all_times, first_time = glb.add(times, 'SCALAR', bounds=True), glb.add([0.0], 'SCALAR', bounds=True)

    def animate(node, path, values, rest):
        if (values == values[0]).all():
            if (values[0] == rest).all():
                return
            values = values[:1]
        samplers.append({'input': all_times if len(values) > 1 else first_time,
                         'output': glb.add(values, 'VEC4' if path == 'rotation' else 'VEC3')})
        channels.append({'sampler': len(samplers) - 1, 'target': {'node': node, 'path': path}})

    translation, rotation = root_motion(doc)
    if translation is not None:
        animate(0, 'translation', translation, [0, 0, 0])
        animate(0, 'rotation', rotation, [0, 0, 0, 1])
    undo = compensated(doc)
    children = collections.defaultdict(list)
    for i, bone in enumerate(bones):
        node = top = BONES_NODE + i
        parent = 0 if bone['parent'] == NO_BONE else BONES_NODE + bone['parent']
        if pose is not None:
            if undo[i] and (pose[:, bone['parent'], 8:11] != 1.0).any():
                # A node between the bone and its parent takes the parent's scale back out.
                top = len(nodes)
                nodes.append({'name': names[i] + ' unscaled', 'translation': nodes[node].pop('translation')})
                children[top].append(node)
                animate(top, 'scale', 1.0 / pose[:, bone['parent'], 8:11], [1, 1, 1])
            animate(top, 'translation', pose[:, i, 4:7] + offsets[i], offsets[i])
            animate(node, 'rotation', continuous(pose[:, i, :4]), [0, 0, 0, 1])
            animate(node, 'scale', pose[:, i, 8:11], [1, 1, 1])
        children[parent].append(top)
    for node, below in children.items():
        nodes[node]['children'] = below

    vertices, joints, indices = [], [], []

    def octahedron(start, end, radius, joint):
        axis = end - start
        length = np.sqrt((axis ** 2).sum())
        side = np.zeros(3)
        side[int(np.argmin(abs(axis)))] = 1.0
        u = np.cross(axis, side)
        u *= radius / np.sqrt((u ** 2).sum())
        v = np.cross(axis, u) / length
        middle = start + axis * 0.15
        first = len(vertices)
        vertices.extend([start, middle + u, middle + v, middle - u, middle - v, end])
        joints.extend([[joint, 0, 0, 0]] * 6)
        for k in range(4):
            a, b = first + 1 + k, first + 1 + (k + 1) % 4
            indices.extend([first, b, a, first + 5, a, b])

    for i, bone in enumerate(bones):
        if bone['parent'] != NO_BONE:
            start = places[bone['parent']]
            length = np.sqrt(((places[i] - start) ** 2).sum())
            if length > 1e-4:
                octahedron(start, places[i], length * 0.08, bone['parent'])
    if not vertices:
        for i in range(len(bones)):
            octahedron(places[i], places[i] + [0, 0.2, 0], 0.05, i)

    inverse = np.tile(np.eye(4), (len(bones), 1, 1))
    inverse[:, 3, :3] = -places
    weights = np.tile([1.0, 0, 0, 0], (len(vertices), 1))
    primitive = {'attributes': {'POSITION': glb.add(vertices, 'VEC3', bounds=True, target=34962),
                                'JOINTS_0': glb.add(joints, 'VEC4', 5123, target=34962),
                                'WEIGHTS_0': glb.add(weights, 'VEC4', target=34962)},
                 'indices': glb.add(indices, 'SCALAR', 5123, target=34963)}
    document = {'asset': {'version': '2.0', 'generator': 'denut_install'}, 'scene': 0, 'scenes': [{'nodes': [0, 1]}],
                'nodes': nodes, 'meshes': [{'name': 'bones', 'primitives': [primitive]}],
                'skins': [{'inverseBindMatrices': glb.add(inverse, 'MAT4'), 'skeleton': 0,
                           'joints': list(range(BONES_NODE, BONES_NODE + len(bones)))}]}
    if channels:
        document['animations'] = [{'name': '0x%08x' % aid, 'samplers': samplers, 'channels': channels}]
    return glb.finish(document)


# ---- A reader of .glb files of its own, and the game's matrices to hold them against.

def matrices(rotation, scale, translation):
    """Row vectors, as the game's: Matrix44_RotationQuaternion with its rows scaled."""
    x, y, z, w = np.moveaxis(rotation, -1, 0)
    m = np.zeros(rotation.shape[:-1] + (4, 4))
    m[..., 0, 0], m[..., 0, 1], m[..., 0, 2] = 1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)
    m[..., 1, 0], m[..., 1, 1], m[..., 1, 2] = 2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)
    m[..., 2, 0], m[..., 2, 1], m[..., 2, 2] = 2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)
    m[..., :3, :3] *= scale[..., None]
    m[..., 3, :3], m[..., 3, 3] = translation, 1
    return m


def game_matrices(doc, pose):
    """[key, bone] matrices of ComputeBones, without the root's motion."""
    bones, undo = doc['skeleton']['bones'], compensated(doc)
    out = np.zeros(pose.shape[:2] + (4, 4))
    for i, bone in enumerate(bones):
        local = matrices(pose[:, i, :4], pose[:, i, 8:11], pose[:, i, 4:7] + bone['parentOffset'])
        if bone['parent'] == NO_BONE:
            out[:, i] = local
            continue
        if undo[i]:
            local[:, :3, :3] /= pose[:, bone['parent'], None, 8:11]
        out[:, i] = local @ out[:, bone['parent']]
    return out


class GlbFile:
    def __init__(self, data):
        magic, version, size, text, kind = struct.unpack_from('<4sIII4s', data)
        need((magic, version, size, kind) == (b'glTF', 2, len(data), b'JSON'), 'not a .glb')
        self.doc = json.loads(data[20:20 + text])
        length, kind = struct.unpack_from('<I4s', data, 20 + text)
        self.bin = data[28 + text:]
        need(kind == b'BIN\0' and length == len(self.bin) == self.doc['buffers'][0]['byteLength'], 'a damaged .glb')

    def accessor(self, index):
        a = self.doc['accessors'][index]
        view = self.doc['bufferViews'][a['bufferView']]
        need(view['byteOffset'] % 4 == 0 and view['byteOffset'] + view['byteLength'] <= len(self.bin), 'a bad view')
        width = {'SCALAR': 1, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[a['type']]
        code = {5126: '<f4', 5123: '<u2'}[a['componentType']]
        array = np.frombuffer(self.bin, code, a['count'] * width, view['byteOffset'])
        return array.reshape(a['count'], width).astype(np.float64)

    def world(self, keys):
        """[key, node] matrices at the animation's own keys."""
        nodes = self.doc['nodes']
        local = []
        for node in nodes:
            local.append([np.tile(np.array(node.get(name, rest), dtype=np.float64), (keys, 1)) for name, rest in
                          (('rotation', [0, 0, 0, 1]), ('scale', [1, 1, 1]), ('translation', [0, 0, 0]))])
        for animation in self.doc.get('animations', []):
            for channel in animation['channels']:
                sampler = animation['samplers'][channel['sampler']]
                times, values = self.accessor(sampler['input'])[:, 0], self.accessor(sampler['output'])
                need(len(times) == len(values) and len(times) in (1, keys) and (np.diff(times) > 0).all() and times[0] == 0,
                     'times out of order')
                need(np.isfinite(values).all(), 'a value that is no number')
                target = channel['target']
                local[target['node']][('rotation', 'scale', 'translation').index(target['path'])][:] = values
        out = np.zeros((keys, len(nodes), 4, 4))
        seen = []
        pending = [(root, None) for root in self.doc['scenes'][0]['nodes']]
        while pending:
            index, parent = pending.pop()
            seen.append(index)
            own = matrices(*local[index])
            out[:, index] = own if parent is None else own @ out[:, parent]
            pending += [(child, index) for child in nodes[index].get('children', [])]
        need(sorted(seen) == list(range(len(nodes))), 'nodes outside the scene')
        return out


def check_glb(doc, pose, data):
    glb = GlbFile(data)
    keys = key_count(doc['keyCount'], doc['keyRate'])
    world = glb.world(keys)
    joints = glb.doc['skins'][0]['joints']
    game = game_matrices(doc, pose) @ world[:, 0, None]
    error = abs(world[:, joints] - game).max() / max(1.0, abs(game).max())
    need(error < 1e-3, 'the .glb poses the bones differently, by %g' % error)
    return error


# ---- The runs.

def full_check(job):
    path, wanted = job
    visit = visitor()
    results = []
    for aid, make in bundles.assets_of(path):
        if aid not in wanted:
            continue
        wanted.discard(aid)
        notes, problem = collections.Counter(), ''
        try:
            asset = make()
            doc = read_record(visit, asset)
            check_record(doc)
            pose = check_blocks(doc, notes)
            data = make_glb(aid, doc, pose)
            notes['largest .glb error'] = check_glb(doc, pose, data)
            notes['bytes of .glb'] = len(data)
            notes['bytes of .data'] = len(asset.raw)
            notes['keys'] = len(pose)
            notes['with root motion'] = doc['rootRecord'] is not None
            notes['with a node that takes a scale out'] = b' unscaled"' in data
            bones = doc['skeleton']['bones']
            chain = np.array([b['parentOffset'] for b in bones], dtype=np.float64)
            for i, bone in enumerate(bones):
                if bone['parent'] != NO_BONE:
                    chain[i] += chain[bone['parent']]
            notes['largest position error'] = float(abs(chain - [b['position'] for b in bones]).max())
        except Problem as e:
            problem = str(e)
        except (struct.error, IndexError, KeyError, ValueError, TypeError, StopIteration) as e:
            problem = '%s: %s' % (type(e).__name__, e)
        results.append((aid, problem, notes))
    return results


def jobs_of(index):
    jobs = [(path, {a for a in ids if bundles.type_of(a) == 'anim'}) for path, ids in index.items()]
    return [job for job in jobs if job[1]]


def full():
    with Pool(bundles.JOBS) as pool:
        results = [r for part in pool.imap_unordered(full_check, jobs_of(bundles.index())) for r in part]
    bad = [r for r in results if r[1]]
    print('%d anims, %d with problems' % (len(results), len(bad)))
    for aid, problem, _ in bad[:20]:
        print('  0x%08x: %s' % (aid, problem))
    totals = collections.Counter()
    for _, _, notes in results:
        for name, value in notes.items():
            largest = name.startswith(('largest', 'longest', 'most'))
            totals[name] = max(totals[name], value) if largest else totals[name] + value
    for name, value in sorted(totals.items()):
        print('  %-40s %s' % (name, value))


def hash_copies(path):
    visit = visitor()
    out = []
    if 'loctext' in path:
        return out
    for aid, make in bundles.assets_of(path):
        if bundles.type_of(aid) == 'anim':
            asset = make()
            codec = check_types.Codec(asset)
            visit(codec, 0)
            out.append((aid, path, len(asset.raw), hashlib.sha1(asset.raw).hexdigest(),
                        hashlib.sha1(json.dumps(codec.doc).encode()).hexdigest()))
    return out


def copies():
    files = [os.path.join(d, f) for folder in bundles.FOLDERS for d, _, names in os.walk(folder) for f in names]
    files = [f for f in files if os.path.getsize(f) > 120 and '.' not in os.path.basename(f)]
    files = sorted(files, key=os.path.getsize, reverse=True)
    found = collections.defaultdict(list)
    with Pool(bundles.JOBS) as pool:
        for rows in pool.imap_unordered(hash_copies, files, 1):
            for row in rows:
                found[row[0]].append(row[1:])
    several = {aid: rows for aid, rows in found.items() if len(rows) > 1}
    print('%d anims, %d copies, %d anims in more than one place' % (len(found), sum(map(len, found.values())), len(several)))
    print('  %d of those differ in their raw bytes' % sum(len({r[2] for r in rows}) > 1 for rows in several.values()))
    differ = {aid: rows for aid, rows in several.items() if len({r[3] for r in rows}) > 1}
    print('  %d of those differ once their pointers are followed' % len(differ))
    for aid, rows in list(differ.items())[:20]:
        print('    0x%08x: %s' % (aid, ', '.join('%s %s' % (os.path.relpath(r[0], bundles.ROOT), r[3][:8]) for r in rows)))


def load(aid):
    for path, ids in bundles.index().items():
        if aid in ids:
            asset = next(make for a, make in bundles.assets_of(path) if a == aid)()
            doc = read_record(visitor(), asset)
            return doc, check_blocks(doc, collections.Counter())
    raise SystemExit('no anim 0x%08x' % aid)


def picture(data, path):
    from PIL import Image, ImageDraw
    glb = GlbFile(data)
    keys = max([len(glb.accessor(s['input'])) for a in glb.doc.get('animations', []) for s in a['samplers']] or [1])
    world = glb.world(keys)
    skin, primitive = glb.doc['skins'][0], glb.doc['meshes'][0]['primitives'][0]
    points = glb.accessor(primitive['attributes']['POSITION'])
    joints = glb.accessor(primitive['attributes']['JOINTS_0'])[:, 0].astype(int)
    faces = glb.accessor(primitive['indices']).astype(int).reshape(-1, 3)
    inverse = glb.accessor(skin['inverseBindMatrices']).reshape(-1, 4, 4)
    points = np.hstack([points, np.ones((len(points), 1))])
    shots = []
    for key in np.linspace(0, keys - 1, 6).astype(int):
        skinning = inverse @ world[key, skin['joints']]
        shots.append(np.einsum('ij,ijk->ik', points, skinning[joints])[:, :3])
    everything = np.concatenate(shots)
    low, high = everything.min(0), everything.max(0)
    size = 330
    scale = (size - 20) / max((high - low).max(), 1e-6)
    image = Image.new('RGB', (size * len(shots), size * 2), 'white')
    draw = ImageDraw.Draw(image)
    for column, shot in enumerate(shots):
        for row, (across, sign) in enumerate(((0, 1), (2, 1))):
            x = column * size + size / 2 + sign * (shot[:, across] - (low + high)[across] / 2) * scale
            y = row * size + size / 2 - (shot[:, 1] - (low + high)[1] / 2) * scale
            for face in faces:
                draw.polygon([(x[i], y[i]) for i in face], outline=(30, 60, 120))
    image.save(path)


def main(arguments):
    if arguments[:1] == ['--copies']:
        copies()
    elif arguments[:1] in (['--glb'], ['--picture']):
        aid = int(arguments[1], 16)
        data = make_glb(aid, *load(aid))
        if arguments[0] == '--glb':
            with open(arguments[2], 'wb') as f:
                f.write(data)
        else:
            picture(data, arguments[2])
    else:
        full()


if __name__ == '__main__':
    main(sys.argv[1:])
