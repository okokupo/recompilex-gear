from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ue_fixture as fixture
from nid import nid


def run(tool, path, *arguments):
    result = subprocess.run([str(tool), str(path), *map(str, arguments)], capture_output=True, text=True, timeout=60)
    assert result.returncode == 0, (arguments, result.stdout, result.stderr)
    return result.stdout.splitlines()


def call_sites(image, target):
    sites = []
    for offset in range(fixture.TEXT_FILE, fixture.TEXT_FILE + fixture.TEXT_SIZE - 5):
        if image[offset] == 0xE8 and fixture.TEXT + offset - fixture.TEXT_FILE + 5 + struct.unpack_from("<i", image, offset + 1)[0] == target:
            sites.append(fixture.TEXT + offset - fixture.TEXT_FILE)
    return sites


def main():
    tool = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-x64-image-analysis-") as directory:
        elf = Path(directory) / "ue.elf"
        image = fixture.build()
        elf.write_bytes(image)

        segments = run(tool, elf, "segments")
        assert len(segments) == 3 and all(line.startswith("segment0x") for line in segments), segments
        assert [line.split("flags=")[1] for line in segments] == ["5", "4", "6"], segments

        assert run(tool, elf, "value", fixture.VTABLE + 22 * 8) == [hex(fixture.GETTER)]
        assert run(tool, elf, "relocs-at", fixture.VTABLE + 22 * 8) == ["reloc type=8 symbol=0 addend=0x%x" % fixture.GETTER]
        assert run(tool, elf, "reloc-addend", fixture.GETTER) == [hex(fixture.VTABLE + 22 * 8)]
        assert run(tool, elf, "value", fixture.GOT + 0x18) == [hex(fixture.RESERVE_STUB + 6)]
        assert run(tool, elf, "value", fixture.BASE_GLOBAL + 0x20) == ["none"]
        assert run(tool, elf, "value", fixture.OBJECT + 0x700) == ["none"]

        assert run(tool, elf, "lea-to", fixture.NAME) == ["lea site=0x%x reg=0 wide=1 target=0x%x" % (fixture.GETTER + 4, fixture.NAME)]
        assert run(tool, elf, "lea-to", fixture.VTABLE) == ["lea site=0x%x reg=0 wide=1 target=0x%x" % (fixture.CONSTRUCTOR + 27, fixture.VTABLE)]
        assert run(tool, elf, "lea-to", fixture.CONSTANTS) == ["lea site=0x%x reg=0 wide=1 target=0x%x" % (fixture.RODATA_USER, fixture.CONSTANTS)]

        assert sorted((line.split()[0], int(line.split()[1], 16)) for line in run(tool, elf, "branches-to", fixture.CONSTRUCTOR)) == [("call", call_sites(image, fixture.CONSTRUCTOR)[0])]
        assert run(tool, elf, "branches-to", fixture.RESERVE_STUB) == ["call 0x%x" % call_sites(image, fixture.RESERVE_STUB)[0]]

        assert run(tool, elf, "start", fixture.CONSTRUCTOR + 27) == [hex(fixture.CONSTRUCTOR)]
        assert run(tool, elf, "start", fixture.GETTER + 4) == [hex(fixture.GETTER)]
        assert run(tool, elf, "start", fixture.RESERVE_STUB) == [hex(fixture.RESERVE_STUB)]
        assert run(tool, elf, "start", fixture.TEXT - 1) == ["none"]
        starts = int(run(tool, elf, "starts-count")[0])
        assert starts == 13, starts

        assert run(tool, elf, "function", fixture.CALLER + 0x40) == ["range 0x%x end=0x%x" % (fixture.CALLER, fixture.CONSTANT_USER)]
        assert run(tool, elf, "function", fixture.CONSTRUCTOR + 27) == ["range 0x%x end=0x%x" % (fixture.CONSTRUCTOR, fixture.CALLER)]
        assert run(tool, elf, "function", fixture.RESERVE_STUB) == ["range 0x%x end=0x%x" % (fixture.RODATA_USER, fixture.TEXT + fixture.TEXT_SIZE)]
        assert run(tool, elf, "function", fixture.TEXT - 0x100) == ["none"]

        stubs = run(tool, elf, "plt")
        assert stubs == ["plt 0x%x got=0x%x symbol=1 name=%s" % (fixture.RESERVE_STUB, fixture.GOT + 0x18, nid(fixture.RESERVE)),
                         "plt 0x%x got=0x%x symbol=2 name=%s" % (fixture.DIRECT_SIZE_STUB, fixture.GOT + 0x20, nid(fixture.DIRECT_SIZE))], stubs

        decoded = run(tool, elf, "decode", fixture.CONSTRUCTOR, 11)
        assert [int(line.split()[0][3:], 16) for line in decoded] == [fixture.CONSTRUCTOR + offset for offset in (0, 1, 4, 6, 8, 10, 12, 13, 20, 27, 34)]
        assert [int(line.split("len=")[1].split()[0]) for line in decoded] == [1, 3, 2, 2, 2, 2, 1, 7, 7, 7, 3]
        assert "rip=0x%x" % fixture.END_GLOBAL in decoded[8] and "access=8" in decoded[8]
        assert "rip=0x%x" % fixture.VTABLE in decoded[9] and "access=0" in decoded[9]
        caller = run(tool, elf, "decode", fixture.CALLER, 5)
        assert [int(line.split()[0][3:], 16) for line in caller] == [fixture.CALLER + offset for offset in (0, 1, 4, 8, 10)]
        assert "imm=0x%x" % fixture.RESERVATION in caller[4] and "immsize=8" in caller[4]
        assert "imm=" not in caller[3] and "imm=" not in caller[2]

        name = "Binned3\0".encode("utf-16-le")
        assert run(tool, elf, "find", name.hex(), "d") == [hex(fixture.to_file(fixture.NAME))]
        window = struct.pack("<Q", fixture.WINDOW).hex()
        assert len(run(tool, elf, "find", window)) == 5
        assert len(run(tool, elf, "find", window, "x")) == 3
        assert len(run(tool, elf, "find", window, "d")) == 2

        references = sorted(int(line, 16) for line in run(tool, elf, "riprefs", fixture.BASE_GLOBAL))
        assert references == [fixture.CALLER + 44, fixture.CONSTANT_USER + 2, fixture.RODATA_USER + 9], references

        scratch = Path(directory) / "scratch.elf"
        lengths = [
            ("15 e3 05 48 8d", 5), ("14 40", 2), ("1d e3 05 48 8d", 5), ("66 3d 00 10", 4), ("48 15 10 01 00 00", 6), ("66 05 00 00", 4),
            ("66 69 c8 00 10", 5), ("66 a9 00 10", 4), ("66 68 00 10", 4),
            ("40 4c 8b 7c d0 08", 6), ("46 40 89 83 d0 02 00 00", 8), ("48 4c 8d 7d bc", 5), ("4c 3e 5d", 3), ("4a f2 10 4c 3b 64", 6),
            ("8f 03", 2), ("41 8f 06", 3), ("8f 05 00 00 00 00 90", 6),
            ("f2 0f 78 ca 18 00", 6), ("66 0f 78 ca 18 00", 6), ("0f 78 ca 90", 3),
            ("cd 41", 2), ("d4 0a", None), ("60", None), ("82 c0 01", None), ("ff ff", None), ("f6 c8 01", None), ("8f fc", None), ("fe c8 90", 2),
            ("c5 f8 57 c9 90", 4), ("c4 e3 71 22 d0 05 90", 6), ("62 f1 7c 48 58 c1 90", 6), ("62 f1 7c 08 58 41 10 90", 7), ("62 f1 7c 48 58 41 10 90", 7),
        ]
        for text, length in lengths:
            image[fixture.to_file(fixture.OBJECT + 0x10):fixture.to_file(fixture.OBJECT + 0x10) + 12] = bytes.fromhex(text) + b"\x90" * (12 - len(bytes.fromhex(text)))
            scratch.write_bytes(image)
            line = run(tool, scratch, "decode", fixture.OBJECT + 0x10)[0]
            assert line.split(" ")[:2] == (["decode-fail", "0x%x" % (fixture.OBJECT + 0x10)] if length is None else ["ins0x%x" % (fixture.OBJECT + 0x10), "len=%d" % length]), (text, line)

        invalid = Path(directory) / "invalid.elf"
        image[fixture.to_file(fixture.OBJECT + 0x10)] = 0x06
        invalid.write_bytes(image)
        assert run(tool, invalid, "decode", fixture.OBJECT + 0x10) == ["decode-fail 0x%x" % (fixture.OBJECT + 0x10)]
        assert run(tool, invalid, "decode", fixture.TEXT + fixture.TEXT_SIZE + 0x100) == ["decode-fail 0x%x" % (fixture.TEXT + fixture.TEXT_SIZE + 0x100)]
        empty = Path(directory) / "empty.elf"
        empty.write_bytes(b"")
        assert run(tool, empty, "valid") == ["none"]
    print("x86-64 image analysis tests passed")


if __name__ == "__main__":
    main()
