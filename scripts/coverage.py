#!/usr/bin/env python3
"""Summarise line coverage from gcov data without gcovr/lcov.

Runs `gcov --json-format --stdout` on every .gcda under the build tree, merges
line hits per source file, and prints a per-file table and a total for files
under <source>/src (generated moc/rcc files are skipped).
"""
import argparse
import json
import os
import subprocess
import sys
from collections import defaultdict


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", required=True)
    ap.add_argument("--source", required=True)
    ap.add_argument("--gcov", default="gcov")
    args = ap.parse_args()

    src_root = os.path.realpath(os.path.join(args.source, "src")) + os.sep
    gcdas = []
    for root, _dirs, files in os.walk(args.build):
        gcdas += [os.path.join(root, f) for f in files if f.endswith(".gcda")]
    if not gcdas:
        print("coverage: no .gcda files found; configure with -DOBSBOT_COVERAGE=ON and run the tests", file=sys.stderr)
        return 1

    hits: dict[str, dict[int, int]] = defaultdict(dict)
    for gcda in gcdas:
        out = subprocess.run([args.gcov, "--json-format", "--stdout", gcda],
                             cwd=os.path.dirname(gcda), capture_output=True, text=True)
        if out.returncode != 0:
            continue
        for chunk in out.stdout.splitlines():
            chunk = chunk.strip()
            if not chunk.startswith("{"):
                continue
            data = json.loads(chunk)
            cwd = data.get("current_working_directory", "")
            for f in data.get("files", []):
                path = os.path.realpath(os.path.join(cwd, f["file"]))
                if not path.startswith(src_root):
                    continue
                lines = hits[path]
                for ln in f.get("lines", []):
                    n = ln["line_number"]
                    lines[n] = max(lines.get(n, 0), ln["count"])

    total = covered = 0
    rows = []
    for path in sorted(hits):
        lines = hits[path]
        t = len(lines)
        c = sum(1 for v in lines.values() if v > 0)
        total += t
        covered += c
        rows.append((os.path.relpath(path, args.source), c, t))

    width = max(len(r[0]) for r in rows)
    print(f"{'file':<{width}}  covered/lines   %")
    for name, c, t in rows:
        pct = 100.0 * c / t if t else 100.0
        print(f"{name:<{width}}  {c:>5}/{t:<5}  {pct:5.1f}")
    pct = 100.0 * covered / total if total else 0.0
    print(f"{'TOTAL':<{width}}  {covered:>5}/{total:<5}  {pct:5.1f}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
