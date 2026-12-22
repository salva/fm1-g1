"""C4 mapped extents and the shared GFX2/GFP2 LZSS wire format."""
from collections import defaultdict
import struct

import gfx1


def compress(data: bytes) -> bytes:
    """Minimum byte cost, including flag groups, as in g1fs_system.compress."""
    data = bytes(data)
    size = len(data)
    positions = defaultdict(list)
    for i in range(size):
        positions[data[i:i+3]].append(i)
    costs = [[0] * 8 for _ in range(size + 1)]
    choices = [[] for _ in range(size)]
    for i in reversed(range(size)):
        earlier = positions[data[i:i+3]]
        earlier.pop()
        matches = [(1, 0)]
        limit = min(18, size-i)
        # Only the nearest source for each length can win a tie.
        for j in reversed(earlier):
            if i-j > 2048:
                break
            n = 3
            while n < limit and data[j+n] == data[i+n]:
                n += 1
            for length in range(max(3, matches[-1][0]+1), n+1):
                matches.append((length, i-j))
            if n == limit:
                break
        for bit in range(8):
            cost, n, dist = min((costs[i+n][(bit+1) % 8] + (2 if d else 1), n, d)
                                for n, d in matches)
            choices[i].append((n, dist))
            costs[i][bit] = cost + (bit == 0)
    out = bytearray()
    i = bit = 0
    while i < size:
        if not bit:
            flags = len(out)
            out.append(0)
        n, dist = choices[i][bit]
        if dist:
            out[flags] |= 1 << bit
            out.extend(struct.pack('<H', (n-3) << 12 | (dist-1)))
        else:
            out.append(data[i])
        i += n
        bit = (bit+1) % 8
    return bytes(out)


def decompress(data: bytes, size: int) -> bytes:
    out = bytearray()
    pos = flags = 0
    while len(out) < size:
        if pos >= len(data):
            raise ValueError('missing LZSS flags')
        flags = data[pos]
        pos += 1
        for _ in range(8):
            if pos + 1 + (flags & 1) > len(data):
                raise ValueError('short LZSS token')
            if flags & 1:
                token, = struct.unpack_from('<H', data, pos)
                pos += 2
                distance = (token & 4095) + 1
                length = (token >> 12) + 3
                if distance > min(2048, len(out)) or len(out)+length > size:
                    raise ValueError('invalid LZSS match')
                for _ in range(length):
                    out.append(out[-distance])
            else:
                out.append(data[pos])
                pos += 1
            flags >>= 1
            if len(out) == size:
                break
    if flags or pos != len(data) or len(out) != size:
        raise ValueError('invalid LZSS padding or length')
    return bytes(out)


def pack(files: dict[str, tuple[bytes, bool]]) -> bytes:
    if not 1 <= len(files) <= 64:
        raise ValueError('invalid GFX2 count')
    raw = gfx1.BANKS | {'buttons.bc', 'transprt.bc', 'policy.bc', 'projects.bc'}
    return gfx1._pack(files, b'GFX2', raw, compress, gfx1.ROLES | {'catlog.g2'}, drawers=False)
