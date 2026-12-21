"""Exercise the actual G1 dispatcher, not a second firmware implementation."""
from pathlib import Path
import struct
import subprocess
import sys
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
    send("B")
    send("B", token=99, status=1)
    # USB clocks and TRS notes share the incoming FIFO. Drain them without
    # playing them, keeping the backup alive across more than one device FIFO.
    lines.extend(["clock 96 1", "midi TRS 90 3c 64", "clock 96 1"])
    lines.append("sysex f0 7d 68 31 4c f7")  # exclusive: neither send nor defer export
    send("I")
    send("R", 2, 3)
    send("E", status=3)
    send("R", token=99, status=2)
    send("R", 4096, 3)
    send("A")
    lines.extend(["peakreset", "wait 100", "expect peak_db_max -55"])
    send("B")
    send("R", 0)
    lines.extend(["usb unplug", "usb plug"])
    send("R", 1, status=2)
    lines.append("wait 16")  # let audio consume the disconnect panic before BEGIN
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
    # Export owns the link until it completes or the USB session changes.
    # Depending on scheduling, a header can already be queued before unplug.
    lines.extend(["wait 100", "sysex_log out:mixed.syx", "sysex f0 7d 68 31 4c f7"])
    mixed = len(calls)
    send("B", status=1)
    lines.extend(["usb unplug", "sysex_log out:replug.syx", "usb plug", "wait 100"])
    send("B")
    send("A")
    lines.append("sysex_log off")
    script = root / "g1.txt"
    script.write_text("\n".join(lines)+"\n")
    host = sys.argv[1] if len(sys.argv) > 1 else "app/build/host/g1_host"
    subprocess.run([host, str(script), tmp], check=True)
    frames = (root / "g1.syx").read_bytes().split(b"\xf7")
    assert frames.pop() == b"" and len(frames) == mixed
    replies = [response(f, *call) for f, call in zip(frames, calls)]
    assert replies[0].startswith(b"G1 ") and replies[0].endswith(b" 1 1048576 256 2 READ")
    assert replies[start-1] == replies[start]
    image = b"".join(replies[start:start+4096])
    assert image == bytes((i ^ (i >> 8) ^ (i >> 16)) & 255 for i in range(1 << 20))
    assert replies[-2] == struct.pack("<II", len(image), zlib.crc32(image))
    frames = (root / "mixed.syx").read_bytes().split(b"\xf7")
    assert frames.pop() == b""
    busy = [f for f in frames if not f.startswith(b"\xf0\x7dh1")]
    assert len(busy) == 1 and response(busy[0], *calls[mixed]) == b""
    frames = (root / "replug.syx").read_bytes().split(b"\xf7")
    assert frames.pop() == b"" and len(frames) == 2  # no stale export after reconnect
    for frame, call in zip(frames, calls[mixed+1:]):
        assert response(frame, *call) == b""
    print("G1: identity, exclusivity, disconnect, timeout, abort, ordering, retransmission, 1 MiB and CRC OK")
