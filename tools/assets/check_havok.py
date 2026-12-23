"""Converts every havok asset as install/converters/havok.cpp does and loads it back as src/assets/loaders/havok.cpp does.

    python tools/assets/check_havok.py                 check them all, then count the classes they hold
    python tools/assets/check_havok.py --show id [dir] print one asset's JSON; with a folder, put its files there

The record itself goes through src/assets/types/havok.cpp, translated by check_types.py. Every byte of an asset has to be
read or skipped by name, the built record has to read back the same, and the objects have to make sense: hulls inside
their planes and boxes, bodies' rotations in agreement, triangles inside their mesh's box, joints' frames square.
"""
import collections
import json
import math
import os
import struct
import sys
from multiprocessing import Pool

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bundles
import check_types
from check_types import Problem

RECORD_BYTES = 32
VISITOR = 'VisitHavok', [os.path.join(check_types.SOURCES, 'types', 'havok.cpp')]
UFLOAT8_127 = 202.8


# ---- install/packfile.cpp

class Packfile:
    def __init__(self, data):
        self.data, self.seen = data, bytearray(len(data))
        word = lambda at: struct.unpack_from('>I', data, at)[0]
        self.pointers, self.objects = {}, {}
        if data[:8].hex() != '57e0e05710c0c010' or word(12) != 5 or word(16) != 0x04000001 or self.text_at(0x28) != 'Havok-5.5.0-r1':
            raise Problem("not a Havok packfile of the Xbox's")
        starts = [word(0x40 + 0x30 * i + 0x14) for i in range(word(0x14))]
        for i, start in enumerate(starts):
            local, far, classes, end = (start + word(0x40 + 0x30 * i + 0x18 + 4 * j) for j in range(4))
            if not local <= far <= classes <= end <= len(data):
                raise Problem('a damaged Havok packfile')
            for at in range(local, far - 7, 8):
                if word(at) != 0xFFFFFFFF:
                    self.pointers[start + word(at)] = start + word(at + 4)
            for at in range(far, classes - 11, 12):
                if word(at) != 0xFFFFFFFF:
                    self.pointers[start + word(at)] = starts[word(at + 4)] + word(at + 8)
            for at in range(classes, end - 11, 12):
                if word(at) != 0xFFFFFFFF and i == word(0x18):  # the other sections' are hkClass and its like
                    self.objects[start + word(at)] = self.text_at(starts[word(at + 4)] + word(at + 8))
        self.contents = starts[word(0x18)] + word(0x1C)
        self.data_end = starts[word(0x18)] + word(0x40 + 0x30 * word(0x18) + 0x18)
        self.contents_class = self.text_at(starts[word(0x20)] + word(0x24))
        if self.objects.get(self.contents) != self.contents_class:
            raise Problem('a damaged Havok packfile')
        self.order = sorted(self.objects) + [self.data_end]
        self.after = dict(zip(self.order, self.order[1:]))

    def text_at(self, at):
        return self.data[at:self.data.index(b'\0', at)].decode('ascii')

    def skip(self, at, size):
        if at + size > len(self.data):
            raise Problem('%d bytes at 0x%X run past the packfile' % (size, at))
        self.seen[at:at + size] = b'\1' * size

    def get(self, at, code):
        self.skip(at, struct.calcsize('>' + code))
        value = struct.unpack_from('>' + code, self.data, at)
        return value[0] if len(value) == 1 else value

    def u8(self, at): return self.get(at, 'B')
    def u16(self, at): return self.get(at, 'H')
    def u32(self, at): return self.get(at, 'I')
    def f32(self, at): return self.get(at, 'f')
    def floats(self, at, count): return list(self.get(at, '%df' % count))

    def pointer(self, at):
        value = self.u32(at)
        if at in self.pointers:
            return self.pointers[at]
        if value:
            raise Problem("the pointer at 0x%X holds a value but isn't in the tables" % at)
        return 0

    def simple_list(self, at):
        data, count = self.pointer(at), self.u32(at + 4)
        if count > len(self.data) or count and not data:
            raise Problem('the array at 0x%X has no data' % at)
        return data, count

    def list(self, at):
        self.skip(at + 8, 4)
        return self.simple_list(at)

    def text(self, at):
        place = self.pointer(at)
        if not place:
            return None
        text = self.text_at(place)
        self.skip(place, len(text))
        return text


# ---- install/converters/havok.cpp

