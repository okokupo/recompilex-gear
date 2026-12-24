from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ue_fixture as fixture


def run(tool, path, *arguments):
    result = subprocess.run([str(tool), str(path), *map(str, arguments)], capture_output=True, text=True, timeout=60)
    assert result.returncode == 0, (arguments, result.stdout, result.stderr)
    return result.stdout.splitlines()


def scan(tool, work, name, image):
    path = work / (name + ".elf")
    path.write_bytes(image)
    return run(tool, path, "binned3")


def main():
    tool = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-ue-binned3-") as directory:
        work = Path(directory)
        found = scan(tool, work, "found", fixture.build())
        assert found == [
            "status found step= reason=",
            "name 0x%x wide=1" % fixture.NAME,
            "getter 0x%x" % fixture.GETTER,
            "vtable 0x%x slots=26 nameslot=22 nextheader=1 layout=22" % fixture.VTABLE,
            "constructor 0x%x" % fixture.CONSTRUCTOR,
            "call 0x%x function=0x%x object=0x%x" % (fixture.CALLER + 69, fixture.CALLER, fixture.OBJECT),
        ], found
        narrow = scan(tool, work, "narrow", fixture.build(wide_name=False))
        assert narrow[1] == "name 0x%x wide=0" % fixture.NAME and narrow[2:] == found[2:], narrow
        assert scan(tool, work, "short-vtable", fixture.build(short_vtable=True))[3] == "vtable 0x%x slots=24 nameslot=22 nextheader=1 layout=999" % fixture.VTABLE
        assert scan(tool, work, "zero-page", fixture.build(zero_page=True)) == found

        missing = scan(tool, work, "missing", fixture.build(name="Ansi"))
        assert missing == ["status notfound step=name reason=no allocator name string"], missing
        assert scan(tool, work, "two-names", fixture.build(duplicate_name=True))[0] == "status rejected step=name reason=several allocator name strings: 0x%x, 0x%x" % (fixture.NAME, fixture.RODATA + 0xA0)
        assert scan(tool, work, "getter-not-in-table", fixture.build(getter_in_table=False))[0] == "status rejected step=slot reason=the name getter is not in a vtable"
        assert scan(tool, work, "getter-in-two-tables", fixture.build(duplicate_slot=True))[0] == "status rejected step=slot reason=the name getter is in several vtables: 0x%x, 0x%x" % (fixture.VTABLE + 22 * 8, fixture.BASE_GLOBAL + 0x28)
        assert scan(tool, work, "late-getter", fixture.build(late_getter=True))[0] == "status rejected step=getter reason=no function returns the allocator name"
        assert scan(tool, work, "two-getters", fixture.build(second_getter=True))[0] == "status rejected step=getter reason=several functions return the allocator name: 0x%x, 0x%x" % (fixture.GETTER, fixture.SECOND_GETTER)
        assert scan(tool, work, "tail-call", fixture.build(tail_call=True))[0] == "status rejected step=calls reason=the constructor is tail-called"
        assert scan(tool, work, "constructor-pointer", fixture.build(constructor_pointer=True))[0] == "status rejected step=calls reason=the constructor address is taken by relocation at 0x%x" % (fixture.BASE_GLOBAL + 0x18)
        assert scan(tool, work, "no-call-site", fixture.build(inline_constructor=True))[0] == "status rejected step=calls reason=the constructor has no direct call site"
        assert run(tool, work / "found.elf", "binned3", "Ansi") == ["status notfound step=name reason=no allocator name string"]
    print("UE allocator chain tests passed")


if __name__ == "__main__":
    main()
