import pathlib
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root / "tools/ios"))
import convert_game

NIDS = ["_2VF3mEweOpI", "_h9cGGfHyMHU", "_w6dfLpf9Os4"]
SYSTEM = ["___divti3", "___modti3", "___stack_chk_fail", "___stack_chk_guard", "_memset_pattern16"]
MARKED = ["_io-+Ahbd3dA", "_b+v7BB12y5I", "_prJ++4gQB9U"]

assert convert_game.missing_imports([*NIDS, *SYSTEM]) == NIDS
assert convert_game.missing_imports(SYSTEM) == []
assert convert_game.missing_imports(MARKED) == MARKED
assert convert_game.missing_imports(["_AAAAAAAAAAAA", "_AAAAAAAAA", "_a-b_cdefghi", "sceNpTitleId", "__ZN2rx7MissingEv", *SYSTEM]) == []

assert convert_game.missing_imports_source(["_a+b-c", "_otIKRcJlh1A"]) == """.section __TEXT,__text,regular,pure_instructions
.p2align 2
.globl "_a+b-c"
"_a+b-c":
    adrp x0, Lrx_missing_0@PAGE
    add x0, x0, Lrx_missing_0@PAGEOFF
    b _NotImplemented_nid_no_patch
.p2align 2
.globl "_otIKRcJlh1A"
"_otIKRcJlh1A":
    adrp x0, Lrx_missing_1@PAGE
    add x0, x0, Lrx_missing_1@PAGEOFF
    b _NotImplemented_nid_no_patch
.section __TEXT,__cstring,cstring_literals
Lrx_missing_0:
    .asciz "a+b-c"
Lrx_missing_1:
    .asciz "otIKRcJlh1A"
"""


def link(work, libraries, needed, runtime_exports=(), metadata=None):
    prx = work / "libs"
    (prx / "sub").mkdir(parents=True, exist_ok=True)
    runtime = prx / "sub" / "librx_runtime.dylib"
    runtime.write_bytes(b"")
    for name in libraries:
        (prx / name).write_bytes(b"")
    (work / "objects").mkdir(exist_ok=True)
    (work / "objects" / "Part0.o").write_bytes(b"")
    (work / "app.elf").write_bytes(b"")
    by_file = {name: set(names) for name, names in libraries.items()}
    by_file[runtime.name] = set(runtime_exports)
    commands, logs = [], []

    def run(command, **options):
        commands.append([pathlib.Path(part) if "/" in str(part) else part for part in command])
        pathlib.Path(command[command.index("-o") + 1]).write_bytes(b"")
        return None

    convert_game.tool = lambda *names: names[0]
    convert_game.symbols = lambda nm, objects: set(needed)
    convert_game.needed_libraries = lambda elf: sorted(libraries)
    convert_game.exports = lambda objdump, library: by_file[pathlib.Path(library).name]
    convert_game.run = run
    convert_game.log = logs.append
    convert_game.link(work, prx, runtime, work / "app.elf", metadata)
    return commands, logs


