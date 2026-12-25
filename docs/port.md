# The RISC-V port

`kernel/` decides who runs. It knows no registers and no clock. `port/riscv/` connects it to a machine: 32 or 64 bits from
one source, on the `virt` board of QEMU. The kernel runs in machine mode, all tasks run in user mode.

## A trap

Everything the kernel does happens in a trap, and every trap goes the same way:

```
 task in user mode
   |  ecall, interrupt, or a fault
 entry.S   swap a0 with mscratch, which points to the task's context; save all 31 registers and the pc there
   |       set mscratch to 0; switch to the kernel's only stack
 port.c    1  read the clock
   |       2  act: system call, or fault, or give the semaphore of an interrupt
   |       3  let the time pass that has gone by since the last trap: esc_advance()
   |       4  if nobody can run: set the alarm, wfi, read the clock, look at mip, and back to 3
   |       5  if the task that runs now had waited, put the result into its a0 and a1
   |       6  set the alarm to the next timer; if the task is another one, load its rights into the PMP
 entry.S   point mscratch to its context, load all registers, mret
   |
 task in user mode
```

- **No nesting.** Interrupts stay off in the kernel, also while the machine is idle: `wfi` returns when an interrupt is
  waiting even if it cannot be taken, and step 4 then looks at `mip`. So each event is one whole step, as the model checker
  assumes. A trap that finds 0 in `mscratch` comes from the kernel itself. That is a panic: it prints the cause and ends QEMU
  with status 99.
- **Calls act before time passes.** `esc_advance()` may wake a more urgent task, and the core lets calls act for
  `running`. In the other order a call would now and then act for the wrong task.
- **No periodic tick.** The alarm is set to the next timer. The core counts from the last `esc_advance()`, but a caller counts
  from now, so step 2 lengthens each timeout by the time in between, rounded up. A timeout is never too short.
  `sys_sleep_until()` takes an absolute time, so periodic tasks do not drift.
- **Stack.** The compiler reports the size of each function's frame. All of them together fit into the 2 KiB of the stack, and
  no function calls itself, so it cannot overflow. `make check-stack` checks the sum.

## Who may touch what

| From `0x8000_0000` | Task | PMP entry |
|---|---|---|
| kernel code and constants | nothing | |
| common code: all tasks, small library | read, execute | 0 and 1 |
| constants, and the configuration | read | 2 |
| kernel variables, contexts, stack | nothing | |
| memory of each task: stack below, data above | read and write its own | 3 |
| shared regions | read and write, if configured | 4 |
| a device, somewhere else | read and write, if configured | 5 |

The stack is at the low end of a task's memory and nothing a task may write to lies below it. A stack that grows too far,
even by one large step, therefore hits something forbidden. Variables outside `ESC_MEMORY()` and `ESC_SHARED()` would be of no
use to any task, so the linker script refuses them.

An application is one constant structure, `esc_config` (`user/config.h`): for each task its function, memory, priority, the
locks, semaphores and queues it may use, and the tasks it may start and stop. The kernel checks at the start that no task
gets the kernel's memory or another task's. No system call takes a pointer, so there is none to check. `tests/qemu/uart.c` is a
short example.

**Faults.** Any exception in a task other than `ecall` stops it. Its locks go to those who wait for them, who are told
(`ESC_OWNER_DIED`). Cause, address and pc are kept for a supervisor, semaphores are given if the configuration says so, and the
task starts again unless it has used up its restarts. It then clears its own memory, in user mode, at its own priority: the
time for that is its own problem and not everyone's.

**Devices.** An interrupt is claimed, its source switched off, and a semaphore given. The driver is a task with the device's
registers as its region. When it is done it switches the source on again with a system call.

## Is this the kernel that was explored?

The explorer runs the C code of the kernel on the host. On the machine it is compiled for another processor and called from
assembly by tasks and interrupts. `tests/conformance/` checks that nothing changes on the way. The structure of the kernel has
the same bytes everywhere, so both sides go through the same script and print a digest of it after every event.

On the machine, tasks in user mode make the calls of the script with `ecall`, and software and timer interrupts cause the rest,
also while it is idle. The image differs from any other in one file: the clock, which takes the time from the script. Scripts
are the shortest counterexamples the explorer found for the bugs of `catalogue/`, and random walks. With one of these bugs in
the machine's kernel only, the comparison names the event and the field:

