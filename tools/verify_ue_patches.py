#!/usr/bin/env python3
"""Compare the engine patches the relinker generates for an Unreal Engine executable with a reference table.

usage: verify_ue_patches.py <relinker> <executable.elf> <expected.toml|expected.json> [--reference-slide <address>] [--report <file>]

The relinker converts the executable with --engine-patches-only into a temporary directory, the
entries of the written patch manifest are compared with the reference table entry by entry, and the
patches are applied to a copy of the input in Python to confirm that they change exactly their own
bytes. The exit code is 0 when everything matches and 1 otherwise. The executable must be one the
relinker converts (ET_DYN or an SCE type): an ET_EXEC image, such as the output of an earlier
conversion, is refused before any patch is written.

Every address of a manifest entry lies in the input executable, while a reference table written
against a converted image carries the base the ELF output places the executable at (0x400000 unless
--linux-fixed-base or --lazy-binding was given): --reference-slide subtracts it from each reference address.
"""
import argparse
import json
import pathlib
import struct
import subprocess
import sys
import tempfile
import tomllib


def entries_from_toml(text):
    return [{"va": entry["va"], "expected": entry["expected"], "value": entry["value"], "name": entry.get("name", "")} for entry in tomllib.loads(text)["patch"]]


def load_reference(path, slide):
    if path.suffix == ".json":
        document = json.loads(path.read_text())
        return [{"va": entry["vaddr"] - slide, "expected": entry["old"], "value": entry["new"], "name": entry.get("kind", "")} for entry in document["patches"]]
    return [{"va": entry["va"] - slide, "expected": entry["expected"], "value": entry["value"], "name": entry.get("name", "")} for entry in tomllib.loads(path.read_text())["patch"]]


def load_segments(image):
    header = struct.unpack_from("<Q", image, 0x20)[0]
    size, count = struct.unpack_from("<HH", image, 0x36)
    return [struct.unpack_from("<IIQQQQQQ", image, header + index * size) for index in range(count)]


def offset_of(segments, address):
    for kind, _, offset, mapped, _, file_size, _, _ in segments:
        if kind == 1 and mapped <= address and address < mapped + file_size:
            return offset + address - mapped
    raise SystemExit(f"address {address:#x} is not in a loadable segment")


def apply(image, entries):
    patched = bytearray(image)
    segments = load_segments(image)
    changed = set()
    for entry in entries:
        start = offset_of(segments, entry["va"])
        expected, value = bytes.fromhex(entry["expected"]), bytes.fromhex(entry["value"])
        if image[start:start + len(expected)] != expected:
            raise SystemExit(f"input does not hold the expected bytes at {entry['va']:#x}")
        if len(expected) != len(value):
            raise SystemExit(f"entry at {entry['va']:#x} changes its width")
        patched[start:start + len(value)] = value
        changed.update(range(start, start + len(value)))
    return patched, changed


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("relinker", type=pathlib.Path)
    parser.add_argument("executable", type=pathlib.Path)
    parser.add_argument("reference", type=pathlib.Path)
    parser.add_argument("--reference-slide", type=lambda value: int(value, 0), default=0, help="subtract this amount from every reference address (a table written against the converted image: the base the ELF output places the executable at)")
    parser.add_argument("--report", type=pathlib.Path)
    arguments = parser.parse_args()
    reference = load_reference(arguments.reference, arguments.reference_slide)
    image = arguments.executable.read_bytes()
    with tempfile.TemporaryDirectory(prefix="verify-ue-patches-") as directory:
        work = pathlib.Path(directory)
        result = subprocess.run([str(arguments.relinker), "--engine-patches-only", "--skip-sce-module", str(arguments.executable), str(work / "app.elf")],
                                capture_output=True, text=True, timeout=3600)
        manifest = work / "app.patches.toml"
        if result.returncode != 0 or not manifest.exists():
            print(f"FAIL: the relinker wrote no engine patch manifest (exit {result.returncode})")
            print(result.stdout[-2000:])
            print(result.stderr[-2000:])
            return 1
        generated = entries_from_toml(manifest.read_text())
        verified = subprocess.run([str(arguments.relinker), "--verify-patches", str(manifest), "--verify-output", str(work / "app.elf")],
                                  capture_output=True, text=True, timeout=600)
    findings = {"generated": generated, "reference": reference, "reference_slide": arguments.reference_slide, "verify_output": verified.stdout.strip().splitlines()[-1] if verified.stdout else "", "problems": []}
    problems = findings["problems"]
    by_address = {entry["va"]: entry for entry in generated}
    if len(generated) != len(reference):
        problems.append(f"count: generated {len(generated)}, reference {len(reference)}")
    for entry in reference:
        found = by_address.get(entry["va"])
        if found is None:
            problems.append(f"missing entry at {entry['va']:#x}")
        elif (found["expected"], found["value"]) != (entry["expected"], entry["value"]):
            problems.append(f"entry at {entry['va']:#x}: generated {found['expected']} -> {found['value']}, reference {entry['expected']} -> {entry['value']}")
    for address in by_address:
        if not any(entry["va"] == address for entry in reference):
            problems.append(f"extra entry at {address:#x}")
    if verified.returncode != 0:
        problems.append(f"--verify-output exited {verified.returncode}")
    patched, changed = apply(image, reference)
    covered = set()
    segments = load_segments(image)
    for entry in reference:
        start = offset_of(segments, entry["va"])
        covered.update(range(start, start + len(bytes.fromhex(entry["value"]))))
    if changed != covered or len(changed) != sum(len(bytes.fromhex(entry["value"])) for entry in reference):
        problems.append("the applied patches overlap or change bytes outside their ranges")
    findings["changed_bytes"] = len(changed)
    text = json.dumps(findings, indent=1)
    if arguments.report:
        arguments.report.write_text(text + "\n")
    print(f"generated {len(generated)} engine patches; reference {len(reference)}; changed bytes {len(changed)}; {findings['verify_output']}")
    for problem in problems:
        print("FAIL:", problem)
    if not problems:
        print("OK: every generated entry matches the reference table byte for byte")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
