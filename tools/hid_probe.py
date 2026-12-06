"""Read-only Windows HID probe for Logitech VID 046D / PID C294.

Uses Windows' own HID stack. No Logitech package or third-party modules needed.
Does not install drivers, send output reports, or change device configuration.
"""
import argparse
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import sys
import time
from hid_layout import ValueCaps, ButtonCaps, Data, describe, signed_value, summarize


class GUID(C.Structure):
    _fields_ = [('Data1', W.DWORD), ('Data2', W.WORD), ('Data3', W.WORD),
                ('Data4', C.c_ubyte * 8)]


class InterfaceData(C.Structure):
    _fields_ = [('cbSize', W.DWORD), ('InterfaceClassGuid', GUID),
                ('Flags', W.DWORD), ('Reserved', C.c_size_t)]


class Attributes(C.Structure):
    _fields_ = [('Size', W.ULONG), ('VendorID', W.USHORT),
                ('ProductID', W.USHORT), ('VersionNumber', W.USHORT)]


class Caps(C.Structure):
    _fields_ = [(name, W.USHORT) for name in (
        'Usage', 'UsagePage', 'InputReportByteLength', 'OutputReportByteLength',
        'FeatureReportByteLength')]
    _fields_ += [('Reserved', W.USHORT * 17)]
    _fields_ += [(name, W.USHORT) for name in (
        'NumberLinkCollectionNodes', 'NumberInputButtonCaps', 'NumberInputValueCaps',
        'NumberInputDataIndices', 'NumberOutputButtonCaps', 'NumberOutputValueCaps',
        'NumberOutputDataIndices', 'NumberFeatureButtonCaps',
        'NumberFeatureValueCaps', 'NumberFeatureDataIndices')]


class Overlapped(C.Structure):
    _fields_ = [('Internal', C.c_size_t), ('InternalHigh', C.c_size_t),
                ('Offset', W.DWORD), ('OffsetHigh', W.DWORD), ('hEvent', W.HANDLE)]


def bind(dll, name, args, result):
    fn = getattr(dll, name)
    fn.argtypes, fn.restype = args, result
    return fn


