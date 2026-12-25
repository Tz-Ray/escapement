# Research notes

Background for a small preemptive kernel in C and RISC-V assembly whose
scheduler and locks are explored by a model checker over the same source.
Compiled December 2026.

How to read this:

- Every claim carries the URL it came from. Unmarked claims were read on that page.
- **[snippet]**: seen only in a search-engine summary, page not opened.
- **[inferred]**: our own reasoning or code reading, not stated by the source.
- **[unverified]**: could not be confirmed. Do not rely on it.
- In scenarios, H, M, L are high, medium and low priority tasks. "Boost" means
  raising a lock holder's priority by inheritance.

## 1. Real bugs, written as regression scenarios

### 1.1 Inheritance missing altogether

**B1. Mars Pathfinder (VxWorks).** Three tasks matter: a high-priority bus
scheduler, a fairly high bus-distribution task, a low-priority weather task,
plus medium tasks in between.

1. L calls `select()`, which takes an internal mutex created without the
   inheritance option.
2. L is preempted before releasing it, and medium tasks run.
3. The distribution task wakes and blocks on that mutex. Medium tasks keep running.
4. The scheduler task wakes for the next 8 Hz cycle, sees that distribution has
   not finished, and resets the spacecraft.

Found by replaying the activity on a ground copy with event tracing. Fixed by
turning on the inheritance option for those mutexes. The symptom had been seen
before landing but not explained.
<https://www.cs.unc.edu/~anderson/teach/comp790/papers/mars_pathfinder_long_version.html>

Lesson: locks hidden inside kernel services need the same policy as user locks.

### 1.2 Dropping the boost wrongly

**B2. Nested release drops too far (Zephyr).** Numbers are Zephyr priorities,
lower is more urgent.

1. L (10) locks A, then B.
2. H (5) blocks on A. L is boosted to 5.
3. L unlocks B. L drops to 10 while still holding A.
4. Any task between 5 and 10 now starves H.

Fixed by keeping a list of held mutexes per thread and recomputing from the
waiters of every lock still held.
<https://github.com/zephyrproject-rtos/zephyr/pull/113440>. An older issue speaks
of priorities and several mutexes in general, but not of this fault:
<https://github.com/zephyrproject-rtos/zephyr/issues/47942>

**B3. Same fault in RTEMS, found by model checking.** L takes m0 then m1; H
blocks on m0 and boosts L; M becomes ready; L releases m1 and returns to its
saved low priority; M preempts. Detected with a Java model of the RTEMS lock
code under Java Pathfinder: 3 threads, 3 locks each, up to about 93.6 million states.
<https://people.kth.se/~artho/papers/gadia-2016.pdf>

**B4. Boost kept too long (RTEMS, older versions).** L holds a file-system
mutex, then takes the allocator mutex. H blocks on the allocator. L releases the
allocator but stays boosted through long file-system work, because priority was
restored only when the last mutex was released. The ticket also lists good
requirements for a correct design.
<https://lists.rtems.org/pipermail/bugs/2015-September/006134.html>.
Current documentation says updates are immediate and recursive:
<https://docs.rtems.org/docs/main/c-user/key_concepts.html>

**B5. FreeRTOS keeps the boost while any other mutex is held.** Holding an
unrelated second mutex means giving the contended one neither lowers the giver
nor switches to the waiter. <https://github.com/FreeRTOS/FreeRTOS/issues/1168>

### 1.3 Chains and nested locks

**B6. No propagation in µC/OS-II.** Its mutex lifts the owner to a per-mutex
priority. Priorities rise in the order D < C < S2 < B < A < S1.

1. D takes S2. C preempts, takes S1, then blocks on S2; D is lifted to S2's level.
2. A wakes and blocks on S1; C is lifted to S1's level, but C is itself blocked.
3. B becomes ready. B outranks D, owns nothing, and can run for ever while A waits.

Found while attempting a Coq proof of inversion freedom; the theorem was proved
only for non-nested use. Figure 27 of
<https://brightfu.github.io/research/certiucos/paper-tr.pdf>

**B7. ThreadX does not propagate past the first owner by default.** Chain
inheritance is an opt-in setting, merged 2026-11-25.
<https://github.com/eclipse-threadx/threadx/pull/808>

### 1.4 Timeouts on lock waits

**B8. Boost survives the departed waiter (ThreadX, FreeRTOS, Zephyr).**

1. L holds M. H blocks on M with a timeout; L is boosted.
2. H times out (or is aborted or deleted).
3. L keeps H's priority until it releases M.

ThreadX: <https://github.com/eclipse-threadx/threadx/pull/807>, merged
2026-11-24. FreeRTOS improved this after V9:
<https://raw.githubusercontent.com/FreeRTOS/FreeRTOS-Kernel/main/History.txt>.
Zephyr had a variant where the owner was lowered only once the *waiter* ran
again; if it could not run, the owner stayed boosted. The fix lowers the owner
from the timeout handler:
<https://github.com/zephyrproject-rtos/zephyr/commit/2f036e965a8340eadbaddbfa750aa904eeefa916>

