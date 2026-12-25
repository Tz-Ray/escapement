#!/usr/bin/env python3
"""Breaks the kernel in many small ways, one at a time, and counts how often the checks notice: first the tests in edges.c, and
if they pass, the explorer. One that crashes or does not end has noticed.

A change that survives is either harmless or shows something these checks do not look at. Those that are known to be
harmless are listed in mutants-harmless.txt with the reason; any other survivor makes this exit with 1.
"""

import argparse
import re
import subprocess
import sys
import tempfile
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KERNEL = ROOT / "kernel/escapement.c"
HARMLESS = ROOT / "check/mutants-harmless.txt"

# Small configurations first: most changes are noticed there. edges.c comes before all of them.
CONFIGS = [
    ({"TASKS": 3, "LOCKS": 2, "SEMAPHORES": 1, "QUEUES": 1}, "--limit 0 --length none --timeouts 0,1,ever --set 1,2,3 --stop --yield"),
    ({"TASKS": 3, "LOCKS": 1, "SEMAPHORES": 1, "QUEUES": 1}, "--limit 2 --length 2 --timeouts 0,1,ever --yield --stop"),
    ({"TASKS": 3, "LOCKS": 1, "SEMAPHORES": 1, "QUEUES": 1}, "--limit 0 --length 0 --timeouts 0,1,ever --stop"),
    ({"TASKS": 3, "LOCKS": 1, "SEMAPHORES": 1, "QUEUES": 1}, "--limit 0 --length none --timeouts 1,2,3,ever --sleep --stop --priorities 1,1,2"),
    ({"TASKS": 4, "LOCKS": 2, "SEMAPHORES": 1, "QUEUES": 1}, "--limit 0 --length none --timeouts 1,ever --priorities 1,2,2,4"),
    # Queues of three with different priorities, into which a fourth task goes in the middle, and four equal tasks
    ({"TASKS": 4, "LOCKS": 1, "SEMAPHORES": 1, "QUEUES": 1}, "--limit 1 --length none --timeouts 1,ever --priorities 1,2,3,4"),
    ({"TASKS": 4, "LOCKS": 1, "SEMAPHORES": 1, "QUEUES": 1}, "--limit 1 --length none --timeouts ever --priorities 2,2,2,2 --yield"),
    ({"TASKS": 3, "LOCKS": 1, "SEMAPHORES": 1, "QUEUES": 1}, "--limit 1 --length 1 --timeouts ever --set 1,2,3"),
]

BY_TESTS, BY_SEARCH = "noticed by edges.c", "noticed by the search"

EDGES = [f"-I{ROOT / 'kernel'}", "-DESC_TASKS=3", "-DESC_LOCKS=2", "-DESC_SEMAPHORES=2", "-DESC_QUEUES=2", "-DESC_QUEUE_LENGTH=2", "-DESC_PRIORITIES=4"]

SWAPS = [
    (r"==", "!="), (r"!=", "=="), (r"<=", "<"), (r"(?<![<-])<(?![<=])", "<="), (r">=", ">"), (r"(?<![->])>(?![>=])", ">="),
    (r"&&", "||"), (r"\btrue\b", "false"), (r"\bfalse\b", "true"), (r"\+\+", "--"), (r"--", "++"), (r"\+=", "-="), (r"-=", "+="),
    (r"\bnext\b(?=[;\s=])", "previous"), (r"\bprevious\b(?=[;\s=])", "next"), (r"\blater\b(?=[;\s=\])])", "earlier"),
    (r"\bearlier\b(?=[;\s=\])])", "later"), (r"\bESC_OK\b", "ESC_TIMEOUT"), (r"\bESC_TIMEOUT\b", "ESC_OK"), (r"\bESC_NONE\b", "0"),
]


def mutants(text):
    """Yields (line number, what was done, new text)."""
    lines = text.split("\n")
    inside = False
    for i, line in enumerate(lines):
        code = re.sub(r"/\*.*?\*/", "", line)
        if line.startswith(("static", "enum esc_result", "void", "bool", "uint32_t")):
            inside = "{" in line or (i + 1 < len(lines) and lines[i + 1].startswith("{"))
        if not inside or not code.startswith("    ") or code.strip().startswith(("* ", "/*")):
            continue
        declares = re.match(r"\s*(static |const |struct |uint8_t |uint32_t |bool |enum |int |unsigned |for )", code)
        if code.rstrip().endswith(";") and not declares and "return" not in code and "break" not in code:
            yield i + 1, "removed", "\n".join([*lines[:i], re.match(r"\s*", line)[0] + ";", *lines[i + 1:]])
        for pattern, new in SWAPS:
            for m in re.finditer(pattern, code):
                if "->" in code[max(0, m.start() - 1):m.end() + 1] and pattern in ("--", r">="):
                    continue
                changed = line[:m.start()] + new + line[m.end():]
                yield i + 1, f"{m[0]} -> {new}", "\n".join([*lines[:i], changed, *lines[i + 1:]])


