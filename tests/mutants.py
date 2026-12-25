#!/usr/bin/env python3
"""Are the tests any good? Puts a fault into a copy of the port, or a bug of catalogue/ into the kernel of the image only, and
checks that the test meant for it fails. Then makes a change that must not matter, and checks that the test still passes.

    mutants.py             all of them
    mutants.py wfi B02     those with one of these words in their title

Exits with 1 if a fault is not noticed, or if such a change is. Needs the images and the host's program: run `make` first.
"""

import argparse
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

PORT, PMP, VIRT, CLOCK = (f"port/riscv/{name}.c" for name in ("port", "pmp", "virt", "clock"))
ENTRY, BEGIN = "port/riscv/entry.S", "user/begin.S"

# What is wrong, the test that has to notice, and the change: file, old text, new text; and the machine if it matters.
FAULTS = [
    ("x27 is neither saved nor restored", "registers", ENTRY, "26, 27, 28", "26, 28"),
    ("a0 is not saved", "registers", ENTRY, "    STORE t0, 10 * WORD(a0)\n", ""),
    ("a0 is not restored", "registers", ENTRY, "    LOAD a0, 10 * WORD(a0)\n", ""),
    ("the kernel's code counts as common code", "violations", PMP, "csr_write(pmpaddr0, (uintptr_t)esc_code >> 2)", "csr_write(pmpaddr0, 0x80000000 >> 2)"),
    ("constants reach over the kernel's variables", "violations", PMP, "(uintptr_t)esc_constants_end >> 2", "(uintptr_t)esc_memory >> 2"),
    ("a task's region is twice its memory", "violations", PMP, "(r.size >> 3) - 1", "(r.size >> 2) - 1"),
    ("data can be executed", "violations", PMP, "POWER_OF_TWO | READ | WRITE :", "POWER_OF_TWO | READ | WRITE | EXECUTE :"),
    ("a switch does not change the rights", "violations", PORT, "if (loaded != &esc_config.task[next])", "if (!loaded)"),
    ("time does not pass", "timeouts", PORT, "    esc_advance(k, passed);\n", ""),
    ("timeouts count from the last trap", "timeouts", PORT, "? n + late :", "? n :"),
    ("timeouts are rounded down", "timeouts", PORT, "(since + CLOCK_COUNTS_PER_TICK - 1)", "since"),
    ("a long timeout overflows", "idle", PORT, "n < ESC_FOREVER - 1 - late ? n + late : ESC_FOREVER - 1", "n + late"),
    ("time passes before the call acts", "race", PORT, "    read_clock();\n    /* First", "    read_clock();\n    pass_time();\n    since %= CLOCK_COUNTS_PER_TICK;\n    /* First"),
    ("sleep_until counts from now", "periodic", PORT, "esc_sleep(k, (uint32_t)(time - ticks))", "esc_sleep(k, (uint32_t)(time - now))"),
    ("the high half of the alarm is not set", "idle", CLOCK, "half[1] = (uint32_t)(when >> 32);", "half[1] = 0;", "rv32"),
    ("a faulty task keeps its locks", "died", PORT, "    esc_stop(k, t);\n", ""),
    ("the semaphore for a fault is not given", "died", PORT, "        if (task->notify >> s & 1)", "        if (false)"),
    ("memory is not cleaned for a new start", "died", BEGIN, "    sw zero, 0(a0)\n", ""),
    ("the result of waiting is not delivered", "timeouts", PORT, "            context[next].x[A0] = result;\n", ""),
    ("the message of waiting is not delivered", "calls", PORT, "            context[next].x[A1] = message;\n", ""),
    ("the right to a lock is not checked", "calls", PORT, "        if (in(may->locks, a))\n            result = esc_lock", "        if (true)\n            result = esc_lock"),
    ("anyone can start tasks", "calls", PORT, "        if (in(may->manages, a))\n            result = esc_begin", "        if (true)\n            result = esc_begin"),
    ("who manages one task manages all", "violations", PORT, "        if (in(may->manages, a))\n            result = esc_stop", "        if (may->manages)\n            result = esc_stop"),
    ("an interrupt is never completed", "uart", VIRT, "    *CLAIM = source;\n", ""),
    ("idle without wfi", "idle", PORT, '        __asm__ volatile("wfi");\n', ""),
    ("a panic ends with status 0", "panic", PORT, "virt_exit(PANIC_STATUS)", "virt_exit(0)"),
    ("regions are not checked", "refused", PORT, '        esc_panic("a region reaches into the kernel");', "        return;"),
    ("a task gets the memory of another", "refused-memory", PORT, '            esc_panic("a task may use the memory of another");', "            return;"),
    ("a stack larger than the memory", "refused-stack", PORT, '        esc_panic("a task has no proper memory or stack");', "        return;"),
    ("anyone can enable an interrupt", "uart", PORT, " && interrupt->task == me)", " && me < ESC_TASKS)"),
]

