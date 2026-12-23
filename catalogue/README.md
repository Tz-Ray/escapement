# Bugs that real kernels had

Priority inheritance is a small idea that is hard to get right. Each patch here puts one mistake that a real kernel
made into a copy of this one. `run.py` applies them one at a time and lets the explorer in [check/](../check) look for it. The
patches are the same mistakes written for this kernel. No code of the other kernels is copied.

    catalogue/run.py              all of them
    catalogue/run.py B06 -v       one, with the events that lead to it
    catalogue/run.py --table      the table below

| Bug | Found with the specification | Found with the properties alone |
|---|---|---|
| [No inheritance at all (VxWorks on Mars Pathfinder, 1997)](B01-no-inheritance.patch) | after 4 events: a priority is not what inheritance makes it | after 5 events: priority inversion: a less urgent task runs |
| [Releasing one lock drops the boost that another one still needs (Zephyr, and an older RTEMS model)](B02-release-drops-too-far.patch) | after 6 events: a priority is not what inheritance makes it | after 7 events: priority inversion: a less urgent task runs |
| [The boost stays until the last lock is released (FreeRTOS, older RTEMS)](B05-boost-kept-too-long.patch) | after 6 events: a priority is not what inheritance makes it | after 6 events: priority inversion: a less urgent task runs |
| [Only the direct owner is boosted (uC/OS-II, ThreadX by default)](B06-no-chain.patch) | after 7 events: a priority is not what inheritance makes it | after 8 events: priority inversion: a less urgent task runs |
| [The boost survives a waiter that gave up (ThreadX, FreeRTOS, Zephyr)](B08-boost-outlives-timeout.patch) | after 5 events: a priority is not what inheritance makes it | after 5 events: priority inversion: a less urgent task runs |
| [The boost survives a waiter that was stopped (ThreadX)](B08b-boost-outlives-stopped-waiter.patch) | after 5 events: a priority is not what inheritance makes it | after 6 events: priority inversion: a less urgent task runs |
| [The wrong ready bit is cleared when a boost ends (FreeRTOS, ports with a priority bitmap, fixed in 2025)](B10-wrong-ready-bit.patch) | after 4 events: the ready bits do not match the ready lists | after 4 events: the ready bits do not match the ready lists |
| [A chain is raised but not lowered again (Zephyr, 2026)](B11-chain-is-not-lowered.patch) | after 8 events: a priority is not what inheritance makes it | after 8 events: priority inversion: a less urgent task runs |
| [The lock still names its last owner after it was passed on (RIOT)](B13-owner-not-updated.patch) | after 5 events: a task has a lock in its list that it does not own | after 5 events: a task has a lock in its list that it does not own |
| [A release wakes someone more urgent, who does not run (Zephyr)](B14-release-does-not-switch.patch) | after 5 events: the running task is not the first of the most urgent | after 5 events: the running task is not the first of the most urgent |
| [A waiting task inherits a priority but keeps its place in the queue (FreeRTOS)](B16-queue-not-sorted-again.patch) | after 7 events: the kernel and the specification are in different states | not found |
| [Setting a priority overwrites an inherited one (Zephyr)](B17-new-priority-overwrites-boost.patch) | after 5 events: a priority is not what inheritance makes it | after 6 events: priority inversion: a less urgent task runs |
| [A priority set during a boost is forgotten (Zephyr)](B17b-new-priority-is-lost.patch) | after 5 events: the kernel and the specification are in different states | not found |
| [Of tasks with the same priority, the newest runs first (FreeRTOS)](B20-newest-first.patch) | after 2 events: the kernel and the specification are in different states | not found |

"Events" are system calls, clock ticks and interrupts from a fresh start. The search goes breadth first, so no shorter
sequence exists within the configuration searched.

**The two columns.** The first compares the kernel with [spec.hpp](../check/spec.hpp), a second and much simpler kernel written
to be obviously right. If both had the same mistake, that would show nothing. So the second column leaves it out and only
asks whether the kernel's own data make sense: no less urgent task runs in place of a more urgent one, no wake-up is lost,
nobody waits in a circle. Three bugs do not break any of those rules. They are about who comes first among equals, or about
what a caller was promised, and only the comparison finds them.

**What this does not show.** Each patch names the configuration in which its bug is looked for ("Explore:" in its header), and
that was chosen by someone who knew the bug. That the explorer also notices mistakes nobody picked for it is what
[check/mutate.py](../check/mutate.py) measures.

**Left out,** from the list in [docs/research.md](../docs/research.md):

- B9 and B12 (Zephyr) need a kernel that can be interrupted in the middle of a call. This one cannot be: every entry runs to
  its end with interrupts off. So the mistakes cannot be made here, and the explorer would not find them in a kernel where
  they can.
- B15 (ThreadX) is about two calls that have to be made one after the other. Here one call does both.
- B18 and B19 (RIOT, FreeRTOS) are about the hardware port, which the explorer does not see.
- B3, B4 and B7 are the same mistakes as B2, B5 and B6 in other kernels.
