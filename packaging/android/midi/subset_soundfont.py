#!/usr/bin/env python3
"""Keep only some presets of an SF2/SF3 soundfont (samples, instruments and zones are pruned to match).

Fugue's TinySoundFont synth decodes EVERY sample of the font to float at load (4 bytes per sample), so the full
FluidR3Mono GM font (14.5 MB of Ogg, ~70 M samples) would need hundreds of MB of RAM on a phone. The presets Fugue plays
(vg's instrument notes and its Christmas lobby tune) are a small part of it.

    subset_soundfont.py in.sf3 out.sf3 0:9,0:13,128:0,...        (bank:program list)

The output keeps the input's INFO chunk (including its copyright text) unchanged. Loop points are kept as they are: in
an SF3 they are relative to each sample, and only the (compressed) sample byte offsets change.
"""
import struct
import sys


def chunks(buf, pos, end):
    while pos + 8 <= end:
        cid = buf[pos:pos + 4]
        size = struct.unpack_from('<I', buf, pos + 4)[0]
        yield cid, pos + 8, size
        pos += 8 + size + (size & 1)


def parse(buf):
    assert buf[:4] == b'RIFF' and buf[8:12] == b'sfbk', 'not a soundfont'
    out = {}
    for cid, pos, size in chunks(buf, 12, 8 + struct.unpack_from('<I', buf, 4)[0]):
        assert cid == b'LIST'
        kind = buf[pos:pos + 4]
        out[kind] = {}
        for c, p, s in chunks(buf, pos + 4, pos + size):
            out[kind][c] = buf[p:p + s]
    return out


def recs(data, size):
    return [data[i:i + size] for i in range(0, len(data), size)]


def chunk(cid, data):
    return cid + struct.pack('<I', len(data)) + data + (b'\0' if len(data) & 1 else b'')


def lst(kind, parts):
    body = kind + b''.join(parts)
    return b'LIST' + struct.pack('<I', len(body)) + body + (b'\0' if len(body) & 1 else b'')


