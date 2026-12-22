"""Independent oracle for compacted C4 NOR replays (no GC in progress)."""
from pathlib import Path
import struct
import sys
import zlib

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'base/tools'))
import fm1pkg_make as pkg

MASK = (1 << 60) - 1
CAT = 0xdc70001cf314043
ABC = ' abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_'


def text(key):
    s = ''.join(ABC[(key >> i) & 63] for i in range(0, 60, 6))
    name = s[:8].rstrip()
    ext = s[8:].rstrip()
    assert name and ' ' not in name+ext
    return name + ('.'+ext if ext else '')


def lz(src, size):
    buf = bytearray()
    pos = 0
    while len(buf) < size:
        flags = src[pos]
        pos += 1
        for _ in range(8):
            if len(buf) == size:
                break
            if flags & 1:
                word, = struct.unpack_from('<H', src, pos)
                pos += 2
                d = 1 + (word & 4095)
                assert d <= min(len(buf), 2048)
                for _ in range(3+(word >> 12)):
                    buf.append(buf[-d])
            else:
                buf.append(src[pos])
                pos += 1
            flags >>= 1
        assert not flags
    assert len(buf) == size and pos == len(src)
    return bytes(buf)


def decode(entry, src, size):
    data = lz(src, size) if entry & (1 << 60) else bytes(src)
    assert len(data) == size
    return data


def extents(volume):
    magic, n, size, crc = struct.unpack_from('<8sIII', volume)
    assert magic == b'G1FSGFX2' and 0 < n <= 64 and size == len(volume)
    assert crc == zlib.crc32(volume[:16]+volume[20:])
    files = {}
    cursor, prev = 20 + 24*n, 0
    for i in range(n):
        key, start, stored, length, crc = struct.unpack_from('<QIIII', volume, 20+i*24)
        assert cursor == start and key >> 62 == 1 and (key & MASK) > prev
        prev = key & MASK
        end = start+stored
        data = decode(key, volume[start:end], length)
        assert data and zlib.crc32(data) == crc
        files[(1 << 63) | (i+1)] = key, data
        cursor = (end+3) & ~3
        assert not any(volume[end:cursor])
    assert cursor == len(volume)
    return files


def journal(flash, first):
    roots, parts = {}, {}
    for s in (*range(first, 0xe0), *range(0xe5, 0xff)):
        for j in range(16):
            off = 4096*s+256*j
            p = flash[off:off+256]
            if p == b'\xff'*256:
                continue
            assert j != 15
            assert zlib.crc32(p[:20]+bytes(4)+p[24:], 0x32504647) == int.from_bytes(p[20:24], 'little')
            if not j:
                assert p[:8] == b'G1FSGFP2' and int.from_bytes(p[24:28], 'little') == s
                continue
            sig, kind, v, length, seq, ordinal, slot = struct.unpack_from('<4sBBHQHH', p)
            assert sig == b'G1PG' and v == 1 and 0 < length <= 232 and seq
            if kind == 1:
                assert (seq, ordinal) not in parts
                parts[seq, ordinal] = p[24:24+length]
            else:
                assert kind == 2 and not ordinal and slot == 65535
                name, = struct.unpack_from('<Q', p, 40)
                assert (name & MASK) not in roots and name >> 62 == 0
                roots[name & MASK] = (name, p, off)
    files = {}
    for k, (name, p, off) in roots.items():
        length, crc, count = struct.unpack_from('<IIB', p, 24)
        assert count <= 15 and int.from_bytes(p[6:8], 'little') == 64+11*count
        data = bytearray()
        for i in range(count):
            seq, n, m = struct.unpack_from('<QHB', p, 88+11*i)
            assert 0 < n <= 1640 and 0 < m <= 8
            if k == CAT:
                assert name == CAT and count == 13 and n == 221 and m == 1
            data.extend(decode(name, b''.join(parts[seq,j] for j in range(m)), n))
        assert len(data) == length and zlib.crc32(data) == crc
        files[k+1] = name, bytes(data)
    return files, roots