**B9. Timeout races with unlock (Zephyr crash).**

1. L locks A. H blocks on A with a timeout.
2. The timer fires and removes H from the wait queue. H has not run yet.
3. L unlocks A, finds no waiter, clears the owner.
4. H runs its timeout path and dereferences the null owner.

<https://github.com/zephyrproject-rtos/zephyr/issues/48056>

**B10. Ready bitmap damaged on timeout (FreeRTOS).** Affects ports using the
bitmap-based task selection.

1. L holds M and is ready. H, alone at its level, blocks on M with a timeout.
2. L is raised and becomes the only ready task at H's level.
3. H times out and L is lowered. The code cleared the ready bit of the *new*
   priority instead of the one just emptied.
4. The bitmap now claims a level whose list is empty.

Found by reading the code. Fix merged 2025-12-31.
<https://github.com/FreeRTOS/FreeRTOS-Kernel/issues/1337>,
<https://github.com/FreeRTOS/FreeRTOS-Kernel/pull/1338>

**B11. Follow-up faults in the Zephyr rewrite.** Stale "waiting on" pointer
after a timeout gives a false deadlock report; an unlock that lowers priority
with no waiters left did not reschedule; a timeout at the end of a chain did not
lower the deeper owners. Open when read.
<https://github.com/zephyrproject-rtos/zephyr/pull/120716>

### 1.5 Hand-off and ownership

**B12. Two owners at once (Zephyr).**

1. A begins to unlock: the lock count becomes 0.
2. A lowers its own priority, which reschedules in the middle of the unlock.
3. B runs, sees count 0, and takes the mutex.
4. A resumes and hands the mutex to queued waiter C. B and C both own it.

Found by a RISC-V soft-core team running the philosophers sample.
<https://github.com/zephyrproject-rtos/zephyr/issues/11798>

**B13. Stale owner after hand-off (RIOT).** L (5) locks; M (4) blocks and boosts
L; L unlocks and the mutex passes to M, but the owner field still names L; H (3)
blocks and boosts L instead of M. Open when read.
<https://github.com/RIOT-OS/RIOT/issues/21268>

Two more faults look possible in the same file **[inferred, untested]**:
cancelling a wait does not lower the owner, and unlock restores the priority
saved at lock time whatever else is held.
<https://raw.githubusercontent.com/RIOT-OS/RIOT/master/core/mutex.c>

**B14. Unlock was not a scheduling point (Zephyr).** A higher-priority waiter
became ready but did not run until something else rescheduled.
<https://github.com/zephyrproject-rtos/zephyr/issues/20802>

**B15. Prioritise-then-signal is not atomic (ThreadX).** A thread moves the
highest waiter to the front of a semaphore queue; an interrupt does the same and
signals; the thread's own signal then wakes the wrong waiter.
<https://github.com/eclipse-threadx/threadx/issues/507>

### 1.6 Priority changes while blocked or boosted

**B16. Wait queue not re-sorted (FreeRTOS).**

1. L holds M and is blocked on queue Q, behind X.
2. H blocks on M, so L inherits H's priority.
3. A message arrives on Q. X is woken, although L now outranks it.

The code changed the sort key in place without moving the entry. Found during a
VCC refinement proof; `vTaskPrioritySet` had the same fault.
<https://www.csa.iisc.ac.in/~deepakd/FreeRTOS/bugs/bugs.pdf>,
<https://eprints.whiterose.ac.uk/94516/1/refinement_based_verification.pdf>.
Current source still changes the key without re-inserting **[inferred from code]**:
<https://raw.githubusercontent.com/FreeRTOS/FreeRTOS-Kernel/main/tasks.c>

**B17. Base-priority change lost or boost lost (Zephyr).** A holds a mutex and is
boosted by B; C sets A's priority to X; A unlocks and returns to the *old*
priority. Closed as out of scope, because the documentation warns of it:
<https://github.com/zephyrproject-rtos/zephyr/issues/3814>. A later
open change addresses set-priority overwriting the boost:
<https://github.com/zephyrproject-rtos/zephyr/pull/125724>

**B18. Switch timing differs by port (RIOT on AVR).** The inheritance test
failed there. The reported cause, code that assumed a priority change never
switches immediately, is **[snippet]**.
<https://github.com/RIOT-OS/RIOT/issues/18545>

### 1.7 Scheduling and protection

**B19. Task loses its whole time slice (FreeRTOS, Cortex-M4).** The tick becomes
pending while the context-switch handler is choosing a task. The tick handler
runs before the chosen task executes anything and treats its slice as used. A
SPIN model found it; it was then reproduced on a board.
<https://ar5iv.labs.arxiv.org/html/2205.07480>

