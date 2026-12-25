#!/usr/bin/env python3
import argparse
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from nid_names import compute_nid

THIN_MAGICS = {b"\xcf\xfa\xed\xfe": ("<", 64), b"\xfe\xed\xfa\xcf": (">", 64), b"\xce\xfa\xed\xfe": ("<", 32), b"\xfe\xed\xfa\xce": (">", 32)}
FAT_MAGICS = {b"\xca\xfe\xba\xbe": (">", 64), b"\xca\xfe\xba\xbf": ("<", 64), b"\xbe\xba\xfe\xca": ("<", 32), b"\xbf\xba\xfe\xca": (">", 32)}


def uleb(data, cursor, end):
    value = shift = 0
    while cursor < end and shift <= 63:
        byte = data[cursor]
        cursor += 1
        value |= (byte & 0x7f) << shift
        if byte < 0x80:
            return value, cursor
        shift += 7
    raise ValueError("invalid ULEB128 in the export trie")


def name_of(symbol):
    return symbol[1:] if symbol.startswith("_") else symbol


def export_trie(data, offset, size):
    end = offset + size
    found, visited = {}, set()

    def walk(node, prefix):
        if node in visited or node >= size:
            raise ValueError("cyclic or invalid export trie")
        visited.add(node)
        terminal_size, cursor = uleb(data, offset + node, end)
        terminal_end = cursor + terminal_size
        if terminal_end > end:
            raise ValueError("truncated export trie terminal")
        if terminal_size:
            flags, cursor = uleb(data, cursor, terminal_end)
            if flags & 0x08:
                _, cursor = uleb(data, cursor, terminal_end)
            else:
                address, cursor = uleb(data, cursor, terminal_end)
                found[name_of(prefix)] = address
            if flags & 0x10:
                _, cursor = uleb(data, cursor, terminal_end)
        cursor = terminal_end + 1
        for _ in range(data[terminal_end]):
            stop = data.index(b"\0", cursor, end)
            edge = data[cursor:stop].decode("utf-8")
            child, cursor = uleb(data, stop + 1, end)
            walk(child, prefix + edge)

    walk(0, "")
    return found


def thin(data):
    if data[:4] not in THIN_MAGICS or len(data) < 32:
        raise ValueError("not a Mach-O file")
    endian, bits = THIN_MAGICS[data[:4]]
    filetype, ncmds = struct.unpack_from(endian + "II", data, 12)
    if filetype != 6:
        raise ValueError("the Mach-O file is not a dynamic library")
    cursor = 32 if bits == 64 else 28
    symtab = trie = None
    for _ in range(ncmds):
        command, size = struct.unpack_from(endian + "II", data, cursor)
        base = command & 0x7fffffff
        if base == 2:
            symtab = struct.unpack_from(endian + "IIII", data, cursor + 8)
        elif base == 0x22:
            trie = struct.unpack_from(endian + "II", data, cursor + 40)
        elif command == 0x80000033:
            trie = struct.unpack_from(endian + "II", data, cursor + 8)
        cursor += size
    symbols = {}
    if symtab:
        symoff, nsyms, stroff, strsize = symtab
        strings = data[stroff:stroff + strsize]
        entry = 16 if bits == 64 else 12
        for index in range(nsyms):
            if bits == 64:
                strx, kind, _, _, value = struct.unpack_from(endian + "IbbHQ", data, symoff + entry * index)
            else:
                strx, kind, _, _, value = struct.unpack_from(endian + "IBBHI", data, symoff + entry * index)
            if kind & 0x01 and kind & 0x0e and 0 < strx < len(strings):
                symbols.setdefault(name_of(strings[strx:strings.index(b"\0", strx)].decode("utf-8", "replace")), value)
    exports = export_trie(data, *trie) if trie else {}
    return exports, symbols


def macho(data):
    if data[:4] not in FAT_MAGICS:
        return thin(data)
    endian, bits = FAT_MAGICS[data[:4]]
    count = struct.unpack_from(endian + "I", data, 4)[0]
    exports, symbols = {}, {}
    for index in range(count):
        if bits == 64:
            offset, size = struct.unpack_from(endian + "IIQQ", data, 8 + 32 * index)[2:]
        else:
            offset, size = struct.unpack_from(endian + "IIIII", data, 8 + 20 * index)[2:]
        slice_exports, slice_symbols = thin(data[offset:offset + size])
        exports.update(slice_exports)
        symbols.update(slice_symbols)
    return exports, symbols


def unbridged_exports(exports, symbols, undeclared):
    exported_at = {}
    for name, address in exports.items():
        exported_at.setdefault(address, set()).add(name)
    missing = []
    for name in sorted(undeclared):
        names = set(exported_at.get(symbols.get(name), ()))
        if name in exports:
            names.add(name)
        if compute_nid(name) in exports:
            names.add(compute_nid(name))
        if names:
            missing.append((name, sorted(names)))
    return missing


def main(argv=None):
    parser = argparse.ArgumentParser(description="Fail when a library exports a function that rx_bridges.py reports as declared in no header: a recompiled game "
                                                 "reaches an export only through its bridge, so calling it stops the game with \"with no bridge\"")
    parser.add_argument("library", type=Path, help="the library that was just linked")
    parser.add_argument("report", type=Path, help="the report.json rx_bridges.py wrote for the same library")
    arguments = parser.parse_args(argv)
    try:
        exports, symbols = macho(arguments.library.read_bytes())
        undeclared = set(json.loads(arguments.report.read_text(encoding="utf-8"))["undeclared"])
    except (OSError, ValueError, KeyError, struct.error, IndexError) as error:
        print(f"{arguments.library}: cannot check its rx bridges: {error}")
        return 2
    missing = unbridged_exports(exports, symbols, undeclared)
    print(f"{arguments.library.name}: {len(exports)} exports, {len(undeclared)} functions defined in no header, {len(missing)} exported without an rx bridge")
    for name, names in missing:
        print(f"  {name} is exported as {', '.join(names)} and has no rx bridge")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