class Hid:
    def __init__(self):
        k = C.WinDLL('kernel32', use_last_error=True)
        s = C.WinDLL('setupapi', use_last_error=True)
        h = C.WinDLL('hid', use_last_error=True)
        P = C.c_void_p
        self.guid = GUID()
        bind(h, 'HidD_GetHidGuid', [P], None)(C.byref(self.guid))
        self.get_set = bind(s, 'SetupDiGetClassDevsW', [P, W.LPCWSTR, P, W.DWORD], P)
        self.enum = bind(s, 'SetupDiEnumDeviceInterfaces', [P, P, P, W.DWORD, P], W.BOOL)
        self.detail = bind(s, 'SetupDiGetDeviceInterfaceDetailW',
                           [P, P, P, W.DWORD, P, P], W.BOOL)
        self.destroy = bind(s, 'SetupDiDestroyDeviceInfoList', [P], W.BOOL)
        self.open = bind(k, 'CreateFileW',
                         [W.LPCWSTR, W.DWORD, W.DWORD, P, W.DWORD, W.DWORD, P], W.HANDLE)
        self.close = bind(k, 'CloseHandle', [W.HANDLE], W.BOOL)
        self.attrs = bind(h, 'HidD_GetAttributes', [W.HANDLE, P], W.BOOL)
        self.product = bind(h, 'HidD_GetProductString', [W.HANDLE, P, W.ULONG], W.BOOL)
        self.preparsed = bind(h, 'HidD_GetPreparsedData', [W.HANDLE, P], W.BOOL)
        self.free = bind(h, 'HidD_FreePreparsedData', [P], W.BOOL)
        self.caps = bind(h, 'HidP_GetCaps', [P, P], W.LONG)
        self.value_caps = bind(h, 'HidP_GetValueCaps', [C.c_int, P, P, P], W.LONG)
        self.button_caps = bind(h, 'HidP_GetButtonCaps', [C.c_int, P, P, P], W.LONG)
        self.max_data = bind(h, 'HidP_MaxDataListLength', [C.c_int, P], W.ULONG)
        self.get_data = bind(h, 'HidP_GetData', [C.c_int, P, P, P, P, W.ULONG], W.LONG)
        self.event = bind(k, 'CreateEventW', [P, W.BOOL, W.BOOL, W.LPCWSTR], W.HANDLE)
        self.reset = bind(k, 'ResetEvent', [W.HANDLE], W.BOOL)
        self.read = bind(k, 'ReadFile', [W.HANDLE, P, W.DWORD, P, P], W.BOOL)
        self.wait = bind(k, 'WaitForSingleObject', [W.HANDLE, W.DWORD], W.DWORD)
        self.result = bind(k, 'GetOverlappedResult', [W.HANDLE, P, P, W.BOOL], W.BOOL)
        self.cancel = bind(k, 'CancelIoEx', [W.HANDLE, P], W.BOOL)

    def paths(self):
        devices = self.get_set(C.byref(self.guid), None, None, 0x12)
        if devices == C.c_void_p(-1).value:
            raise C.WinError(C.get_last_error())
        try:
            index = 0
            while True:
                data = InterfaceData()
                data.cbSize = C.sizeof(data)
                if not self.enum(devices, None, C.byref(self.guid), index, C.byref(data)):
                    error = C.get_last_error()
                    if error == 259:
                        break
                    raise C.WinError(error)
                index += 1
                size = W.DWORD()
                self.detail(devices, C.byref(data), None, 0, C.byref(size), None)
                if C.get_last_error() != 122 or size.value < 8:
                    raise C.WinError(C.get_last_error())
                detail = C.create_string_buffer(size.value)
                C.cast(detail, C.POINTER(W.DWORD))[0] = 8 if C.sizeof(C.c_void_p) == 8 else 6
                if not self.detail(devices, C.byref(data), detail, size, None, None):
                    raise C.WinError(C.get_last_error())
                path = C.wstring_at(C.addressof(detail) + 4)
                # Never open or capture unrelated keyboards, mice or other devices.
                if 'vid_046d&pid_c294' in path.lower():
                    yield path
        finally:
            self.destroy(devices)

    def handle(self, path, read=False):
        handle = self.open(path, 0x80000000 if read else 0, 3, None, 3,
                           0x40000000 if read else 0, None)
        if handle == C.c_void_p(-1).value:
            raise C.WinError(C.get_last_error())
        return handle

    def inspect(self, path):
        handle = self.handle(path)
        try:
            attrs = Attributes()
            attrs.Size = C.sizeof(attrs)
            if not self.attrs(handle, C.byref(attrs)):
                raise C.WinError(C.get_last_error())
            name = C.create_unicode_buffer(256)
            self.product(handle, name, C.sizeof(name))
            data = C.c_void_p()
            if not self.preparsed(handle, C.byref(data)):
                raise C.WinError(C.get_last_error())
            try:
                caps = Caps()
                status = self.caps(data, C.byref(caps))
                if status != 0x110000:
                    raise RuntimeError(f'HidP_GetCaps status: {status:#x}')
                return dict(path=path, product=name.value, vendor_id=attrs.VendorID,
                            product_id=attrs.ProductID, version=attrs.VersionNumber,
                            controls=self.controls(data, caps),
                            caps={name: getattr(caps, name) for name, _ in Caps._fields_
                                  if name != 'Reserved'})
            finally:
                self.free(data)
        finally:
            self.close(handle)

    def controls(self, preparsed, caps):
        result = {}
        for report_type, label in enumerate(('Input', 'Output', 'Feature')):
            entries = []
            for kind, structure, fn, suffix in (
                ('value', ValueCaps, self.value_caps, 'ValueCaps'),
                ('button', ButtonCaps, self.button_caps, 'ButtonCaps'),
            ):
                count = W.USHORT(getattr(caps, f'Number{label}{suffix}'))
                if not count.value:
                    continue
                buffer = (structure * count.value)()
                status = fn(report_type, buffer, C.byref(count), preparsed)
                if status != 0x110000:
                    raise RuntimeError(f'HidP_Get{suffix}: {status & 0xffffffff:#x}')
                entries.extend(describe(buffer[i], kind) for i in range(count.value))
            result[label.lower()] = entries
        return result

    def decode_capture(self, device, reports):
        handle = self.handle(device['path'])
        preparsed = C.c_void_p()
        try:
            if not self.preparsed(handle, C.byref(preparsed)):
                raise C.WinError(C.get_last_error())
            capacity = self.max_data(0, preparsed)
            if not capacity:
                raise RuntimeError('No decodable input data indices')
            specs = {}
            for cap in device['controls']['input']:
                # Value arrays require a separate API; do not mislabel their data.
                if cap['kind'] == 'value' and cap['report_count'] > 1 and cap['usage_min'] == cap['usage_max']:
                    continue
                for index in range(cap['data_index_min'], cap['data_index_max'] + 1):
                    specs[(cap['report_id'], index)] = cap
            for report in reports:
                raw = bytes.fromhex(report['hex'])
                buffer = C.create_string_buffer(raw, len(raw))
                values = (Data * capacity)()
                count = W.ULONG(capacity)
                status = self.get_data(0, values, C.byref(count), preparsed, buffer, len(raw))
                if status != 0x110000:
                    report['decode_error'] = f'{status & 0xffffffff:#x}'
                    continue
                # HidP_GetData only emits pressed buttons; initialize others as released.
                decoded = {str(index): 0 for (rid, index), cap in specs.items()
                           if rid == raw[0] and cap['kind'] == 'button'}
                for datum in values[:count.value]:
                    cap = specs.get((raw[0], datum.DataIndex))
                    if cap:
                        value = int(bool(datum.RawValue & 0xff)) if cap['kind'] == 'button' else signed_value(
                            datum.RawValue, cap['bit_size'], cap['logical_min'])
                        decoded[str(datum.DataIndex)] = value
                report['data'] = decoded
        finally:
            if preparsed:
                self.free(preparsed)
            self.close(handle)
        device['observed_input'] = summarize(reports)

    def capture(self, device, seconds):
        size = device['caps']['InputReportByteLength']
        if not size:
            return []
        handle = self.handle(device['path'], read=True)
        event = self.event(None, True, False, None)
        if not event:
            self.close(handle)
            raise C.WinError(C.get_last_error())
        reports = []
        start = time.monotonic()
        try:
            while time.monotonic() - start < seconds:
                self.reset(event)
                operation = Overlapped(hEvent=event)
                buffer = C.create_string_buffer(size)
                count = W.DWORD()
                ok = self.read(handle, buffer, size, C.byref(count), C.byref(operation))
                if not ok:
                    error = C.get_last_error()
                    if error != 997:
                        raise C.WinError(error)
                    remaining = max(1, int((seconds - (time.monotonic() - start)) * 1000))
                    waited = self.wait(event, min(remaining, 250))
                    if waited != 0:
                        # Drain completion before releasing OVERLAPPED and buffer memory.
                        self.cancel(handle, C.byref(operation))
                        self.result(handle, C.byref(operation), C.byref(count), True)
                        if waited == 258:
                            continue
                        raise C.WinError(C.get_last_error())
                    if not self.result(handle, C.byref(operation), C.byref(count), False):
                        raise C.WinError(C.get_last_error())
                raw = buffer.raw[:count.value].hex()
                if not reports or reports[-1]['hex'] != raw:
                    reports.append(dict(seconds=round(time.monotonic() - start, 4), hex=raw))
                if len(reports) >= 10000:
                    break
        finally:
            self.close(event)
            self.close(handle)
        return reports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--capture', type=float, default=0, metavar='SECONDS')
    parser.add_argument('--output', type=Path, default=Path('artifacts/hid-probe.json'))
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('This tool requires Windows.')
    if not 0 <= args.capture <= 120:
        parser.error('--capture must be between 0 and 120 seconds')
    hid = Hid()
    result = dict(schema_version=1, target='046d:c294', devices=[], errors=[])
    for path in hid.paths():
        try:
            device = hid.inspect(path)
            result['devices'].append(device)
            if args.capture:
                device['reports'] = hid.capture(device, args.capture)
                hid.decode_capture(device, device['reports'])
        except (OSError, RuntimeError) as error:
            result['errors'].append(dict(path=path, error=str(error)))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2), encoding='utf-8')
    print(f"Found {len(result['devices'])} target HID collection(s). Report: {args.output}")
    for error in result['errors']:
        print(error['error'], file=sys.stderr)
    return 1 if result['errors'] else (0 if result['devices'] else 2)


if __name__ == '__main__':
    sys.exit(main())