def rename_visible(flash, old, new):
    """Make a graph-valid negative fixture. Keep backing and payload intact."""
    first, _, paths, _ = read(flash)
    files, roots = journal(flash, first)
    image = bytearray(files[CAT+1][1])
    index, = [i for i in range(0,len(image),17) if any(image[i:i+8])
              and text(int.from_bytes(image[i:i+8],'little')) == old]
    assert old[1:] == new[1:] and new[0] in ABC[1:]
    image[index] = (image[index] & 192) | ABC.index(new[0])
    _, page, root_off = roots[CAT]
    leaf = index//221
    seq = page[88+leaf*11:96+leaf*11]
    part, = [off for off in range(first*4096,0xff000,256)
             if flash[off:off+5] == b'G1PG\x01' and flash[off+8:off+16] == seq]
    flash[part+24:part+245] = image[leaf*221:leaf*221+221]
    struct.pack_into('<I',flash,root_off+28,zlib.crc32(image))
    for off in (part,root_off):
        flash[off+20:off+24] = bytes(4)
        struct.pack_into('<I',flash,off+20,zlib.crc32(flash[off:off+256],0x32504647))
    assert read(flash)[2] == {'/'.join([*p.split('/')[:-1],new]) if p.split('/')[-1] == old
                              else p: data for p,data in paths.items()}


def damage_control(flash):
    """Keep the volume and payload checksums valid, invalidate CTL1 entry IDs."""
    _, raw, _, _ = read(flash)
    vol = bytearray(raw)
    count, = struct.unpack_from('<I',vol,8)
    row, = [i for i in range(20,20+24*count,24)
            if text(struct.unpack_from('<Q',vol,i)[0]) == 'projects.bc']
    at, size, logical = struct.unpack_from('<III',vol,row+8)
    assert size == logical and vol[at:at+4] == b'CTL1'
    vol[at+6] = vol[at+7]
    struct.pack_into('<I',vol,row+20,zlib.crc32(vol[at:at+size]))
    struct.pack_into('<I',vol,16,zlib.crc32(vol[:16]+vol[20:]))
    sdk = bytearray(flash[0x4000:0x4100])
    pkg.sfc(sdk,0,len(sdk),0,pkg.KEY)
    start = (0x4120+int.from_bytes(sdk[40:44],'little')+1102+31) & ~31
    flash[start:start+len(vol)] = vol
    pkg.sfc(flash,start,len(vol),0x4000,pkg.KEY)
    assert read(flash)[1] == vol


def read(flash):
    assert len(flash) == 1048576
    mapped = bytearray(flash[0x4000:0x93000])
    pkg.sfc(mapped, 0, len(mapped), 0, pkg.KEY)
    end = 0x120 + int.from_bytes(mapped[40:44], 'little')
    assert mapped[end-8:end] == b'G1CAT001'
    start = (end+1102+31) & ~31
    size = int.from_bytes(mapped[start+12:start+16], 'little')
    first = (0x4000+start+size+4095)//4096
    assert 0x50 <= first <= 0x93
    raw = bytes(mapped[start:start+size])
    files, roots = journal(flash, first)
    files.update(extents(raw))
    _, image = files.pop(CAT+1)
    assert len(image) == 2873
    names, tree, visible, offsets, refs = set(), {}, {}, {}, set()
    roles = {'work.g1', 'factory.bi', 'settings.cf'} | {f'{i:02}.g1' for i in range(1,33)}
    for i, (name, parent, ref) in enumerate(struct.iter_unpack('<QBQ', image), 1):
        if not name:
            assert not ref and not parent
            continue
        t = text(name)
        assert t not in names and t != 'catlog.g2' and parent <= 41
        names.add(t)
        tree[i] = t, parent
        if i <= 41:
            assert not ref and name < 1 << 48
            continue
        assert ref and ref not in refs
        refs.add(ref)
        if ref < 1 << 63:
            key = text(ref-1)
            if key in roles:
                roles.remove(key)
                if key != 'work.g1' and ref not in files:
                    del tree[i]
                    continue
            offsets[t] = roots[ref-1][2]
        backing, data = files.pop(ref)
        assert name >> 60 == backing >> 60
        visible[t] = data
    assert not files and not roles
    paths = {}
    for i in tree:
        seen, parts = set(), []
        while i:
            assert i not in seen
            seen.add(i)
            leaf, i = tree[i]
            parts.append(leaf)
        paths['/'.join(reversed(parts))] = visible.get(parts[0])
    return first, raw, paths, offsets
