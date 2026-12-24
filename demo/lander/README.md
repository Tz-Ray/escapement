# A landing on Mars, with bits flipping

A lander falls towards Mars from 1.2 to 1.5 km, at 45 to 65 m/s. Seven tasks run on the kernel: one is the world, five are the
flight software, one watches them. All the while, random bits flip in the memory the tasks use and in their saved registers.
The kernel stops what goes wrong. The question is whether what is left can still land.

```sh
make lander
python3 demo/lander/replay.py                # the same flight with and without defences, as a page: build/replay.html
python3 demo/lander/radiation.py             # how many of 10 land, for each rate and defence
python3 demo/lander/timing.py                # the times the tasks take, against the analysis
build/host/lander 20000                      # the same physics and control on the host, without kernel or radiation
```

## What helps

| Flips a second | No defence | Restarts | Renewals | Both |
|---|---|---|---|---|
| 1 | 28 (42–69 %) | 42 (71–92 %) | 46 (81–97 %) | **50** (93–100 %) |
| 10 | 0 (0–7 %) | 11 (13–35 %) | 25 (37–63 %) | **49** (90–100 %) |
| 100 | 0 (0–7 %) | 2 (1–13 %) | 0 (0–7 %) | **49** (90–100 %) |
| 300 | 0 (0–7 %) | 11 (13–35 %) | 0 (0–7 %) | **48** (87–99 %) |
| 1 000 | 0 (0–7 %) | 16 (21–46 %) | 0 (0–7 %) | **45** (79–96 %) |
| 3 000 | 0 (0–7 %) | 1 (0–10 %) | 0 (0–7 %) | **4** (3–19 %) |

