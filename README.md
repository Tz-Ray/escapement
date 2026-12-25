# escapement

**[Watch two landings in the same radiation](https://tz-ray.github.io/escapement/)**

A small real-time operating system for RISC-V, written from the first instruction after reset, and an attempt to find out
whether it is right instead of hoping so. An escapement is the part of a clock that lets it move only one tooth at a time.

- **The kernel:** preemptive scheduling with fixed priorities, locks with priority inheritance that also holds when locks nest,
  semaphores, queues, timers, memory protection, and tasks that are stopped and started again when they fail. The part that
  decides who runs is 530 lines of C.
- **Every state, not some tests:** the same C code runs in a program on the host that goes through *all* states a small
  configuration can reach, and compares each step with a specification.
- **Known bugs as a yardstick:** mistakes in priority inheritance that VxWorks, FreeRTOS, Zephyr, ThreadX, RIOT and RTEMS
  really had, put into this kernel one at a time. The search finds [all 14](catalogue/README.md), each with the shortest list of
  events that shows it.
- **Deadlines worked out first, then measured:** [analysis/response.py](analysis/response.py) says how long each task can take at
  worst, and the machine is then checked against it.
- **A lander:** [flight software for a landing on Mars](demo/lander/README.md) runs on the kernel while random bits flip in the
  memory of its tasks.

![Two landers in the same radiation: the one without defences has crashed at 108 m/s, the other one is about to land. Below, when tasks failed or got stuck.](docs/images/replay.jpg)

*The same landing twice, with 100 bit flips a second in 7 KB of memory. On the left failed tasks stay
down, all but the supervisor. On the right the kernel's means are used. `demo/lander/replay.py` makes this page from two real runs.*

## Try it

On Ubuntu 24.04 (x86-64) with `clang-18`, `g++`, `make` and Python 3. Nothing has to be installed as root: the script puts QEMU
and the linker for RISC-V into `~/.cache/escapement`.

```sh
tools/fetch.sh
make -j4                          # all images for rv32 and rv64
make lander
python3 demo/lander/replay.py     # flies twice and writes build/replay.html
make check                        # everything below, some minutes
```

## How it is built

```
 user/        tasks, in user mode: system calls, start code, configuration
 --------------------------------- ecall, interrupt, fault ---------------------------------
 port/riscv/  registers, clock, memory protection, interrupts       runs only on the machine
 kernel/      who runs, who holds what, who waits for whom          runs on both
 check/       every state of small configurations; a specification  runs only on the host
```

One decision makes the rest possible. Every entry into the kernel runs to its end with interrupts off, also while the machine is
idle. So one event is one function call, and between two events the kernel is a plain structure without pointers that can be
copied, compared and stored. The explorer on the host drives exactly the functions that the trap handler calls. The price is a
longer wait for whoever is released during a kernel call: about 700 instructions at worst, and that is part of the analysis.

An application is one constant structure that says which memory, locks, semaphores and queues each task may use, and which other
tasks it may stop. No system call takes a pointer. [docs/port.md](docs/port.md) describes traps, memory protection and what the calls cost.

## What was checked, and how

| Question | Answer |
|---|---|
| Does the kernel do what the specification says? | In all 772 152 states with three tasks, two locks and a semaphore, for all calls, timeouts, changes of priority, and stops: `make check-explorer`. Also in all 29 779 440 states with four tasks and three locks, without sleeping and yielding: `make explore-large` |
| Would the search notice mistakes? | It finds all 14 [known bugs](catalogue/README.md). Of 371 small changes to the kernel, 7 do not compile and 349 are noticed. The other 15 are harmless, each for a [written reason](check/mutants-harmless.txt). `make mutants-kernel` |
| Is the kernel on the machine the same? | [Conformance](docs/port.md#is-this-the-kernel-that-was-explored): scripts and random walks run on both, and all bytes of the kernel's state agree after each of 40 148 events. `make check-conformance` |
| Does the port keep its promises? | 13 programs test themselves in QEMU, on rv32 and rv64 and with several seeds: registers, memory protection, timers, restarts, idling. `make check-qemu` |
| Would these tests notice? | 41 faults put into the port and the kernel, all noticed. `make mutants` |
| Do deadlines hold? | [Yes](demo/lander/README.md#are-the-times-right), and no task took longer than the analysis allows at any of four speeds. `make check-lander` |

## What this is not

- **Not a proof.** All states of a *small* configuration is a strong test, but says nothing certain about 16 tasks. seL4 and
  CertiKOS prove far more. [docs/research.md](docs/research.md) compares.
- **Not on a real board yet.** Only QEMU, which counts instructions. Real processors have caches, pipelines and slow buses,
  so none of the times here are cycles.
- **One processor, no floating point, no dynamic memory.** By choice.
- **The specification and the kernel have the same author.** A misunderstanding could be in both. That is why
  the search is also run without the specification, with properties alone, and still finds 11 of the 14 known bugs.

## Where to look

| | |
|---|---|
| [kernel/escapement.c](kernel/escapement.c) | the scheduler, inheritance, locks |
| [check/spec.hpp](check/spec.hpp), [check/view.hpp](check/view.hpp) | the specification, and the properties |
| [port/riscv/entry.S](port/riscv/entry.S), [port/riscv/port.c](port/riscv/port.c) | a trap from beginning to end |
| [tests/qemu/uart.c](tests/qemu/uart.c) | a short application: a driver as a task |
| [docs/research.md](docs/research.md) | the bugs of other kernels, with sources |

[MIT license](LICENSE)
