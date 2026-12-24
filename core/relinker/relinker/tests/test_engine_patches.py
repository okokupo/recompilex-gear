from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ue_fixture as fixture

GIB = 1 << 30
INSTALL = 0x0000700000000000
SLIDE = 0x400000
PROLOGUE = bytes.fromhex("55 48 89 e5 41 57 41 56 41 55 41 54 53 48 81 ec 98 02 00 00 48 8b 05")


def little(value, size=8):
    return value.to_bytes(size, "little")


def trampoline(vtable, key=22, install=INSTALL, padding=5):
    return b"\xBE" + little(vtable, 4) + b"\xBA" + little(key, 4) + b"\x48\xB8" + little(install) + b"\xFF\xE0" + b"\x90" * padding


def dump(tool, path, *arguments):
    result = subprocess.run([str(tool), str(path), "engine-patches", *map(str, arguments)], capture_output=True, text=True, timeout=60)
    assert result.returncode == 0, (arguments, result.stdout, result.stderr)
    return result.stdout.splitlines()


def convert(relinker, work, name, image, *options, code=0):
    source = work / (name + ".elf")
    source.write_bytes(image)
    output = work / (name + ".out")
    result = subprocess.run([str(relinker), "--skip-sce-module", *options, str(source), str(output)], capture_output=True, text=True, timeout=180)
    assert result.returncode == code, (name, options, result.returncode, result.stdout[-3000:], result.stderr[-3000:])
    return source, output, result


def manifest_of(output):
    return output.parent / (output.stem + ".patches.toml")


def entries(path):
    return tomllib.loads(path.read_text())["patch"]


def verify(relinker, manifest, image, *options, code=0):
    result = subprocess.run([str(relinker), "--verify-patches", str(manifest), *options, str(image)], capture_output=True, text=True, timeout=60)
    assert result.returncode == code, (options, result.returncode, result.stdout, result.stderr)
    return result.stdout


