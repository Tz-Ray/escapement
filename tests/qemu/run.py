#!/usr/bin/env python3
"""Runs the images of this directory on both machines and checks what they print and how they end.

    run.py                      all of them
    run.py registers uart -v    these, with their output
    run.py --arch rv32          on one machine only

What each has to print is in the comment at the top of its source; a # there stands for any number.
"""

import argparse
import re
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import machine  # noqa: E402

SEED_AT = 0x87000000


class Test:
    def __init__(self, source):
        self.name = source.stem
        comment = source.read_text().split("*/", 1)[0]
        self.output = [line[5:] for line in comment.split(" * Output:\n", 1)[1].splitlines() if line.startswith(" *   ")]
        self.status = int(self.field(comment, "Status", "0"))
        self.seeds = [int(s) for s in self.field(comment, "Seeds", "0").split()]
        self.input = self.field(comment, "Input", "")
        self.input += "\n" if self.input else ""

    @staticmethod
    def field(comment, name, default):
        found = re.search(rf"^ \* {name}: (.*)$", comment, re.M)
        return found[1] if found else default

    def check(self, arch, seed, build, limit):
        """What is wrong, or nothing; and the output."""
        image = build / arch / f"{self.name}.elf"
        status, output = machine.run(arch, image, words=[(SEED_AT, seed)] if seed else [], given=self.input, limit=limit)
        if status is None:
            return f"not finished after {limit} s", output
        pattern = re.escape("\n".join(self.output)).replace(r"\#", "[0-9a-f]+")
        if not re.fullmatch(pattern, output.strip()):
            return f"other output than expected, exit status {status}", output
        if status != self.status:
            return f"exit status {status} instead of {self.status}", output
        return None, output


def tests(names=()):
    every = [Test(source) for source in sorted(HERE.glob("*.c"))]
    unknown = set(names) - {t.name for t in every}
    if unknown:
        sys.exit(f"no such test: {', '.join(sorted(unknown))}")
    return [t for t in every if not names or t.name in names]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*")
    parser.add_argument("--arch", action="append", choices=machine.ARCHS)
    parser.add_argument("--build", type=Path, default=machine.ROOT / "build")
    parser.add_argument("--limit", type=int, default=120, help="seconds for each run")
    parser.add_argument("--seeds", type=int, help="use only the first so many seeds of each test")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()
    runs = [(t, arch, seed) for t in tests(args.names) for arch in args.arch or machine.ARCHS for seed in t.seeds[: args.seeds]]
    failed = 0
    with ThreadPoolExecutor(3) as pool:
        results = pool.map(lambda r: r[0].check(r[1], r[2], args.build, args.limit), runs)
        for (test, arch, seed), (wrong, output) in zip(runs, results):
            failed += wrong is not None
            print(f"{'FAIL' if wrong else 'ok  '} {arch} {test.name}{f' seed {seed}' if seed else ''}{f': {wrong}' if wrong else ''}", flush=True)
            if wrong or args.verbose:
                print("\n".join("       | " + line for line in output.strip().splitlines()))
    print(f"{len(runs) - failed} of {len(runs)} runs as expected")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