**B20. Other FreeRTOS findings from the same verification work.** Suspending and
resuming a delayed or blocked task made it ready early; at start-up the most
recently created of equal-priority tasks ran first.
<https://www.csa.iisc.ac.in/~deepakd/FreeRTOS/bugs/bugs.pdf>

**B21. Protection faults for milestone 3.**

- Zephyr RISC-V: stack-guard and user-mode setup both wrote PMP entries from the
  same starting index, so the guard was overwritten.
  <https://github.com/zephyrproject-rtos/zephyr/issues/69313>
- Tock on ARM: the switch to a process forgot to drop privilege, bypassing the
  MPU; rounding let a process region overlap kernel memory; an unchecked size
  underflowed. Found by verification with Flux.
  <https://css.csail.mit.edu/6.858/2026/readings/ticktock.pdf>

**Uncertain.** NuttX fixed boost restoration in
<https://github.com/apache/nuttx/pull/6318>; the interleaving was not read.
SPIN rediscovering a time-partitioning bug in Honeywell's DEOS is **[snippet]**:
<https://www.doi.org/10.1145/337180.337364>

## 2. Correct inheritance rules

### 2.1 The rule

`eff(T) = max( base(T), eff(W) for every waiter W on every lock T holds )`

Exact definition with a worked example, and the two common approximations:
<https://cflmark.nms.kcl.ac.uk/hg/pip/raw-file/tip/Literature/disinheritance.pdf>

| Strategy on release | Effect | Seen in |
|---|---|---|
| Recompute from locks still held | Exact | RTEMS 5.1+, current Zephyr |
| Restore priority saved at lock time | Wrong: drops too early | old Zephyr, old RTEMS model |
| Stay boosted until the last lock is released | Late but never early | VxWorks 5.5, FreeRTOS |

Sources: VxWorks <https://bitsavers.org/pdf/windRiver/VxWorks-5.5/reference/semMLib.html>;
Zephyr <https://raw.githubusercontent.com/zephyrproject-rtos/zephyr/main/kernel/mutex.c>;
others in section 1.

An Isabelle proof shows that the originally published "return to the previous
priority" rule is wrong, that taking the maximum of remaining waiters is right,
and that a chain walk may stop as soon as a priority does not change.
<https://link.springer.com/article/10.1007/s10817-019-09511-5>

### 2.2 Where implementations differ

- **Chains.** POSIX requires recursive propagation:
  <https://www.man7.org/linux/man-pages/man3/pthread_mutexattr_getprotocol.3p.html>.
  Zephyr caps the walk at 16 hops. FreeRTOS does not propagate **[inferred from code]**.
- **Timeouts.** Linux re-evaluates and walks the chain downwards as well as up:
  <https://docs.kernel.org/locking/rt-mutex-design.html>. FreeRTOS lowers after a
  timeout only when exactly one mutex is held (code comment in `tasks.c`).
- **Queue position.** POSIX says a holder is not moved to the tail of its
  priority level when inheritance changes its priority.
- **Base change while boosted.** Must take effect at once if it raises the
  effective priority, and must be remembered if it does not (RTEMS ticket, B4).

### 2.3 Simplifications

Sound on one core **[inferred, except where cited]**:

1. One global critical section around every kernel operation.
2. Recompute from scratch by scanning held locks. No incremental bookkeeping.
3. Walk the chain in a loop, stopping when nothing changes (proved, above).
4. Keep `base` and `eff` as separate fields. Only one function writes `eff`.
5. Whenever a blocked task's `eff` changes, remove and re-insert it.
6. The canceller (timeout, delete, abort) repairs the chain, not the waiter.
7. Hand ownership directly to the top waiter inside the critical section.
8. Every unlock and every drop in priority is a scheduling point.
9. Staying boosted until the last release is safe for exclusion, but enlarges
   the blocking term in section 6.

Not sound: restoring a saved priority; boosting only the direct owner when
nesting is allowed; changing a sort key in place.

Inheritance does not prevent deadlock and allows several blockings per job.
Ceiling protocols avoid both, at the cost of knowing each lock's users in
advance. <https://www.math.unipd.it/~tullio/RTS/2011/L05.pdf>

## 3. QEMU `virt` for bare metal

Read in QEMU master (11.2.50) and v8.2.2; the addresses below are the same in both.

### 3.1 Memory map

<https://raw.githubusercontent.com/qemu/qemu/master/hw/riscv/virt.c>

| Device | Base | Notes |
|---|---|---|
| Boot ROM | `0x0000_1000` | reset vector |
| Test finisher | `0x0010_0000` | exit with status |
| RTC | `0x0010_1000` | goldfish |
| CLINT | `0x0200_0000` | size `0x10000` |
| PLIC | `0x0C00_0000` | |
| UART0 | `0x1000_0000` | NS16550A, IRQ 10 |
| virtio-mmio | `0x1000_1000` | 8 slots, IRQ 1 to 8 |
| Flash | `0x2000_0000` | |
| RAM | `0x8000_0000` | |