class Objects:
    def __init__(self, pack, facts):
        self.pack, self.items, self.made, self.converted, self.facts = pack, [], {}, set(), facts
        self.triangles = None
        self.makers = {
            'hkpSphereShape': self.sphere, 'hkpCylinderShape': self.cylinder, 'hkpBoxShape': self.box,
            'hkpConvexVerticesShape': self.hull, 'hkpConvexTranslateShape': self.translated,
            'hkpConvexTransformShape': self.transformed, 'hkpListShape': self.shape_list, 'hkpExtendedMeshShape': self.mesh,
            'hkpMoppBvTreeShape': self.mesh_tree, 'hkpRigidBody': self.body, 'hkpConstraintInstance': self.constraint,
            'hkpBallAndSocketConstraintData': self.ball_socket, 'hkpHingeConstraintData': self.hinge,
            'hkpLimitedHingeConstraintData': self.limited_hinge, 'hkpPrismaticConstraintData': self.prismatic,
            'hkpRagdollConstraintData': self.ragdoll, 'hkpRagdollLimitsData': self.ragdoll_limits,
            'hkpPositionConstraintMotor': self.position_motor, 'hkpVelocityConstraintMotor': self.velocity_motor,
            'hkpSpringDamperConstraintMotor': self.spring_motor, 'hkpPoweredChainData': self.chain_data,
            'hkpConstraintChainInstance': self.chain, 'hkpPoweredChainMapper': self.chain_mapper,
            'hkpPhysicsSystem': self.system, 'hkpPhysicsData': self.physics_data, 'hkRootLevelContainer': self.container,
        }

    def object(self, at):
        if not at:
            return None
        if at not in self.made:
            name = self.pack.objects.get(at)
            if name not in self.makers:
                raise Problem('an object of the class %s, which nothing converts' % name)
            self.made[at] = None  # one that leads back to itself fails below
            item = self.makers[name](at)
            self.converted.add(at)
            self.items.append(item)
            self.made[at] = len(self.items) - 1
        elif self.made[at] is None:
            raise Problem('an object that leads back to itself')
        return self.made[at]

    def pointed(self, at): return self.object(self.pack.pointer(at))

    def expect(self, at, code, value):
        found = self.pack.get(at, code)
        if found != value:
            raise Problem('+0x%X of the %s is %r, not %r' % (at - self.owner(at), self.pack.objects[self.owner(at)], found, value))

    def owner(self, at): return max(x for x in self.pack.objects if x <= at)

    def pointers(self, at):
        data, count = self.pack.list(at)
        return [self.pointed(data + 4 * i) for i in range(count)]

    def frame(self, at, columns=4):
        out = [self.pack.floats(at + 16 * i, 3) for i in range(columns)]
        self.pack.skip(at + 0x3C, 4 if columns == 4 else 0)
        self.square(out)
        return out

    def square(self, frame):
        for i in range(3):
            for j in range(3):
                if abs(sum(frame[i][k] * frame[j][k] for k in range(3)) - (i == j)) > 2e-3:
                    raise Problem('a frame that is no rotation: %s' % frame)

    def sphere(self, at):
        return {'type': 'sphere', 'radius': self.pack.f32(at + 0x10)}

    def cylinder(self, at):
        self.expect(at + 0x18, 'f', struct.unpack('>f', struct.pack('>f', 0.8))[0])
        for w in (0x2C, 0x3C):
            self.pack.skip(at + w, 4)
        self.pack.skip(at + 0x40, 0x20)
        return {'type': 'cylinder', 'start': self.pack.floats(at + 0x20, 3), 'end': self.pack.floats(at + 0x30, 3),
                'cylinderRadius': self.pack.f32(at + 0x14), 'radius': self.pack.f32(at + 0x10)}

    def box(self, at):
        self.pack.skip(at + 0x2C, 4)
        return {'type': 'box', 'halfExtents': self.pack.floats(at + 0x20, 3), 'radius': self.pack.f32(at + 0x10)}

    def hull(self, at):
        half, centre = struct.unpack_from('>3f', self.pack.data, at + 0x20), struct.unpack_from('>3f', self.pack.data, at + 0x30)
        self.pack.skip(at + 0x20, 0x20)
        groups, group_count = self.pack.list(at + 0x40)
        count = self.pack.u32(at + 0x4C)
        if group_count != (count + 3) // 4:
            raise Problem('%d vertices in %d groups' % (count, group_count))
        vertices = []
        for i in range(count):
            x = groups + i // 4 * 0x30 + i % 4 * 4
            vertices.append([self.pack.f32(x), self.pack.f32(x + 0x10), self.pack.f32(x + 0x20)])
        self.pack.skip(groups, group_count * 0x30)
        planes, plane_count = self.pack.list(at + 0x50)
        planes = [self.pack.floats(planes + 16 * i, 4) for i in range(plane_count)]
        faces = None
        connectivity = self.pack.pointer(at + 0x5C)
        if connectivity:
            if self.pack.objects.get(connectivity) != 'hkpConvexVerticesConnectivity':
                raise Problem("a hull's faces are of another class")
            self.converted.add(connectivity)
            indices, index_count = self.pack.list(connectivity + 0x08)
            counts, face_count = self.pack.list(connectivity + 0x14)
            faces, used = [], 0
            for i in range(face_count):
                corners = self.pack.u8(counts + i)
                if corners > index_count - used:
                    raise Problem("a hull's faces have more corners than it lists")
                faces.append([self.pack.u16(indices + 2 * (used + j)) for j in range(corners)])
                used += corners
            if used != index_count:
                raise Problem("a hull's faces have fewer corners than it lists")
            if any(j >= count for face in faces for j in face):
                raise Problem("a face's corner is no vertex")
        size = max(half) + 1
        # A box whose centre is off by the convex radius is still the hull's.
        for i in range(3):
            low, high = min(v[i] for v in vertices), max(v[i] for v in vertices)
            self.facts['hull box off'] = max(self.facts['hull box off'], abs(low - centre[i] + half[i]) / size, abs(high - centre[i] - half[i]) / size)
        for x, y, z, w in planes:
            if abs(x * x + y * y + z * z - 1) > 1e-2:
                raise Problem('a plane without a unit normal')
        # A few flat ones have planes that cut them in the game's own files.
        if any(x * v[0] + y * v[1] + z * v[2] + w > 1e-3 * size for v in vertices for x, y, z, w in planes):
            self.facts['count of hulls their own planes cut'] += 1
        return {'type': 'convexHull', 'radius': self.pack.f32(at + 0x10), 'vertices': vertices, 'planes': planes, 'faces': faces}

    def translated(self, at):
        self.pack.skip(at + 0x10, 4)
        return {'type': 'translated', 'shape': self.child(at + 0x18), 'translation': self.pack.floats(at + 0x20, 3)}

    def transformed(self, at):
        self.pack.skip(at + 0x10, 4)
        return {'type': 'transformed', 'shape': self.child(at + 0x18), 'transform': self.frame(at + 0x20)}

    def child(self, at):
        shape = self.pointed(at)
        if shape is None:
            raise Problem('a shape without its child')
        return shape

    def shape_list(self, at):
        data, count = self.pack.list(at + 0x18)
        self.pack.skip(at + 0x30, 0x20)
        if count > 256:
            raise Problem('a list of %d shapes, more than have a switch' % count)
        children = []
        for i in range(count):
            child = data + 0x10 * i
            self.pack.skip(child + 0x0C, 4)
            children.append({'shape': self.child(child), 'filterInfo': self.pack.u32(child + 4),
                             'enabled': bool(self.pack.u32(at + 0x50 + i // 32 * 4) >> i % 32 & 1)})
        self.pack.skip(at + 0x50, 0x20)
        return {'type': 'list', 'children': children}

    def mesh(self, at):
        self.pack.skip(at + 0x14, 1)
        self.pack.skip(at + 0x2C, 4)
        self.box_of_mesh = struct.unpack_from('>3f', self.pack.data, at + 0x30), struct.unpack_from('>3f', self.pack.data, at + 0x40)
        self.pack.skip(at + 0x30, 0x20)
        welding, count = self.pack.list(at + 0x60)
        self.pack.skip(welding, count * 2)
        self.pack.skip(at + 0x6C, 1)
        self.pack.skip(at + 0x70, 0x40)

        shape_parts = []
        parts, count = self.pack.simple_list(at + 0x58)
        for i in range(count):
            part = parts + 0x40 * i
            self.expect(part, 'B', 1)
            self.expect(part + 0x01, 'B', 1)
            self.expect(part + 0x0A, 'H', 1)
            data, shapes = self.pack.simple_list(part + 0x10)
            shapes = [self.child(data + 4 * j) for j in range(shapes)]
            moved, turned = self.pack.u8(part + 0x18), self.pack.u8(part + 0x19)
            self.pack.skip(part + 0x20, 0x20)
            shape_parts.append({'shapes': shapes, 'translation': self.pack.floats(part + 0x30, 3) if moved or turned else None,
                                'rotation': self.pack.floats(part + 0x20, 4) if turned else None})

        triangles = None
        parts, count = self.pack.simple_list(at + 0x50)
        if count > 1:
            raise Problem('a mesh of %d parts, where the asset has the triangles of one' % count)
        if count:
            self.expect(parts + 0x01, 'B', 1)
            self.expect(parts + 0x02, 'H', 12)
            self.expect(parts + 0x08, 'H', 1)
            self.pack.skip(parts + 0x0A, 2)
            self.expect(parts + 0x18, 'I', 12)
            self.expect(parts + 0x34, 'I', 6)
            self.expect(parts + 0x38, 'B', 1)
            triangles = {'count': self.pack.u32(parts + 0x10), 'vertices': self.pack.u32(parts + 0x1C)}
        self.triangles, self.shape_parts = triangles, shape_parts
        return {'type': 'mesh', 'radius': self.pack.f32(at + 0xB0), 'keyBits': self.pack.u32(at + 0x18),
                'scaling': self.pack.floats(at + 0x20, 3), 'triangles': triangles, 'shapeParts': shape_parts}

    def mesh_tree(self, at):
        code = self.pack.pointer(at + 0x10)
        if self.pack.objects.get(code) != 'hkpMoppCode':
            raise Problem('a tree without its code')
        return {'type': 'meshTree', 'shape': self.child(at + 0x34)}

    def body(self, at):
        pack = self.pack
        self.expect(at + 0x14, 'I', 0xFFFFFFFF)  # no shape key
        self.expect(at + 0x28, 'B', 1)           # an entity's
        pack.skip(at + 0x30, 0x20)
        for runtime in (0x5C, 0xA0, 0xAC):
            if pack.list(at + runtime)[1]:
                raise Problem('a body with the lists the simulation fills')
        self.expect(at + 0x94, 'H', 0xFFFF)
        self.expect(at + 0xC0, 'I', 0xFFFFFFFF)
        self.expect(at + 0xCA, 'B', 3)
        self.expect(at + 0xCB, 'B', 1)
        self.expect(at + 0xD9, 'B', 15)
        self.expect(at + 0xDA, 'I', 0xC000C000)
        columns = [struct.unpack_from('>3f', pack.data, at + 0xE0 + 16 * i) for i in range(3)]
        pack.skip(at + 0xE0, 0x30)
        pack.skip(at + 0x11C, 4)
        centres = struct.unpack_from('>8f', pack.data, at + 0x120)
        pack.skip(at + 0x120, 0x30)
        motion = pack.u8(at + 0xD8)
        self.expect(at + 0x18E, 'B', 1 if motion == 7 else 2)
        pack.skip(at + 0x1EC, 2)
        properties = []
        data, count = pack.list(at + 0x74)
        for i in range(count):
            self.expect(data + 16 * i + 4, 'I', 0xCDCDCDCD)
            properties.append({'key': pack.u32(data + 16 * i), 'value': pack.get(data + 16 * i + 8, 'Q')})
        x, y, z, w = rotation = pack.floats(at + 0x150, 4)
        turned = [(1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)),
                  (2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)),
                  (2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y))]
        if any(abs(a - b) > 1e-3 for p, q in zip(columns, turned) for a, b in zip(p, q)):
            raise Problem("a body's rotation disagrees with its transform")
        for speed in (0x18C, 0x18D):
            self.expect(at + speed, 'B', 127)
        inverse = pack.floats(at + 0x190, 4)
        position, centre = pack.floats(at + 0x110, 3), pack.floats(at + 0x160, 3)
        placed = [sum(columns[j][i] * centre[j] for j in range(3)) + position[i] for i in range(3)]
        if max(abs(a - b) for a, b in zip(placed + placed, centres[:3] + centres[4:7])) > 1e-2:
            raise Problem("a body's centre of mass isn't where its transform puts it")
        if inverse[3] < 0 or min(inverse) < 0:
            raise Problem('a negative mass')
        return {'type': 'rigidBody', 'name': pack.text(at + 0x70), 'shape': self.pointed(at + 0x10),
                'motionType': motion, 'quality': pack.u16(at + 0x2A), 'filterInfo': pack.u32(at + 0x2C),
                'responseType': pack.u8(at + 0x80), 'contactCallbackDelay': pack.u16(at + 0x96),
                'position': position, 'rotation': rotation,
                'centerOfMass': centre, 'inverseMass': inverse[3], 'inverseInertia': inverse[:3],
                'linearVelocity': pack.floats(at + 0x1A0, 3), 'angularVelocity': pack.floats(at + 0x1B0, 3),
                'linearDamping': pack.f32(at + 0x184), 'angularDamping': pack.f32(at + 0x188),
                'maxLinearVelocity': UFLOAT8_127, 'maxAngularVelocity': UFLOAT8_127,
                'friction': pack.f32(at + 0x84), 'restitution': pack.f32(at + 0x88),
                'allowedPenetration': pack.f32(at + 0x58), 'objectRadius': pack.f32(at + 0x180), 'properties': properties}

    def constraint(self, at):
        data = self.pointed(at + 0x0C)
        if data is None:
            raise Problem('a constraint without its data')
        return {'type': 'constraint', 'name': self.pack.text(at + 0x20), 'data': data,
                'bodies': [self.pointed(at + 0x14), self.pointed(at + 0x18)], 'priority': self.pack.u8(at + 0x1C),
                'wantRuntime': bool(self.pack.u8(at + 0x1D))}

    def atoms(self, *atoms):
        for at, kind in atoms:
            self.expect(at, 'H', kind)

    def limit(self, enabled, values, tau=True):
        out = {'enabled': bool(self.pack.u8(enabled)), 'min': self.pack.f32(values), 'max': self.pack.f32(values + 4)}
        if tau:
            out['tau'] = self.pack.f32(values + 8)
        return out

    def ball_socket(self, at):
        self.atoms((at + 0x10, 3), (at + 0x40, 5))
        return {'type': 'ballSocket', 'pivotA': self.pack.floats(at + 0x20, 3), 'pivotB': self.pack.floats(at + 0x30, 3)}

    def hinge(self, at):
        self.atoms((at + 0x10, 2), (at + 0xA0, 12), (at + 0xA4, 5))
        return {'type': 'hinge', 'frameA': self.frame(at + 0x20), 'frameB': self.frame(at + 0x60)}

    def limited_hinge(self, at):
        self.atoms((at + 0x10, 2), (at + 0xA0, 18), (at + 0xB4, 17), (at + 0xC0, 14), (at + 0xD0, 12), (at + 0xD4, 5))
        self.pack.skip(at + 0xA4, 6)
        self.expect(at + 0xB8, 'B', 1)
        return {'type': 'limitedHinge', 'frameA': self.frame(at + 0x20), 'frameB': self.frame(at + 0x60),
                'motorEnabled': bool(self.pack.u8(at + 0xA2)), 'targetAngle': self.pack.f32(at + 0xAC),
                'motor': self.pointed(at + 0xB0), 'frictionEnabled': bool(self.pack.u8(at + 0xB6)),
                'maxFrictionTorque': self.pack.f32(at + 0xBC), 'limit': self.limit(at + 0xC2, at + 0xC4)}

    def prismatic(self, at):
        self.atoms((at + 0x10, 2), (at + 0xA0, 11), (at + 0xB0, 10), (at + 0xB8, 13), (at + 0xBC, 7), (at + 0xC0, 7), (at + 0xC4, 9))
        self.pack.skip(at + 0xA4, 4)
        self.expect(at + 0xBB, 'B', 3)
        self.expect(at + 0xBE, 'B', 1)
        self.expect(at + 0xC2, 'B', 2)
        return {'type': 'prismatic', 'frameA': self.frame(at + 0x20), 'frameB': self.frame(at + 0x60),
                'motorEnabled': bool(self.pack.u8(at + 0xA2)), 'targetPosition': self.pack.f32(at + 0xA8),
                'motor': self.pointed(at + 0xAC), 'frictionEnabled': bool(self.pack.u8(at + 0xB2)),
                'maxFrictionForce': self.pack.f32(at + 0xB4), 'limit': self.limit(at + 0xC6, at + 0xC8, False)}

    def ragdoll_angles(self, twist, cone, planes):
        """The three limits' atoms; the cone's and the planes' differ in the axis they measure against and how."""
        self.atoms((twist, 15), (cone, 16), (planes, 16))
        self.expect(twist + 0x04, 'B', 1)
        self.pack.skip(cone + 0x06, 1)
        self.expect(planes + 0x04, 'B', 1)
        self.expect(planes + 0x05, 'B', 1)
        return {'twist': self.limit(twist + 0x02, twist + 0x08), 'cone': self.limit(cone + 0x02, cone + 0x08),
                'planes': self.limit(planes + 0x02, planes + 0x08)}

    def ragdoll(self, at):
        self.atoms((at + 0x10, 2), (at + 0xA0, 19), (at + 0xF0, 17), (at + 0x138, 5))
        self.pack.skip(at + 0xA4, 4)
        self.expect(at + 0xF4, 'B', 3)
        return {'type': 'ragdoll', 'frameA': self.frame(at + 0x20), 'frameB': self.frame(at + 0x60),
                'motorsEnabled': bool(self.pack.u8(at + 0xA2)), 'target': self.frame(at + 0xB0, 3),
                'motors': [self.pointed(at + 0xE0 + 4 * i) for i in range(3)],
                'frictionEnabled': bool(self.pack.u8(at + 0xF2)), 'maxFrictionTorque': self.pack.f32(at + 0xF8),
                **self.ragdoll_angles(at + 0xFC, at + 0x110, at + 0x124)}

    def ragdoll_limits(self, at):
        self.atoms((at + 0x10, 4))
        return {'type': 'ragdollLimits', 'rotationA': self.frame(at + 0x20, 3), 'rotationB': self.frame(at + 0x50, 3),
                **self.ragdoll_angles(at + 0x80, at + 0x94, at + 0xA8)}

    def motor(self, at, name, kind):
        self.expect(at + 0x08, 'B', kind)
        return {'type': name, 'minForce': self.pack.f32(at + 0x0C), 'maxForce': self.pack.f32(at + 0x10)}

    def position_motor(self, at):
        return {**self.motor(at, 'positionMotor', 1), 'tau': self.pack.f32(at + 0x14), 'damping': self.pack.f32(at + 0x18),
                'proportionalRecoveryVelocity': self.pack.f32(at + 0x1C), 'constantRecoveryVelocity': self.pack.f32(at + 0x20)}

    def velocity_motor(self, at):
        return {**self.motor(at, 'velocityMotor', 2), 'tau': self.pack.f32(at + 0x14), 'velocityTarget': self.pack.f32(at + 0x18),
                'useVelocityTargetFromConstraintTargets': bool(self.pack.u8(at + 0x1C))}

    def spring_motor(self, at):
        return {**self.motor(at, 'springDamperMotor', 3), 'springConstant': self.pack.f32(at + 0x14),
                'springDamping': self.pack.f32(at + 0x18)}

    def chain_data(self, at):
        self.expect(at + 0x0C, 'H', 1)
        if self.pack.pointer(at + 0x14) != at:
            raise Problem("a chain's atom of another chain")
        data, count = self.pack.list(at + 0x18)
        links = []
        for i in range(count):
            link = data + 0x50 * i
            links.append({'pivotA': self.pack.floats(link, 3), 'pivotB': self.pack.floats(link + 0x10, 3),
                          'targetA': self.pack.floats(link + 0x20, 4), 'targetB': self.pack.floats(link + 0x30, 4),
                          'motors': [self.pointed(link + 0x40 + 4 * j) for j in range(3)],
                          'switchBodies': bool(self.pack.u8(link + 0x4C))})
        return {'type': 'poweredChainData', 'tau': self.pack.f32(at + 0x24), 'damping': self.pack.f32(at + 0x28),
                'cfmLinAdd': self.pack.f32(at + 0x2C), 'cfmLinMul': self.pack.f32(at + 0x30),
                'cfmAngAdd': self.pack.f32(at + 0x34), 'cfmAngMul': self.pack.f32(at + 0x38),
                'maxErrorDistance': self.pack.f32(at + 0x3C), 'links': links}

    def chain(self, at):
        self.expect(at + 0x1C, 'B', 1)
        data = self.pointed(at + 0x0C)
        if data is None:
            raise Problem('a chain without its data')
        bodies = self.pointers(at + 0x2C)
        if [self.pointed(at + 0x14), self.pointed(at + 0x18)] != bodies[:2]:
            raise Problem("a chain's pair isn't its first two bodies")
        if self.pack.objects.get(self.pack.pointer(at + 0x38)) != 'hkpConstraintChainInstanceAction':
            raise Problem('a chain without its action')
        if len(self.items[data]['links']) != len(bodies) - 1:
            raise Problem('a chain of %d bodies with %d links' % (len(bodies), len(self.items[data]['links'])))
        return {'type': 'chain', 'data': data, 'bodies': bodies}

    def chain_mapper(self, at):
        links, targets = [], []
        data, count = self.pack.list(at + 0x08)
        for i in range(count):
            links.append({'firstTarget': self.pack.u32(data + 12 * i), 'targetCount': self.pack.u32(data + 12 * i + 4),
                          'limits': self.pointed(data + 12 * i + 8)})
        data, count = self.pack.list(at + 0x14)
        for i in range(count):
            targets.append({'chainData': self.pointed(data + 8 * i), 'link': self.pack.u32(data + 8 * i + 4)})
        for link in links:
            if link['firstTarget'] + link['targetCount'] > count:
                raise Problem("a mapper's link past its targets")
        for target in targets:
            if target['link'] >= len(self.items[target['chainData']]['links']):
                raise Problem("a mapper's target past its chain's links")
        return {'type': 'poweredChainMapper', 'links': links, 'targets': targets, 'chains': self.pointers(at + 0x20)}

    def system(self, at):
        if self.pack.list(at + 0x20)[1] or self.pack.list(at + 0x2C)[1]:
            raise Problem('a system with actions or phantoms')
        return {'type': 'physicsSystem', 'name': self.pack.text(at + 0x38), 'active': bool(self.pack.u8(at + 0x40)),
                'bodies': self.pointers(at + 0x08), 'constraints': self.pointers(at + 0x14)}

    def physics_data(self, at):
        return {'type': 'physicsData', 'systems': self.pointers(at + 0x0C)}

    def container(self, at):
        variants = []
        data, count = self.pack.simple_list(at)
        for i in range(count):
            variant = data + 16 * i
            name, kind, place = self.pack.text(variant), self.pack.text(variant + 4), self.pack.pointer(variant + 8)
            self.pack.pointer(variant + 12)
            if self.pack.objects.get(place) != kind:
                raise Problem("a variant's object is of another class than it says")
            variants.append({'name': name, 'class': kind, 'object': None if kind == 'hkxScene' else self.object(place)})
        return {'type': 'container', 'variants': variants}

    def run(self):
        self.object(self.pack.contents)
        for at, name in self.pack.objects.items():
            if at not in self.converted:
                if name not in ('hkpMoppCode', 'hkpConstraintChainInstanceAction') and not name.startswith('hkx'):
                    raise Problem('an object of the class %s that nothing leads to' % name)
                continue
            for i in range(at, self.pack.after[at]):
                if self.pack.data[i] and not self.pack.seen[i]:
                    raise Problem('+0x%X of a %s, 0x%02x, is neither read nor skipped' % (i - at, name, self.pack.data[i]))
        return self.items


CONTENTS = {0: ('hkpExtendedMeshShape',), 1: ('hkpMoppBvTreeShape',), 3: ('hkpConvexVerticesShape',), 5: ('hkRootLevelContainer',)}
CONTENTS_OF_6 = ('hkpPhysicsData', 'hkpPhysicsSystem')


class Wiped:
    """The asset without the parts the converter takes itself, for the record's visitor."""

    def __init__(self, asset):
        self.asset, self.data, self.slots = asset, bytearray(asset.region(0)), set()

    def region(self, index): return self.asset.region(index) if index else self.data
    def pointer(self, region, offset): return None if not region and offset in self.slots else self.asset.pointer(region, offset)
    def word(self, at): return struct.unpack_from('>I', self.asset.region(0), at)[0]

    def take(self, slot, size):
        """Wipes what a slot points at and the slot; gives the bytes."""
        target = self.asset.pointer(0, slot)
        if not target or target[0] or target[1] + size > len(self.data):
            raise Problem('the pointer at +0x%X has no %d bytes' % (slot, size))
        self.slots.add(slot)
        self.data[slot:slot + 4] = bytes(4)
        self.data[target[1]:target[1] + size] = bytes(size)
        return bytes(self.asset.region(0)[target[1]:target[1] + size])

    def sized(self, slot):
        size = self.word(slot + 4)
        self.data[slot + 4:slot + 8] = bytes(4)
        return self.take(slot, size)


def convert(asset, facts, packs):
    """(the JSON document, the mesh or None)"""
    wiped = Wiped(asset)
    physics, mesh = [], None

    def add(kind, data, classes=None):
        pack = Packfile(data)
        if classes and pack.contents_class not in classes:
            raise Problem('chunk %d holds a %s' % (kind, pack.contents_class))
        objects = Objects(pack, facts)
        physics.append({'chunk': kind, 'objects': objects.run()})
        if objects.triangles and kind not in (0, 1):
            raise Problem('triangles in a chunk that has none for them')
        packs.append(collections.Counter(pack.objects.values()))
        return objects

    count = wiped.word(4)
    table = asset.pointer(0, 0)[1] if count else 0
    for i in range(count):
        kind, at = wiped.word(table + 8 * i), asset.pointer(0, table + 8 * i + 4)[1]
        if kind in (0, 1):
            objects = add(kind, wiped.sized(at), CONTENTS[kind])
            indices, vertices = wiped.word(at + 0x0C), wiped.word(at + 0x14)
            if (objects.triangles or {'count': 0, 'vertices': 0}) != {'count': indices // 3, 'vertices': vertices} or indices % 3:
                raise Problem("a mesh's shape and chunk differ in their triangles")
            if indices:
                if mesh:
                    raise Problem('two meshes')
                mesh = (struct.unpack('>%dH' % indices, wiped.take(at + 0x08, indices * 2)),
                        struct.unpack('>%df' % (vertices * 3), wiped.take(at + 0x10, vertices * 12)))
                if max(mesh[0]) >= vertices or not all(map(math.isfinite, mesh[1])):
                    raise Problem('a triangle without its vertices')
                half, centre = objects.box_of_mesh
                for axis in range(3) if not objects.shape_parts else ():
                    values = [mesh[1][3 * j + axis] for j in set(mesh[0])]
                    off = max(abs(min(values) - centre[axis] + half[axis]), abs(max(values) - centre[axis] - half[axis]))
                    facts['mesh box off'] = max(facts['mesh box off'], off / (max(half) + 1))
        elif kind == 3:
            shapes = wiped.word(at + 0x0C)
            offsets = struct.unpack('>%dI' % shapes, wiped.take(at + 0x10, shapes * 4))
            sizes = struct.unpack('>%dI' % shapes, wiped.take(at + 0x14, shapes * 4))
            data = wiped.sized(at)
            # The game's own sizes start counting a shape too early, which its reader doesn't mind.
            ends = offsets[1:] + (len(data),)
            for j, (offset, end) in enumerate(zip(offsets, ends)):
                if not offset < end <= len(data) or sizes[j] != end - offsets[max(j - 1, 0)]:
                    raise Problem("a shape of another size than the chunk's offsets leave it")
                add(kind, data[offset:end], CONTENTS[kind])
            facts['shapes'] = max(facts['shapes'], shapes)
        elif kind in (4, 5):
            add(kind, wiped.sized(at), CONTENTS.get(kind))
        elif kind == 6:
            add(kind, wiped.sized(at), CONTENTS_OF_6[:1])
            add(kind, wiped.sized(at + 8), CONTENTS_OF_6[1:])

    codec = check_types.Codec(wiped)
    check_types_visitor()(codec, 0)
    loose = codec.unvisited()
    if loose:
        raise Problem('%d bytes no field holds, the first at +0x%X' % (len(loose), loose[0]))
    return {'asset': '0x%08x' % asset.aid, 'type': 'havok', 'size': len(asset.raw), 'data': codec.doc, 'physics': physics}, mesh


_visitor = None


def check_types_visitor():
    global _visitor
    _visitor = _visitor or check_types.visitor_of(VISITOR)
    return _visitor


# ---- The .glb: one primitive, its vertices and then its indices in the binary chunk.

def number(value):
    """A float's shortest text, as Json::Float writes it."""
    return float('%.9g' % value)


def write_glb(mesh):
    indices, vertices = mesh
    positions = struct.pack('<%df' % len(vertices), *vertices)
    binary = positions + struct.pack('<%dH' % len(indices), *indices)
    binary += bytes(-len(binary) % 4)
    axes = [vertices[i::3] for i in range(3)]
    head = {'asset': {'version': '2.0', 'generator': 'denut_install'}, 'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'mesh': 0}],
            'meshes': [{'primitives': [{'attributes': {'POSITION': 0}, 'indices': 1}]}],
            'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': len(vertices) // 3, 'type': 'VEC3',
                           'min': [number(min(a)) for a in axes], 'max': [number(max(a)) for a in axes]},
                          {'bufferView': 1, 'componentType': 5123, 'count': len(indices), 'type': 'SCALAR'}],
            'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': len(positions), 'target': 34962},
                            {'buffer': 0, 'byteOffset': len(positions), 'byteLength': 2 * len(indices), 'target': 34963}],
            'buffers': [{'byteLength': len(binary)}]}
    text = json.dumps(head).encode()
    text += b' ' * (-len(text) % 4)
    return (struct.pack('<4sII', b'glTF', 2, 28 + len(text) + len(binary)) + struct.pack('<I4s', len(text), b'JSON') + text
            + struct.pack('<I4s', len(binary), b'BIN\0') + binary)