def compile_kernel(source, sizes, out):
    flags = [f"-DESC_{k}={v}" for k, v in sizes.items()] + ["-DESC_QUEUE_LENGTH=2", "-DESC_PRIORITIES=6", f"-I{ROOT / 'kernel'}"]
    return subprocess.run(["cc", "-std=c11", "-O1", "-w", *flags, "-c", source, "-o", out], capture_output=True, check=False).returncode == 0


def judge(job):
    number, (line, what, text), explorers, directory, limit = job
    source = directory / f"m{number}.c"
    source.write_text(text)
    label = f"{line}: {what}: {KERNEL.read_text().splitlines()[line - 1].strip()}"
    edges = directory / f"m{number}-edges"
    subprocess.run(["cc", "-std=c11", "-O1", "-w", "-fsanitize=address,undefined", "-fno-sanitize-recover", *EDGES, source, ROOT / "check/edges.c", "-o", edges], capture_output=True, check=False)
    if not edges.exists():
        return label, "does not compile"
    try:
        run = subprocess.run([edges], capture_output=True, timeout=limit, check=False)
    except subprocess.TimeoutExpired:
        return label, BY_TESTS
    finally:
        edges.unlink()
    if run.returncode != 0:
        return label, BY_TESTS
    for c, (sizes, options) in enumerate(CONFIGS):
        kernel, program = directory / f"m{number}-{c}.o", directory / f"m{number}-{c}"
        if not compile_kernel(source, sizes, kernel):
            return label, "does not compile"
        subprocess.run(["c++", explorers[c], kernel, "-o", program, "-pthread"], check=True)
        try:
            run = subprocess.run([program, *options.split(), "--threads", "2", "--most", "3000000"], capture_output=True, timeout=limit, check=False)
        except subprocess.TimeoutExpired:
            # Either the kernel runs in a circle, or there are many more states than before. A smaller search tells which.
            try:
                run = subprocess.run([program, *options.split(), "--threads", "1", "--most", "20000"], capture_output=True, timeout=limit, check=False)
            except subprocess.TimeoutExpired:
                return label, BY_SEARCH
        finally:
            program.unlink()
            kernel.unlink()
        if run.returncode < 0 or run.returncode == 1:
            return label, BY_SEARCH
        if run.returncode == 3:
            return label, "more states than searched"
        if run.returncode != 0:
            return label, f"unclear ({run.returncode})"
    return label, "survived"


def harmless():
    """Change and reason for each."""
    entries = [entry.strip() for entry in HARMLESS.read_text().split("\n\n")]
    return dict(entry.split("\n", 1) for entry in entries if entry and not entry.startswith("#"))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--limit", type=float, default=120, help="seconds for one run")
    args = parser.parse_args()
    text = KERNEL.read_text()
    known_harmless = harmless()
    with tempfile.TemporaryDirectory() as name, ThreadPoolExecutor(args.jobs) as pool:
        directory = Path(name)
        explorers = []
        for c, (sizes, options) in enumerate(CONFIGS):
            flags = [f"-DESC_{k}={v}" for k, v in sizes.items()] + ["-DESC_QUEUE_LENGTH=2", "-DESC_PRIORITIES=6"]
            out = directory / f"explore{c}.o"
            subprocess.run(["c++", "-std=c++20", "-O2", *flags, "-c", ROOT / "check/explore.cpp", "-o", out], check=True)
            explorers.append(out)
            compile_kernel(KERNEL, sizes, directory / "good.o")
            subprocess.run(["c++", out, directory / "good.o", "-o", directory / "good", "-pthread"], check=True)
            run = subprocess.run([directory / "good", *options.split()], capture_output=True, text=True, check=False)
            if run.returncode != 0:
                sys.exit(f"the unchanged kernel does not pass configuration {c}:\n{run.stdout}{run.stderr}")
            print(f"configuration {c + 1}: {run.stdout.splitlines()[1]}", flush=True)
        jobs = [(n, m, explorers, directory, args.limit) for n, m in enumerate(mutants(text))]
        print(f"{len(jobs)} changes", flush=True)
        results = list(pool.map(judge, jobs))
    count = Counter(outcome for _, outcome in results)
    unknown = [f"{outcome}: {label}" for label, outcome in results if outcome not in (BY_TESTS, BY_SEARCH, "does not compile") and label.split(": ", 1)[1] not in known_harmless]
    known = sum(outcome in ("survived", "more states than searched") and label.split(": ", 1)[1] in known_harmless for label, outcome in results)
    print(", ".join(f"{n} {outcome}" for outcome, n in count.most_common()), f"({known} known to be harmless)")
    for label in unknown:
        print(f"not explained: {label}")
    sys.exit(1 if unknown else 0)


if __name__ == "__main__":
    main()