### 3.2 Timer

`msip` for hart 0 at `0x0200_0000`; `mtimecmp` for hart 0 at `0x0200_4000`, plus
8 per hart; `mtime` at `0x0200_BFF8`; 10 MHz, so 100 ns per tick.
<https://raw.githubusercontent.com/qemu/qemu/master/include/hw/intc/riscv_aclint.h>

`mtime` follows QEMU's virtual clock, and writing a compare value already in the
past raises the interrupt at once.
<https://raw.githubusercontent.com/qemu/qemu/master/hw/intc/riscv_aclint.c>

`-M virt,aclint=on` swaps the SiFive CLINT for ACLINT devices (TCG only).
<https://raw.githubusercontent.com/qemu/qemu/master/docs/system/riscv/virt.rst>

### 3.3 PLIC

96 sources, priorities 0 to 7. Each hart has an M context then an S context, so
hart 0 M-mode is context 0.
<https://raw.githubusercontent.com/qemu/qemu/master/include/hw/riscv/virt.h>,
<https://raw.githubusercontent.com/riscv/riscv-plic-spec/master/riscv-plic.adoc>

| Register, hart 0 M-mode | Address |
|---|---|
| Priority of source n | `0x0C00_0000 + 4n` (UART: `0x0C00_0028`) |
| Pending bits | `0x0C00_1000` |
| Enable bits | `0x0C00_2000` |
| Threshold | `0x0C20_0000` |
| Claim and complete | `0x0C20_0004` |

### 3.4 Exiting with a status

Write a 32-bit word to `0x0010_0000`:

| Value | Meaning |
|---|---|
| `0x5555` | pass, exit status 0 |
| `(code << 16) \| 0x3333` | fail with `code` |
| `0x7777` | reset |

<https://raw.githubusercontent.com/qemu/qemu/master/hw/misc/sifive_test.c>

**Trap:** a fail write with code 0 exits with status 0, because the default panic
action is "shutdown", not "exit-failure". Always use a nonzero code, and keep it
in 1 to 255 since the host keeps 8 bits.
<https://raw.githubusercontent.com/qemu/qemu/master/system/runstate.c>,
<https://raw.githubusercontent.com/qemu/qemu/master/system/runstate-action.c>

### 3.5 Boot and command line

With `-bios none` the machine starts in M-mode and the boot ROM jumps to
`0x8000_0000`. The ELF entry point is not used, so the reset code must be linked
first at that address. `a0` holds the hart id and `a1` the device tree address
(`virt.c`, `virt.rst`).

```
qemu-system-riscv64 -M virt -smp 1 -m 128M -bios none \
  -display none -monitor none -serial stdio \
  -icount shift=0,sleep=off -kernel kernel.elf
```

Use `qemu-system-riscv32` for 32-bit. `tests/machine.py` starts it like this.

### 3.6 PMP

16 regions with 4-byte granularity by default. If PMP exists and nothing
matches, U-mode access is refused, so at least one entry must be set before the
first `mret` to U-mode. An access only partly inside an entry fails.
<https://raw.githubusercontent.com/qemu/qemu/master/target/riscv/tcg/pmp.c>

### 3.7 Deterministic timing with `-icount`

<https://raw.githubusercontent.com/qemu/qemu/master/docs/devel/tcg-icount.rst>,
<https://raw.githubusercontent.com/qemu/qemu/master/qemu-options.hx>

- `shift=N` makes one instruction take 2^N ns. With `shift=0`, 100 instructions
  pass per `mtime` tick **[inferred]**.
- Timers expire at an exact instruction count, so runs repeat exactly. (Found later:
  nearly always. One of six runs of the same landing differed on a busy computer.)
- `sleep=off` jumps to the next timer when the CPU sleeps in `wfi`.
- It is **not** cycle accurate: no cache, pipeline or bus model. Report latencies
  as instruction counts, never as hardware timing.
- TCG only, and not with multi-threaded TCG.
- Serial or network input breaks repeatability unless recorded and replayed:
  `-icount shift=0,rr=record,rrfile=run.bin`, then `rr=replay`.
  <https://raw.githubusercontent.com/qemu/qemu/master/docs/system/replay.rst>

For randomised interrupts, derive `mtimecmp` from a seed compiled in or passed at
start, so that any failure can be repeated from its seed **[inferred]**.

## 4. RISC-V details

Privileged specification, machine level:
<https://raw.githubusercontent.com/riscv/riscv-isa-manual/main/src/priv/machine.adoc>

**Trap entry.** Hardware saves the PC in `mepc`, sets `mcause` (top bit set for
interrupts), copies `MIE` to `MPIE`, clears `MIE`, stores the old mode in `MPP`.
There is one level of saving, so save `mepc` and `mstatus` before re-enabling
interrupts.

**Trap exit.** `mret` restores `MIE` from `MPIE`, returns to the mode in `MPP`,
sets `MPIE`, resets `MPP` to the least privileged mode. After an `ecall`, `mepc`
points at the `ecall` itself, so software must add 4.

