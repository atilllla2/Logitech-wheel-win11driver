"""Summarize descriptor controls and observed movement from a saved HID capture."""
import argparse
import json
from pathlib import Path


USAGES = {0x30: 'X', 0x31: 'Y', 0x32: 'Z', 0x33: 'Rx', 0x34: 'Ry',
          0x35: 'Rz', 0x39: 'Hat'}


def rows(device):
    observations = device.get('observed_input', {})
    for cap in device.get('controls', {}).get('input', []):
        for index in range(cap['data_index_min'], cap['data_index_max'] + 1):
            usage = cap['usage_min'] + index - cap['data_index_min']
            if cap['usage_page'] == 1:
                name = USAGES.get(usage, f'GenericDesktop/{usage:04x}')
            elif cap['usage_page'] == 9:
                name = f'Button {usage}'
            else:
                name = f"Vendor/{cap['usage_page']:04x}/{usage:04x}"
            seen = observations.get(str(index))
            yield dict(index=index, control=name,
                       logical_range=[cap.get('logical_min', 0), cap.get('logical_max', 1)],
                       observed_range=[seen['min'], seen['max']] if seen else None,
                       changes=seen['changes'] if seen else 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    args = parser.parse_args()
    capture = json.loads(args.capture.read_text(encoding='utf-8'))
    for device in capture['devices']:
        print(f"{device['product']}  revision={device['version']:04x}")
        print(f"Reports: {len(device.get('reports', []))}; "
              f"decode errors: {sum('decode_error' in r for r in device.get('reports', []))}")
        print('Index  Control                     Declared       Observed       Changes')
        for row in rows(device):
            declared = '..'.join(map(str, row['logical_range']))
            observed = '..'.join(map(str, row['observed_range'])) if row['observed_range'] else '-'
            print(f"{row['index']:5}  {row['control']:26}  {declared:13}  {observed:13}  {row['changes']}")
    for error in capture.get('errors', []):
        print(f"ERROR: {error['error']}")


if __name__ == '__main__':
    main()
