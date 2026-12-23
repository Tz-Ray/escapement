#!/usr/bin/env python3
"""Can the kernel's stack overflow? Usage: stack.py BYTES DIRECTORY...

The kernel has one stack, traps do not nest, and no function of it calls itself, directly or through others. So no chain of
calls needs more than all functions together, and if that fits, nothing can go wrong. The compiler writes the size of every
function's frame into the *.su files next to the objects.
"""

import sys
from pathlib import Path


def main():
    size, failed = int(sys.argv[1]), False
    for directory in map(Path, sys.argv[2:]):
        total = 0
        for path in [*directory.glob("*.kernel.su"), directory / "memory.su"]:
            for line in path.read_text().splitlines():
                where, frame, kind = line.split("\t")
                total += int(frame)
                if kind != "static":
                    print(f"FAIL {where}: the frame has no fixed size")
                    failed = True
        good = 0 < total <= size
        failed |= not good
        print(f"{'ok  ' if good else 'FAIL'} {directory}: all functions together need {total} of {size} bytes of stack")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