def read_glb(data):
    magic, version, size, text, kind = struct.unpack_from('<4sIII4s', data)
    if (magic, version, size, kind) != (b'glTF', 2, len(data), b'JSON'):
        raise Problem('a damaged .glb')
    head = json.loads(data[20:20 + text])
    binary = data[28 + text:]
    primitive = head['meshes'][0]['primitives'][0]
    def view(accessor, code, parts):
        accessor = head['accessors'][accessor]
        at = head['bufferViews'][accessor['bufferView']]['byteOffset']
        return struct.unpack_from('<%d%s' % (accessor['count'] * parts, code), binary, at)
    return view(primitive['indices'], 'H', 1), view(primitive['attributes']['POSITION'], 'f', 3)


# ---- src/assets/loaders/havok.cpp

class Blob:
    def __init__(self, document):
        codec = check_types.Codec(RECORD_BYTES, doc=document['data'])
        check_types_visitor()(codec, 0)
        self.data, self.pointers = codec.blob, codec.pointers

    def word(self, at): return struct.unpack_from('<I', self.data, at)[0]
    def set(self, at, value): struct.pack_into('<I', self.data, at, value)

    def add(self, data):
        at = len(self.data) + 15 & ~15
        self.data.extend(bytes(at - len(self.data)) + data)
        return at

    def point(self, slot, target):
        if self.word(slot):
            raise Problem('a slot that is taken')
        self.set(slot, target)
        self.pointers.append(slot)


