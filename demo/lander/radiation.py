#!/usr/bin/env python3
"""How much radiation can the lander take, and what helps? Flies the same landings with and without its defences.

    radiation.py                              a quick look, some minutes
    radiation.py --flights 100 --json radiation.json

Every flight is a run of the whole image in QEMU. The same seed gives the same landing, wind and radiation, and nearly always
exactly the same flight (see tests/machine.py). Prints how many landed, and between
which shares the truth is likely to lie (Wilson's interval, 95 %).
"""

import argparse
import json
import math
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests"))
import machine  # noqa: E402

ORDER_AT = 0x87000000
NO_REPORTS, RESTARTS, RENEWALS = 1, 2, 4
DEFENCES = {"none": 0, "restarts": RESTARTS, "renewals": RENEWALS, "both": RESTARTS | RENEWALS}
OUTCOMES = {1: "landed", 2: "crashed", 3: "lost"}


def rate(text):
    """Bit flips a second. flight.h takes the time between two of them in whole microseconds, so high rates would not be exact."""
    try:
        value = float(text)
    except ValueError:
        value = -1
    if value != 0 and not 0.001 <= value <= 10_000:
        raise argparse.ArgumentTypeError(f"bit flips a second have to be 0, or from 0.001 to 10000, not {text}")
    return value


def rates(text):
    return [rate(one) for one in text.split(",")]


def gap(rate):
    return round(1e6 / rate) if rate else 0


def fly(arch, seed, rate, defence, image="lander"):
    """rate: bit flips a second. Returns the numbers of the E line, or None if the machine did not get to the end."""
    words = [(ORDER_AT, seed), (ORDER_AT + 4, gap(rate)), (ORDER_AT + 8, NO_REPORTS | DEFENCES[defence])]
    status, output = machine.run(arch, ROOT / f"build/{arch}/{image}.elf", words=words, limit=900, shift=6)
    last = [line for line in output.splitlines() if line.startswith("E,")]
    if status != 0 or not last:
        return None
    names = ("outcome", "ms", "x", "vx", "vy", "tilt", "hits", "faults", "stuck", "doubts", "watchdog")
    return dict(zip(names, map(int, last[0][2:].split(",")), strict=True))


def interval(successes, n, z=1.96):
    share = successes / n
    middle = (share + z * z / (2 * n)) / (1 + z * z / n)
    half = z / (1 + z * z / n) * math.sqrt(share * (1 - share) / n + z * z / (4 * n * n))
    return max(0.0, middle - half), min(1.0, middle + half)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--arch", choices=machine.ARCHS, default="rv32")
    parser.add_argument("--image", choices=("lander", "lander-brain"), default="lander", help="lander-brain: a neural network decides")
    parser.add_argument("--flights", type=int, default=10, help="for each rate and defence, with the seeds 1, 2, ...")
    parser.add_argument("--rates", type=rates, default="1,10,100,1000", help="bit flips a second")
    parser.add_argument("--defences", default=",".join(DEFENCES))
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--json", type=Path)
    args = parser.parse_args()
    defences = args.defences.split(",")
    result, broken = [], 0
    print(f"{'flips a second':>14}  {'defence':<10}{'landed':>12}{'likely between':>18}{'flips':>10}{'faults':>8}{'stuck':>7}{'watchdog':>10}   (medians of a flight)")
    with ThreadPoolExecutor(args.jobs) as pool:
        for rate in args.rates:
            for defence in defences:
                flights = list(pool.map(lambda seed: fly(args.arch, seed, rate, defence, args.image), range(1, args.flights + 1)))
                broken += flights.count(None)
                ended = [f for f in flights if f]
                landed = sum(f["outcome"] == 1 for f in ended)
                low, high = interval(landed, args.flights)
                middle = {k: sorted(f[k] for f in ended)[len(ended) // 2] for k in ("hits", "faults", "stuck", "watchdog")} if ended else {}
                print(f"{rate:>14g}  {defence:<10}{f'{landed} of {args.flights}':>12}{f'{low:.0%} and {high:.0%}':>18}"
                      + "".join(f"{middle.get(k, 0):>{w}}" for k, w in (("hits", 10), ("faults", 8), ("stuck", 7), ("watchdog", 10))), flush=True)
                result.append({"rate": rate, "defence": defence, "flights": args.flights, "landed": landed, "low": low, "high": high, "median": middle,
                               "failed": [seed for seed, f in enumerate(flights, 1) if not f or f["outcome"] != 1]})
                if args.json:
                    args.json.write_text(json.dumps(result, indent=2) + "\n")
    if broken:
        print(f"{broken} flights did not get to an end")
    sys.exit(bool(broken))


if __name__ == "__main__":
    main()
