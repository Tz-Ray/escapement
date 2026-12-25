"""Published examples. docs/research.md, section 6, says where each comes from and how it was checked."""

import itertools
import json
import random
import unittest

from response import Task, blocking, read, response


def worked(*rows):
    """Tasks as (period, cost[, deadline[, jitter[, blocking]]]), the most urgent first."""
    return [Task(f"t{i}", 100 - i, r[0], r[1], *(r[2:4] if len(r) > 2 else ()), blocking=r[4] if len(r) > 4 else 0) for i, r in enumerate(rows)]


def all_of(tasks):
    return [response(t, tasks) for t in tasks]


class Published(unittest.TestCase):
    def test_harmonic_and_other_periods(self):
        self.assertEqual(all_of(worked((7, 3), (12, 3), (20, 5))), [3, 6, 20])
        self.assertEqual(all_of(worked((20, 5), (40, 10), (80, 40))), [5, 15, 80])  # exactly 100 %

    def test_blocking_in_tenths(self):
        # The last task cannot be interrupted for 1.1.
        tasks = worked((40, 10, 40, 0, 11), (50, 18, 50, 0, 11), (200, 50, 200, 0, 0))
        self.assertEqual(all_of(tasks), [21, 39, 144])

    def test_deadlines_before_periods(self):
        tasks = worked((50, 1, 4), (9, 2, 6), (20, 5, 12))
        self.assertEqual(response(tasks[2], tasks), 8)
        tasks = worked((50, 3, 4), (9, 2, 6), (20, 5, 12))
        self.assertEqual(response(tasks[2], tasks), 12)

    def test_jitter(self):
        self.assertEqual(response(*second(worked((12, 3, 8, 0), (20, 6, 10)))), 9)
        self.assertIsNone(response(*second(worked((12, 3, 8, 4), (20, 6, 10)))))  # 12, but the deadline is 10
        self.assertEqual(response(*second(worked((12, 3, 8, 0), (20, 5, 10)))), 8)

    def test_avionics(self):
        """The case study of Audsley and others (1993) in microseconds. Rows 11 and 12 are left out of the comparison, as the notes explain."""
        rows = [  # C, T, B, J, R
            (51, 1000, 0, 0, 51), (3000, 200000, 300, 0, 3504), (2000, 25000, 600, 0, 5906), (5000, 25000, 900, 0, 11512),
            (1000, 40000, 1350, 0, 13064), (3000, 50000, 1350, 0, 16217), (5000, 50000, 750, 0, 20821), (8000, 59000, 750, 0, 36637),
            (9000, 80000, 1350, 0, 47798), (2000, 80000, 450, 0, 48949), (5000, 100000, 1050, 0, None), (1000, 200000, 450, 1000, None),
            (3000, 200000, 450, 0, 140641), (1000, 200000, 450, 0, 141692), (1000, 200000, 1350, 0, 143694), (3000, 200000, 0, 0, 145446),
            (1000, 1000000, 0, 0, 146497), (1000, 1000000, 0, 0, 147548),
        ]
        tasks = worked(*[(t, c, t, j, b) for c, t, b, j, _ in rows])
        for task, row in zip(tasks, rows, strict=True):
            if row[4] is not None:
                self.assertEqual(response(task, tasks), row[4], task.name)
        # The smallest solution, not the larger one that a start further up ends at.
        self.assertEqual([response(t, tasks) for t in tasks[10:12]], [99150, 99550 + 1000])


def second(tasks):
    return tasks[1], tasks


class Blocking(unittest.TestCase):
    def test_one_section_per_lock_and_per_task(self):
        tasks = [
            Task("high", 3, 1000, 50, sections={"a": 5, "b": 5}),
            Task("middle", 2, 1000, 50, sections={"a": 7}),
            Task("low", 1, 1000, 50, sections={"a": 9, "b": 8, "own": 40}),
        ]
        self.assertEqual(blocking(tasks[0], tasks), 16)  # 9 for a, then middle's 7; or a: 9 and b: 8, which is 17
        self.assertEqual(blocking(tasks[1], tasks), 9)  # only low, only once; b is used by someone more urgent too
        self.assertEqual(blocking(tasks[2], tasks), 0)
        self.assertEqual(blocking(tasks[2], tasks, not_preemptible=4), 4)