How many of 50 land, with the seeds 1 to 50 each time, so that all defences see the same landings and wind. In brackets, between
which shares the truth is likely to lie (Wilson's interval, 95 %). From
`radiation.py --flights 50 --rates 1,10,100,300,1000,3000`, with the kernel of commit c5c6c32. [upset](https://github.com/Tz-Ray/upset),
a RISC-V machine that shares no code with QEMU, flew the same 1,200 landings, and
[1,177 of them](https://github.com/Tz-Ray/upset/blob/main/docs/qemu.md#a-thousand-landings-in-a-storm) ended the same way.

- **Restarts:** the kernel's memory protection stops a task that reaches where it should not. A supervisor starts it again, and
  also stops and starts tasks that no longer do their rounds. A watchdog outside starts the supervisor again if that one hangs.
- **Renewals:** when a task has finished a round, it does not go on where it stopped. It begins again as if it had just been
  started: memory cleared, new stack, no register that still matters. Whatever was flipped while it slept is gone.
- What lasts from one round to the next is only on a board they all share, in two copies, each with a checksum.

**Alone, neither helps for long. Together they take a hundred times the radiation.** With renewals only, the first task that fails is
gone for good. With restarts only, nobody notices a task that goes on with a wrong number in a register.

**Restarts alone save more landers at 1 000 flips a second than at 100.** The reason would be that more flips make tasks fail more
often, and each failure wipes away the damage that nobody has noticed. If so, it should help to make tasks fail on purpose. It does:
when each of the six is made to fail five times a second, restarts alone land

| Flips a second | 10 | 100 | 300 | 1 000 |
|---|---|---|---|---|
| left alone | 11 | 2 | 11 | 16 |
| made to fail every 200 ms | 50 | 46 | 38 | 25 |

of 50. ([`storm --crash 200`](https://github.com/Tz-Ray/upset/tree/main/crates/storm), the same program on a machine that can reach into it.)
Renewals are the gentle way to do this.

**One flight of the 1,200 never ended,** neither landing nor crashing. The other machine can look inside. After 30.65 seconds the supervisor
stopped a task that hung, `sys_stop(4)`, and was interrupted right after it. While it waited, a bit flipped in its saved program counter:
`80004516` became `80004512`, one instruction back. So it made the same call again. But where the number of the task had been, there was now
the answer to the first call: 0, for success. Task 0 is the world. Time stood still.

The kernel only did what the supervisor was allowed to ask for, so it was allowed too much. Since then, the right to stop tasks is not for all
of them, but for a list (`manages` in [config.h](../../user/config.h)), and the world is not on it.

## A neural pilot

`lander-brain.elf` is the same lander, except that a neural network of eight neurons does the guidance: when to brake, and which way to lean.
It learned that in [greenhorn](https://github.com/Tz-Ray/greenhorn), where bits flipped in its weights while it practised. Its 66 weights are
in the memory of the task, one byte each, and are hit like everything else. Renewals bring back fresh ones 25 times a second.

| Flips a second | 1 | 10 | 100 | 300 | 1 000 |
|---|---|---|---|---|---|
| formulas, no defence | 28 | 0 | 0 | 0 | 0 |
| network, no defence | 22 | 0 | | | |
| formulas, both defences | 50 | 49 | 49 | 48 | 44 |
| network, both defences | | 49 | 48 | 47 | 37 |

Of 50 landings each, the same ones as above. An empty field was not flown. Without radiation the network lands all 50. The formulas' first column
and their first row are from the table above, everything else is with the kernel as it is now, in which the supervisor can no
longer stop the world.

**The network is no sturdier than the formulas, and up to 300 flips a second no weaker either.** At 1 000 it looks weaker, but 37 and 44 of 50 are
close enough to be chance. One could have hoped for more, because a network can lose a weight and still work. But the
weights are 66 of the 7 000 bytes that are hit. Registers, stacks and program counters matter as much to one pilot as to the other. What
saves both of them is the kernel around them.

The network costs 5 000 instructions a round, where the formulas take 4 375.

```sh
python3 demo/lander/radiation.py --image lander-brain
python3 demo/lander/timing.py --image lander-brain
```

**How much radiation is that?** Far more than anywhere. Ordinary memory chips flown at 10 km altitude had
[4.8 · 10⁻⁸ flips a day for each bit](https://www.osti.gov/biblio/6535585). For the 7 KB here, that would be about one a year.

## Are the times right?

[analysis/response.py](../../analysis/response.py) works out how long each task can take at worst, from what a round costs, how
often it comes, and which locks it shares. `timing.py` measures the costs in a flight in which the tasks are kept apart, and then
compares the analysis with normal flights, in which all of them want to run at the same moment every 100 ms.

16 million instructions a second, 36 % of the processor in use, microseconds:

| Task | Priority | Period | At most, by analysis | Longest measured |
|---|---|---|---|---|
| world | 15 | 1 000 | 186 | 152 |
| supervisor | 14 | 10 000 | 511 | 422 |
| attitude | 10 | 5 000 | 1 144 | 635 |
| estimator | 9 | 10 000 | 1 653 | 939 |
| guidance | 8 | 40 000 | 1 698 | 1 342 |
| science | 4 | 100 000 | 14 784 | 13 830 |
| telemetry | 2 | 100 000 | 14 829 | 14 147 |

The same holds with 31, 8 and 4 million instructions a second, over two flights each, and for the neural pilot below. With 4 million the work asks for 145 % of the processor. The
analysis then promises nothing below the supervisor, science and telemetry are late, and the lander still lands: with fixed
priorities, what is less important is late first.

The bound is not tight for the estimator, because the analysis assumes that it finds the state locked at the worst moment each
time, by guidance and by telemetry.

## What to know before believing this

- **The kernel's own memory is left alone.** On a real craft it would have to be in memory that corrects its errors. The same is
  true for the sensors, the actuators and the world, of course.
- **Code is not hit** either. It would be in read-only memory.
- **The physics are simple:** a rigid craft in a vertical plane, gusts of wind, noisy sensors, an engine that reacts with a delay.
- **The world is a task too.** It has the highest priority, because physics does not wait. Its time counts in the analysis.
- **A cost is the longest one measured,** plus rounding, not a proven worst case.

## The files

| | |
|---|---|
| [craft.c](craft.c) | the physics, 1 ms a step, whole numbers only |
| [control.c](control.c) | estimator, guidance and attitude control |
| [flight.c](flight.c) | the tasks, their rights, the supervisor, restarts and renewals |
| [brain.c](brain.c), [pilot.c](pilot.c) | the neural pilot, and all it has learned |
| [outside.c](outside.c) | radiation, the watchdog, and the reports; runs with the kernel's rights |
| [host.c](host.c) | flies many landings on the host, to try out the control |
