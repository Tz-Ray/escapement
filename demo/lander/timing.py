#!/usr/bin/env python3
"""Does analysis/response.py tell the truth? Compares the times it works out with those the lander's tasks take in QEMU.

    timing.py                    a table for processors of 31, 16, 8 and 4 million instructions a second
    timing.py --seeds 5 --json timing.json

First it measures what a round of each task costs: the longest of a whole flight in which the releases are moved apart, so that
no other task is in the way. This is a measurement and not a proof that a round never takes longer. The analysis makes of it
the longest time each task can take when all of them get in each other's way, and flights show the longest it did take. Exits
with 1 if one of them took longer than the analysis says.
"""

import argparse
import json
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tests"), str(ROOT / "analysis")]
import bound  # noqa: E402
import machine  # noqa: E402
import response  # noqa: E402

ORDER_AT = 0x87000000
NO_REPORTS, RESTARTS, RENEWALS, SPREAD = 1, 2, 4, 8

# From run_* and esc_config in flight.c: name, priority, period in microseconds, locks. In the order of the T line.
TASKS = [
    ("world", 15, 1000, ()),
    ("supervisor", 14, 10000, ()),
    ("attitude", 10, 5000, ("command",)),
    ("estimator", 9, 10000, ("state",)),
    ("guidance", 8, 40000, ("state", "command")),
    ("science", 4, 100000, ()),
    ("telemetry", 2, 100000, ("state",)),
]
# In instructions. The round of a task goes on for a while after it has looked at the clock for the last time. Whoever is released
# may have to wait for the longest way through the kernel, because interrupts are off there.
INTERRUPT, ROUND_END, LONGEST = bound.limits()


def fly(arch, image, seed, options, shift):
    """Returns how the flight ended and, for each task, its rounds and the longest in microseconds."""
    words = [(ORDER_AT, seed), (ORDER_AT + 4, 0), (ORDER_AT + 8, options | NO_REPORTS | RESTARTS | RENEWALS)]
    status, output = machine.run(arch, ROOT / f"build/{arch}/{image}.elf", words=words, limit=600, shift=shift)
    lines = {line[0]: [int(n) for n in line[2:].split(",")] for line in output.splitlines() if line[:2] in ("E,", "T,")}
    if status != 0 or "T" not in lines:
        sys.exit(f"the flight did not end as it should, status {status}: {output[-300:]}")
    numbers = lines["T"]
    return lines["E"], list(zip(numbers[::2], numbers[1::2], strict=True))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--arch", choices=machine.ARCHS, default="rv32")
    parser.add_argument("--image", choices=("lander", "lander-brain"), default="lander", help="lander-brain: a neural network decides")
    parser.add_argument("--seeds", type=int, default=2)
    parser.add_argument("--shifts", default="5,6,7,8", help="an instruction takes 2 ** shift nanoseconds")
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--json", type=Path)
    args = parser.parse_args()
    shifts = [int(s) for s in args.shifts.split(",")]
    seeds = range(1, args.seeds + 1)

    with ThreadPoolExecutor(args.jobs) as pool:
        # With 4 and with 8 ns for each instruction: both are upper bounds, so the smaller one holds. The clock shows whole
        # microseconds, so there may be one more than it says.
        apart = [(seed, shift) for seed in seeds for shift in (2, 3)]
        costs = {}
        for (seed, shift), (_, times) in zip(apart, pool.map(lambda j: fly(args.arch, args.image, j[0], SPREAD, j[1]), apart), strict=True):
            costs[seed, shift] = [(longest + 1) * 1000 >> shift for _, longest in times]
        cost = [min(max(costs[seed, shift][i] for seed in seeds) for shift in (2, 3)) for i in range(len(TASKS))]
        flights = [(seed, shift) for shift in shifts for seed in seeds]
        flown = dict(zip(flights, pool.map(lambda j: fly(args.arch, args.image, j[0], 0, j[1]), flights), strict=True))

    wrong, result = 0, {"arch": args.arch, "cost": dict(zip([t[0] for t in TASKS], cost, strict=True)), "speeds": []}
    for shift in shifts:
        tasks = [
            response.Task(name, priority, period * 1000 >> shift, c + ROUND_END, sections=dict.fromkeys(locks, c))
            for (name, priority, period, locks), c in zip(TASKS, cost, strict=True)
        ]
        used = response.utilisation(tasks, interrupt=INTERRUPT)
        landed = sum(flown[seed, shift][0][0] == 1 for seed in seeds)
        print(f"\n{1000 / 2**shift:.0f} million instructions a second, {used:.0%} of the processor in use, {landed} of {len(seeds)} landed")
        print(f"  {'task':<12}{'cost':>9}{'period':>10}{'at most':>10}{'measured':>10}   microseconds; the cost in instructions")
        speed = {"shift": shift, "used": used, "landed": landed, "flights": len(seeds), "tasks": {}}
        for i, task in enumerate(tasks):
            most = response.response(task, tasks, interrupt=INTERRUPT, not_preemptible=LONGEST)
            most = None if most is None else -(-(most << shift) // 1000)
            period = TASKS[i][2]
            # A task that is too late leaves out rounds, and then the time since its last release says nothing.
            missed = max(flown[seed, shift][0][1] * 1000 // period - flown[seed, shift][1][i][0] for seed in seeds)
            measured = max(flown[seed, shift][1][i][1] for seed in seeds) if missed <= 1 else None
            bad = most is not None and (measured is None or measured > most)
            wrong += bad
            print(f"  {task.name:<12}{cost[i]:>9}{period:>10}{most if most is not None else 'too late':>10}"
                  f"{measured if measured is not None else 'too late':>10}{'   LONGER THAN IT CAN BE' if bad else ''}")
            speed["tasks"][task.name] = {"period": period, "bound": most, "measured": measured}
        result["speeds"].append(speed)
    if args.json:
        args.json.write_text(json.dumps(result, indent=2) + "\n")
    print(f"\n{wrong} times longer than the analysis allows" if wrong else "\nNo task took longer than the analysis says.")
    sys.exit(bool(wrong))


if __name__ == "__main__":
    main()
