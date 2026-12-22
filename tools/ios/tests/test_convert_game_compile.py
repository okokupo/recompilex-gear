import hashlib
import json
import os
import pathlib
import resource
import subprocess
import sys
import tempfile
import time

root = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root / "tools/ios"))
import convert_game

FAKE = """#!/usr/bin/env python3
import json, os, sys, time
argv = sys.argv[1:]
name = os.path.basename(argv[argv.index("-c") + 1])
watch = os.environ.get("FAKE_WATCH")
record = {"name": name, "argv": argv, "pid": os.getpid(), "t": time.time_ns(), "watch": open(watch).read() if watch else ""}
os.write(os.open(os.environ["FAKE_LOG"], os.O_WRONLY | os.O_APPEND | os.O_CREAT, 0o644), (json.dumps(record) + "\\n").encode())
if name in os.environ.get("FAKE_FAIL", "").split(","):
    sys.stderr.write("boom " + name + "\\n")
    sys.exit(3)
if name in os.environ.get("FAKE_SLOW", "").split(","):
    time.sleep(float(os.environ["FAKE_SLEEP"]))
with open(argv[argv.index("-o") + 1], "w") as output:
    output.write("object " + name)
"""

FIELDS = {"file", "bytes", "max_labels", "opt", "start", "end", "seconds", "peak_rss_kb", "rc", "stderr", "status"}
convert_game.log = lambda message: None


def cases(*counts):
    text = '#include "Module.hpp"\n\nnamespace rx_guest {\n\n'
    for index, count in enumerate(counts):
        text += f"void F_{index:x}(rx::GuestContext* ctx) {{\n    std::uint64_t r0 = ctx->gpr[0];\nL_1:;\n    r0 = r0 + 1;\nrx_indirect:;\n    switch (rx_jump_target - rx_module_base) {{\n"
        text += "".join(f"    case 0x{value:x}ull: goto L_1;\n" for value in range(count))
        text += "    }\n}\n\n"
    return text + "}\n"


