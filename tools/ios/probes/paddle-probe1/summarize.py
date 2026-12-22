#!/usr/bin/env python3
import argparse
import os
import re
import sys

TARGETS = [
    ("rx_player", "player-build.log"),
    ("rx_runtime", "player-build.log"),
    ("libSceAgcDriver", "agc-build.log"),
    ("libSceVideoOut", "videoout-build.log"),
]
COMPILE_OUTPUT = (".o", ".obj")
LINK_OUTPUT = (".prx", ".dylib", ".so", ".dll", ".a", ".app/Contents/MacOS/")
ERROR = re.compile(r"(^|\s)(fatal )?error: |^ld: |Undefined symbols for architecture|^clang: error: |^ninja: build stopped")
WARNING = re.compile(r": warning: ")


def read(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as handle:
            return handle.read().splitlines()
    except OSError:
        return []


def failed_edges(lines):
    edges = []
    for number, line in enumerate(lines):
        if not line.startswith("FAILED: "):
            continue
        outputs = line[len("FAILED: "):].strip()
        detail = []
        for follower in lines[number + 1:number + 40]:
            if follower.startswith(("FAILED: ", "ninja: ")):
                break
            detail.append(follower)
        edges.append((outputs, detail))
    return edges


def classify(outputs):
    names = outputs.split()
    if any(name.endswith(COMPILE_OUTPUT) for name in names):
        return "compile"
    if any(name.endswith(LINK_OUTPUT) or ("." not in os.path.basename(name) and "/CMakeFiles/" not in name) for name in names):
        return "link"
    return "generate"


def object_state(path, marker):
    if not os.path.exists(path):
        return "missing"
    if marker and os.path.exists(marker) and os.path.getmtime(path) < os.path.getmtime(marker):
        return "stale"
    return "ok"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--results", required=True)
    parser.add_argument("--root", default=".")
    parser.add_argument("--diagnostics", required=True)
    parser.add_argument("--newer-than", dest="marker", default="")
    parser.add_argument("--object", action="append", default=[])
    parser.add_argument("--missing", action="append", default=[])
    parser.add_argument("--show", type=int, default=60)
    args = parser.parse_args()

    results = {}
    for line in read(os.path.join(args.root, args.results)):
        parts = line.split()
        if len(parts) == 2 and parts[1].startswith("rc=") and parts[1][3:].isdigit():
            results[parts[0]] = int(parts[1][3:])

    logs = {}
    for name in sorted({log for _, log in TARGETS}):
        lines = read(os.path.join(args.root, name))
        edges = failed_edges(lines)
        kinds = [classify(outputs) for outputs, _ in edges]
        errors = [text for text in lines if ERROR.search(text)]
        warnings = [text for text in lines if WARNING.search(text)]
        logs[name] = {"lines": len(lines), "edges": edges, "kinds": kinds, "errors": errors, "warnings": warnings}

    failed = False
    for target, log in TARGETS:
        state = "ok" if results.get(target) == 0 else "fail"
        failed = failed or state != "ok"
        print("RESULT {} {}".format(target, state))
    print("--- per target")
    for target, log in TARGETS:
        entry = logs[log]
        if target not in results:
            compile_state = link_state = "not built (no result recorded; an earlier step failed)"
        elif results[target] == 0:
            compile_state = link_state = "ok"
        else:
            kinds = entry["kinds"]
            compile_state = "fail ({} failed compile(s))".format(kinds.count("compile")) if "compile" in kinds else "ok"
            link_state = "fail ({} failed link(s))".format(kinds.count("link")) if "link" in kinds else ("not reached" if "compile" in kinds else "fail")
            if "generate" in kinds:
                link_state += ", {} failed generator(s)".format(kinds.count("generate"))
        print("DETAIL {} rc={} compile={} link={} log={} lines={} errors={} warnings={}".format(
            target, results.get(target, "-"), compile_state, link_state, log, entry["lines"], len(entry["errors"]), len(entry["warnings"])))

    print("--- objects that must have been compiled or linked in this job")
    for path in args.object:
        state = object_state(os.path.join(args.root, path), os.path.join(args.root, args.marker) if args.marker else "")
        failed = failed or state != "ok"
        print("OBJECT {} {}".format(path, state))
    for name in args.missing:
        failed = True
        print("OBJECT {} missing (not found under the build tree)".format(name))

    with open(args.diagnostics, "w", encoding="utf-8") as out:
        for name, entry in logs.items():
            out.write("=== {} ({} lines)\n".format(name, entry["lines"]))
            for outputs, detail in entry["edges"]:
                out.write("FAILED [{}] {}\n".format(classify(outputs), outputs))
                out.writelines("    {}\n".format(text) for text in detail if ERROR.search(text) or WARNING.search(text))
            out.write("--- error lines ({})\n".format(len(entry["errors"])))
            out.writelines(text + "\n" for text in entry["errors"])
            out.write("--- warning lines ({})\n".format(len(entry["warnings"])))
            out.writelines(text + "\n" for text in entry["warnings"])

    print("--- failed edges and error lines (details in {})".format(os.path.basename(args.diagnostics)))
    for name, entry in logs.items():
        for outputs, _ in entry["edges"]:
            print("FAILED [{}] {}".format(classify(outputs), outputs))
    shown = 0
    for name, entry in logs.items():
        for text in entry["errors"]:
            if shown >= args.show:
                print("... {} more error lines in the diagnostics file".format(sum(len(item["errors"]) for item in logs.values()) - shown))
                break
            print("ERROR {}".format(text))
            shown += 1
        else:
            continue
        break
    print("--- warnings in the sources this probe is about")
    focus = ("Player.mm", "PaddleRows.hpp", "PadMappingStatus.hpp", "PadInput.cpp", "InputProfile.hpp", "MetalFxUpscaler.mm", "VulkanDevice.cpp", "LauncherEnv.hpp", "LauncherSettings.hpp")
    focus_count = 0
    for name, entry in logs.items():
        for text in entry["warnings"]:
            if any(token in text for token in focus):
                focus_count += 1
                if focus_count <= args.show:
                    print("WARNING {}".format(text))
    print("focus warnings={} total warnings={}".format(focus_count, sum(len(item["warnings"]) for item in logs.values())))
    print("PADDLE PROBE SUMMARY {}".format("FAILED" if failed else "all targets ok"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