**mscratch.** Keep a pointer to the kernel context there and swap it with a
register using `csrrw` as the first instruction.

**Interrupts and U-mode.** While in U-mode, machine interrupts are enabled
whatever `MIE` says. A user task therefore cannot mask the timer. Good for
containment, but user code cannot build critical sections that way.

**Vectored mode.** `mtvec` bits 1:0 are 0 for direct, 1 for vectored. Interrupts
go to `BASE + 4 × cause`, exceptions to `BASE`. Causes: software 3, timer 7,
external 11. Taken in the order external, software, timer.

**Timer.** The pending bit clears when `mtimecmp` is written with a later value.
It may stay visible briefly, so tolerate one spurious interrupt. On RV32 write
the low word as all ones, then the high word, then the low word.

**Lazy FP.** `mstatus.FS` is Off, Initial, Clean or Dirty. FP instructions trap
when Off. Either save only when Dirty, or set Off at each switch and save on the
first trap. The second leaves one task's values in registers while another runs,
and adds an ownership state to verify. Start with "save if Dirty" **[inferred]**.

**PMP encoding.** `pmpaddr` holds the address shifted right by 2. In the config
byte, R, W, X are bits 0 to 2, A is bits 4:3 (0 off, 1 TOR, 2 NA4, 3 NAPOT), L is
bit 7.

- NAPOT, size a power of two and at least 8, base aligned to it:
  `pmpaddr = (base >> 2) | ((size >> 3) - 1)`
- TOR: entry i covers `[pmpaddr[i-1], pmpaddr[i])`; entry 0 starts at address 0.
- The lowest-numbered matching entry decides, and must cover every byte.
- L also applies the entry to M-mode, and stays set until reset.
- W without R is reserved. RV64 has only even-numbered config registers.

**Also.** Do a dummy `sc` on context switch, because `mret` may leave a
reservation in place. `wfi` may act as a no-op, so loop around it. The stack must
be 16-byte aligned at calls:
<https://raw.githubusercontent.com/riscv-non-isa/riscv-elf-psabi-doc/master/riscv-cc.adoc>

## 5. Model-checking the real C code

| Approach | Strength | Limit here |
|---|---|---|
| CBMC | Checks real C for all inputs up to a bound; memory safety, overflow | Loops unwound to a bound; long schedules get expensive |
| GenMC | Explores each execution once; weak memory; symmetry reduction | Runs pthread-style programs; aimed at multicore memory models |
| Nidhugg | Same family; several memory models | Needs pthreads and deterministic threads |
| CHESS-style search | Real code; fewest preemptions first | Built for user-mode threads |
| SPIN with embedded C | Mature state store; LTL properties | C state must be declared for tracking; glue model to maintain |
| Kernel core compiled for the host, own explorer | Same source, exact interrupt semantics, readable traces | Must be written and itself tested |

Sources: CBMC <https://www.cprover.org/cbmc/>, used by FreeRTOS for memory-safety
proofs <https://raw.githubusercontent.com/FreeRTOS/FreeRTOS/main/FreeRTOS/Test/CBMC/README.md>;
GenMC <https://plv.mpi-sws.org/genmc/>;
Nidhugg <https://raw.githubusercontent.com/nidhugg/nidhugg/master/README>;
context bounding <https://www.cs.columbia.edu/~junfeng/08fa-e6998/sched/readings/context-bounding.pdf>;
SPIN <https://people.irisa.fr/Nicolas.Markey/PDF/Papers/spin2004-HJ.pdf> and
<https://www.cefns.nau.edu/~adg326/vmcai08.pdf>;
dynamic partial-order reduction <https://users.soe.ucsc.edu/~cormac/papers/popl05.pdf>.
Entries in the "limit" column are partly our judgement.

Useful results:

- Context bounding found 9 previously unknown bugs, each needing at most 2
  preemptions, and for a fixed bound the number of schedules is polynomial in
  the length of the run (same paper).
- Threads allow a superset of what interrupts allow, so treating handlers as
  threads gives false alarms. Partial-order arguments can skip interrupt points
  that touch nothing shared.
  <https://past.date-conference.com/proceedings-archive/2015/pdf/0360.pdf>
- Reducing where handlers must be tried preserved branching-time properties:
  <https://publications.embedded.rwth-aachen.de/file/3k>

### Recommendation

Compile the kernel core for the host behind a very small port layer, and drive
it with our own explicit-state explorer. **[Our judgement]**

- **Why it fits.** On one core, kernel code inside a critical section is atomic.
  The only choices are which system call the running task makes, and whether an
  interrupt or timeout arrives at each point where interrupts are enabled. Weak
  memory, the hard part GenMC and Nidhugg solve, does not arise.
