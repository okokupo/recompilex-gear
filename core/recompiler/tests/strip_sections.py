#!/usr/bin/env python3
import struct
import sys


def main():
    if len(sys.argv) != 3:
        raise SystemExit(f"usage: {sys.argv[0]} <elf> <copy>")
    with open(sys.argv[1], "rb") as stream:
        data = bytearray(stream.read())
    if len(data) < 64 or data[:5] != b"\x7fELF\x02" or data[5] != 1:
        raise SystemExit(f"{sys.argv[1]} is not a little-endian 64-bit ELF file")
    table, = struct.unpack_from("<Q", data, 32)
    size, count = struct.unpack_from("<HH", data, 54)
    if count == 0:
        raise SystemExit(f"{sys.argv[1]} has no program headers")
    end = 64 + size * count
    for index in range(count):
        entry = table + index * size
        offset, = struct.unpack_from("<Q", data, entry + 8)
        length, = struct.unpack_from("<Q", data, entry + 32)
        end = max(end, offset + length)
    struct.pack_into("<Q", data, 40, 0)
    struct.pack_into("<HHH", data, 58, 0, 0, 0)
    with open(sys.argv[2], "wb") as stream:
        stream.write(data[:end])


if __name__ == "__main__":
    main()
