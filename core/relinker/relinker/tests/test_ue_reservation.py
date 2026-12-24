from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ue_fixture as fixture

GIB = 1 << 30


def run(tool, path, *arguments):
    result = subprocess.run([str(tool), str(path), *map(str, arguments)], capture_output=True, text=True, timeout=60)
    assert result.returncode == 0, (arguments, result.stdout, result.stderr)
    return result.stdout.splitlines()


def scan(tool, work, name, image, cap=None):
    path = work / (name + ".elf")
    path.write_bytes(image)
    return run(tool, path, "reservation", "Binned3", *([cap] if cap is not None else []))


def accepted(lines):
    return sorted(int(line.split()[1], 16) for line in lines if line.startswith("window ") and " accepted=1 " in line)


def rejected(lines):
    return sorted(int(line.split()[1], 16) for line in lines if line.startswith("window ") and " accepted=0 " in line)


def main():
    tool = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-ue-reservation-") as directory:
        work = Path(directory)
        image = fixture.build()
        found = scan(tool, work, "found", image)
        assert found[0] == "status found step= reason=", found
        assert found[1] == "reservation length=0x%x operand=0x%x window=0x%x base=0x%x end=0x%x site=0x%x import=sceKernelReserveVirtualRange function=0x%x" % (
            fixture.RESERVATION, fixture.CALLER + 12, fixture.WINDOW, fixture.BASE_GLOBAL, fixture.END_GLOBAL, fixture.CALLER + 23, fixture.CALLER), found[1]
        assert accepted(found) == sorted([fixture.CALLER + 34, fixture.CONSTANT_USER + 9, fixture.CONSTANTS]), found
        assert rejected(found) == sorted([fixture.UNRELATED_USER + 2, fixture.UNRELATED_CONSTANT]), found
        assert found[-1].endswith("not referenced by the platform memory functions"), found[-1]
        assert scan(tool, work, "zero-page", fixture.build(zero_page=True)) == found
        assert scan(tool, work, "versioned-imports", fixture.build(versioned_imports=True)) == found
        assert scan(tool, work, "title-executable", fixture.build(zero_page=True, versioned_imports=True)) == found

        for cap, length, window in ((8 * GIB, 8 * GIB, 7 * GIB), (4 * GIB, 4 * GIB, 3 * GIB), (512 * GIB, fixture.RESERVATION, fixture.WINDOW), (1024 * GIB, fixture.RESERVATION, fixture.WINDOW)):
            plan = run(tool, work / "found.elf", "reservation", "Binned3", hex(cap))
            assert plan[1] == "plan length=0x%x window=0x%x" % (length, window), (cap, plan)
        for cap in (1 * GIB, 0):
            assert run(tool, work / "found.elf", "reservation", "Binned3", hex(cap))[1] == "plan none", cap

        assert scan(tool, work, "no-reserve", fixture.build(reserve_call=False))[0] == "status notfound step=reservation reason=no reservation call before the constructor call"
        assert scan(tool, work, "loaded-length", fixture.build(register_length=True))[0] == "status rejected step=reservation reason=the reservation length at 0x%x is not an immediate" % (fixture.CALLER + 20)
        large = scan(tool, work, "window-above-reservation", fixture.build(window=1 << 40))
        assert large[0] == "status rejected step=reservation reason=the window 0x10000000000 does not fit the reservation 0x%x" % fixture.RESERVATION, large
        small = scan(tool, work, "small-window", fixture.build(window=100 * GIB))
        assert small[0] == "status rejected step=reservation reason=the window 0x%x does not fit the reservation 0x%x" % (100 * GIB, fixture.RESERVATION), small
        assert scan(tool, work, "tail-call", fixture.build(tail_call=True))[0] == "status nochain step=calls reason=the constructor is tail-called"
    print("UE reservation tests passed")


if __name__ == "__main__":
    main()
