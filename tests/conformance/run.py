#!/usr/bin/env python3
"""Compares the kernel in QEMU with the kernel the model checker explores, after every event.

    run.py                      all traces, and random walks, on both machines
    run.py SCRIPT... -v         these scripts, with every event
    run.py --new-traces         makes traces/ again: for each bug of the catalogue, the shortest way the explorer finds to show it

Both go through the same script: one event per line, "event object value timeout", as the explorer writes it with --trace. On
the machine, tasks in user mode make the calls, and interrupts cause the other events. After each event both sides print a
digest of struct esc_kernel, which has the same bytes on both, and one of all answers that tasks have got.
"""

import argparse
import collections
import importlib.util
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import machine  # noqa: E402

SCRIPT_AT = 0x87000000
TRACES = sorted((HERE / "traces").glob("*.txt"))

# Every way in which a call can end must come up, and events from outside must come while the machine is idle.
RESULTS = {
    "lock": "ok waits timeout owner-died deadlock invalid",
    "unlock": "ok not-owner invalid",
    "take": "ok waits timeout invalid",
    "send": "ok waits timeout invalid",
    "receive": "ok waits timeout invalid",
    "sleep": "ok waits",
    "yield": "ok",
    "set-priority": "ok invalid",
    "exit": "ok",
    "give": "ok full invalid",
    "tick": "ok",
    "start": "ok invalid",
    "stop": "ok invalid",
    "after waiting": "ok timeout owner-died",
    "while idle": "give tick start stop",
}


class Script:
    """A script, and the limit of semaphores and length of queues it is meant for."""

    def __init__(self, name, text, limit, length):
        self.name, self.text, self.sizes = name, text, [str(limit), str(length)]


def host(build, *args, given=""):
    done = subprocess.run([build / "host/conformance", *map(str, args)], input=given, capture_output=True, text=True, check=False)
    if done.returncode:
        sys.exit(f"the program on the host failed: {done.stderr}")
    return done.stdout


def walk(build, seed, events):
    length = 3 if seed % 5 else 0  # queues of length 0 hand messages from task to task
    return Script(f"walk {seed}", host(build, "walk", seed, events, 2, length), 2, length)


def trace(path):
    return Script(path.stem, path.read_text(), 1, 1)  # what catalogue/run.py uses


def both(arch, build, image, script, limit, show=0):
    with tempfile.NamedTemporaryFile(suffix=".bin") as binary:
        expected = host(build, "replay", *script.sizes, show, binary.name, given=script.text).splitlines()
        status, output = machine.run(arch, image, files=[(SCRIPT_AT, binary.name)], limit=limit)
    return expected, status, output.splitlines()


def compare(arch, build, image, script, limit):
    """Returns the lines of the host, and a description of the first difference, if there is one."""
    expected, status, got = both(arch, build, image, script, limit)
    for i, line in enumerate(expected):
        digests, *comment = line.split("\t")
        if i < len(got) and got[i] == digests:
            continue
        where = f"event {i} of {len(expected) - 1}, {comment[0]}: "
        if i >= len(got) or not re.fullmatch("[0-9a-f]{8} [0-9a-f]{8}", got[i]):
            says = f"says {got[i:]!r}" if i < len(got) else "does not come back" if status is None else f"ends with status {status}"
            return expected, where + "the machine " + says
        if got[i][:8] == digests[:8]:
            return expected, where + "the same state, but a task has got another answer"
        return expected, where + difference(arch, build, image, script, limit, i)
    if status != 0 or len(got) != len(expected):
        return expected, f"all events are the same, but the image ends with status {status}: {got[len(expected):]}"
    return expected, None


def difference(arch, build, image, script, limit, event):
    """Goes there again and looks at the bytes. For the beginning, 0, the image does not show them."""
    if event == 0:
        return "other digest"
    expected, _, got = both(arch, build, image, script, limit, show=event)
    mine, theirs = bytes.fromhex(expected[event + 1]), bytes.fromhex(got[event + 1])
    found = {}
    for at, (a, b) in enumerate(zip(mine, theirs)):
        if a != b:
            found.setdefault(host(build, "where", at).strip(), f"{b} instead of {a}")
    return "; ".join(f"{name} is {values}" for name, values in list(found.items())[:4]) + ("; ..." if len(found) > 4 else "")


def new_traces():
    spec = importlib.util.spec_from_file_location("catalogue", machine.ROOT / "catalogue/run.py")
    catalogue = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(catalogue)

    def make(patch):
        text = patch.read_text()
        config, options = re.search(r"^Explore: (.*?) -- (.*)$", text, re.M).groups()
        sizes = {k: int(v) for k, v in (pair.split("=") for pair in config.split())}
        with tempfile.TemporaryDirectory() as directory:
            place = Path(directory)
            subprocess.run(["cp", "-r", machine.ROOT / "kernel", place], check=True)
            subprocess.run(["patch", "-s", "-p1", "-d", place, "-i", patch], check=True)
            base = catalogue.build(place / "kernel/escapement.c", sizes, place / "explore")
            out = HERE / "traces" / f"{patch.stem}.txt"
            subprocess.run([place / "explore", *base, *options.split(), "--threads", "3", "--expect-violation", "--trace", out], check=True, capture_output=True)
            out.write_text(f"# {text.splitlines()[0]}\n" + out.read_text())
            print(out.relative_to(machine.ROOT))

    (HERE / "traces").mkdir(exist_ok=True)
    for patch in sorted((machine.ROOT / "catalogue").glob("*.patch")):
        make(patch)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("scripts", nargs="*", type=Path)
    parser.add_argument("--arch", action="append", choices=machine.ARCHS)
    parser.add_argument("--build", type=Path, default=machine.ROOT / "build")
    parser.add_argument("--walks", type=int, help="10 if no script is given, otherwise 0")
    parser.add_argument("--events", type=int, default=2000, help="in each walk")
    parser.add_argument("--first-seed", type=int, default=1)
    parser.add_argument("--limit", type=int, default=120, help="seconds for each run")
    parser.add_argument("--new-traces", action="store_true")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()
    if args.new_traces:
        return new_traces()
    scripts = [trace(path) for path in args.scripts or TRACES]
    walks = args.walks if args.walks is not None else 0 if args.scripts else 10
    scripts += [walk(args.build, args.first_seed + i, args.events) for i in range(walks)]
    runs = [(arch, script) for arch in args.arch or machine.ARCHS for script in scripts]
    failed = events = 0
    seen = collections.defaultdict(collections.Counter)
    with ThreadPoolExecutor(3) as pool:
        results = pool.map(lambda r: compare(r[0], args.build, args.build / r[0] / "conformance.elf", r[1], args.limit), runs)
        for (arch, script), (lines, wrong) in zip(runs, results):
            failed += wrong is not None
            events += len(lines) - 1
            print(f"{'FAIL' if wrong else 'ok  '} {arch} {script.name}, {len(lines) - 1} events{f': {wrong}' if wrong else ''}", flush=True)
            if args.verbose:
                print("\n".join("       | " + line for line in lines))
            for line in lines[1:] if arch == runs[0][0] else []:
                for part in line.split("\t")[2:]:
                    call, result = part.split(": ")
                    seen[call][result.replace(" ", "-")] += 1
    print(f"{len(runs) - failed} of {len(runs)} runs the same, {events} events in all")
    if not args.scripts:
        print("how the calls ended, on each machine:")
        for call, counts in RESULTS.items():
            print(f"  {call:13} " + ", ".join(f"{result} {seen[call][result]}" for result in counts.split()))
            failed += any(seen[call][result] == 0 for result in counts.split())
    return sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
