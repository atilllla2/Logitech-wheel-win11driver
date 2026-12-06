"""Guard the unpowered USB diagnostic against accidentally starting an effect."""
import contextlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch, MagicMock, call

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import ffb_probe


class TransportTests(unittest.TestCase):
    def test_transport_mode_only_sends_three_stop_packets(self):
        device = dict(path='test-wheel', caps={'OutputReportByteLength': 8}, controls={
            'output': [dict(report_id=0, usage_page=1, usage_min=3, usage_max=3,
                            bit_size=8, report_count=7)]})
        hid = MagicMock()
        hid.paths.return_value = ['test-wheel']
        hid.inspect.return_value = device
        output = MagicMock()
        with patch.object(sys, 'argv', ['ffb_probe.py', '--transport-check']), \
             patch.object(ffb_probe, 'Hid', return_value=hid), \
             patch.object(ffb_probe, 'validate_profile'), \
             patch.object(ffb_probe, 'Output', return_value=output), \
             patch.object(ffb_probe, 'weak_pulse') as pulse, \
             patch.object(ffb_probe.time, 'sleep') as sleep, \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(ffb_probe.main(), 0)
        self.assertEqual(output.send.call_args_list, [call(bytes.fromhex('0013000000000000'))] * 3)
        output.close.assert_called_once()
        pulse.assert_not_called()
        sleep.assert_not_called()


if __name__ == '__main__':
    unittest.main()
