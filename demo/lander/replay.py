#!/usr/bin/env python3
"""Flies one landing twice, without and with the defences, and makes a page that shows both side by side.

    replay.py                                 writes build/replay.html
    replay.py --seed 7 --rate 300 -o page.html
"""

import argparse
import json
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests"))
import machine  # noqa: E402
from radiation import DEFENCES, ORDER_AT, OUTCOMES, RESTARTS, gap, rate  # noqa: E402

TASKS = ["supervisor", "attitude", "estimator", "guidance", "science", "telemetry"]
TEXTS = {
    "none": ("Without defences", "Failed tasks stay down. Only the supervisor is started again, by the kernel, but here it helps nobody."),
    "restarts": ("With restarts", "A supervisor starts tasks again that fail or get stuck."),
    "renewals": ("With renewals", "Every round of a task begins with clean memory."),
    "both": ("With defences", "Failed tasks start again, and every round begins with clean memory."),
}
# Radiation reaches the supervisor too. Then it can start a task that was to stay down, or write down a wrong number.
MISLED = "Failed tasks should stay down, but radiation has hit the supervisor as well: it started some again, or counted failures that never were."


def memory(arch):
    """What outside.c hits: the board, and for each task its memory and its registers."""
    return 256 + len(TASKS) * (1024 + 32 * int(arch[2:]) // 8)


def describe(defence, faults):
    """The name of a flight and a sentence about it. faults: how often each of TASKS failed, as the supervisor counted."""
    name, what = TEXTS[defence]
    if not DEFENCES[defence] & RESTARTS and max(faults[1:]) > 1:
        what = MISLED if defence == "none" else f"{what} {MISLED}"
    return name, what


def fly(arch, seed, rate, defence):
    words = [(ORDER_AT, seed), (ORDER_AT + 4, gap(rate)), (ORDER_AT + 8, DEFENCES[defence])]
    status, output = machine.run(arch, ROOT / f"build/{arch}/lander.elf", words=words, limit=900, shift=6)
    rows, last = [], None
    for line in output.splitlines():
        numbers = [int(n) for n in line[2:].split(",")] if line[:2] in ("R,", "E,") else []
        if line.startswith("R,"):
            ms, x, y, vx, vy, tilt, thrust, _turn, hits, *counts = numbers
            rows.append([ms, *(round(n / 65536, 3) for n in (x, y, vx, vy, tilt, thrust)), hits, *counts])
        elif line.startswith("E,"):
            last = numbers
    if status != 0 or last is None:
        sys.exit(f"the flight did not end as it should, status {status}: {output[-300:]}")
    name, what = describe(defence, rows[-1][8 : 8 + len(TASKS)])
    return {"name": name, "what": what, "outcome": OUTCOMES[last[0]], "rows": rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--arch", choices=machine.ARCHS, default="rv32")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--rate", type=rate, default=100, help="bit flips a second")
    parser.add_argument("--defences", default="none,both", help=f"two or more of {', '.join(DEFENCES)}")
    parser.add_argument("-o", "--output", type=Path, default=ROOT / "build/replay.html")
    args = parser.parse_args()
    with ThreadPoolExecutor() as pool:
        flights = list(pool.map(lambda d: fly(args.arch, args.seed, args.rate, d), args.defences.split(",")))
    data = {"seed": args.seed, "rate": args.rate, "memory": memory(args.arch), "tasks": TASKS, "flights": flights}
    page = Path(__file__).with_name("replay.html").read_text()
    if page.count("/*DATA*/null") != 1:
        sys.exit("replay.html has no place for the data")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(page.replace("/*DATA*/null", json.dumps(data, separators=(",", ":"))))
    for flight in flights:
        print(f"{flight['name']}: {flight['outcome']} after {flight['rows'][-1][0] / 1000:.1f} s")
        if MISLED in flight["what"]:
            print(f"  {MISLED}")
    print(args.output)


if __name__ == "__main__":
    main()