- **Store states, do not only replay.** Keep all kernel state in one copyable
  struct with indices instead of pointers. Hash it, prune repeats, and sort
  identical tasks and locks into a canonical order. This handles loops, which
  stateless search does not.
- **Store time as remaining ticks**, not absolute time, or states never repeat.
- **Search breadth first**, so the first counterexample is the shortest. For
  large configurations bound the number of preemptions.
- **Check after every step:** the rule in 2.1 against an independent, naive
  implementation; running task is the highest ready one; one owner per lock;
  bitmap matches lists; queues sorted; no lost wake-ups.
- **Seed known bugs.** Re-introduce B2, B8, B9, B10, B12, B13 and B16 behind test
  switches and require the explorer to find each. This tests the checker.
- **Reduction second.** Add partial-order reduction only if stored states are not
  enough, and compare results with it on and off.

**CBMC as a complement** for list and bitmap code, PMP encoding and response-time
arithmetic.

**Not covered:** the assembly trap path, compiler errors, real interrupt timing,
and anything outside the explored configurations. A critical section missing by
mistake is visible only if the host port offers an interrupt at every point where
interrupts are really enabled, so the port must count enables and disables
instead of assuming atomicity.

## 6. Response-time analysis

### 6.1 Formulas

`hp(i)` is the set of higher-priority tasks. Iterate from a start value until
nothing changes.

| Purpose | Formula |
|---|---|
| Basic, with blocking | `R = C_i + B_i + Σ_hp ceil(R / T_j) · C_j` |
| Release jitter | `w = C_i + B_i + Σ_hp ceil((w + J_j) / T_j) · C_j`, `R = J_i + w` |
| Context switch | `R = CS1 + C_i + B_i + Σ_hp ceil(R / T_j) · (CS1 + C_j + CS2)` |
| Blocking, inheritance | `B_i = Σ_k usage(k,i) · CS(k)` |
| Blocking, ceiling | `B_i = max_k usage(k,i) · CS(k)` |

`usage(k,i)` is 1 when lock k is used by a task below i and by a task at or above
i. `CS1` and `CS2` are the costs of switching to and away from a task.

- Basic, jitter and tick: <https://www.math.unipd.it/~tullio/RTS/2009/ABRTW-1993.pdf>
- Context switch: <https://homes.cs.aau.dk/~adavid/teaching/TSW-10/14-lect14-chap11.pdf>
- Blocking: <https://www.math.unipd.it/~tullio/RTS/2011/L06.pdf>

**Tick overhead.** Model the tick as the highest-priority task with its own C and
T. A task released by the tick after an asynchronous event has jitter of up to
one tick; periods that are multiples of the tick have none (first source above).
Per-job queue costs are discussed in <https://www.math.unipd.it/~tullio/RTS/2011/L07.pdf>.

**Longest interrupt-off section.** Add it to B, with two context switches per job:
<https://my.eng.utah.edu/~cs5785/slides-f10/24-1up.pdf>

**Timer interrupts of less urgent tasks.** Not in these formulas. This kernel sets
a timer for whoever wakes next, so a less urgent task interrupts a more urgent one
for a moment each time it is released. `analysis/response.py` adds that
**[inferred]**, and `tests/bound.py` shows that it is needed.

**Caution.** The inheritance bound counts each critical section once and assumes
outermost sections **[inferred]**. With nested locks, compute transitive blocking
explicitly or forbid nesting in analysed task sets.

### 6.2 Worked examples to use as tests

Highest priority first. Each was recomputed with an independent script, and the
results agree with the source unless stated.

**E1.** (T, C) = (7,3), (12,3), (20,5). R = **3, 6, 20**. Iterates for the third:
5, 11, 14, 17, 20, 20. <https://www.math.unipd.it/~tullio/RTS/2011/L04.pdf>

**E2.** (T, C) = (20,5), (40,10), (80,40). R = **5, 15, 80**, at exactly 100 %
utilisation. Same source.

**E3, blocking.** (T, C, D) = (4,1,4), (5,1.8,5), (20,5,20); the lowest task has a
1.1 non-preemptable section. R = **2.1, 3.9, 14.4**.
<https://www.math.unipd.it/~tullio/RTS/2011/L07.pdf>

**E4.** (C, T, D) = (1,50,4), (2,9,6), (5,20,12). R of the third = **8**. With the
first C raised to 3 it is **12**. ABRTW 1993, Table 1.

**E5, jitter.** Task 1: C 3, T 12, D 8, J 4. Task 2: C 6, T 20, D 10. R of task 2 =
**9** without jitter, **12** with it, which misses the deadline. With C 5 it is
**8** without jitter. ABRTW 1993, Table 2.

**E6, avionics case study with tick task.** ABRTW 1993, Table 3, microseconds.