class AgainstSimulation(unittest.TestCase):
    """Runs small task sets step by step and compares. No published numbers needed. Each release costs an interrupt, whoever runs."""

    def test_equal_to_a_simulation(self):
        """From the worst moment, all released together."""
        rng = random.Random(1)
        compared = 0
        for _ in range(400):
            tasks, interrupt = some_tasks(rng), rng.randint(0, 2)
            for task in tasks:
                bound, seen = response(task, tasks, interrupt=interrupt), simulate(task, tasks, interrupt)
                self.assertEqual(bound, seen if seen <= task.deadline else None, (tasks, interrupt))
                compared += bound is not None
        self.assertGreater(compared, 500)

    def test_never_longer_from_another_moment(self):
        rng = random.Random(2)
        compared = 0
        for _ in range(400):
            tasks, interrupt = some_tasks(rng), rng.randint(0, 2)
            begin = {t.name: rng.randrange(t.period) for t in tasks}
            for task in tasks:
                bound = response(task, tasks, interrupt=interrupt)
                if bound is not None:
                    self.assertLessEqual(simulate(task, tasks, interrupt, begin, jobs=20), bound, (tasks, interrupt, begin))
                    compared += 1
        self.assertGreater(compared, 500)


def some_tasks(rng):
    return [Task(f"t{i}", 9 - i, p := rng.randint(4, 30), rng.randint(1, max(1, p // 3))) for i in range(rng.randint(1, 4))]


def simulate(task, tasks, interrupt=0, begin=None, jobs=1):
    """The longest that the first jobs of a task take, if each task starts when `begin` says, by default all at 0."""
    begin = begin or {t.name: 0 for t in tasks}
    left = {t.name: 0 for t in tasks}
    kernel, released, longest = 0, [], 0
    for now in itertools.count():
        for t in tasks:
            if now >= begin[t.name] and (now - begin[t.name]) % t.period == 0 and not (t is task and len(released) == jobs):
                left[t.name] += t.cost
                kernel += interrupt
                if t is task:
                    released.append(now)
        running = next((t for t in tasks if left[t.name] > 0), None)
        if now > 1000:
            return now
        if kernel > 0:
            kernel -= 1
        elif running is not None:
            left[running.name] -= 1
            if running is task and left[task.name] == 0:
                longest = max(longest, now + 1 - released[-1])
                if len(released) == jobs:
                    return longest


class Files(unittest.TestCase):
    def test_reading(self):
        tasks, costs = read(json.dumps({"switch": 5, "tasks": [{"name": "a", "priority": 1, "period": 100, "cost": 10}, {"name": "b", "priority": 2, "period": 50, "cost": 9}]}))
        self.assertEqual([t.name for t in tasks], ["b", "a"])
        self.assertEqual([response(t, tasks, **costs) for t in tasks], [19, 39])

    def test_refuses_nonsense(self):
        good = {"name": "a", "priority": 1, "period": 100, "cost": 10}
        for bad in (
            {"cost": 0}, {"cost": 1.5}, {"cost": True}, {"period": 0}, {"deadline": 200}, {"priority": -1}, {"blocking": -300}, {"blocking": "x"},
            {"sections": {"x": 11}}, {"sections": {"x": -1}}, {"sections": {"x": "1"}}, {"sections": 5},
        ):
            with self.assertRaises(ValueError, msg=str(bad)):
                Task(**good | bad)
        for bad in ({"switch": -300}, {"switch": 0.5}, {"interrupt": {"cost": -5000}}, {"interrupt": 5}, {"not_preemptible": "x"}):
            with self.assertRaises(ValueError, msg=str(bad)):
                read(json.dumps({"tasks": [good]} | bad))


if __name__ == "__main__":
    unittest.main()
