#!/usr/bin/env python3
"""Line and branch coverage for every source file under <source>/src.

Uses gcov's JSON output (no gcovr/lcov needed). Every compiled file counts,
including ones no test ever ran (a .gcno with no .gcda counts as all zero),
and any src/*.cpp that was not compiled with coverage at all is listed, so the
total cannot look better by leaving files out.

The headline total excludes the test doubles (FakeBackend, FakePreviewSource):
they are test code that ships in the app only for --fake-camera. Their numbers
are still printed. Branches the compiler adds for exception unwinding are not
counted.
"""
import argparse
import glob
import json
import os
import subprocess
import sys
from collections import defaultdict

FAKES = ("FakeBackend.", "FakePreviewSource.")


def gcov_json(gcov: str, note: str) -> list:
    """Runs gcov on one .gcno/.gcda pair; returns the parsed JSON chunks."""
    out = subprocess.run([gcov, "--json-format", "--stdout", "--branch-probabilities", note],
                         cwd=os.path.dirname(note), capture_output=True, text=True)
    if out.returncode != 0:
        return []
    return [json.loads(c) for c in out.stdout.splitlines() if c.strip().startswith("{")]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", required=True, help="build tree configured with -DOBSBOT_COVERAGE=ON")
    ap.add_argument("--source", required=True, help="source tree")
    ap.add_argument("--gcov", default="gcov")
    args = ap.parse_args()
    build = os.path.abspath(args.build)
    source = os.path.abspath(args.source)
    src_root = os.path.realpath(os.path.join(source, "src")) + os.sep

    notes = []
    for root, _dirs, files in os.walk(build):
        notes += [os.path.join(root, f) for f in files if f.endswith(".gcno")]
    if not notes:
        print("coverage: no .gcno files; configure with -DOBSBOT_COVERAGE=ON and build", file=sys.stderr)
        return 1
    if not any(os.path.exists(n[:-5] + ".gcda") for n in notes):
        print("coverage: no .gcda files; run the tests first", file=sys.stderr)
        return 1

    lines: dict[str, dict[int, int]] = defaultdict(dict)
    branches: dict[str, dict[tuple, int]] = defaultdict(dict)
    for note in notes:
        for data in gcov_json(args.gcov, note):
            cwd = data.get("current_working_directory", "")
            for f in data.get("files", []):
                path = os.path.realpath(os.path.join(cwd, f["file"]))
                if not path.startswith(src_root):
                    continue
                lh, bh = lines[path], branches[path]
                for ln in f.get("lines", []):
                    n = ln["line_number"]
                    lh[n] = max(lh.get(n, 0), ln["count"])
                    for i, br in enumerate(ln.get("branches", [])):
                        if br.get("throw"):
                            continue
                        # Headers are compiled into many objects: merge by
                        # line and branch index, as gcov numbers them alike.
                        key = (n, i)
                        bh[key] = max(bh.get(key, 0), br["count"])

    compiled = set(lines)
    missing = sorted(os.path.relpath(p, source) for p in glob.glob(os.path.join(src_root, "**", "*.cpp"), recursive=True)
                     if os.path.realpath(p) not in compiled)

    rows = []
    for path in sorted(lines):
        lt, lc = len(lines[path]), sum(1 for v in lines[path].values() if v > 0)
        bt, bc = len(branches[path]), sum(1 for v in branches[path].values() if v > 0)
        rows.append((os.path.relpath(path, source), lc, lt, bc, bt))

    def pct(c, t):
        return 100.0 * c / t if t else 100.0

    width = max(len(r[0]) for r in rows) if rows else 10
    print(f"{'file':<{width}}   lines            branches")
    for name, lc, lt, bc, bt in rows:
        tag = "  (test double)" if any(k in name for k in FAKES) else ""
        print(f"{name:<{width}}  {lc:>5}/{lt:<5} {pct(lc, lt):5.1f}%  {bc:>5}/{bt:<5} {pct(bc, bt):5.1f}%{tag}")

    def total(rs):
        return [sum(r[i] for r in rs) for i in (1, 2, 3, 4)]

    real = [r for r in rows if not any(k in r[0] for k in FAKES)]
    lc, lt, bc, bt = total(real)
    alc, alt, abc, abt = total(rows)
    print()
    print(f"TOTAL (src/, test doubles excluded)  lines {lc}/{lt} {pct(lc, lt):.1f}%   branches {bc}/{bt} {pct(bc, bt):.1f}%")
    print(f"TOTAL (src/, everything)             lines {alc}/{alt} {pct(alc, alt):.1f}%   branches {abc}/{abt} {pct(abc, abt):.1f}%")
    if missing:
        print()
        print("not compiled with coverage, so not counted above:")
        for m in missing:
            print(f"  {m}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
