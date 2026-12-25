#!/usr/bin/env python3
"""Puts each bug of the catalogue into a copy of the kernel and lets the explorer look for it.

    run.py                 all of them, twice: against the specification, and with the properties alone
    run.py B02 B16 -v      these, with the events that show the bug
    run.py --table         the results as a Markdown table

Exits with 1 if the explorer misses a bug that it is known to find.
"""

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# These break the order of tasks with equal priority, or a rule about who is told what. No property in view.hpp speaks of that.
ONLY_SPECIFICATION = {"B16-queue-not-sorted-again", "B17b-new-priority-is-lost", "B20-newest-first"}


def build(kernel, sizes, out):
    given = {"tasks": 3, "locks": 1, "semaphores": 0, "queues": 0, **sizes}
    # An array of length 0 is not C. One that is never set up takes no part.
    flags = [f"-DESC_{name.upper()}={max(1, n)}" for name, n in given.items()] + ["-DESC_QUEUE_LENGTH=2", "-DESC_PRIORITIES=6"]
    subprocess.run(["cc", "-std=c11", "-O2", *flags, "-c", kernel, "-o", f"{out}.o"], check=True)
    subprocess.run(["c++", "-std=c++20", "-O2", *flags, ROOT / "check/explore.cpp", f"{out}.o", "-o", out, "-pthread"], check=True)
    return ["--limit", "1" if given["semaphores"] else "0", "--length", "1" if given["queues"] else "none"]


def original(text):
    """What a patch says about the kernel it takes its bug from: a bug that was fixed, or a limit that is described."""
    return re.search(r"^Original: (.*)$", text, re.M)[1]


def look(patch, directory):
    text = patch.read_text()
    title = text.split("\n", 1)[0]
    config, options = re.search(r"^Explore: (.*?) -- (.*)$", text, re.M).groups()
    place = Path(directory) / patch.stem
    shutil.copytree(ROOT / "kernel", place / "kernel")
    subprocess.run(["patch", "-s", "-p1", "-d", place, "-i", patch], check=True)
    sizes = {k: int(v) for k, v in (pair.split("=") for pair in config.split())}
    base = build(place / "kernel/escapement.c", sizes, place / "explore")
    results = []
    for mode in ([], ["--properties"]):
        run = subprocess.run([place / "explore", *base, *options.split(), *mode], capture_output=True, text=True, check=False)
        found = re.search(r"violated after (\d+) events:\n(.*)", run.stdout, re.S)
        if run.returncode not in (0, 1) or (run.returncode == 1) != bool(found):
            sys.exit(f"{patch.stem}: the explorer failed\n{run.stdout}{run.stderr}")
        results.append((int(found[1]), found[2].rstrip()) if found else None)
    return patch.stem, title, original(text), results


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*")
    parser.add_argument("-v", "--verbose", action="store_true")
    parser.add_argument("--table", action="store_true")
    args = parser.parse_args()
    patches = [p for p in sorted((ROOT / "catalogue").glob("*.patch")) if not args.names or any(p.name.startswith(n) for n in args.names)]
    missed = 0
    with tempfile.TemporaryDirectory() as directory, ThreadPoolExecutor(3) as pool:
        if args.table:
            print("| Bug | In the original | Found with the specification | Found with the properties alone |\n|---|---|---|---|")
        for name, title, there, (full, alone) in pool.map(lambda p: look(p, directory), patches):
            missed += full is None or (alone is None and name not in ONLY_SPECIFICATION)
            says = [f"after {r[0]} events: {r[1].splitlines()[-1].strip()}" if r else "not found" for r in (full, alone)]
            if args.table:
                print(f"| [{title}]({name}.patch) | {there} | {says[0]} | {says[1]} |")
            else:
                print(f"{name}\n    specification  {says[0]}\n    properties     {says[1]}")
            if args.verbose:
                print("\n" + ((alone or full or (0, ""))[1]) + "\n")
    sys.exit(1 if missed else 0)


if __name__ == "__main__":
    main()