def load(document, glb):
    blob = Blob(document)
    parts = iter(document['physics'])

    def text(kind):
        part = next(parts)
        if part['chunk'] != kind:
            raise Problem('a chunk %d where the record has a %d' % (part['chunk'], kind))
        return json.dumps(part['objects']).encode()

    def describe(kind, slot):
        data = text(kind)
        blob.point(slot, blob.add(data))
        blob.set(slot + 4, len(data))

    table, count = blob.word(0), blob.word(4)
    for i in range(count):
        kind, at = blob.word(table + 8 * i), blob.word(table + 8 * i + 4)
        if kind in (0, 1):
            describe(kind, at)
            if blob.word(at + 0x0C):
                indices, vertices = read_glb(glb)
                if len(indices) != blob.word(at + 0x0C) or len(vertices) != 3 * blob.word(at + 0x14):
                    raise Problem("the .glb isn't the record's mesh")
                blob.point(at + 0x08, blob.add(struct.pack('<%dH' % len(indices), *indices)))
                blob.point(at + 0x10, blob.add(struct.pack('<%df' % len(vertices), *vertices)))
        elif kind == 3:
            shapes = blob.word(at + 0x0C)
            texts = [text(kind) for _ in range(shapes)]
            places = [blob.add(data) for data in texts]
            blob.point(at, places[0])
            blob.set(at + 4, places[-1] + len(texts[-1]) - places[0])
            blob.point(at + 0x10, blob.add(struct.pack('<%dI' % shapes, *(p - places[0] for p in places))))
            blob.point(at + 0x14, blob.add(struct.pack('<%dI' % shapes, *map(len, texts))))
        elif kind in (4, 5):
            describe(kind, at)
        elif kind == 6:
            describe(kind, at)
            describe(kind, at + 8)
    if next(parts, None):
        raise Problem('more objects than the record has chunks for')
    return blob