with tempfile.TemporaryDirectory(prefix="recompilex-convert-link-test-") as temporary:
    base = pathlib.Path(temporary)
    libc = {"libc.prx": ["_NotImplemented_nid_no_patch", "_malloc_guest"]}

    commands, logs = link(base / "known", libc, [*NIDS, *SYSTEM])
    work = base / "known"
    assert logs == ["3 imports no library provides yet (2VF3mEweOpI, h9cGGfHyMHU, w6dfLpf9Os4); the game stops with the import's name if it calls one",
                    "linking against 1 libraries; from the system: ___divti3, ___modti3, ___stack_chk_fail, ___stack_chk_guard, _memset_pattern16"]
    assert commands[0] == ["clang-18", "--target=arm64-apple-ios18.0", "-c", work / "MissingImports.s", "-o", work / "MissingImports.o"]
    assert commands[1][-6:] == [work / "Game.dylib", work / "objects" / "Part0.o", work / "MissingImports.o", work / "libs" / "libc.prx",
                                work / "libs" / "sub" / "librx_runtime.dylib", work / "libSystem.tbd"]
    assert commands[1][commands[1].index("-o") + 1] == work / "Game.dylib"
    source = (work / "MissingImports.s").read_text()
    assert [line for line in source.splitlines() if line.startswith(".globl")] == ['.globl "_2VF3mEweOpI"', '.globl "_h9cGGfHyMHU"', '.globl "_w6dfLpf9Os4"']
    assert source.count('_w6dfLpf9Os4":\n    adrp x0, Lrx_missing_2@PAGE\n    add x0, x0, Lrx_missing_2@PAGEOFF\n') == 1
    assert source.count("    b _NotImplemented_nid_no_patch\n") == 3
    assert [line for line in source.splitlines() if ".asciz" in line] == ['    .asciz "2VF3mEweOpI"', '    .asciz "h9cGGfHyMHU"', '    .asciz "w6dfLpf9Os4"']
    tbd = (work / "libSystem.tbd").read_text()
    assert all(f"'{name}'" in tbd for name in SYSTEM) and "'dyld_stub_binder'" in tbd
    assert not any(name[1:] in tbd for name in NIDS)

    commands, logs = link(base / "chosen", {"libc.prx": ["_NotImplemented_nid_no_patch", "_memset_pattern16"]}, [*NIDS, *SYSTEM])
    assert logs[1] == "linking against 1 libraries; from the system: ___divti3, ___modti3, ___stack_chk_fail, ___stack_chk_guard"
    assert commands[1][-4:] == [base / "chosen" / "MissingImports.o", base / "chosen" / "libs" / "libc.prx",
                                base / "chosen" / "libs" / "sub" / "librx_runtime.dylib", base / "chosen" / "libSystem.tbd"]
    assert (base / "chosen" / "libSystem.tbd").read_text().count("_memset_pattern16") == 0

    commands, logs = link(base / "runtime", {"libc.prx": ["_malloc_guest"]}, [*NIDS, *SYSTEM], ["_NotImplemented_nid_no_patch"])
    assert logs[1].startswith("linking against 0 libraries; from the system: ___divti3")
    assert commands[1][-3:] == [base / "runtime" / "MissingImports.o", base / "runtime" / "libs" / "sub" / "librx_runtime.dylib",
                                base / "runtime" / "libSystem.tbd"]

    commands, logs = link(base / "marked", libc, MARKED)
    source = (base / "marked" / "MissingImports.s").read_text()
    assert '.globl "_io-+Ahbd3dA"' in source and '.globl "_b+v7BB12y5I"' in source and '.globl "_prJ++4gQB9U"' in source
    assert '.asciz "io-+Ahbd3dA"' in source and '.asciz "prJ++4gQB9U"' in source
    assert logs == ["3 imports no library provides yet (b+v7BB12y5I, io-+Ahbd3dA, prJ++4gQB9U); the game stops with the import's name if it calls one",
                    "linking against 1 libraries; from the system: nothing"]
    assert (base / "marked" / "libSystem.tbd").read_text().split("symbols: [ ")[1] == "'dyld_stub_binder' ]\n...\n"
    assert [line for line in source.splitlines() if ".asciz" in line] == ['    .asciz "b+v7BB12y5I"', '    .asciz "io-+Ahbd3dA"', '    .asciz "prJ++4gQB9U"']

    commands, logs = link(base / "system-only", libc, SYSTEM)
    work = base / "system-only"
    assert [command[0] for command in commands] == ["ld64.lld-18"]
    assert not (work / "MissingImports.s").exists() and not (work / "MissingImports.o").exists()
    assert work / "MissingImports.o" not in commands[0]
    assert logs == ["linking against 0 libraries; from the system: ___divti3, ___modti3, ___stack_chk_fail, ___stack_chk_guard, _memset_pattern16"]
    (work / "MissingImports.o").write_bytes(b"stale")
    commands, logs = link(work, libc, SYSTEM)
    assert not (work / "MissingImports.o").exists()

    try:
        link(base / "no-handler", {"libkernel.prx": ["_malloc_guest"]}, [*NIDS, *SYSTEM])
    except SystemExit as error:
        assert str(error) == "convert: no library exports _NotImplemented_nid_no_patch"
    else:
        raise AssertionError("a missing import without a stop handler was accepted")

    try:
        link(base / "unexpected", libc, [*NIDS, *SYSTEM, "__ZN2rx7MissingEv"])
    except SystemExit as error:
        assert str(error) == "convert: no library exports __ZN2rx7MissingEv"
    else:
        raise AssertionError("an unexpected unprovided import was accepted")

with tempfile.TemporaryDirectory(prefix="recompilex-convert-link-test-") as temporary:
    base = pathlib.Path(temporary)
    text = convert_game.metadata_text("PPSA00001", "Dreaming Sarah", "Game-PPSA00001.dylib")
    assert text == '{"titleId":"PPSA00001","title":"Dreaming Sarah","library":"Game-PPSA00001.dylib"}\n'
    assert convert_game.metadata_text("PPSA00002", "明日 \u2026", "Game-PPSA00002.dylib").startswith('{"titleId":"PPSA00002","title":"明日 \u2026","library":"Game-PPSA00002.dylib"}')
    commands, logs = link(base / "meta", libc, SYSTEM, metadata=text)
    work = base / "meta"
    command = commands[0]
    assert (work / "GameMeta.json").read_text(encoding="utf-8") == text
    assert command[command.index("-sectcreate"):command.index("-sectcreate") + 4] == ["-sectcreate", "__TEXT", "__rx_meta", work / "GameMeta.json"]
    assert command.index("-rpath") < command.index("-sectcreate") < command.index("-o") < command.index(work / "objects" / "Part0.o")
    assert command[command.index("-o") + 1] == work / "Game.dylib"
    (work / "GameMeta.json").write_text("stale")
    commands, logs = link(work, libc, SYSTEM)
    assert not (work / "GameMeta.json").exists() and "-sectcreate" not in commands[0]

print("convert_game link: NID-shaped imports become stopping stubs, system imports stay in libSystem.tbd; provider, quoting, no-handler and unexpected cases passed")
