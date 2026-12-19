"""Exercise the actual G1 dispatcher, not a second firmware implementation."""
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


def digits(number, n):
    return bytes((number >> (7 * i)) & 127 for i in range(n))


def request(op, index=0, token=12345678):
    body = b"\x7dg1\x01" + op.encode() + digits(token, 4) + digits(index, 2)
    return b"\xf0" + body + digits(zlib.crc32(body), 5) + b"\xf7"


def response(frame, req, status):
    assert frame[:5] == req[:5] and frame[5] == req[5] + 32
    assert frame[6:12] == req[6:12] and frame[12] == status, (req, frame[:13])
    data = bytearray()
    wire = frame[13:-5]
    for i in range(0, len(wire), 8):
        for j, v in enumerate(wire[i+1:i+8]):
            data.append(v | (((wire[i] >> j) & 1) << 7))
    assert digits(zlib.crc32(frame[1:13] + data), 5) == frame[-5:]
    return bytes(data)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    calls = []
    lines = ["wait 3000", "sysex_log out:g1.syx"]

    def send(op, index=0, status=0, token=12345678):
        req = request(op, index, token)
        lines.append("sysex " + req.hex(" "))
        calls.append((req, status))

    bad = bytearray(request("B"))
    bad[-2] ^= 1
    lines.append("sysex " + bad.hex(" "))
    send("I")
    send("R", status=2)
    send("B")
    send("R", 2, 3)
    send("E", status=3)
    send("R", token=99, status=2)
    send("R", 4096, 3)
    send("A")
    send("B")
    lines.append("wait 5200")
    send("R", status=2)
    send("B")
    send("R", 0)
    start = len(calls)
    for i in range(4096):
        send("R", i)
    send("E")
    send("R", status=2)
    lines.append("sysex_log off")
    script = root / "g1.txt"
    script.write_text("\n".join(lines)+"\n")
    subprocess.run(["app/build/host/g1_host", str(script), tmp], check=True)
    frames = (root / "g1.syx").read_bytes().split(b"\xf7")
    assert frames.pop() == b"" and len(frames) == len(calls)
    replies = [response(f, *call) for f, call in zip(frames, calls)]
    assert replies[0].startswith(b"G1 ") and replies[0].endswith(b" 1 1048576 256 1 READ")
    assert replies[start-1] == replies[start]
    image = b"".join(replies[start:start+4096])
    assert image == bytes((i ^ (i >> 8) ^ (i >> 16)) & 255 for i in range(1 << 20))
    assert replies[-2] == struct.pack("<II", len(image), zlib.crc32(image))
    print("G1: identity, timeout, abort, ordering, retransmission, 1 MiB and CRC OK")