def read_back(blob, asset, document, mesh):
    """What the game's code finds in the block, against the Xbox's asset."""
    data = blob.data
    here, there = blob.word, lambda at: struct.unpack_from('>I', asset.raw, at)[0]
    parts = iter(document['physics'])
    def objects(at, size):
        found = json.loads(bytes(data[at:at + size]))
        if found != next(parts)['objects']:
            raise Problem('a description reads back differently')
    for slot in blob.pointers:
        if slot % 4 or not 0 < here(slot) < len(data) or here(slot) % 16:
            raise Problem('a bad pointer at +0x%X' % slot)
    if len(set(blob.pointers)) != len(blob.pointers):
        raise Problem('a slot pointed twice')
    for i in range(there(4)):
        table = asset.pointer(0, 0)[1] + 8 * i
        kind, at, old = here(here(0) + 8 * i), here(here(0) + 8 * i + 4), asset.pointer(0, table + 4)[1]
        if kind != there(table):
            raise Problem('another chunk')
        if kind == 3:
            for j in range(here(at + 0x0C)):
                objects(here(at) + here(here(at + 0x10) + 4 * j), here(here(at + 0x14) + 4 * j))
            if here(at + 0x0C) == 1 and here(at + 4) != here(here(at + 0x14)):
                raise Problem("a lone shape's size")
        elif kind != 7:
            objects(here(at), here(at + 4))
            if kind == 6:
                objects(here(at + 8), here(at + 12))
        size = {0: 0x80, 1: 0x80, 3: 0x1C, 4: 0x60, 5: 0x20, 6: 0x40, 7: 8}[kind]
        taken = {0: (0, 4), 1: (0, 4), 3: (0, 4), 4: (0, 4), 5: (0, 4), 6: (0, 4, 8, 12), 7: ()}[kind]
        for offset in range(0, size, 4):
            if offset in taken:
                continue
            if (at + offset in blob.pointers) != bool(asset.pointer(0, old + offset)):
                raise Problem('+0x%X of chunk %d is a pointer in only one' % (offset, kind))
            if at + offset not in blob.pointers and here(at + offset) != there(old + offset):
                raise Problem('+0x%X of chunk %d differs' % (offset, kind))
        if kind in (0, 1) and mesh:
            indices, vertices = mesh
            if struct.unpack_from('<%dH' % len(indices), data, here(at + 8)) != indices:
                raise Problem('other indices')
            if struct.unpack_from('<%df' % len(vertices), data, here(at + 0x10)) != vertices:
                raise Problem('other vertices')