def main(src, dst, spec):
    keep = {tuple(int(x) for x in p.split(':')) for p in spec.split(',')}
    sf = parse(open(src, 'rb').read())
    pd = sf[b'pdta']
    phdr, pbag, pmod, pgen = recs(pd[b'phdr'], 38), recs(pd[b'pbag'], 4), recs(pd[b'pmod'], 10), recs(pd[b'pgen'], 4)
    inst, ibag, imod, igen = recs(pd[b'inst'], 22), recs(pd[b'ibag'], 4), recs(pd[b'imod'], 10), recs(pd[b'igen'], 4)
    shdr = recs(pd[b'shdr'], 46)
    smpl = sf[b'sdta'][b'smpl']
    u16 = lambda r, o: struct.unpack_from('<H', r, o)[0]

    presets = []  # (record, bank, program)
    for i in range(len(phdr) - 1):
        prog, bank = u16(phdr[i], 20), u16(phdr[i], 22)
        if (bank, prog) in keep:
            presets.append(i)
    found = {(u16(phdr[i], 22), u16(phdr[i], 20)) for i in presets}
    missing = keep - found
    if missing:
        print('warning: not in the font:', sorted(missing))

    new_inst, new_shdr = {}, {}  # old index -> new index (assigned on first use)

    def sample_ref(old):
        if old not in new_shdr:
            new_shdr[old] = len(new_shdr)
            link = u16(shdr[old], 42)
            if link and link < len(shdr) - 1 and link not in new_shdr:
                sample_ref(link)
        return new_shdr[old]

    # Walk presets -> instruments -> samples, building the new tables in order.
    o_phdr, o_pbag, o_pmod, o_pgen = [], [], [], []
    for i in presets:
        h = bytearray(phdr[i])
        struct.pack_into('<H', h, 24, len(o_pbag))
        o_phdr.append(bytes(h))
        for b in range(u16(phdr[i], 24), u16(phdr[i + 1], 24)):
            g0, g1 = u16(pbag[b], 0), u16(pbag[b + 1], 0)
            m0, m1 = u16(pbag[b], 2), u16(pbag[b + 1], 2)
            o_pbag.append(struct.pack('<HH', len(o_pgen), len(o_pmod)))
            o_pmod.extend(pmod[m0:m1])
            for g in range(g0, g1):
                r = bytearray(pgen[g])
                if u16(r, 0) == 41:  # instrument
                    old = u16(r, 2)
                    if old not in new_inst:
                        new_inst[old] = len(new_inst)
                    struct.pack_into('<H', r, 2, new_inst[old])
                o_pgen.append(bytes(r))
    o_phdr.append(struct.pack('<20sHHHIII', b'EOP', 0, 0, len(o_pbag), 0, 0, 0))
    o_pbag.append(struct.pack('<HH', len(o_pgen), len(o_pmod)))
    o_pgen.append(b'\0' * 4)
    o_pmod.append(b'\0' * 10)

    o_inst, o_ibag, o_imod, o_igen = [], [], [], []
    for old, new in sorted(new_inst.items(), key=lambda kv: kv[1]):
        h = bytearray(inst[old])
        struct.pack_into('<H', h, 20, len(o_ibag))
        o_inst.append(bytes(h))
        for b in range(u16(inst[old], 20), u16(inst[old + 1], 20)):
            g0, g1 = u16(ibag[b], 0), u16(ibag[b + 1], 0)
            m0, m1 = u16(ibag[b], 2), u16(ibag[b + 1], 2)
            o_ibag.append(struct.pack('<HH', len(o_igen), len(o_imod)))
            o_imod.extend(imod[m0:m1])
            for g in range(g0, g1):
                r = bytearray(igen[g])
                if u16(r, 0) == 53:  # sampleID
                    struct.pack_into('<H', r, 2, sample_ref(u16(r, 2)))
                o_igen.append(bytes(r))
    o_inst.append(struct.pack('<20sH', b'EOI', len(o_ibag)))
    o_ibag.append(struct.pack('<HH', len(o_igen), len(o_imod)))
    o_igen.append(b'\0' * 4)
    o_imod.append(b'\0' * 10)

    # Samples: copy each kept blob (SF3: byte range of the compressed data; SF2: 16-bit frame range).
    sf3 = any(u16(s, 44) & 0x30 for s in shdr[:-1])
    o_shdr, blob = [None] * len(new_shdr), bytearray()
    for old, new in new_shdr.items():
        r = bytearray(shdr[old])
        start, end = struct.unpack_from('<II', r, 20)
        if sf3 and u16(r, 44) & 0x30:
            o_start = len(blob)
            blob += smpl[start:end]
            struct.pack_into('<II', r, 20, o_start, o_start + (end - start))
            # the loop points of a compressed sample are relative to it: unchanged
        else:
            assert not sf3, 'mixed raw/compressed fonts are not supported'
            o_start = len(blob) // 2
            blob += smpl[start * 2:end * 2]
            d = o_start - start
            sl, el = struct.unpack_from('<II', r, 28)
            struct.pack_into('<IIII', r, 20, o_start, end + d, sl + d, el + d)
        o_shdr[new] = bytes(r)
    o_shdr.append(struct.pack('<20sIIIIIBbHH', b'EOS', 0, 0, 0, 0, 0, 0, 0, 0, 0))

    pdta = lst(b'pdta', [chunk(b'phdr', b''.join(o_phdr)), chunk(b'pbag', b''.join(o_pbag)),
                         chunk(b'pmod', b''.join(o_pmod)), chunk(b'pgen', b''.join(o_pgen)),
                         chunk(b'inst', b''.join(o_inst)), chunk(b'ibag', b''.join(o_ibag)),
                         chunk(b'imod', b''.join(o_imod)), chunk(b'igen', b''.join(o_igen)),
                         chunk(b'shdr', b''.join(o_shdr))])
    info = lst(b'INFO', [chunk(c, d) for c, d in sf[b'INFO'].items()])
    sdta = lst(b'sdta', [chunk(b'smpl', bytes(blob))])
    body = b'sfbk' + info + sdta + pdta
    open(dst, 'wb').write(b'RIFF' + struct.pack('<I', len(body)) + body)
    print('presets %d  instruments %d  samples %d  -> %d bytes' % (len(presets), len(new_inst), len(new_shdr), 12 + len(body)))


if __name__ == '__main__':
    main(*sys.argv[1:4])
