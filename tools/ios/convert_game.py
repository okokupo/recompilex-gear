#!/usr/bin/env python3
import argparse
import concurrent.futures
import datetime
import hashlib
import json
import os
import pathlib
import re
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time
import zipfile

REPO = pathlib.Path(__file__).resolve().parents[2]
TARGET = "arm64-apple-ios18.0"


def log(message):
    print(f"convert: {message}", flush=True)


def run(command, **options):
    result = subprocess.run([str(part) for part in command], **options)
    if result.returncode != 0:
        sys.exit(f"convert: failed ({result.returncode}): {' '.join(str(part) for part in command)}")
    return result


def tool(*names):
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    sys.exit(f"convert: none of {', '.join(names)} is installed")


def build_tools(build, jobs):
    relinker = build / "relinker" / "core" / "relinker" / "relinker"
    rx = build / "rx" / "rx"
    image = build / "rx" / "rx_image"
    if not relinker.exists():
        log("building the relinker")
        run(["cmake", "-S", REPO, "-B", build / "relinker", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DANYPS5_RELINKER_ONLY=ON"], stdout=subprocess.DEVNULL)
        run(["cmake", "--build", build / "relinker", "--target", "relinker", "-j", jobs], stdout=subprocess.DEVNULL)
    if not rx.exists() or not image.exists():
        if not (REPO / "3rdparty" / "zydis" / "CMakeLists.txt").exists():
            sys.exit("convert: 3rdparty/zydis is empty; run git submodule update --init --recursive 3rdparty/zydis")
        log("building the recompiler")
        run(["cmake", "-S", REPO / "core" / "recompiler", "-B", build / "rx", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF"], stdout=subprocess.DEVNULL)
        run(["cmake", "--build", build / "rx", "--target", "rx", "rx_image", "-j", jobs], stdout=subprocess.DEVNULL)
    return relinker, rx, image


def elf_entry_and_low(path):
    data = path.read_bytes()
    if data[:4] != b"\x7fELF" or data[4] != 2:
        sys.exit(f"convert: {path} is not a 64-bit ELF")
    entry = struct.unpack_from("<Q", data, 24)[0]
    program, size, count = struct.unpack_from("<Q", data, 32)[0], struct.unpack_from("<H", data, 54)[0], struct.unpack_from("<H", data, 56)[0]
    low = None
    for index in range(count):
        kind, _, _, address = struct.unpack_from("<IIQQ", data, program + index * size)
        if kind == 1 and (low is None or address < low):
            low = address
    return entry, low or 0


def find_artifact(libs):
    prx = sorted({path.parent for path in libs.rglob("libkernel.prx")})
    if not prx:
        sys.exit(f"convert: no libkernel.prx under {libs}; unzip the ios-libs artifact there")
    runtime = next(iter(libs.rglob("librx_runtime.dylib")), None)
    if runtime is None:
        sys.exit(f"convert: no librx_runtime.dylib under {libs}")
    player = next(iter(libs.rglob("RxPlayer-unsigned.ipa")), None)
    return prx[0], runtime, player


RX_HEADERS = REPO / "core" / "recompiler" / "include"
LEVELS = {"-O0": "-O0", "-O1": "-O0", "-O2": "-O1", "-O3": "-O2"}
JOURNAL = "compile-journal.jsonl"
SUMMARY = "compile-summary.txt"
DEFAULT_LABELS = 0
OUTCOME = {"ok": "", "cached": " (unchanged)", "failed": " (failed)", "timeout": " (timed out)", "error": " (error)"}
UNKNOWN = object()
FUNCTION = re.compile(rb"^(?:static\s+|inline\s+)*void\s+\w+\(")
CASE = re.compile(rb"^\s*case\b")


def file_digest(digest, path):
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def available_memory():
    try:
        for line in pathlib.Path("/proc/meminfo").read_text().splitlines():
            if line.startswith("MemAvailable:"):
                return int(line.split()[1]) * 1024
    except OSError:
        pass
    try:
        return os.sysconf("SC_AVPHYS_PAGES") * os.sysconf("SC_PAGE_SIZE")
    except (AttributeError, OSError, ValueError):
        return None


def job_limit(jobs, budget, available=UNKNOWN, cpus=None):
    available = available_memory() if available is UNKNOWN else available
    cpus = os.cpu_count() or 2 if cpus is None else cpus
    if budget <= 0 or available is None:
        return max(1, jobs)
    return max(1, min(jobs, cpus, available // budget))


def unit_flags(flags, size, threshold, labels, label_threshold):
    unit = [LEVELS.get(flag, flag) for flag in flags] if threshold and size > threshold else list(flags)
    return ["-O0" if isinstance(flag, str) and flag.startswith("-O") else flag for flag in unit] if label_threshold and labels > label_threshold else unit


def largest_case_count(source):
    largest, current = 0, 0
    with source.open("rb") as stream:
        for line in stream:
            if FUNCTION.match(line):
                largest, current = max(largest, current), 0
            elif CASE.match(line):
                current += 1
    return max(largest, current)


def resident_peak_kb(pid):
    peak, pending = 0, [pid]
    while pending:
        base = pathlib.Path("/proc") / str(pending.pop())
        try:
            for line in (base / "status").read_text().splitlines():
                if line.startswith("VmHWM:"):
                    peak = max(peak, int(line.split()[1]))
            for thread in os.listdir(base / "task"):
                pending += [int(child) for child in (base / "task" / thread / "children").read_text().split()]
        except OSError:
            continue
    return peak


def timestamp():
    return datetime.datetime.now().astimezone().isoformat(timespec="seconds")


def compile_all(clang, flags, sources, objects, jobs, out, threshold=0, timeout=0, label_threshold=0):
    objects.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    headers = "".join(path.read_text() for path in sorted((RX_HEADERS / "rx").glob("*.hpp")))
    journal, summary, lock = out / JOURNAL, out / SUMMARY, threading.Lock()
    journal.write_text("")
    total, tally = len(sources), dict.fromkeys(OUTCOME, 0)

    def one(source):
        size = source.stat().st_size
        labels = largest_case_count(source)
        unit = unit_flags(flags, size, threshold, labels, label_threshold)
        target, stamp, errors = (objects / (source.stem + suffix) for suffix in (".o", ".sha256", ".stderr"))
        digest = file_digest(hashlib.sha256((" ".join(str(flag) for flag in unit) + headers).encode()), source)
        record = {"file": source.name, "bytes": size, "max_labels": labels, "opt": next((flag for flag in unit if flag in LEVELS), None), "start": None, "end": None, "seconds": 0.0,
                  "peak_rss_kb": None, "rc": None, "stderr": None, "status": "ok"}
        if target.exists() and stamp.exists() and stamp.read_text() == digest:
            record["status"] = "cached"
            return record
        errors.unlink(missing_ok=True)
        begin = time.monotonic()
        record["start"] = timestamp()
        with errors.open("w") as stream:
            process = subprocess.Popen([clang, *unit, "-c", source, "-o", target], stdout=subprocess.DEVNULL, stderr=stream, start_new_session=bool(timeout))
            peak, deadline, pause = 0, begin + timeout, 0.05
            while True:
                pid, status, usage = os.wait4(process.pid, os.WNOHANG if timeout else 0)
                if pid:
                    record["rc"] = os.waitstatus_to_exitcode(status)
                    break
                peak = max(peak, resident_peak_kb(process.pid))
                if time.monotonic() >= deadline:
                    try:
                        os.killpg(process.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    _, status, usage = os.wait4(process.pid, 0)
                    record["rc"], record["status"] = os.waitstatus_to_exitcode(status), "timeout"
                    break
                time.sleep(pause)
                pause = min(0.5, pause * 2)
        process.returncode = record["rc"]
        record["peak_rss_kb"] = max(peak, usage.ru_maxrss // 1024 if sys.platform == "darwin" else usage.ru_maxrss) or None
        record["end"], record["seconds"] = timestamp(), round(time.monotonic() - begin, 3)
        if record["status"] == "ok" and record["rc"] != 0:
            record["status"] = "failed"
        if record["status"] == "ok":
            stamp.write_text(digest)
        if errors.stat().st_size:
            record["stderr"] = str(errors)
        else:
            errors.unlink()
        return record

    def tracked(source):
        try:
            record = one(source)
        except Exception as error:
            record = {"file": source.name, "bytes": source.stat().st_size if source.exists() else None, "max_labels": None, "opt": None, "start": None, "end": timestamp(), "seconds": 0.0,
                      "peak_rss_kb": None, "rc": None, "stderr": None, "status": "error", "error": f"{type(error).__name__}: {error}"}
        with lock:
            tally[record["status"]] += 1
            with journal.open("a") as stream:
                stream.write(json.dumps(record) + "\n")
            if record["status"] not in ("ok", "cached"):
                print(f"convert: compiling {record['file']} {record['status']} (rc {record['rc']}); stderr: {record['stderr']}" + (f"; {record['error']}" if "error" in record else ""), file=sys.stderr, flush=True)
            log(f"compiled {sum(tally.values())}/{total} {record['file']}" + OUTCOME[record["status"]])
        return record

    started = time.monotonic()
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        futures = [pool.submit(tracked, source) for source in sorted(sources, key=lambda path: -path.stat().st_size)]
        try:
            records = [future.result() for future in futures]
        except KeyboardInterrupt:
            for future in futures:
                future.cancel()
            raise
    levels = {}
    for record in records:
        if record["status"] == "ok":
            levels[record["opt"]] = levels.get(record["opt"], 0) + 1
    lines = [f"compile summary {timestamp()}",
             f"files {total}  ok {tally['ok']}  cached {tally['cached']}  failed {tally['failed']}  timed out {tally['timeout']}  error {tally['error']}  wall {time.monotonic() - started:.1f} s",
             f"jobs {max(1, jobs)}  size threshold {threshold} B (larger files compile one level lower)  case-label threshold {label_threshold} (a file with a function of more case labels compiles at -O0)  timeout {timeout} s  compiled by level: "
             + (", ".join(f"{level}: {count}" for level, count in sorted(levels.items(), key=lambda item: str(item[0]))) or "nothing"),
             f"journal {journal}"]
    for status in ("failed", "timeout", "error"):
        lines += [f"{status}: {record['file']} (rc {record['rc']}, {record['seconds']} s, {record['opt']}, {record['bytes']} B, {record['peak_rss_kb']} kB) stderr {record['stderr']}"
                  + (f" {record['error']}" if "error" in record else "") for record in records if record["status"] == status]
    lines.append("slowest ok (seconds, level, peak RSS, bytes):")
    lines += [f"  {record['seconds']:>9.1f}  {record['opt']}  {record['peak_rss_kb'] or 0:>9} kB  {record['bytes']:>12} B  {record['file']}"
              for record in sorted((record for record in records if record["status"] == "ok"), key=lambda record: -record["seconds"])[:10]]
    summary.write_text("\n".join(lines) + "\n")
    if len(records) != tally["ok"] + tally["cached"]:
        sys.exit(f"convert: {len(records) - tally['ok'] - tally['cached']} of {total} files did not compile ({tally['failed']} failed, {tally['timeout']} timed out, {tally['error']} errors); see {summary}")


def exports(objdump, library):
    text = subprocess.run([objdump, "--macho", "--exports-trie", library], capture_output=True, text=True, check=True).stdout
    return {match.group(1) for match in re.finditer(r"^\s*(?:0x[0-9A-Fa-f]+|\[re-export\])\s+(\S+)", text, re.M)}


def symbols(nm, objects):
    defined, undefined = set(), set()
    for line in subprocess.run([nm, "-g", "--no-sort", *objects], capture_output=True, text=True, check=True).stdout.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] in ("U", "w"):
            undefined.add(parts[1])
        elif len(parts) == 3 and parts[1] != "U":
            defined.add(parts[2])
    return undefined - defined


def needed_libraries(elf):
    text = subprocess.run([tool("llvm-readelf-18", "llvm-readelf"), "-d", elf], capture_output=True, text=True, check=True).stdout
    return re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", text)


NID = re.compile(r"[0-9A-Za-z+-]{11}")
STOP_HANDLER = "_NotImplemented_nid_no_patch"


def missing_imports(system):
    return [name for name in system if NID.fullmatch(name.removeprefix("_"))]


def missing_imports_source(symbols):
    def quoted(text):
        return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'

    text = ".section __TEXT,__text,regular,pure_instructions\n"
    for index, symbol in enumerate(symbols):
        name, label = quoted(symbol), f"Lrx_missing_{index}"
        text += f".p2align 2\n.globl {name}\n{name}:\n"
        text += f"    adrp x0, {label}@PAGE\n    add x0, x0, {label}@PAGEOFF\n    b {STOP_HANDLER}\n"
    text += ".section __TEXT,__cstring,cstring_literals\n"
    for index, symbol in enumerate(symbols):
        text += f"Lrx_missing_{index}:\n    .asciz {quoted(symbol.removeprefix('_'))}\n"
    return text


def link(work, prx, runtime, app, metadata=None):
    objdump, nm, ld = tool("llvm-objdump-18", "llvm-objdump"), tool("llvm-nm-18", "llvm-nm"), tool("ld64.lld-18", "ld64.lld")
    objects = sorted((work / "objects").glob("*.o"))
    needed = symbols(nm, objects)
    order = [name for name in needed_libraries(app) if (prx / name).exists()]
    order += sorted(path.name for path in prx.glob("*.prx") if path.name not in order)
    chosen, left = [], set(needed) - exports(objdump, runtime)
    for name in order:
        if not left:
            break
        provided = exports(objdump, prx / name) & left
        if provided:
            chosen.append(name)
            left -= provided
    system = sorted(left)
    unexpected = [name for name in system if name.startswith("__ZN2rx") or name.endswith("_nid_no_patch") or name.endswith("_nid_postfix")]
    if unexpected:
        sys.exit("convert: no library exports " + ", ".join(unexpected[:10]))
    stub, stubs = work / "MissingImports.o", []
    stub.unlink(missing_ok=True)
    missing = missing_imports(system)
    if missing:
        if STOP_HANDLER not in exports(objdump, runtime):
            provider = next((name for name in order if STOP_HANDLER in exports(objdump, prx / name)), None)
            if provider is None:
                sys.exit("convert: no library exports " + STOP_HANDLER)
            if provider not in chosen:
                chosen.append(provider)
        source = work / "MissingImports.s"
        source.write_text(missing_imports_source(missing))
        run([tool("clang-18", "clang"), "--target=" + TARGET, "-c", source, "-o", stub])
        stubs = [stub]
        system = [name for name in system if name not in missing]
        log(f"{len(missing)} imports no library provides yet ({', '.join(name.removeprefix('_') for name in missing)}); the game stops with the import's name if it calls one")
    tbd = work / "libSystem.tbd"
    tbd.write_text("--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\ninstall-name: '/usr/lib/libSystem.B.dylib'\ncurrent-version: 0\ncompatibility-version: 0\nexports:\n  - targets: [ arm64-ios ]\n    symbols: [ "
                   + ", ".join(f"'{name}'" for name in ["dyld_stub_binder", *system]) + " ]\n...\n")
    log(f"linking against {len(chosen)} libraries; from the system: {', '.join(system) or 'nothing'}")
    output = work / "Game.dylib"
    meta, section = work / "GameMeta.json", []
    meta.unlink(missing_ok=True)
    if metadata is not None:
        meta.write_text(metadata, encoding="utf-8")
        section = ["-sectcreate", "__TEXT", "__rx_meta", meta]
    run([ld, "-dylib", "-arch", "arm64", "-platform_version", "ios", "18.0", "18.0", "-install_name", "@rpath/Game.dylib", "-rpath", "@loader_path", "-rpath", "@executable_path/Frameworks",
         *section, "-o", output, *objects, *stubs, *[prx / name for name in chosen], runtime, tbd])
    return output


def title_id(game):
    for name in ("param.json",):
        path = game / "sce_sys" / name
        if path.exists():
            try:
                value = json.loads(path.read_text(encoding="utf-8")).get("titleId")
                if value:
                    return value
            except (ValueError, OSError):
                pass
    return game.name


def title_name(game, fallback):
    try:
        data = json.loads((game / "sce_sys" / "param.json").read_text(encoding="utf-8"))
    except (ValueError, OSError):
        return fallback
    localized = data.get("localizedParameters") if isinstance(data, dict) else None
    if isinstance(localized, dict):
        default = localized.get(localized.get("defaultLanguage", ""))
        if isinstance(default, dict) and isinstance(default.get("titleName"), str) and default["titleName"]:
            return default["titleName"]
        for value in localized.values():
            if isinstance(value, dict) and isinstance(value.get("titleName"), str) and value["titleName"]:
                return value["titleName"]
    return fallback


def library_title_id(value):
    return re.fullmatch(r"[A-Z0-9]{1,16}", value) is not None


def metadata_text(name, title, library):
    return json.dumps({"titleId": name, "title": title, "library": library}, ensure_ascii=False, separators=(",", ":")) + "\n"


def package(player, library, out, name, title=None):
    staging = out / "ipa"
    shutil.rmtree(staging, ignore_errors=True)
    with zipfile.ZipFile(player) as archive:
        for member in archive.namelist():
            parts = pathlib.PurePosixPath(member).parts
            if member.startswith("/") or ".." in parts or not parts or parts[0] != "Payload":
                sys.exit(f"convert: {player} has an unsafe or unexpected member: {member}")
        archive.extractall(staging)
    apps = list((staging / "Payload").glob("*.app"))
    if len(apps) != 1:
        sys.exit(f"convert: {player} has no single app in Payload")
    app = apps[0]
    if not (app / "RxPlayer").is_file():
        sys.exit(f"convert: {player} is not a RecompileX player")
    (app / "RxPlayer").chmod(0o755)
    frameworks = app / "Frameworks"
    library_layout = (app / "RecompileXLibrary.json").is_file() and library_title_id(name)
    if library_layout:
        shutil.copy2(library, frameworks / f"Game-{name}.dylib")
        (frameworks / f"Game-{name}.dylib").chmod(0o755)
        (app / f"RxGame-{name}.json").write_text(metadata_text(name, title or name, f"Game-{name}.dylib"), encoding="utf-8")
        games = sorted(path.name[len("Game-"):-len(".dylib")] for path in frameworks.glob("Game-*.dylib"))
        log(f"player library: {', '.join(games)}")
    else:
        shutil.copy2(library, frameworks / "Game.dylib")
        log("this player holds one game, in Game.dylib")
    target = out / ("RecompileX-Player.ipa" if library_layout else f"{name}.ipa")
    target.unlink(missing_ok=True)
    run(["zip", "-qry", target, "Payload"], cwd=staging)
    shutil.rmtree(staging, ignore_errors=True)
    return target


def seed_options(args):
    options = []
    if args.seed_pointers:
        options.append("--seed-pointers")
    if args.seed_prologues:
        options.append("--seed-prologues")
    if args.seed_entries:
        options.append("--seed-entries")
    return options


def build_parser():
    parser = argparse.ArgumentParser(description="Convert a decrypted PS5 game into a library for the RecompileX iOS player, and package it with the player.")
    parser.add_argument("--game", required=True, type=pathlib.Path, help="the game's folder, holding eboot.bin (and sce_sys/param.json for its title ID)")
    parser.add_argument("--libs", required=True, type=pathlib.Path, help="the unzipped ios-libs artifact")
    parser.add_argument("--out", required=True, type=pathlib.Path, help="where the work and the IPA go")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    parser.add_argument("--parts", type=int, default=0, help="translation parts (default: four per job, at least 32)")
    parser.add_argument("--seed-pointers", action="store_true", help="also translate the functions that only relocation entries and data pointers (callback and virtual tables) refer to; the translation takes longer and the library grows (default: off)")
    parser.add_argument("--seed-prologues", action="store_true", help="also translate the functions that only a function prologue after padding or at a 16-byte boundary reveals (default: off)")
    parser.add_argument("--seed-entries", action="store_true", help="also translate the entries that a call target's range swallowed (initializer arrays, callback slots, addresses taken in code); call targets are bounded like the other seeds and relocated trap stubs and tail-merged entries pass validation (default: off)")
    parser.add_argument("--player", type=pathlib.Path, help="a RecompileX player IPA you made before, to add this game to its library (default: the artifact's RxPlayer-unsigned.ipa)")
    parser.add_argument("--compile-o0-above", type=int, default=0, metavar="BYTES", help="compile translation units larger than BYTES one optimization level lower (-O1 becomes -O0) (default: 0, every file keeps its level)")
    parser.add_argument("--compile-o0-labels-above", type=int, default=DEFAULT_LABELS, metavar="CASES", help=f"compile translation units holding a function with more than CASES case labels at -O0 (default: {DEFAULT_LABELS}, off; pass a threshold such as 1679 for a game whose largest functions do not finish at their level)")
    parser.add_argument("--compile-budget-mb", type=int, default=512, metavar="MiB", help="memory one compile job may take; jobs = min(--jobs, cpus, available memory / budget) (default: 512; 0 applies no memory limit)")
    parser.add_argument("--compile-timeout", type=float, default=0, metavar="SECONDS", help="kill a compile job that runs longer than SECONDS and count it as a failure (default: 0, no limit)")
    parser.add_argument("--no-engine-patches", action="store_true", help="leave an Unreal Engine allocator and its virtual reservation as the title ships them, instead of the relinker replacing the allocator (the default, which passes --engine-patches to the relinker)")
    parser.add_argument("--ue-reserve-cap-gib", type=int, default=8, metavar="GIB", help="virtual reservation an Unreal Engine allocator may keep, in GiB, passed to the relinker (default: 8)")
    return parser


def main():
    args = build_parser().parse_args()
    game, out = args.game.resolve(), args.out.resolve()
    work = out / "work"
    eboot = game / "eboot.bin"
    if not eboot.exists():
        sys.exit(f"convert: no eboot.bin in {game}")
    prx, runtime, player = find_artifact(args.libs.resolve())
    if args.player is not None:
        player = args.player.resolve()
        if not player.is_file():
            sys.exit(f"convert: no player IPA at {player}")
    relinker, rx, image_tool = build_tools(out / "tools", str(args.jobs))
    clang = tool("clang++-18", "clang++")

    source = work / "source"
    source.mkdir(parents=True, exist_ok=True)
    log("unwrapping eboot.bin")
    run([sys.executable, "-I", REPO / "tools" / "unwrap_self.py", eboot, source / "eboot.elf"])
    modules = source / "sce_module"
    shutil.rmtree(modules, ignore_errors=True)
    modules.mkdir()
    log("relinking")
    app = work / "app.elf"
    shutil.rmtree(work / "app0", ignore_errors=True)
    run([relinker, "--no-engine-patches" if args.no_engine_patches else "--engine-patches",
         *(["--ue-reserve-cap-gib", str(args.ue_reserve_cap_gib)] if args.ue_reserve_cap_gib != 8 else []),
         source / "eboot.elf", app])

    log("recompiling x86-64 to C++")
    parts = args.parts or max(32, args.jobs * 4)
    translated = work / "translated"
    translated.mkdir(exist_ok=True)
    for stale in [*translated.glob("Part*.cpp"), *translated.glob("Entries*.cpp")]:
        stale.unlink()
    plan = REPO / "tools" / "ios" / "convert" / "memory-plans" / f"{title_id(game)}.txt"
    run([rx, app, "--output-dir", translated, "--parts", parts, "--application-area-end", "0x8400000000", "--report",
         *seed_options(args), *(["--memory-plan", plan] if plan.is_file() else [])])
    entry, _ = elf_entry_and_low(source / "eboot.elf")
    _, low = elf_entry_and_low(app)
    image = work / "image"
    run([image_tool, app, "-o", image, "--macho", "--entry", hex(low + entry)])

    flags = ["--target=" + TARGET, "-std=c++20", "-w", "-O1", "-ffp-contract=off", "-fPIC", "-mcpu=apple-a12",
             "-nostdinc", "-nostdinc++", "-DRX_FREESTANDING", "-I", RX_HEADERS]
    sources = [*translated.glob("*.cpp"), image / "Image.cpp"]
    objects = work / "objects"
    for stale in [*objects.glob("Part*.o"), *objects.glob("Entries*.o")] if objects.exists() else []:
        if not (translated / (stale.stem + ".cpp")).exists():
            stale.unlink()
    budget, available = args.compile_budget_mb << 20, available_memory()
    jobs = job_limit(args.jobs, budget, available)
    log(f"compiling {len(sources)} files for iOS with {jobs} jobs; the largest can take a long time"
        + ("" if jobs == args.jobs else f" ({args.jobs} requested, {os.cpu_count() or 2} cpus, {available / 2**30:.1f} GiB available, {args.compile_budget_mb} MiB per job)")
        + f"; files over {args.compile_o0_above} B compile one level lower and files with a function of more than {args.compile_o0_labels_above} case labels compile at -O0; every file lands in {out / JOURNAL}")
    compile_all(clang, [*flags, "-I", translated], sources, objects, jobs, out, args.compile_o0_above, args.compile_timeout, args.compile_o0_labels_above)
    run([tool("clang-18", "clang"), "--target=" + TARGET, "-c", "-I", image, image / "Image.s", "-o", objects / "Image_s.o"])

    name = title_id(game)
    title = title_name(game, game.name)
    library = link(work, prx, runtime, app, metadata_text(name, title or name, f"Game-{name}.dylib"))
    log(f"title {name} ({title})")
    shutil.copy2(library, out / f"{name}.dylib")
    log(f"game library: {out / (name + '.dylib')}")
    if player is None:
        log("the artifact has no RxPlayer-unsigned.ipa; add the library to the player's Frameworks folder as Game.dylib yourself")
        return
    log(f"ready to install: {package(player, library, out, name, title)}")


if __name__ == "__main__":
    main()