# QEMU gives up a reservation at every trap, so there this sc.w never stores. Another processor may do it.
ALLOWED = [
    ("the sc.w before a task goes on stores", "calls", ENTRY, "    sc.w zero, t0, (a0)", "    sw t0, 0(a0)"),
]


def copy(place, *objects):
    """With the objects, so that make only compiles what is changed."""
    shutil.copy2(ROOT / "Makefile", place)
    for name in ("kernel", "port", "user", "tests", "check", *(f"build/{path}" for path in objects)):
        shutil.copytree(ROOT / name, place / name, ignore=shutil.ignore_patterns("__pycache__"))


def failures(place, arch, image, script, *args):
    """Builds the image and runs a test script on it. Returns its lines that say FAIL."""
    subprocess.run(["make", "-s", "-C", place, f"build/{arch}/{image}.elf"], check=True)
    done = subprocess.run([sys.executable, ROOT / script, "--arch", arch, "--build", place / "build", *args], capture_output=True, text=True, check=False)
    lines = [line for line in done.stdout.splitlines() if "FAIL" in line]
    if done.returncode not in (0, 1) or (done.returncode == 1) != bool(lines):
        sys.exit(f"{script} itself failed:\n{done.stdout}{done.stderr}")
    return lines


def port(fault, arch):
    title, test, file, old, new, *only = fault
    arch = only[0] if only else arch
    with tempfile.TemporaryDirectory() as directory:
        place = Path(directory)
        copy(place, f"{arch}/standard")
        text = (place / file).read_text()
        if text.count(old) != 1:
            sys.exit(f"{title}: the text to change is {text.count(old)} times in {file}")
        (place / file).write_text(text.replace(old, new))
        return title, test, failures(place, arch, test, "tests/qemu/run.py", test, "--limit", "20", "--seeds", "2")


def kernel(patch, arch):
    """The host's program keeps the good kernel."""
    with tempfile.TemporaryDirectory() as directory:
        place = Path(directory)
        copy(place, f"{arch}/small", "host")
        subprocess.run(["patch", "-s", "-p1", "-d", place, "-i", patch], check=True)
        trace = ROOT / "tests/conformance/traces" / f"{patch.stem}.txt"
        by_trace = failures(place, arch, "conformance", "tests/conformance/run.py", trace, "--limit", "10")
        by_walks = failures(place, arch, "conformance", "tests/conformance/run.py", trace, "--limit", "10", "--walks", "3")
    return patch.stem, "conformance", by_trace and by_walks[1:] and [by_trace[0], by_walks[1]]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("words", nargs="*")
    args = parser.parse_args()
    jobs = [(port, fault, fault[0]) for fault in FAULTS]
    jobs += [(kernel, patch, patch.stem) for patch in sorted((ROOT / "catalogue").glob("*.patch"))]
    jobs += [(port, change, change[0]) for change in ALLOWED]
    jobs = [j for j in jobs if not args.words or any(word in j[2] for word in args.words)]
    allowed = {change[0] for change in ALLOWED}
    missed = broken = 0
    with ThreadPoolExecutor(3) as pool:
        for title, test, lines in pool.map(lambda job: job[1][0](job[1][1], ("rv32", "rv64")[job[0] % 2]), enumerate(jobs)):
            if title in allowed:
                broken += bool(lines)
                print(f"{'FAILS  ' if lines else 'passes '} {title} ({test})", flush=True)
            else:
                missed += not lines
                print(f"{'noticed' if lines else 'MISSED '} {title} ({test})", flush=True)
            for line in lines[:2]:
                print(f"            {line}", flush=True)
    faults = sum(job[2] not in allowed for job in jobs)
    print(f"{faults - missed} of {faults} faults noticed" + (f"; {broken} changes that must not matter do" if broken else ""))
    sys.exit(1 if missed or broken else 0)


if __name__ == "__main__":
    main()
