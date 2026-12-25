#!/usr/bin/env python3
"""Runs build/*/interrupted.elf, in which less urgent tasks wake while the most urgent one works, and compares how long that one
takes with the longest time that analysis/response.py works out from what tests/qemu/cost.c measures.

    bound.py [--build DIRECTORY]
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "tests"), str(ROOT / "analysis")]
import machine  # noqa: E402
import response  # noqa: E402

PERIOD = 200_000  # instructions, at one for each nanosecond


def limits():
    """INTERRUPT, ROUND_END and LONGEST from tests/qemu/cost.c, which fails if one of them is too low."""
    source = (ROOT / "tests/qemu/cost.c").read_text()
    return [int(re.search(rf"\b{name} = (\d+)", source)[1]) for name in ("INTERRUPT", "ROUND_END", "LONGEST")]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    build = parser.parse_args().build
    interrupt, _, longest = limits()
    wrong = 0
    for arch in machine.ARCHS:
        status, output = machine.run(arch, build / arch / "interrupted.elf")
        numbers = [int(n) for n in re.findall(r"\d+", output)]
        if status != 0 or len(numbers) != 4:
            sys.exit(f"{arch}: status {status}: {output}")
        cost, _, took, others = numbers
        tasks = [response.Task("urgent", 2, PERIOD, cost)] + [response.Task(f"other {n}", 1, PERIOD, 1) for n in range(others)]
        most = response.response(tasks[0], tasks, interrupt=interrupt, not_preemptible=longest)
        bad = took * 1000 > most
        wrong += bad
        print(f"{'FAIL' if bad else 'ok  '} {arch} {cost} instructions, and {others} less urgent tasks wake: {took} us, at most {most / 1000:.1f} us")
    sys.exit(bool(wrong))


if __name__ == "__main__":
    main()
