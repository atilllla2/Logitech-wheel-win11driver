"""Input regression checks plus replay against Windows' native HID parser output."""
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'src'))
from fex_driver.input import decode_report, validate_profile


class InputTests(unittest.TestCase):
    def test_real_initial_report(self):
        # Actual first report from the initial steering capture. Expected values
        # were independently obtained using Windows HidP_GetData.
        state = decode_report(bytes.fromhex('00c801008088ffff'))
        self.assertEqual((state.steering, state.y, state.z, state.rz), (456, 128, 255, 255))
        self.assertIsNone(state.hat)
        self.assertEqual(state.buttons, 0)
        self.assertEqual((state.z_pressed, state.rz_pressed), (0, 0))

    def test_rejects_malformed_reports(self):
        for report in (b'', bytes(7), bytes(9), b'\x01' + bytes(7)):
            with self.subTest(report=report), self.assertRaises(ValueError):
                decode_report(report)

    def test_button_index_validation(self):
        state = decode_report(bytes(8))
        for number in (0, 13):
            with self.subTest(number=number), self.assertRaises(ValueError):
                state.button_pressed(number)

    def test_captured_reports_against_native_hid_parser(self):
        captures = [ROOT / 'artifacts' / name for name in (
            'wheel-input.json', 'pedals-buttons-ready.json')]
        captures = [p for p in captures if p.exists()]
        if not captures:
            self.skipTest('Local hardware captures are not available')
        compared = 0
        for path in captures:
            document = json.loads(path.read_text(encoding='utf-8'))
            self.assertFalse(document['errors'])
            for device in document['devices']:
                validate_profile(device)
                for report in device['reports']:
                    with self.subTest(capture=path.name, time=report['seconds']):
                        self.assertNotIn('decode_error', report)
                        state = decode_report(bytes.fromhex(report['hex']))
                        native = report['data']
                        self.assertEqual((state.steering, state.y, state.z, state.rz),
                                         tuple(native[str(i)] for i in (0, 14, 18, 17)))
                        self.assertEqual(state.hat, native['15'] if native['15'] < 8 else None)
                        for button in range(1, 13):
                            self.assertEqual(state.button_pressed(button), bool(native[str(button)]))
                        compared += 1
        self.assertGreater(compared, 0, 'No reports were replayed')

    def test_rejects_different_hardware(self):
        device = dict(vendor_id=0x046D, product_id=0xC299, version=0x2100)
        with self.assertRaises(ValueError):
            validate_profile(device)


if __name__ == '__main__':
    unittest.main()