def reads(path):
    return [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []


def setup(work, sizes, **environment):
    (work / "translated").mkdir(parents=True, exist_ok=True)
    clang = work / "clang++"
    clang.write_text(FAKE)
    clang.chmod(0o755)
    translated = work / "translated"
    paths = []
    for name, size in sizes.items():
        path = translated / f"{name}.cpp"
        with path.open("wb") as output:
            for _ in range(size // (8 << 20) + 1):
                output.write(b"x" * min(size, 8 << 20))
                size -= min(size, 8 << 20)
        paths.append(path)
    out = work / "out"
    out.mkdir(exist_ok=True)
    for key, value in {"FAKE_LOG": str(out / "records.jsonl"), "FAKE_FAIL": "", "FAKE_SLOW": "", "FAKE_SLEEP": "", "FAKE_WATCH": "", **environment}.items():
        if value:
            os.environ[key] = str(value)
        else:
            os.environ.pop(key, None)
    return clang, paths, out


def call(clang, paths, out, jobs, flags=("-w", "-O1"), **policy):
    started = time.monotonic()
    (out / "records.jsonl").unlink(missing_ok=True)
    try:
        convert_game.compile_all(clang, list(flags), paths, out / "work" / "objects", jobs, out, **policy)
    except SystemExit as error:
        assert error.code, "compile_all exited without a message"
        return reads(out / "records.jsonl"), reads(out / "compile-journal.jsonl"), (out / "compile-summary.txt").read_text(), 1, time.monotonic() - started
    return reads(out / "records.jsonl"), reads(out / "compile-journal.jsonl"), (out / "compile-summary.txt").read_text(), 0, time.monotonic() - started


def status(journal, name):
    return next(record for record in journal if record["file"] == name)["status"]


def levels(records):
    return {record["name"]: next(flag for flag in record["argv"] if flag.startswith("-O") and len(flag) == 3) for record in records}


def labeled(work, contents, padding=()):
    clang, _, out = setup(work, {})
    paths = []
    for name, text in contents.items():
        path = work / "translated" / f"{name}.cpp"
        path.write_text(text + ("//" + "x" * 5000 + "\n" if name in padding else ""))
        paths.append(path)
    return clang, paths, out


with tempfile.TemporaryDirectory(prefix="recompilex-convert-compile-test-") as temporary:
    base = pathlib.Path(temporary)
    sizes = {"Big": 5000, "Mid": 3000, "Small": 1000, "Tiny": 10, "Late": 20, "Last": 30}

    clang, paths, out = setup(base / "failure", sizes, FAKE_FAIL="Big.cpp")
    records, journal, summary, code, _ = call(clang, paths, out, 2)
    assert sorted(record["name"] for record in records) == sorted(f"{name}.cpp" for name in sizes), "a failure kept other files from compiling"
    assert len(journal) == len(sizes) and all(set(record) == FIELDS for record in journal), journal
    assert {status(journal, f"{name}.cpp") for name in sizes if name != "Big"} == {"ok"} and status(journal, "Big.cpp") == "failed"
    failed = next(record for record in journal if record["file"] == "Big.cpp")
    assert failed["rc"] == 3 and failed["stderr"] and pathlib.Path(failed["stderr"]).is_file() and "boom Big.cpp" in pathlib.Path(failed["stderr"]).read_text()
    assert all(record["rc"] == 0 and record["stderr"] is None for record in journal if record["status"] == "ok")
    assert code != 0 and "Big.cpp" in summary and "failed 1" in summary and "ok 5" in summary, summary
    assert all((out / "work" / "objects" / f"{name}.o").is_file() for name in sizes if name != "Big") and not (out / "work" / "objects" / "Big.sha256").exists()
    assert all((out / "work" / "objects" / f"{name}.sha256").exists() for name in sizes if name != "Big")

    clang, paths, out = setup(base / "levels", {"Edge": 1000, "Over": 1001, "Big": 5000, "Tiny": 10})
    records, journal, _, code, _ = call(clang, paths, out, 2, threshold=1000)
    level = {record["name"]: record["argv"][record["argv"].index("-O1") if "-O1" in record["argv"] else record["argv"].index("-O0")] for record in records}
    assert level == {"Edge.cpp": "-O1", "Over.cpp": "-O0", "Big.cpp": "-O0", "Tiny.cpp": "-O1"} and code == 0, level
    assert {record["file"]: record["opt"] for record in journal} == level
    clang, paths, out = setup(base / "levels-off", {"Over": 1001, "Big": 5000})
    records, journal, _, code, _ = call(clang, paths, out, 2, threshold=0)
    assert all("-O1" in record["argv"] and "-O0" not in record["argv"] for record in records) and code == 0

    clang, paths, out = labeled(base / "labels", {"Two": cases(60, 5), "Edge": cases(50), "Over": cases(51), "None": cases(0), "Split": cases(30, 31)})
    assert [convert_game.largest_case_count(path) for path in paths] == [60, 50, 51, 0, 31], "the case labels of one function were not counted on their own"
    policy = {"flags": ("-w", "-O1", "-I", convert_game.RX_HEADERS, "-DRX_FREESTANDING")}
    records, journal, summary, code, _ = call(clang, paths, out, 2, label_threshold=50, **policy)
    assert levels(records) == {"Two.cpp": "-O0", "Edge.cpp": "-O1", "Over.cpp": "-O0", "None.cpp": "-O1", "Split.cpp": "-O1"} and code == 0, levels(records)
    assert {record["file"]: (record["opt"], record["max_labels"]) for record in journal} == {"Two.cpp": ("-O0", 60), "Edge.cpp": ("-O1", 50), "Over.cpp": ("-O0", 51), "None.cpp": ("-O1", 0), "Split.cpp": ("-O1", 31)}, journal
    assert "case-label threshold 50" in summary and "-O0: 2" in summary and "-O1: 3" in summary, summary
    records, journal, _, code, _ = call(clang, paths, out, 2, label_threshold=0, **policy)
    assert levels(records) == {"Two.cpp": "-O1", "Over.cpp": "-O1"} and {record["file"]: record["status"] for record in journal} == {"Two.cpp": "ok", "Over.cpp": "ok", "Edge.cpp": "cached", "None.cpp": "cached", "Split.cpp": "cached"} and code == 0, journal
    records, journal, summary, code, _ = call(clang, paths, out, 2, label_threshold=0, **policy)
    assert records == [] and {record["status"] for record in journal} == {"cached"} and code == 0 and {record["file"]: record["max_labels"] for record in journal} == {"Two.cpp": 60, "Edge.cpp": 50, "Over.cpp": 51, "None.cpp": 0, "Split.cpp": 31}, journal

    clang, paths, out = labeled(base / "both", {"Big": cases(60), "Small": cases(60), "BigPlain": cases(0), "SmallPlain": cases(0)}, padding=("Big", "BigPlain"))
    edge = (base / "both" / "translated" / "Small.cpp").stat().st_size
    assert (base / "both" / "translated" / "Big.cpp").stat().st_size > edge >= (base / "both" / "translated" / "SmallPlain.cpp").stat().st_size
    records, journal, summary, code, _ = call(clang, paths, out, 2, flags=("-w", "-O2"), threshold=edge, label_threshold=50)
    assert levels(records) == {"Big.cpp": "-O0", "Small.cpp": "-O0", "BigPlain.cpp": "-O1", "SmallPlain.cpp": "-O2"} and code == 0, levels(records)
    assert {record["file"]: record["opt"] for record in journal} == levels(records) and "size threshold " + str(edge) in summary and "case-label threshold 50" in summary, summary

    convert_game.available_memory = lambda: 600 << 20
    assert convert_game.job_limit(8, 512 << 20, cpus=8) == 1, "a small available memory did not squeeze the jobs"
    convert_game.available_memory = lambda: 64 << 30
    assert convert_game.job_limit(8, 512 << 20, cpus=8) == 8 and convert_game.job_limit(16, 512 << 20, cpus=8) == 8
    assert convert_game.job_limit(16, 0, cpus=8) == 16 and convert_game.job_limit(16, 512 << 20, cpus=8, available=None) == 16
    assert convert_game.job_limit(4, 512 << 20, cpus=8, available=3 << 30) == 4 and convert_game.job_limit(0, 512 << 20, cpus=8, available=1 << 30) == 1

    clang, paths, out = setup(base / "order", {"Small": 100, "Large": 900, "Mid": 500})
    records, journal, _, code, _ = call(clang, paths, out, 1)
    assert [record["name"] for record in records] == ["Large.cpp", "Mid.cpp", "Small.cpp"] and code == 0
    clang, paths, out = setup(base / "order2", {"Small": 100, "Large": 900, "Mid": 500})
    records, journal, _, code, _ = call(clang, paths, out, 2)
    assert {record["name"] for record in records[:2]} == {"Large.cpp", "Mid.cpp"} and code == 0

    clang, paths, out = setup(base / "timeout", {"Slow": 300, "Late": 200, "Last": 100}, FAKE_SLOW="Slow.cpp", FAKE_SLEEP=5)
    records, journal, summary, code, seconds = call(clang, paths, out, 1, timeout=1)
    assert status(journal, "Slow.cpp") == "timeout" and status(journal, "Late.cpp") == "ok" and status(journal, "Last.cpp") == "ok", journal
    assert code != 0 and seconds < 4.5 and "timed out 1" in summary and "Slow.cpp" in summary, (summary, seconds)
    slow = next(record for record in journal if record["file"] == "Slow.cpp")
    assert slow["rc"] < 0 and 1 <= slow["seconds"] < 4.5, slow
    try:
        os.kill(next(record for record in records if record["name"] == "Slow.cpp")["pid"], 0)
    except ProcessLookupError:
        pass
    else:
        raise AssertionError("the timed-out compiler is still alive")

    assert convert_game.resident_peak_kb(os.getpid()) > 0 and convert_game.job_limit(2, 512 << 20, cpus=2, available=3 << 30) == 2

    digest, expected = hashlib.sha256(), hashlib.sha256()
    before = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    huge = base / "huge.cpp"
    with huge.open("wb") as output:
        for _ in range(256):
            block = os.urandom(1 << 20)
            output.write(block)
            expected.update(block)
    convert_game.file_digest(digest, huge)
    growth = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss - before
    assert growth // (1024 if sys.platform == "darwin" else 1) < 64 * 1024, f"hashing a 256 MiB file grew the resident set by {growth} kB"
    assert digest.hexdigest() == expected.hexdigest()

    small = base / "small.cpp"
    small.write_bytes(os.urandom(4096))
    headers = "".join(path.read_text() for path in sorted((convert_game.RX_HEADERS / "rx").glob("*.hpp")))
    signature = "-w -O1" + headers
    assert convert_game.file_digest(hashlib.sha256(signature.encode()), small) == hashlib.sha256(signature.encode() + small.read_bytes()).hexdigest()

    clang, paths, out = setup(base / "cache", {"Edge": 1000, "Over": 1001, "Big": 5000})
    records, journal, _, code, _ = call(clang, paths, out, 2, threshold=1000)
    assert code == 0 and all(record["status"] == "ok" for record in journal)
    stamps = {name: (out / "work" / "objects" / f"{name}.sha256").read_text() for name in ("Edge", "Over")}
    assert stamps["Edge"] == hashlib.sha256(signature.encode() + (base / "cache" / "translated" / "Edge.cpp").read_bytes()).hexdigest(), "the stamp of a file kept at -O1 no longer matches the old formula"
    assert stamps["Over"] == hashlib.sha256(("-w -O0" + headers).encode() + (base / "cache" / "translated" / "Over.cpp").read_bytes()).hexdigest()
    records, journal, summary, code, _ = call(clang, paths, out, 2, threshold=1000)
    assert records == [] and {record["status"] for record in journal} == {"cached"} and code == 0 and "cached 3" in summary, journal

    clang, paths, out = setup(base / "immediate", {"Bad": 900, "Slow": 500, "Good": 100}, FAKE_FAIL="Bad.cpp", FAKE_SLOW="Slow.cpp", FAKE_SLEEP=1.5)
    capture = base / "immediate" / "stderr.txt"
    saved = os.dup(2)
    with capture.open("w") as stream:
        os.environ["FAKE_WATCH"] = str(capture)
        os.dup2(stream.fileno(), 2)
        try:
            records, journal, summary, code, _ = call(clang, paths, out, 1)
        finally:
            os.dup2(saved, 2)
            os.close(saved)
    line = "compiling Bad.cpp failed"
    bad = next(record for record in journal if record["file"] == "Bad.cpp")
    assert line in capture.read_text() and bad["stderr"] in capture.read_text(), capture.read_text()
    assert line in next(record for record in records if record["name"] == "Slow.cpp")["watch"], "the failure line reached stderr only after the other files finished"
    assert code != 0 and status(journal, "Good.cpp") == "ok" and status(journal, "Slow.cpp") == "ok"

    help_text = subprocess.run([sys.executable, root / "tools/ios/convert_game.py", "--help"], capture_output=True, text=True)
    assert help_text.returncode == 0 and all(option in help_text.stdout for option in ("--jobs", "--parts", "--player", "--compile-o0-above", "--compile-o0-labels-above", "--compile-budget-mb", "--compile-timeout", "--seed-pointers", "--seed-prologues", "--seed-entries"))
    flat = " ".join(help_text.stdout.split())
    assert "--compile-o0-above BYTES" in flat and "(default: 0, every file keeps its level)" in flat and f"(default: {convert_game.DEFAULT_LABELS}, off;" in flat, flat
    assert convert_game.DEFAULT_LABELS == 0 and convert_game.compile_all.__defaults__[-1] == 0, "the case-label rule must stay off by default: a game converted before it existed keeps every optimization level"
    parser_defaults = convert_game.build_parser().parse_args(["--game", "game", "--libs", "libs", "--out", "out"])
    assert parser_defaults.compile_o0_labels_above == 0 and parser_defaults.compile_o0_above == 0, (parser_defaults.compile_o0_labels_above, parser_defaults.compile_o0_above)
    assert parser_defaults.seed_pointers is False and parser_defaults.seed_prologues is False and parser_defaults.seed_entries is False and convert_game.seed_options(parser_defaults) == [], "the seed switches must stay off by default: a game converted before they existed keeps its output byte for byte"
    seeded = convert_game.build_parser().parse_args(["--game", "game", "--libs", "libs", "--out", "out", "--seed-pointers", "--seed-prologues"])
    assert convert_game.seed_options(seeded) == ["--seed-pointers", "--seed-prologues"] and convert_game.seed_options(convert_game.build_parser().parse_args(["--game", "game", "--libs", "libs", "--out", "out", "--seed-prologues"])) == ["--seed-prologues"] and convert_game.seed_options(convert_game.build_parser().parse_args(["--game", "game", "--libs", "libs", "--out", "out", "--seed-entries"])) == ["--seed-entries"], "a seed switch did not reach the recompiler's command line"

print("convert_game compile: a failure keeps the other files compiling, every file lands in the journal with its level and case labels, jobs follow the memory, large files start first, timeouts are killed, hashing streams, errors reach stderr at once, old stamps still match; the size rule and the case-label rule are off by default and the case-label rule picks the lower level when a threshold is passed")
