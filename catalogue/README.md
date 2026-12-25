# Bugs and shortcuts of real kernels

Priority inheritance is a small idea that is hard to get right. Each patch here puts one mistake or shortcut of a real kernel
into a copy of this one. `run.py` applies them one at a time and lets the explorer in [check/](../check) look for it. The
patches do the same in the code of this kernel. No code of the other kernels is copied.

    catalogue/run.py              all of them
    catalogue/run.py B06 -v       one, with the events that lead to it
    catalogue/run.py --table      the table below

| Bug | In the original | Found with the specification | Found with the properties alone |
|---|---|---|---|
| [No inheritance at all (VxWorks on Mars Pathfinder, 1997)](B01-no-inheritance.patch) | a setting: the option was there, but select() did not use it | after 4 events: a priority is not what inheritance makes it | after 5 events: priority inversion: a less urgent task runs |
| [Releasing one lock drops the boost that another one still needs (Zephyr, and an older RTEMS model)](B02-release-drops-too-far.patch) | fixed in Zephyr in 2026 ([pull request](https://github.com/zephyrproject-rtos/zephyr/pull/113440)) | after 6 events: a priority is not what inheritance makes it | after 7 events: priority inversion: a less urgent task runs |
| [The boost stays until the last lock is released (FreeRTOS, older RTEMS)](B05-boost-kept-too-long.patch) | FreeRTOS: a simplification, described in [its book](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/pull/88). RTEMS: changed in 2016 ([message](https://lists.rtems.org/pipermail/bugs/2016-September/021631.html)) | after 6 events: a priority is not what inheritance makes it | after 6 events: priority inversion: a less urgent task runs |
| [Only the direct owner is boosted (uC/OS-II, ThreadX by default)](B06-no-chain.patch) | ThreadX: still so by default, with chains as an option since 2026 ([pull request](https://github.com/eclipse-threadx/threadx/pull/808)). uC/OS-II: found by others in a proof ([paper, section 5](https://brightfu.github.io/research/certiucos/paper-tr.pdf)) | after 7 events: a priority is not what inheritance makes it | after 8 events: priority inversion: a less urgent task runs |
| [The boost survives a waiter that gave up (ThreadX, FreeRTOS, Zephyr)](B08-boost-outlives-timeout.patch) | fixed in 2026 in ThreadX ([pull request](https://github.com/eclipse-threadx/threadx/pull/807)) and Zephyr ([commit](https://github.com/zephyrproject-rtos/zephyr/commit/2f036e965a8340eadbaddbfa750aa904eeefa916)). FreeRTOS: only with several mutexes, described in [its book](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/pull/88) | after 5 events: a priority is not what inheritance makes it | after 5 events: priority inversion: a less urgent task runs |
| [The boost survives a waiter that was stopped (ThreadX)](B08b-boost-outlives-stopped-waiter.patch) | fixed in 2026 ([pull request](https://github.com/eclipse-threadx/threadx/pull/807)) | after 5 events: a priority is not what inheritance makes it | after 6 events: priority inversion: a less urgent task runs |
| [The wrong ready bit is cleared when a boost ends (FreeRTOS, ports with a priority bitmap)](B10-wrong-ready-bit.patch) | fixed in 2025 ([pull request](https://github.com/FreeRTOS/FreeRTOS-Kernel/pull/1338)) | after 4 events: the ready bits do not match the ready lists | after 4 events: the ready bits do not match the ready lists |
| [A chain is raised but not lowered again (Zephyr, 2026)](B11-chain-is-not-lowered.patch) | open, a fix is proposed ([pull request](https://github.com/zephyrproject-rtos/zephyr/pull/120716)) | after 8 events: a priority is not what inheritance makes it | after 8 events: priority inversion: a less urgent task runs |
| [The lock still names its last owner after it was passed on (RIOT)](B13-owner-not-updated.patch) | open, reported without an answer ([issue](https://github.com/RIOT-OS/RIOT/issues/21268)) | after 5 events: a task has a lock in its list that it does not own | after 5 events: a task has a lock in its list that it does not own |
| [A release wakes someone more urgent, who does not run (Zephyr)](B14-release-does-not-switch.patch) | fixed in 2019 ([pull request](https://github.com/zephyrproject-rtos/zephyr/pull/20919)) | after 5 events: the running task is not the first of the most urgent | after 5 events: the running task is not the first of the most urgent |
| [A waiting task inherits a priority but keeps its place in the queue (FreeRTOS)](B16-queue-not-sorted-again.patch) | reported in 2014 after a proof, and still so in version 11.3.3 according to [its source](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/V11.3.3/tasks.c#L6766) | after 7 events: the kernel and the specification are in different states | not found |
| [Setting a priority overwrites an inherited one (Zephyr)](B17-new-priority-overwrites-boost.patch) | open, a fix is proposed ([pull request](https://github.com/zephyrproject-rtos/zephyr/pull/125724)) | after 5 events: a priority is not what inheritance makes it | after 6 events: priority inversion: a less urgent task runs |
| [A priority set during a boost is forgotten (Zephyr)](B17b-new-priority-is-lost.patch) | a limit: closed as out of scope, with a warning in the documentation ([issue](https://github.com/zephyrproject-rtos/zephyr/issues/3814)) | after 5 events: the kernel and the specification are in different states | not found |
| [Of tasks with the same priority, the newest runs first (FreeRTOS, when the scheduler starts)](B20-newest-first.patch) | only when the scheduler starts: reported in 2014 after a proof, and still so in version 11.3.3 according to [its source](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/V11.3.3/tasks.c#L2073) | after 2 events: the kernel and the specification are in different states | not found |

**In the original.** Not everything here is a bug to those who made it. Six of the 14 were fixed in at least one of the kernels
named, or their behaviour was changed. Others are a setting, a design, or a limit that the documentation names, and some are open.
The links show what was read, in December 2026.

"Events" are system calls, clock ticks and interrupts from a fresh start. The search goes breadth first, so no shorter
sequence exists within the configuration searched.

**The two columns.** The first compares the kernel with [spec.hpp](../check/spec.hpp), a second and much simpler kernel written
to be obviously right. If both had the same mistake, that would show nothing. So the second column leaves it out and only
asks whether the kernel's own data make sense: no less urgent task runs in place of a more urgent one, no wake-up is lost,
nobody waits in a circle. Three bugs do not break any of those rules. They are about who comes first among equals, or about
what a caller was promised, and only the comparison finds them.

**What this does not show.** Each patch names the configuration in which its bug is looked for ("Explore:" in its header), and
that was chosen by someone who knew the bug. Whether the explorer also notices mistakes nobody picked for it is what
[check/mutate.py](../check/mutate.py) measures: it counts what the tests in edges.c notice, and what is left for the search.

**Left out,** from the list in [docs/research.md](../docs/research.md):

- B9 and B12 (Zephyr) need a kernel that can be interrupted in the middle of a call. This one cannot be: every entry runs to
  its end with interrupts off. So the mistakes cannot be made here, and the explorer would not find them in a kernel where
  they can.
- B15 (ThreadX) is about two calls that have to be made one after the other. Here one call does both.
- B18 and B19 (RIOT, FreeRTOS) are about the hardware port, which the explorer does not see.
- B3, B4 and B7 are the same mistakes as B2, B5 and B6 in other kernels.
