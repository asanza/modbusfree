#!/usr/bin/env python3
"""Writes a seed corpus for fuzz_modbusfree and fuzz_modbusfree_buffered:
one valid request per function code, in every transport, delivered as
characters and as whole frames, plus a few that deliver a second request
while the first one executes."""
import os, struct, sys

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "corpus")
os.makedirs(out, exist_ok=True)
SLAVE = 10

def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return struct.pack("<H", crc)

def lrc(data):
    return (-sum(data)) & 0xFF

be = lambda *v: b"".join(struct.pack(">H", x) for x in v)
pdus = {
    "fc01": b"\x01" + be(0, 16),
    "fc02": b"\x02" + be(0, 2000),
    "fc03": b"\x03" + be(0, 125),
    "fc04": b"\x04" + be(10, 3),
    "fc05": b"\x05" + be(3, 0xFF00),
    "fc06": b"\x06" + be(5, 0x1234),
    "fc15": b"\x0f" + be(0, 10) + b"\x02\xff\x03",
    "fc16": b"\x10" + be(1, 2) + b"\x04" + be(0xAAAA, 0x5555),
    "fc17": b"\x11",
    "fc20": b"\x14\x07\x06" + be(1, 0, 4),
    "fc21": b"\x15\x0b\x06" + be(1, 0, 2) + be(0xBEEF, 0xCAFE),
    "fc23": b"\x17" + be(0, 4, 10, 2) + b"\x04" + be(1, 2),
    "fc99": b"\x63\x00",
}

def ops_serial_rx(frame, as_frame):
    return bytes([4 if as_frame else 0, len(frame)]) + frame

for name, pdu in pdus.items():
    rtu = bytes([SLAVE]) + pdu
    rtu += crc16(rtu)
    body = bytes([SLAVE]) + pdu
    asc = b":" + (body + bytes([lrc(body)])).hex().upper().encode() + b"\r\n"
    adu = be(1, 0, len(pdu) + 1) + bytes([1]) + pdu
    seeds = {
        f"rtu_{name}": b"\x00" + ops_serial_rx(rtu, False) + b"\x01\x05",
        f"rtu_buf_{name}": b"\x04" + ops_serial_rx(rtu, True) + b"\x05",
        f"ascii_{name}": b"\x01" + ops_serial_rx(asc[:255], False) + ops_serial_rx(asc[255:], False) + b"\x05",
        f"ascii_buf_{name}": b"\x05" + ops_serial_rx(asc[:255], True) + ops_serial_rx(asc[255:], True) + b"\x05",
        f"tcp_{name}": b"\x02" + b"".join(bytes([0, len(c)]) + c for c in (adu[:255], adu[255:])) + b"\x05",
    }
    for fname, data in seeds.items():
        with open(os.path.join(out, fname), "wb") as f:
            f.write(data)
# A second request arrives while the first executes: op 6 arms the next ops
# to run inside the callback of the poll that op 5 starts.
read = b"\x03" + be(0, 1)
def asc(body):
    return b":" + (body + bytes([lrc(body)])).hex().upper().encode() + b"\r\n"
for name, mode in (("rtu", 0), ("ascii", 1)):
    first = bytes([SLAVE]) + pdus["fc06"]
    second = bytes([SLAVE]) + read
    if mode == 0:
        first += crc16(first)
        second += crc16(second)
        ops = (bytes([mode, 0, len(first)]) + first + b"\x01" + b"\x06\x02" + b"\x05" +
               bytes([0, len(second)]) + second + b"\x01" + b"\x05")
    else:
        first, second = asc(first), asc(second)
        ops = (bytes([mode, 0, len(first)]) + first + b"\x06\x01" + b"\x05" +
               bytes([0, len(second)]) + second + b"\x05")
    with open(os.path.join(out, f"{name}_busy"), "wb") as f:
        f.write(ops)
print(f"wrote {len(os.listdir(out))} seeds to {out}")
