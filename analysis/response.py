#!/usr/bin/env python3
"""Works out how long each task of a set can take to finish at worst, before anything runs.

    response.py tasks.json          a table; exits with 1 if a deadline can be missed
    response.py tasks.json --json   the same for other programs

This is response-time analysis for fixed priorities. A task waits for one stretch of a less urgent one (blocking) and is
interrupted by every more urgent one as often as its period allows. All times are whole numbers in one unit, for instance
processor instructions, so nothing is rounded.

    w = C + B + sum over more urgent j of ceil((w + J_j) / T_j) * (C_j + 2 switches),   R = J + w

The file:

    {"switch": 180, "interrupt": {"cost": 90},
     "tasks": [{"name": "control", "priority": 9, "period": 100000, "cost": 21000, "deadline": 80000, "jitter": 0,
                "sections": {"state": 900}}]}

`sections` has, for each lock a task uses, the longest time it holds it. `interrupt` adds a cost to every release of every
task, for the timer interrupt that causes it.
"""

import argparse
import json
import sys
from dataclasses import dataclass, field


@dataclass(frozen=True)
class Task:
    name: str
    priority: int
    period: int
    cost: int
    deadline: int = 0  # 0: the period
    jitter: int = 0
    sections: dict[str, int] = field(default_factory=dict)
    blocking: int | None = None  # given instead of worked out from the sections

    def __post_init__(self):
        for name in ("priority", "period", "cost", "deadline", "jitter"):
            value = getattr(self, name)
            if not isinstance(value, int) or value < 0:
                raise ValueError(f"{self.name}: {name} has to be a whole number, not {value!r}")
        if self.period == 0 or self.cost == 0:
            raise ValueError(f"{self.name}: period and cost have to be above 0")
        if self.deadline == 0:
            object.__setattr__(self, "deadline", self.period)
        if self.deadline > self.period:
            raise ValueError(f"{self.name}: a deadline after the next release needs another analysis")
        if any(s > self.cost for s in self.sections.values()):
            raise ValueError(f"{self.name}: holds a lock for longer than it runs")


def blocking(task, tasks, not_preemptible=0):
    """The longest a less urgent task can hold this one up, with priority inheritance and locks that are not nested.

    Each lock can cost one section, but only if it is used both by a less urgent task and by this one or a more urgent one.
    Each less urgent task can cost one section too, because once it has let go it does not run again. The smaller of the two
    sums holds. On top comes at most one stretch in which the kernel itself cannot be interrupted.
    """
    if task.blocking is not None:
        return task.blocking + not_preemptible
    lower = [t for t in tasks if t.priority < task.priority]
    upper = {lock for t in tasks if t.priority >= task.priority for lock in t.sections}
    by_lock = sum(max((t.sections.get(lock, 0) for t in lower), default=0) for lock in upper)
    by_task = sum(max((length for lock, length in t.sections.items() if lock in upper), default=0) for t in lower)
    return min(by_lock, by_task) + not_preemptible


def response(task, tasks, switch=0, interrupt=0, not_preemptible=0):
    """The worst response time, or None if the task is not finished by its deadline."""
    upper = [t for t in tasks if t.priority >= task.priority and t is not task]
    # Tasks of equal priority take turns, so in the worst case all others go first: they count as more urgent.
    start = task.cost + 2 * switch + interrupt + blocking(task, tasks, not_preemptible)
    # Starting from what is needed at the least leads to the smallest solution. A higher start could end at a larger one.
    w = start
    while True:
        # A release at the very moment the task would finish does not hold it up any more, hence the ceiling.
        needed = start + sum(-(-(w + t.jitter) // t.period) * (t.cost + 2 * switch + interrupt) for t in upper)
        if needed + task.jitter > task.deadline:
            return None
        if needed == w:
            return w + task.jitter
        w = needed


def utilisation(tasks, switch=0, interrupt=0):
    return sum((t.cost + 2 * switch + interrupt) / t.period for t in tasks)


def read(text):
    data = json.loads(text)
    tasks = [Task(**t) for t in data["tasks"]]
    if len({t.name for t in tasks}) != len(tasks):
        raise ValueError("two tasks have the same name")
    costs = {"switch": data.get("switch", 0), "interrupt": data.get("interrupt", {}).get("cost", 0), "not_preemptible": data.get("not_preemptible", 0)}
    return sorted(tasks, key=lambda t: -t.priority), costs


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("file", type=argparse.FileType())
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    try:
        tasks, costs = read(args.file.read())
    except (ValueError, KeyError, TypeError) as e:
        sys.exit(f"{args.file.name}: {e}")
    results = [(t, blocking(t, tasks, costs["not_preemptible"]), response(t, tasks, **costs)) for t in tasks]
    if args.json:
        print(json.dumps({t.name: {"blocking": b, "response": r, "deadline": t.deadline} for t, b, r in results}, indent=2))
    else:
        print(f"{'task':<16}{'priority':>9}{'period':>12}{'cost':>12}{'blocking':>12}{'response':>12}{'deadline':>12}")
        for t, b, r in results:
            print(f"{t.name:<16}{t.priority:>9}{t.period:>12}{t.cost:>12}{b:>12}{r if r is not None else 'too late':>12}{t.deadline:>12}")
        print(f"processor in use: {utilisation(tasks, costs['switch'], costs['interrupt']):.1%}")
    sys.exit(any(r is None for _, _, r in results))


if __name__ == "__main__":
    main()
