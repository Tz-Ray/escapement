"""What radiation.py and replay.py say must be what is flown. No flights here."""

import argparse
import unittest

import replay
from radiation import DEFENCES, gap, rate


class Scripts(unittest.TestCase):
    def test_no_other_rate_than_the_one_asked_for(self):
        for text in ("0", "0.1", "1", "3000", "10000"):
            flown = 1e6 / gap(rate(text)) if gap(rate(text)) else 0
            self.assertAlmostEqual(flown, float(text), delta=float(text) / 100)
        for text in ("2000000", "20000", "-1", "1e-9", "nan", "inf", "many"):
            with self.assertRaises(argparse.ArgumentTypeError, msg=text):
                rate(text)

    def test_no_page_says_that_tasks_stay_down_if_one_failed_again(self):
        once, again = [51, 1, 1, 1, 0, 1], [51, 1, 1, 257, 0, 1]
        for defence in DEFENCES:
            name, what = replay.TEXTS[defence]
            self.assertEqual(replay.describe(defence, once), (name, what))
            as_usual = defence in ("restarts", "both")
            self.assertEqual(replay.describe(defence, again) == (name, what), as_usual)
            self.assertEqual("supervisor as well" in replay.describe(defence, again)[1], not as_usual)
        self.assertNotIn("tasks stay down", replay.describe("none", again)[1])

    def test_registers_of_the_machine(self):
        self.assertEqual([replay.memory("rv32"), replay.memory("rv64")], [7168, 7936])


if __name__ == "__main__":
    unittest.main()
