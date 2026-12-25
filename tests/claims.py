#!/usr/bin/env python3
"""Do the texts still say what is there? Compares numbers and commands in the README files and docs/ with the files they speak of.

Takes no measurements, so it cannot tell whether a number that was measured is still right. Exits with 1 if something differs.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / place) for place in ("tests", "check", "catalogue")]
import bound  # noqa: E402
import mutants  # noqa: E402
import mutate  # noqa: E402
import run as catalogue  # noqa: E402

wrong = 0


def compare(what, says, there):
    global wrong
    if says != there:
        wrong += 1
        print(f"FAIL {what}: the text says {says}, but it is {there}")


def number(pattern, text, times=1):
    """The number in a text, which may have spaces in it, if it is there as often as expected and always the same."""
    found = {int(re.sub(r"\D", "", n)) for n in re.findall(pattern, text)}
    if len(re.findall(pattern, text)) != times or len(found) != 1:
        return f"nothing, or different things, about {pattern!r}"
    return found.pop()


def main():
    names = ("README.md", "demo/lander/README.md", "docs/port.md", "catalogue/README.md", "Makefile")
    readme, lander, port, table, make = ((ROOT / name).read_text() for name in names)
    count = r"(\d[\d ]*)"

    checks = set(re.search(r"^check: (.*)$", make, re.M)[1].split())
    but = set(re.findall(r"[a-z]+-[a-z]+|mutants\b", " ".join(re.findall(r"^make check +# the checks below but (.*);", readme, re.M))))
    named = set(re.findall(r"`make ([a-z-]+)`", readme))
    compare("what `make check` leaves out of the table in README.md", sorted(but), sorted(named - checks))

    patches = sorted((ROOT / "catalogue").glob("*.patch"))
    compare("bugs in the catalogue", number(r"The search finds \[all (\d+)\]", readme, times=2), len(patches))
    compare("bugs found without the specification", number(rf"finds {count} of the", readme), len(patches) - len(catalogue.ONLY_SPECIFICATION))
    compare("bugs in the catalogue", number(rf"of the {count} known bugs", readme), len(patches))
    for patch in patches:
        text = patch.read_text()
        row = f"| [{text.splitlines()[0]}]({patch.name}) | {catalogue.original(text)} |"
        compare(f"the row of {patch.stem} in catalogue/README.md", row if row in table else "something else", row)

    kernel = mutate.KERNEL.read_text()
    tried = [f"{what}: {kernel.splitlines()[line - 1].strip()}" for line, what, _ in mutate.mutants(kernel)]
    changes, harmless = len(tried), sum(change in mutate.harmless() for change in tried)
    compare("changes to the kernel in README.md", number(rf"Of {count} small changes", readme), changes)
    compare("changes to the kernel in the Makefile", number(rf": {count} small changes", make), changes)
    compare("changes to the kernel in the workflow", number(rf"in {count} small ways", (ROOT / ".github/workflows/mutate-kernel.yml").read_text()), changes)
    others = [number(pattern, readme) for pattern in (rf"changes to the kernel, {count} do not compile", rf"edges\.c\) notice {count},", rf"the search {count} more", rf"The other {count} are harmless")]
    compare("harmless changes", others[-1], harmless)
    compare("the sum of all changes", sum(n for n in others if isinstance(n, int)), changes)

    compare("faults for the tests", number(rf"\| {count} faults put into", readme), len(mutants.FAULTS) + len(patches))
    compare("programs in QEMU", number(rf"\| {count} programs test themselves", readme), len(list((ROOT / "tests/qemu").glob("*.c"))))
    compare("lines of the core", number(rf"{count} lines of C", readme), len(kernel.splitlines()))
    interrupt, round_end, longest = bound.limits()
    compare("a timer interrupt in demo/lander/README.md", number(rf"counts {count} instructions for each timer interrupt", lander), interrupt)
    compare("the end of a round in demo/lander/README.md", number(rf"{count} for the end of each round", lander), round_end)
    compare("the longest time with interrupts off in demo/lander/README.md", number(rf"{count} for the longest time", lander), longest)
    compare("the longest time with interrupts off in README.md", number(rf"analysis allows for {count}\.", readme), longest)
    compare("the longest time with interrupts off in docs/port.md", number(rf"analysis\stakes {count},", port), longest)
    compare("the longest way tried in README.md", number(rf"takes {count} instructions, and the analysis", readme), number(rf"That takes {count} instructions on rv32", port))

    print("the texts and the files agree" if not wrong else f"{wrong} differences")
    sys.exit(bool(wrong))


if __name__ == "__main__":
    main()
