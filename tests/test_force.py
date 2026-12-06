import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from fex_driver.force import constant_force, stop_constant, weak_pulse


class ForceTests(unittest.TestCase):
    def test_zero_disables_slot_instead_of_playing_neutral_force(self):
        self.assertEqual(constant_force(0), bytes.fromhex('0013000000000000'))

    def test_protocol_limits_and_report_framing(self):
        self.assertEqual(constant_force(-128), bytes.fromhex('0011080080000000'))
        self.assertEqual(constant_force(127), bytes.fromhex('001108ff80000000'))
        for value in (-129, 128, 0.5, True):
            with self.subTest(value=value), self.assertRaises(ValueError):
                constant_force(value)

    def test_motor_probe_cannot_request_large_or_long_force(self):
        for level, duration in ((9, 0.2), (-9, 0.2), (0, 0.2), (4, 0), (4, 1), (4, float('nan'))):
            with self.subTest(level=level, duration=duration), self.assertRaises(ValueError):
                weak_pulse(level, duration)
        sequence = weak_pulse(4, 0.2)
        self.assertEqual(sequence[0], stop_constant())
        self.assertEqual(sequence[-1], stop_constant())
        self.assertTrue(all(len(packet) == 8 and packet[0] == 0 for packet in sequence))


if __name__ == '__main__':
    unittest.main()
