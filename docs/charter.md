# Charter: a real-time kernel for RISC-V

**Goal.** A small preemptive real-time operating system, written from the first instruction after reset, whose scheduling
guarantees are checked rather than hoped for. In C and assembly, running under QEMU and portable to a real board.

**What makes it hard**
- Context switching, interrupts, timers and memory protection with no operating system underneath.
- Priority inheritance that is correct when locks nest, which is where well-known kernels have had real bugs.
- Showing that deadlines hold: response-time analysis computed ahead of time, then compared with measured worst cases.

**How it is judged.** The scheduler and locks are explored exhaustively by a model checker for small configurations and by
randomised interrupt timing for large ones. Faults are injected and must be contained to one task.

**Milestones**
1. Boot, traps, timer and preemptive fixed-priority scheduling under QEMU.
2. Mutexes with priority inheritance, semaphores, queues, and a model checker over the same source.
3. Memory protection and restarting a faulty task.
4. Response-time analysis against measured latency.
5. A demonstration: a simulated vehicle flown by a control loop on the kernel, surviving injected faults.

**Not a goal.** Safety certification, or a claim of formal proof beyond the configurations explored.
