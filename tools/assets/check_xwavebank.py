"""Reads every wave bank as install/converters/xwavebank.cpp does, and checks that its parts add up.

check_xwavebank.py                  every bank
check_xwavebank.py --write <id> <n> <file>   one wave as the .wav or .xma the installer makes
"""
import collections
import struct
import sys

import bundles

TYPE = bundles.TYPES.index('xwavebank')
PCM, XMA = 0, 1
XMA_PACKET, XMA_BLOCK = 0x800, 0x10000


def banks():
    seen = set()
    for path, ids in bundles.index().items():
        if not any(aid >> 24 == TYPE for aid in ids):
            continue
        data = bundles.open_file(path)
        _, _, count, _, dependencies = struct.unpack('>f4I', data[:20])
        table = 20 + 4 * dependencies
        for i in range(count):
            aid, at, size = struct.unpack('>3I', data[table + 12 * i:table + 12 * i + 12])
            if aid >> 24 == TYPE and aid not in seen:
                seen.add(aid)
                yield aid, data, at, size


class Bank:
    def __init__(self, data, at, size):
        head = data[at:at + 52]
        self.magic, self.version, _ = struct.unpack('>4sII', head[:12])
        self.segments = [struct.unpack('>II', head[12 + 8 * i:20 + 8 * i]) for i in range(5)]
        self.data, self.at, self.size = data, at, size
        info = self.part(0)
        self.flags, self.count = struct.unpack('>II', info[:8])
        self.name = info[8:72].split(b'\0')[0].decode('ascii')
        self.meta, self.name_size, self.alignment, self.compact, self.time = struct.unpack('>4IQ', info[72:96])
        rows, seek = self.part(1), self.part(2)
        self.waves = []
        for i in range(self.count):
            word, form, play_at, play_size, loop_at, loop_size = struct.unpack('>6I', rows[24 * i:24 * i + 24])
            wave = dict(flags=word & 15, samples=word >> 4, tag=form & 3, channels=form >> 2 & 7, rate=form >> 5 & 0x3FFFF,
                        align=form >> 23 & 0xFF, bits=form >> 31, at=play_at, size=play_size, loop=(loop_at, loop_size), seek=[])
            if seek:
                offset = struct.unpack('>I', seek[4 * i:4 * i + 4])[0]
                if offset != 0xFFFFFFFF:
                    offset += 4 * self.count
                    n = struct.unpack('>I', seek[offset:offset + 4])[0]
                    wave['seek'] = list(struct.unpack('>%dI' % n, seek[offset + 4:offset + 4 + 4 * n]))
                    wave['seek at'] = offset, offset + 4 + 4 * n
            self.waves.append(wave)

    def part(self, i):
        at, size = self.segments[i]
        return self.data[self.at + at:self.at + at + size] if size else b''

    def bytes(self, wave):
        start = self.at + self.segments[4][0] + wave['at']
        return self.data[start:start + wave['size']]


def riff(wave, data):
    channels, rate = wave['channels'], wave['rate']
    if wave['tag'] == PCM:
        bits = 16 if wave['bits'] else 8
        if bits == 16:
            data = b''.join(struct.pack('<%dH' % (len(data) // 2), *struct.unpack('>%dH' % (len(data) // 2), data[:len(data) // 2 * 2])))
        fmt = struct.pack('<HHIIHH', 1, channels, rate, rate * channels * bits // 8, channels * bits // 8, bits)
        chunks = [(b'fmt ', fmt), (b'data', data)]
    else:
        blocks = len(wave['seek'])
        loop_at, loop_size = wave['loop']
        mask = {1: 4, 2: 3, 4: 0x33}[channels]
        fmt = struct.pack('<HHIIHHHHIIIIIIIBBH', 0x166, channels, rate, rate * channels * 2, channels * 2, 16, 34,
                          (channels + 1) // 2, mask, wave['samples'], XMA_BLOCK, 0, wave['samples'], loop_at, loop_size,
                          255 if loop_size else 0, 4, blocks)
        chunks = [(b'fmt ', fmt), (b'data', data), (b'seek', struct.pack('<%dI' % blocks, *wave['seek']))]
    body = b''.join(name + struct.pack('<I', len(d)) + d + b'\0' * (len(d) & 1) for name, d in chunks)
    return b'RIFF' + struct.pack('<I', len(body) + 4) + b'WAVE' + body


def check():
    tally, problems = collections.Counter(), []
    total = waves = 0
    for aid, data, at, size in banks():
        total += 1
        bank = Bank(data, at, size)
        if (bank.magic, bank.version, bank.meta) != (b'DNBW', 43, 24):
            problems.append('%08x: header' % aid)
            continue
        if bank.segments[1][1] != 24 * bank.count or bank.compact or bank.segments[3][1]:
            problems.append('%08x: segments' % aid)
        tally['bank ends with its asset', bank.segments[4][0] + bank.segments[4][1] == size] += 1
        seek_end = 4 * bank.count
        for i, wave in enumerate(bank.waves):
            waves += 1
            tag, where = wave['tag'], '%08x wave %d: ' % (aid, i)
            if wave['at'] + wave['size'] > bank.segments[4][1]:
                problems.append(where + 'past the end')
            loop_at, loop_size = wave['loop']
            if loop_at + loop_size > wave['samples']:
                problems.append(where + 'loop %d+%d of %d' % (loop_at, loop_size, wave['samples']))
            if tag == PCM:
                frame = wave['channels'] * (2 if wave['bits'] else 1)
                tally['pcm', wave['channels'], wave['bits'], 'align', wave['align']] += 1
                tally['pcm samples fit', wave['samples'] * frame - wave['size']] += 1
                if wave['seek']:
                    problems.append(where + 'pcm with a seek table')
            elif tag == XMA:
                tally['xma', wave['channels'], wave['bits']] += 1
                if wave['size'] % XMA_PACKET:
                    problems.append(where + 'not whole packets')
                blocks = -(-wave['size'] // XMA_BLOCK)
                tally['seek entries per 64 KB block', len(wave['seek']) == blocks] += 1
                rising = all(a < b for a, b in zip(wave['seek'], wave['seek'][1:]))
                over = wave['seek'][-1] - wave['samples'] if wave['seek'] else None
                tally['seek rises', rising] += 1
                tally['seek ends past the samples by under 1024', over is not None and 0 <= over < 1024] += 1
                if 'seek at' in wave:
                    if wave['seek at'][0] != seek_end:
                        problems.append(where + 'a gap in the seek tables')
                    seek_end = wave['seek at'][1]
            else:
                problems.append(where + 'format %d' % tag)
        if bank.segments[2][1] and seek_end != bank.segments[2][1]:
            problems.append('%08x: %d bytes of seek tables, not %d' % (aid, bank.segments[2][1], seek_end))
    print('%d wave banks, %d waves, %d problems' % (total, waves, len(problems)))
    for line in problems[:20]:
        print(' ', line)
    for key, count in tally.most_common(40):
        print(' ', count, key)


if sys.argv[1:2] == ['--write']:
    for aid, data, at, size in banks():
        if aid == int(sys.argv[2], 16):
            bank = Bank(data, at, size)
            wave = bank.waves[int(sys.argv[3])]
            print(bank.name, {k: v for k, v in wave.items() if k != 'seek'}, len(wave['seek']))
            with open(sys.argv[4], 'wb') as f:
                f.write(riff(wave, bank.bytes(wave)))
            break
else:
    check()
