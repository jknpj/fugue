#!/usr/bin/env python3
"""Regenerates the MIDI test fixtures next to this file (tests/audio_midi_test.cpp):

  test.sf2     a one-preset (bank 0, program 0) soundfont: a looped 441 Hz sine, 100 ms release. 2 KB.
  note.mid     one A4 note, 0.5 s            (short: rendered to PCM at decode)
  long.mid     A4 at 0 s and again at 40 s   (long: streamed, > kMidiPreRenderMaxMs)
  empty.mid    a valid file with no notes
  corrupt.mid  an MThd header followed by junk
"""
import math
import os
import struct

here = os.path.dirname(os.path.abspath(__file__))


def chunk(cid, data):
    return cid + struct.pack('<I', len(data)) + data + (b'\0' if len(data) & 1 else b'')


def lst(kind, parts):
    body = kind + b''.join(parts)
    return b'LIST' + struct.pack('<I', len(body)) + body + (b'\0' if len(body) & 1 else b'')


def make_sf2():
    n = 2000  # 40 periods of 441 Hz at 22050 Hz
    pcm = b''.join(struct.pack('<h', int(12000 * math.sin(2 * math.pi * 441 * i / 22050))) for i in range(n))
    pcm += b'\0' * (46 * 2)  # the spec's 46 zero guard samples
    info = lst(b'INFO', [chunk(b'ifil', struct.pack('<HH', 2, 1)), chunk(b'isng', b'EMU8000\0'),
                         chunk(b'INAM', b'fugue-test\0\0')])
    sdta = lst(b'sdta', [chunk(b'smpl', pcm)])
    phdr = struct.pack('<20sHHHIII', b'Sine', 0, 0, 0, 0, 0, 0) + struct.pack('<20sHHHIII', b'EOP', 0, 0, 1, 0, 0, 0)
    pbag = struct.pack('<HH', 0, 0) + struct.pack('<HH', 1, 0)
    pgen = struct.pack('<HH', 41, 0) + b'\0' * 4  # instrument 0
    pmod = b'\0' * 10
    inst = struct.pack('<20sH', b'Sine', 0) + struct.pack('<20sH', b'EOI', 1)
    ibag = struct.pack('<HH', 0, 0) + struct.pack('<HH', 3, 0)
    igen = (struct.pack('<HH', 54, 1)            # sampleModes: loop continuously
            + struct.pack('<Hh', 38, -3986)      # releaseVolEnv: 100 ms
            + struct.pack('<HH', 53, 0) + b'\0' * 4)  # sampleID 0
    imod = b'\0' * 10
    shdr = (struct.pack('<20sIIIIIBbHH', b'sine441', 0, n, 50, n - 50, 22050, 69, 0, 0, 1)
            + struct.pack('<20sIIIIIBbHH', b'EOS', 0, 0, 0, 0, 0, 0, 0, 0, 0))
    pdta = lst(b'pdta', [chunk(b'phdr', phdr), chunk(b'pbag', pbag), chunk(b'pmod', pmod), chunk(b'pgen', pgen),
                         chunk(b'inst', inst), chunk(b'ibag', ibag), chunk(b'imod', imod), chunk(b'igen', igen),
                         chunk(b'shdr', shdr)])
    body = b'sfbk' + info + sdta + pdta
    return b'RIFF' + struct.pack('<I', len(body)) + body


def vlq(v):
    out = [v & 0x7f]
    v >>= 7
    while v:
        out.append((v & 0x7f) | 0x80)
        v >>= 7
    return bytes(reversed(out))


def make_mid(events):
    """events: (tick, bytes) at 480 ticks per quarter, 120 bpm = 960 ticks per second."""
    trk = b'\x00\xff\x51\x03\x07\xa1\x20'  # tempo 500000 us/quarter
    last = 0
    for tick, ev in sorted(events, key=lambda e: e[0]):
        trk += vlq(tick - last) + ev
        last = tick
    trk += b'\x00\xff\x2f\x00'
    return b'MThd' + struct.pack('>IHHH', 6, 0, 1, 480) + b'MTrk' + struct.pack('>I', len(trk)) + trk


def note(tick, key=69, ticks=480):
    return [(tick, bytes([0x90, key, 100])), (tick + ticks, bytes([0x80, key, 0]))]


files = {
    'test.sf2': make_sf2(),
    'note.mid': make_mid([(0, b'\xc0\x00')] + note(0)),
    'long.mid': make_mid([(0, b'\xc0\x00')] + note(0) + note(40 * 960)),
    'empty.mid': make_mid([(0, b'\xc0\x00')]),
    'corrupt.mid': b'MThd\x00\x00\x00\x06\x00\x00\x00\x01\x01\xe0MTrk\x00\x00\xff\xff\x90\x45',
}
for name, data in files.items():
    with open(os.path.join(here, name), 'wb') as f:
        f.write(data)
    print(name, len(data))
