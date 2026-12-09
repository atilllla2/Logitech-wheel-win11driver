import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from fex_driver.force import constant_force, stop_constant, weak_pulse, shake_packet


class ForceTests(unittest.TestCase):
    def test_full_range_requires_opt_in_and_remains_bounded(self):
        with self.assertRaises(ValueError):
            shake_packet(127, 0, 5, frequency=20)
        self.assertEqual(shake_packet(127, 1/80, 5, frequency=20, full_force=True), constant_force(127))
        self.assertEqual(shake_packet(127, 3/80, 5, frequency=20, full_force=True), constant_force(-127))
        self.assertEqual(shake_packet(127, 5, 5, frequency=20, full_force=True), stop_constant())
        for level, frequency, duration in ((128,20,5),(127,20,5.01),(127,0,5),(127,21,5)):
            with self.subTest(level=level,frequency=frequency,duration=duration), self.assertRaises(ValueError):
                shake_packet(level, 0, duration, frequency=frequency, full_force=True)

    def test_explicit_shake_bounds_timing_and_polarity(self):
        self.assertEqual(shake_packet(16, 1/120, 5), constant_force(16))
        self.assertEqual(shake_packet(16, 3/120, 5), constant_force(-16))
        self.assertEqual(shake_packet(16, 5, 5), stop_constant())
        for level, elapsed, duration in ((17,0,5),(16,0,5.01),(16,-1,5),(16,6,5),(16,float('nan'),5),(16,0,float('nan'))):
            with self.subTest(level=level,elapsed=elapsed,duration=duration), self.assertRaises(ValueError):
                shake_packet(level,elapsed,duration)

    def test_zero_disables_slot_instead_of_playing_neutral_force(self):
        self.assertEqual(constant_force(0), bytes.fromhex('0013000000000000'))

    def test_protocol_limits_and_report_framing(self):
        self.assertEqual(constant_force(-128), bytes.fromhex('0011080080000000'))
        self.assertEqual(constant_force(127), bytes.fromhex('001108ff80000000'))
        for value in (-129, 128, 0.5, True):
            with self.subTest(value=value), self.assertRaises(ValueError):
                constant_force(value)

    def test_extended_probe_remains_bounded_and_stops(self):
        sequence = weak_pulse(16, 0.4, extended=True)
        self.assertEqual(sequence[2], constant_force(16))
        self.assertEqual(sequence[-1], stop_constant())
        for level, duration in ((17, 0.4), (-17, 0.4), (16, 0.401), (16, float('nan'))):
            with self.subTest(level=level, duration=duration), self.assertRaises(ValueError):
                weak_pulse(level, duration, extended=True)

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