```
FAIL rv32 B02-release-drops-too-far, 6 events: event 6 of 6, C unlocks 1: task[2].priority is 3 instead of 4; ...
```

## Can the tests fail?

`make mutants` puts faults into the port, one at a time, such as a register that is not saved, a wrong PMP entry, or time
that passes before a call acts, and the 14 bugs of `catalogue/` into the machine's kernel. The test meant for each has to fail.
On its first run this found a hole: nobody missed `x27` when it was not saved. The tasks of the register test always finished
their round before they gave the processor back, so the calling convention of C restored it for them. Now they also go to sleep
in the middle of a round.

## Costs

Instructions as a task counts them, from before the call, fault or interrupt until the next task goes on, compiled with clang 18
`-O2`. The higher number is for the case that the clock has moved on by a tick. `tests/qemu/cost.c` measures this.

| | rv32 | rv64 |
|---|---|---|
| a call that changes nothing | 260 to 354 | 249 to 335 |
| a lock that is free | 310 to 404 | 301 to 387 |
| give, until the more urgent task that waited goes on | 471 to 560 | 455 to 539 |
| yield to the next task of the same priority | 346 to 440 | 339 to 425 |
| unlock, until the more urgent task that waited goes on | 606 to 695 | 592 to 676 |
| start of a less urgent task | 425 to 519 | 416 to 502 |
| a fault, the task is started again | 576 to 670 | 566 to 652 |
| stop of a task with a lock that another waits for | 609 to 698 | 587 to 671 |
| stop of a task with 12 locks that others wait for | 2 171 to 2 260 | 2 094 to 2 178 |
| a timer ends, until its task goes on | 489 to 491 | 465 to 468 |
| 12 timers end together | 1 501 to 1 503 | 1 422 to 1 425 |
| the end of a round of the lander's supervisor, with 6 timers in the queue before its own | 1 116 to 1 218 | 1 092 to 1 189 |

Interrupts are off for nearly all of this, so whoever is released meanwhile waits that long. How long at worst depends on the
application. Each further timer that ends in the same trap adds about 90 instructions, but about 200 if a task gives up waiting
for a lock, because the priority of the lock's owner has to come down as well. Each lock that others wait for when its owner is
stopped adds about 140.

For the lander, with seven tasks and two locks, the longest way tried is this: the supervisor fails and is started again, while
three timers end and two tasks give up waiting for a lock. That takes 1 350 instructions on rv32 and 1 308 on rv64. Its analysis
takes 1 400, and the test fails if one of these ways gets longer.

No task of the lander takes a second lock. But if radiation makes one keep a lock that it should have given back, others can wait
in a chain, and then it takes longer: 1 548 instructions on rv32 in the one case tried. The analysis is for flights without
radiation and leaves that out.

The kernel's code is 11.0 KiB for rv32 and 11.2 KiB for rv64; the core is 6.6 and 6.7 KiB of that. About 75 instructions of each
trap save and load registers.

## What this does not show

- **No real board.** Only QEMU 9.2.4 was tried. Another board needs its own `virt.c`, `clock.c` and `link.ld`, and perhaps larger
  regions: QEMU protects memory in steps of 4 bytes, other processors in larger ones.
- **No timing.** QEMU counts instructions. It has no caches, no pipeline and no slow bus. The numbers above are not cycles.
- **Things QEMU cannot show to be wrong.** It drops the reservation of `lr` at every trap by itself and applies a change of the
  PMP at once, and nothing happens between the two writes with which rv32 sets the alarm. The port has the instructions that
  other processors need in these places, but no test would miss them. The `sc.w` that ends a reservation may also store on another
  processor. `make mutants` lets it do so, and the tests still pass.
- **One processor, no floating point.** Other harts are parked. A floating-point instruction is an illegal one.
- **The console is for tests.** `sys_print()` waits for the UART with interrupts off, and any task may call it.
- **The conformance test compares some runs, not all.** It says nothing about the port's arithmetic with time either, because
  its clock comes from the script; `periodic`, `timeouts`, `race` and `idle` are there for that.
