"""A bounded Formula Force EX motor probe. Default: dry-run, no hardware opened.

Execution requires --execute. Clamp the wheel and clear its movement first.
--transport-check sends stop reports only, without starting force or changing autocenter.
No verified device watchdog exists: a host/process failure can leave force active.
Keep the wheel's power supply reachable during development.
"""
import argparse
import ctypes as C
from ctypes import wintypes as W
from pathlib import Path
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
from fex_driver.force import weak_pulse, stop_constant
from fex_driver.input import validate_profile
from hid_probe import Hid, Overlapped, bind


class Output:
    def __init__(self, hid, path):
        self.hid = hid
        self.handle = hid.open(path, 0x40000000, 3, None, 3, 0x40000000, None)
        if self.handle == C.c_void_p(-1).value:
            raise C.WinError(C.get_last_error())
        k = C.WinDLL('kernel32', use_last_error=True)
        self.write = bind(k, 'WriteFile', [W.HANDLE, C.c_void_p, W.DWORD,
                                         C.c_void_p, C.c_void_p], W.BOOL)

    def send(self, report):
        if len(report) != 8 or report[0] != 0:
            raise ValueError('Unexpected output report format')
        event = self.hid.event(None, True, False, None)
        if not event:
            raise C.WinError(C.get_last_error())
        operation = Overlapped(hEvent=event)
        buffer = C.create_string_buffer(report, len(report))
        count = W.DWORD()
        issued = False
        try:
            issued = True
            if not self.write(self.handle, buffer, len(report), C.byref(count), C.byref(operation)):
                error = C.get_last_error()
                if error != 997:
                    raise C.WinError(error)
                waited = self.hid.wait(event, 250)
                if waited != 0:
                    error = C.get_last_error()
                    self.hid.cancel(self.handle, C.byref(operation))
                    self.hid.result(self.handle, C.byref(operation), C.byref(count), True)
                    if waited == 258:
                        raise TimeoutError('HID output timed out')
                    raise C.WinError(error)
                if not self.hid.result(self.handle, C.byref(operation), C.byref(count), False):
                    raise C.WinError(C.get_last_error())
            if count.value != len(report):
                raise OSError(f'Short HID write: {count.value}/{len(report)}')
        finally:
            try:
                if issued:
                    # Includes Ctrl+C during the wait: native I/O must release the
                    # Python-owned buffer and OVERLAPPED before their lifetime ends.
                    self.hid.cancel(self.handle, C.byref(operation))
                    self.hid.result(self.handle, C.byref(operation), C.byref(count), True)
            finally:
                self.hid.close(event)

    def close(self):
        self.hid.close(self.handle)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--execute', action='store_true')
    mode.add_argument('--transport-check', action='store_true',
                      help='Send three stop reports only; no force is started')
    parser.add_argument('--level', type=int, default=4)
    parser.add_argument('--duration', type=float, default=0.2)
    args = parser.parse_args()
    try:
        packets = (stop_constant(),) * 3 if args.transport_check else weak_pulse(args.level, args.duration)
    except ValueError as error:
        parser.error(str(error))
    print('Packets:', ' / '.join(packet.hex(' ') for packet in packets), flush=True)
    if not (args.execute or args.transport_check):
        print('DRY RUN: no device opened and no commands sent.')
        return 0
    hid = Hid()
    devices = [hid.inspect(path) for path in hid.paths()]
    if len(devices) != 1:
        raise RuntimeError(f'Expected exactly one wheel collection, found {len(devices)}')
    device = devices[0]
    validate_profile(device)
    if device['caps']['OutputReportByteLength'] != 8:
        raise RuntimeError('Unexpected output report size')
    outputs = device['controls']['output']
    if len(outputs) != 1 or any(outputs[0].get(k) != v for k, v in
        dict(report_id=0, usage_page=1, usage_min=3, usage_max=3, bit_size=8, report_count=7).items()):
        raise RuntimeError('Unexpected output descriptor')
    output = Output(hid, device['path'])
    try:
        if args.transport_check:
            for index, packet in enumerate(packets, 1):
                started = time.monotonic()
                output.send(packet)
                elapsed = (time.monotonic() - started) * 1000
                print(f'Stop-only USB write {index}/3: 8 bytes completed in {elapsed:.2f} ms', flush=True)
            print('Transport check passed. Motor force and device-side command interpretation are unverified.')
            return 0
        for packet in packets[:-1]:
            output.send(packet)
        print(f'Weak pulse active for {args.duration:.3f}s', flush=True)
        time.sleep(args.duration)
    finally:
        try:
            if not args.transport_check:
                output.send(stop_constant())
                print('Stop report completed.', flush=True)
        finally:
            output.close()
    print('USB writes completed. Physical response requires user confirmation.')
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, RuntimeError) as error:
        print(f'ERROR: {error}', file=sys.stderr)
        sys.exit(1)