def main():
    relinker = Path(sys.argv[1]).resolve()
    tool = Path(sys.argv[2]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-engine-patches-") as directory:
        work = Path(directory)
        image = fixture.build()
        elf = work / "chain.elf"
        elf.write_bytes(image)
        prologue = image[fixture.to_file(fixture.CONSTRUCTOR):fixture.to_file(fixture.CONSTRUCTOR) + 27]
        assert prologue[:23] == PROLOGUE and len(prologue) == 27
        expected = [
            "entry ue_allocator_trampoline va=0x%x expected=%s value=%s" % (fixture.CONSTRUCTOR, prologue.hex(), trampoline(fixture.VTABLE).hex()),
            "entry ue_reservation va=0x%x expected=%s value=%s" % (fixture.CALLER + 12, little(fixture.RESERVATION).hex(), little(8 * GIB).hex()),
            "entry ue_window1 va=0x%x expected=%s value=%s" % (fixture.CALLER + 34, little(fixture.WINDOW).hex(), little(7 * GIB).hex()),
            "entry ue_window2 va=0x%x expected=%s value=%s" % (fixture.CONSTANT_USER + 9, little(fixture.WINDOW).hex(), little(7 * GIB).hex()),
            "entry ue_window3 va=0x%x expected=%s value=%s" % (fixture.CONSTANTS, little(fixture.WINDOW).hex(), little(7 * GIB).hex()),
            "install 0x%x" % INSTALL,
        ]
        lines = dump(tool, elf, hex(INSTALL))
        assert lines[0] == "entries 5 step= reason=", lines
        assert [line.split(" description=")[0] for line in lines[1:7]] == expected, lines
        lines = dump(tool, elf, hex(INSTALL), hex(4 * GIB))
        assert lines[0] == "entries 5 step= reason=" and all(line.split(" value=")[1].split()[0] == little(3 * GIB).hex() for line in lines[3:6]), lines
        assert " value=%s description=" % little(4 * GIB).hex() in lines[2], lines[2]
        assert dump(tool, elf, hex(INSTALL), hex(512 * GIB))[0] == "entries 1 step= reason="
        tail = work / "tail.elf"
        tail.write_bytes(fixture.build(tail_call=True))
        assert dump(tool, tail, hex(INSTALL))[0] == "entries 0 step=calls reason=the constructor is tail-called"
        plain = work / "plain.elf"
        plain.write_bytes(fixture.build(name="Ansi"))
        assert dump(tool, plain, hex(INSTALL))[0] == "entries 0 step= reason="
        assert dump(tool, plain, hex(INSTALL), "0")[0] == "entries 0 step= reason="
        zero_page = work / "zero-page.elf"
        zero_page.write_bytes(fixture.build(zero_page=True, versioned_imports=True))
        zero = dump(tool, zero_page, hex(INSTALL))
        assert zero[0] == "entries 5 step= reason=" and [line.split(" description=")[0] for line in zero[1:7]] == expected, zero
        placed = trampoline(fixture.VTABLE + SLIDE)

        _, output, result = convert(relinker, work, "chain", image, "--engine-patches-only")
        assert "Engine patches: 5 (Unreal Engine allocator)" in result.stdout and "Patch: chain.elf [ue_allocator_trampoline]" in result.stdout, result.stdout
        assert manifest_of(output).exists() and output.exists()
        assert placed in output.read_bytes() and trampoline(fixture.VTABLE) not in output.read_bytes(), "the converted output lacks the placed trampoline"
        assert len(entries(manifest_of(output))) == 5
        assert verify(relinker, manifest_of(output), output, "--verify-output").strip().endswith("Verified 5 patches: 5 ok, 0 not-checked, 0 mismatch")
        assert verify(relinker, manifest_of(output), elf, "--skip-sce-module").strip().endswith("Verified 5 patches: 5 ok, 0 not-checked, 0 mismatch")
        _, default, default_result = convert(relinker, work, "default", image)
        assert not manifest_of(default).exists() and placed not in default.read_bytes() and "Engine patches" not in default_result.stdout and "ue_" not in default_result.stdout
        _, based, _ = convert(relinker, work, "based", image, "--engine-patches-only", "--linux-fixed-base", "0x10000000")
        assert trampoline(fixture.VTABLE + 0x10000000) in based.read_bytes() and placed not in based.read_bytes()
        assert verify(relinker, manifest_of(based), based, "--verify-output").strip().endswith("Verified 5 patches: 5 ok, 0 not-checked, 0 mismatch")
        _, dry, result = convert(relinker, work, "dry", image, "--engine-patches-only", "--dry-run")
        assert not dry.exists() and not manifest_of(dry).exists() and "Would write: " + str(manifest_of(dry)) in result.stdout, result.stdout

        _, cap, _ = convert(relinker, work, "cap", image, "--engine-patches-only", "--ue-reserve-cap-gib", "4")
        assert [entry["value"] for entry in entries(manifest_of(cap)) if entry["va"] == fixture.CALLER + 12] == [little(4 * GIB).hex()]
        assert [entry["value"] for entry in entries(manifest_of(cap)) if entry["va"] == fixture.CALLER + 34] == [little(3 * GIB).hex()]
        assert verify(relinker, manifest_of(cap), cap, "--verify-output").strip().endswith("Verified 5 patches: 5 ok, 0 not-checked, 0 mismatch")

        _, untouched, _ = convert(relinker, work, "off", image, "--no-engine-patches")
        assert not manifest_of(untouched).exists() and placed not in untouched.read_bytes()
        plain_image = fixture.build(name="Ansi")
        _, plain_on, _ = convert(relinker, work, "plain-on", plain_image, "--engine-patches")
        _, plain_off, _ = convert(relinker, work, "plain-off", plain_image)
        assert plain_on.read_bytes() == plain_off.read_bytes() and not manifest_of(plain_on).exists()

        _, red, result = convert(relinker, work, "red", fixture.build(tail_call=True), "--engine-patches-only")
        assert "[RED] UE allocator: calls: the constructor is tail-called" in result.stdout and not manifest_of(red).exists(), result.stdout
        _, red_off, _ = convert(relinker, work, "red-off", fixture.build(tail_call=True), "--no-engine-patches")
        assert red.read_bytes() == red_off.read_bytes()

        user = work / "user.toml"
        user.write_text('format = 1\n\n[[patch]]\nname = "destructor"\ntarget = "merge.elf"\nva = 0x%x\nexpected = "c3"\nvalue = "90"\n' % fixture.DELETING_DESTRUCTOR)
        _, merged, _ = convert(relinker, work, "merge", image, "--engine-patches", "--patches", str(user))
        assert sorted(entry.get("name", "") for entry in entries(manifest_of(merged))) == ["destructor", "ue_allocator_trampoline", "ue_reservation", "ue_window1", "ue_window2", "ue_window3"]
        assert verify(relinker, manifest_of(merged), merged, "--verify-output").strip().endswith("Verified 6 patches: 6 ok, 0 not-checked, 0 mismatch")
        override = work / "override.toml"
        override.write_text('format = 1\n\n[[patch]]\nname = "own_reservation"\ntarget = "override.elf"\nva = 0x%x\nexpected = "%s"\nvalue = "%s"\n' % (fixture.CALLER + 12, little(fixture.RESERVATION).hex(), little(2 * GIB).hex()))
        _, overridden, _ = convert(relinker, work, "override", image, "--engine-patches", "--patches", str(override))
        names = sorted(entry.get("name", "") for entry in entries(manifest_of(overridden)))
        assert names == ["own_reservation", "ue_allocator_trampoline", "ue_window1", "ue_window2", "ue_window3"], names
        assert [entry["value"] for entry in entries(manifest_of(overridden)) if entry["va"] == fixture.CALLER + 12] == [little(2 * GIB).hex()]
        assert verify(relinker, manifest_of(overridden), overridden, "--verify-output").strip().endswith("Verified 5 patches: 5 ok, 0 not-checked, 0 mismatch")

        for options in (("--ue-reserve-cap-gib", "0"), ("--ue-reserve-cap-gib",), ("--ue-reserve-cap-gib", "x"), ("--ue-reserve-cap-gib", "70000"),
                        ("--engine-patches-only", "--patches", str(user)), ("--engine-patches-only", "--no-engine-patches"),
                        ("--engine-patches", "--engine-patches"), ("--verify-patches", str(user), "--engine-patches"), ("--verify-patches", str(user), "--engine-patches-only"),
                        ("--ue-reserve-cap-gib", "4"), ("--engine-patches-only", "--windows"), ("--engine-patches-only", "--macos")):
            convert(relinker, work, "error", image, *options, code=1)
        assert "no-engine-patches" in subprocess.run([str(relinker), "--help"], capture_output=True, text=True).stdout
    print("Engine patch tests passed")


if __name__ == "__main__":
    main()