def check(job):
    path, wanted = job
    results = []
    for aid, make in bundles.assets_of(path):
        if aid not in wanted:
            continue
        wanted.discard(aid)
        facts, packs, problem = collections.defaultdict(float), [], ''
        try:
            asset = make()
            document, mesh = convert(asset, facts, packs)
            text = json.dumps(document)
            glb = write_glb(mesh) if mesh else None
            read_back(load(json.loads(text), glb), asset, document, mesh)
            facts['largest JSON'] = len(text)
            facts['largest .glb'] = len(glb or b'')
        except Problem as e:
            problem = str(e)
        except (struct.error, IndexError, KeyError, ValueError, TypeError) as e:
            problem = '%s: %s' % (type(e).__name__, e)
        chunks = [part['chunk'] for part in document['physics']] if not problem else []
        results.append((aid, problem, dict(facts), sum(packs, collections.Counter()), len(chunks)))
    return results


def main(arguments):
    jobs = []
    show = int(arguments[1], 16) if arguments[:1] == ['--show'] else None
    for path, aids in bundles.index().items():
        wanted = {a for a in aids if bundles.type_of(a) == 'havok' and show in (None, a)}
        if wanted:
            jobs.append((path, wanted))
    if show is not None:
        asset = next(make() for aid, make in bundles.assets_of(jobs[0][0]) if aid == show)
        document, mesh = convert(asset, collections.defaultdict(float), [])
        if len(arguments) < 3:
            print(json.dumps(document, indent=1))
            return
        with open(os.path.join(arguments[2], '%08x.json' % show), 'w') as f:
            json.dump(document, f, indent=1)
        if mesh:
            with open(os.path.join(arguments[2], '%08x.glb' % show), 'wb') as f:
                f.write(write_glb(mesh))
        return

    with Pool(bundles.JOBS) as pool:
        results = [r for part in pool.imap_unordered(check, jobs) for r in part]
    bad = [r for r in results if r[1]]
    print('%d assets, %d with problems, %d packfiles' % (len(results), len(bad), sum(r[4] for r in results)))
    for why, count in collections.Counter(r[1] for r in bad).most_common(12):
        print('    %5d  0x%08x: %s' % (count, next(r[0] for r in bad if r[1] == why), why))
    facts = collections.defaultdict(float)
    for r in results:
        for key, value in r[2].items():
            facts[key] = facts[key] + value if key.startswith('count') else max(facts[key], value)
    for key, value in facts.items():
        print('    %s: %g' % (key if key.startswith('count') else 'most ' + key, value))
    classes, assets = collections.Counter(), collections.Counter()
    for r in results:
        classes.update(r[3])
        assets.update(r[3].keys())
    for name, count in classes.most_common():
        print('    %6d  %s in %d assets' % (count, name, assets[name]))


if __name__ == '__main__':
    main(sys.argv[1:])