| # | C | T | B | J | R |
|---|---|---|---|---|---|
| 1 | 51 | 1000 | 0 | 0 | 51 |
| 2 | 3000 | 200000 | 300 | 0 | 3504 |
| 3 | 2000 | 25000 | 600 | 0 | 5906 |
| 4 | 5000 | 25000 | 900 | 0 | 11512 |
| 5 | 1000 | 40000 | 1350 | 0 | 13064 |
| 6 | 3000 | 50000 | 1350 | 0 | 16217 |
| 7 | 5000 | 50000 | 750 | 0 | 20821 |
| 8 | 8000 | 59000 | 750 | 0 | 36637 |
| 9 | 9000 | 80000 | 1350 | 0 | 47798 |
| 10 | 2000 | 80000 | 450 | 0 | 48949 |
| 11 | 5000 | 100000 | 1050 | 0 | see below |
| 12 | 1000 | 200000 | 450 | 1000 | see below |
| 13 | 3000 | 200000 | 450 | 0 | 140641 |
| 14 | 1000 | 200000 | 450 | 0 | 141692 |
| 15 | 1000 | 200000 | 1350 | 0 | 143694 |
| 16 | 3000 | 200000 | 0 | 0 | 145446 |
| 17 | 1000 | 1000000 | 0 | 0 | 146497 |
| 18 | 1000 | 1000000 | 0 | 0 | 147548 |

Sixteen of eighteen rows reproduce exactly. Rows 11 and 12 do not:

- The paper prints 115966 and 137488. The least solutions from the printed inputs
  are 99150 and 99550.
- 137488 *is* a solution for row 12, but not the smallest. Starting the iteration
  from the paper's row 11 value gives exactly 137488.
- Row 11 is unexplained. The inputs were read from extracted PDF text and not
  checked against a page image **[unverified]**.

Use the sixteen rows as tests. Use row 12 as a second test, that the solver starts
from a true lower bound: starting too high converges to a wrong, larger answer.

**E7, non-preemptive caution.** CAN messages, (T, D, C) in ms: (2.5, 2.5, 1),
(3.5, 3.25, 1), (3.5, 3.25, 1). The third has a true worst case of **3.5 ms**, in
its *second* instance; the older analysis gave 3 ms. Non-preemptive sections at
the end of a job need the whole busy period checked.
<https://link.springer.com/article/10.1007/s11241-007-9012-7>

## 7. Prior art

| System | What is assured | Gap relevant here |
|---|---|---|
| seL4 | Proof from specification to C; RISC-V 64-bit, no FPU. C-level proof for the real-time (MCS) variant done for RISC-V | Multicore unverified; boot code, caches and TLB assumed |
| RT-CertiKOS | Proof of preemptive scheduling with temporal isolation, down to assembly | Time in whole slots; switch cost and interrupt latency assumed negligible |
| eChronos | Isabelle model with interrupts on during scheduling; running task is always highest runnable | Scheduling proof is on an abstract model |
| µC/OS-II in Coq | Scheduler, interrupts, queues, mutexes | Inversion freedom only without nested mutexes |
| RefinedProsa | Links verified C to verified response-time analysis | Non-preemptive, interrupt-free scheduler |
| TickTock (Tock) | Process isolation, ARMv7-M and some RISC-V | Not about locks or timing |
| Hubris | Isolated tasks, supervisor restarts components | Restart design, not verified; avoids inversion by rules on messaging |
| RTEMS | SPIN models generate tests | Separate models, not the C source |
| Zephyr `native_sim` | Runs the kernel deterministically on a host | One schedule per run, no exploration **[inferred]** |
| OSEK generators | Generated system's state graph explored and compared with a checked model | Static configurations only |

Sources in order:
<https://raw.githubusercontent.com/seL4/seL4/master/CAVEATS.md>;
<https://cs.yale.edu/flint/certikos/publications/rtcertikos.pdf>;
<https://arxiv.org/abs/1511.04170> and
<https://www.trustworthy.systems/publications/full_text/Andronick_17_2.pdf>;
<https://brightfu.github.io/research/certiucos/paper.pdf>;
<https://plv.mpi-sws.org/refinedprosa/>;
<https://css.csail.mit.edu/6.858/2026/readings/ticktock.pdf>;
<https://hubris.oxide.computer/reference/>;
<https://docs.rtems.org/docs/6.2/eng/fv/approaches.html>;
<https://docs.zephyrproject.org/latest/boards/native/native_sim/doc/index.html>;
<https://cs.utexas.edu/~hunt/FMCAD/FMCAD17/preprints/s9p1.pdf>.

Related testing work: SimTester forces interrupts at chosen points on a virtual
platform <https://www.cl.cam.ac.uk/research/srg/netos/vee_2012/papers/p51.pdf>.
Random interrupt testing on TinyOS showed that naive random firing causes false
failures <https://www.cecs.uci.edu/~papers/emsoft0405/docs05/p290.pdf>. CBMC and
ESBMC applied to the TOPPERS/ASP3 kernel **[snippet]**:
<https://www.preprints.org/manuscript/202608.2315>

### What this project can honestly offer

