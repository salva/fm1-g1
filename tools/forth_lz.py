"""SYS2: host-optimized LZ parsing with one canonical code for the whole volume."""
from collections import defaultdict
from heapq import heapify, heappop, heappush
import struct

SYMBOLS = 288  # 256 literals, lengths 2..33
TABLE = struct.Struct('<16H288H')


def matches(raw):
    """Only keep the nearest occurrence for each length; distance cost is monotone."""
    seen = defaultdict(list)
    result = []
    for i, byte in enumerate(raw):
        options = [(byte, 1, 0)]
        history = seen[raw[i:i+2]]
        for j in reversed(history):
            n = 2
            while n < 33 and i + n < len(raw) and raw[j+n] == raw[i+n]:
                n += 1
            for length in range(options[-1][1] + 1, n + 1):
                options.append((254 + length, length, i-j))
            if n == 33:
                break
        history.append(i)
        result.append(options)
    return result


def lengths(counts):
    # Keep every symbol available on later passes. Raise the frequency
    # floor if necessary so the decoder never needs more than 16 bits.
    floor = 1
    while True:
        heap = [(max(floor, n), [i]) for i, n in enumerate(counts)]
        heapify(heap)
        widths = [0] * SYMBOLS
        while len(heap) > 1:
            a, x = heappop(heap)
            b, y = heappop(heap)
            nodes = x + y
            for symbol in nodes:
                widths[symbol] += 1
            heappush(heap, (a+b, nodes))
        if max(widths) <= 16:
            return widths
        floor *= 2


def parse(options, widths):
    costs = [0] * (len(options) + 1)
    path = [None] * len(options)
    for i in reversed(range(len(options))):
        costs[i], path[i] = min((widths[s] + (3 + d.bit_length() if d else 0) + costs[i+n], (s, n, d))
                                for s, n, d in options[i])
    i = 0
    while i < len(path):
        symbol, n, distance = path[i]
        yield symbol, distance
        i += n


def encode(files):
    options = {name: matches(raw) for name, raw in files.items()}
    widths = [8] * 256 + [5] * 32
    # Alternate least-cost parsing and retraining; only the build host pays.
    for _ in range(8):
        counts = [0] * SYMBOLS
        for choices in options.values():
            for s, _ in parse(choices, widths):
                counts[s] += 1
        revised = lengths(counts)
        if revised == widths:
            break
        widths = revised
    order = sorted(range(SYMBOLS), key=widths.__getitem__)
    table = TABLE.pack(*(widths.count(n) for n in range(1, 17)), *order)
    codes = {}
    code = prev = 0
    for s in order:
        code <<= widths[s] - prev
        codes[s] = format(code, f'0{widths[s]}b')
        code += 1
        prev = widths[s]
    packed = {}
    for name, choices in options.items():
        parts = []
        for s, d in parse(choices, widths):
            parts.append(codes[s])
            if d:
                parts.append(format(d.bit_length()-1, '04b'))
                parts.append(bin(d)[3:])  # leading one is implicit
        bits = ''.join(parts)
        packed[name] = int(bits + '0' * (-len(bits) % 8), 2).to_bytes((len(bits)+7)//8, 'big')
    return table, packed


def decoder(table):
    fields = TABLE.unpack(table)
    counts, order = fields[:16], fields[16:]
    if sorted(order) != list(range(SYMBOLS)) or sum(counts) != SYMBOLS:
        raise ValueError('invalid SYS2 symbol table')
    codes = {}
    code = index = 0
    for width, count in enumerate(counts, 1):
        code *= 2
        for _ in range(count):
            codes[format(code, f'0{width}b')] = order[index]
            index += 1
            code += 1
    if code != 65536:
        raise ValueError('invalid SYS2 prefix tree')

    def decode(payload, size):
        bits = ''.join(format(byte, '08b') for byte in payload)
        pos = 0
        data = bytearray()
        while len(data) < size:
            for width in range(1, 17):
                symbol = codes.get(bits[pos:pos+width])
                if symbol is not None:
                    pos += width
                    break
            else:
                raise ValueError('truncated SYS2 code')
            if symbol < 256:
                data.append(symbol)
            else:
                if pos + 4 > len(bits):
                    raise ValueError('truncated SYS2 distance')
                extra = int(bits[pos:pos+4], 2)
                pos += 4
                distance = int('1' + bits[pos:pos+extra], 2)
                pos += extra
                if pos > len(bits) or distance > len(data):
                    raise ValueError('invalid SYS2 distance')
                for _ in range(symbol - 254):
                    data.append(data[-distance])
        if len(data) != size or len(bits) - pos >= 8 or '1' in bits[pos:]:
            raise ValueError('invalid SYS2 length or padding')
        return bytes(data)
    return decode
