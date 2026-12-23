"""Runs an image in QEMU. Time in the machine follows the number of instructions, not the clock on the wall.

Two runs of an image are nearly always the same, but not quite always: on a busy computer, one of six runs of the same landing
took an interrupt about one instruction off, and went on a little differently from there."""

import os
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARCHS = ("rv32", "rv64")


def emulator(arch):
    """The one in the directory $QEMU, or the one that tools/fetch.sh has fetched, or one in the PATH."""
    name = f"qemu-system-riscv{arch[2:]}"
    places = [os.environ.get("QEMU", ""), Path.home() / ".cache/escapement/qemu/bin"]
    for place in filter(None, places):
        if (Path(place) / name).exists():
            return Path(place) / name
    return shutil.which(name) or name


def run(arch, image, *, words=(), files=(), given="", limit=60, shift=0):
    """Returns the exit status, None if it had to be stopped, and what the image wrote to its UART.

    words: (address, value) pairs, and files: (address, path) pairs, put into memory before the start.
    shift: an instruction takes 2 ** shift nanoseconds."""
    command = [emulator(arch), "-M", "virt", "-smp", "1", "-m", "128M", "-bios", "none", "-kernel", image]
    command += ["-display", "none", "-monitor", "none", "-serial", "stdio", "-icount", f"shift={shift},sleep=off"]
    for address, value in words:
        command += ["-device", f"loader,addr={address:#x},data={value:#x},data-len=4"]
    for address, path in files:
        command += ["-device", f"loader,addr={address:#x},file={path},force-raw=on"]
    try:
        done = subprocess.run(command, input=given.encode(), capture_output=True, timeout=limit, check=False)
    except subprocess.TimeoutExpired as stopped:
        return None, (stopped.stdout or b"").decode(errors="replace")
    return done.returncode, done.stdout.decode(errors="replace") + done.stderr.decode(errors="replace")