It cannot compete on assurance. seL4 and CertiKOS prove far more; exhaustive
search of small configurations is weaker than proof. Kernels with inheritance,
isolation, or restartable tasks also exist already.

What we did not find in one small, readable system (a limited search, not proof
of absence):

1. Exhaustive exploration of the *shipping* C lock code with nesting, timeouts
   and priority changes together. Section 1 shows mature kernels still getting
   this combination wrong in 2025 and 2026.
2. A public, executable catalogue of historical inheritance bugs, each found
   automatically when re-introduced.
3. A counterexample from the explorer replayed as a schedule in QEMU, tying the
   host model to the real binary.
4. Response-time bounds checked against measured worst cases from the same build.

The second is probably the most useful to other people and the easiest to defend.

## 8. Toolchain on Ubuntu 24.04 without root

`tools/fetch.sh` fetches the recommended emulator and linker, checks their hashes,
and every image and test here uses them. The alternatives were not downloaded or
run. Sizes and hashes were read from release data on 2026-12-23.

### Recommended route

**Compiler: Ubuntu's clang 18 plus `lld`.** Stock clang 18.1.3 lists `riscv32` and
`riscv64` as targets. A trial compile containing a CSR instruction produced valid
object files for both `rv64imac_zicsr`/`lp64` and `rv32imac_zicsr`/`ilp32`
(checked locally). The linker is a separate package, `lld-18`, about 1.4 MB:
<https://packages.ubuntu.com/noble/lld-18>

```
apt-get download lld-18          # no root needed
dpkg -x lld-18_*.deb tools/lld   # unpack into the project
```

`lld-18` depends on `libllvm18` (package index), which an installed clang 18
already brings in. It runs from an unpacked directory.
Freestanding builds get no `libgcc`, so supply `memcpy` and `memset`, and avoid
64-bit division on RV32 **[inferred]**.

**Emulator: xPack QEMU RISC-V 9.2.4-1.** One 34.7 MB archive with both 32- and
64-bit system emulators.
<https://github.com/xpack-dev-tools/qemu-riscv-xpack/releases/tag/v9.2.4-1>

- File: `xpack-qemu-riscv-9.2.4-1-linux-x64.tar.gz`
- SHA-256: `7cd69277dcf32bb024351ea225d549577713302cc5141444bad12836d5967b8c`

### Alternatives

| Option | Size | Checksums |
|---|---|---|
| xPack `riscv-none-elf-gcc` 15.2.0-1, <https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/tag/v15.2.0-1> | 433.5 MB | `.sha` file per archive and listed in the [release post](https://xpack-dev-tools.github.io/riscv-none-elf-gcc-xpack/blog/2025/10/23/riscv-none-elf-gcc-v15-2-0-1-released/); Linux x64 is `aaaa8060c914851a3e5ee1ba82cc3d6f80972f90638a05c6e823a37557a33758` |
| xPack clang 21.1.8-1, <https://github.com/xpack-dev-tools/clang-xpack/releases/tag/v21.1.8-1> | 251.4 MB | `.sha` file per archive |
| `riscv-gnu-toolchain` 2026.12.18, <https://github.com/riscv-collab/riscv-gnu-toolchain/releases/tag/2026.12.18> | about 550 MB (`riscv64-elf-ubuntu-24.04-gcc.tar.xz`) | digest in GitHub release data; no `.sha` file seen |
| Ubuntu `gcc-riscv64-unknown-elf` 13.2.0, <https://packages.ubuntu.com/noble/gcc-riscv64-unknown-elf> | 46.2 MB, plus binutils 2.9 MB | SHA-256 on the package page |
| Ubuntu `qemu-system-misc` 8.2.2, <https://packages.ubuntu.com/noble/amd64/qemu-system-misc/download> | 55.1 MB; 20 packages, about 62 MB, with missing dependencies | SHA-256 on the package page |

- xPack GCC defaults to `rv32imac`/`ilp32` and includes `rv64imac`/`lp64`
  libraries. It needs glibc 2.28 or later. Add `_zicsr` to `-march` for CSR
  instructions:
  <https://xpack-dev-tools.github.io/riscv-none-elf-gcc-xpack/docs/user/>
- Unpacking Ubuntu's QEMU without root also means setting library paths by hand
  **[inferred]**, which is why the xPack archive is preferred.
- CBMC in Ubuntu 24.04 is 5.95.1 (from the package index, not a page). The project
  offers a 6.8.0 package for 24.04: <https://www.cprover.org/cbmc/>
- GenMC now needs LLVM 19 or later, so it will not build against Ubuntu's LLVM 18:
  <https://raw.githubusercontent.com/MPI-SWS/genmc/master/README.md>

## 9. Open points

- Exact interleaving behind the NuttX fix.
- Details of the DEOS result, from the paper itself.
- Rows 11 and 12 of example E6 against a page image of the paper.
- Whether the two inferred RIOT faults in B13 are real. Test before reporting
  them upstream.
