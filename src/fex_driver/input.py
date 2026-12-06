"""Input format observed on 046d:c294 revision 2100 with legacy filters present.

Offsets have been checked against the Windows HID parser on hardware captures.
Revalidate the descriptor after removing legacy filters before using this format.
Pedals use HID usage names until their physical assignments are confirmed.
"""
from dataclasses import dataclass


@dataclass(frozen=True)
class InputState:
    steering: int
    y: int
    z: int
    rz: int
    buttons: int
    hat: int | None

    def button_pressed(self, number: int) -> bool:
        if not 1 <= number <= 12:
            raise ValueError('Button number must be in 1..12')
        return bool(self.buttons & (1 << (number - 1)))

    @property
    def z_pressed(self) -> float:
        return (255 - self.z) / 255

    @property
    def rz_pressed(self) -> float:
        return (255 - self.rz) / 255


def decode_report(report: bytes) -> InputState:
    """Decode the full 8-byte Windows buffer, including the zero report-ID byte."""
    if len(report) != 8:
        raise ValueError(f'Expected an 8-byte report, received {len(report)} bytes')
    if report[0] != 0:
        raise ValueError(f'Unexpected report ID: {report[0]}')
    packed = int.from_bytes(report[1:4], 'little')
    hat = report[5] & 15
    return InputState(steering=packed & 1023, y=report[4],
                      z=report[6], rz=report[7], buttons=(packed >> 10) & 4095,
                      hat=hat if hat < 8 else None)


def validate_profile(device: dict) -> None:
    """Fail closed if the captured descriptor differs from the observed profile."""
    if (device['vendor_id'], device['product_id'], device['version']) != (0x046D, 0xC294, 0x2100):
        raise ValueError('Unsupported hardware identity/revision')
    caps = device['caps']
    if (caps['InputReportByteLength'], caps['UsagePage'], caps['Usage']) != (8, 1, 4):
        raise ValueError('Unsupported input collection')
    expected = {(0x30, 0, 10, 1023), (0x31, 14, 8, 255), (0x39, 15, 4, 7),
                (0x35, 17, 8, 255), (0x32, 18, 8, 255)}
    values = device['controls']['input']
    actual = {(c['usage_min'], c['data_index_min'], c['bit_size'], c['logical_max'])
              for c in values if c['kind'] == 'value' and c['usage_page'] == 1
              and c['report_id'] == 0 and c['logical_min'] == 0 and c['report_count'] == 1}
    if actual != expected or not any(
        c['kind'] == 'button' and c['usage_page'] == 9 and c['report_id'] == 0
        and (c['usage_min'], c['usage_max'], c['data_index_min'], c['data_index_max']) == (1, 12, 1, 12)
        for c in values
    ):
        raise ValueError('Descriptor differs from the measured input profile')
