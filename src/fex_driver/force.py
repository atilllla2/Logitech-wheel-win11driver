"""Original packet encoder for the legacy Logitech 7-byte wheel protocol.

Protocol reference: Linux hid-lg4ff.c, lg4ff_play and
lg4ff_set_autocenter_ffex (https://github.com/torvalds/linux).
Returns Windows HID buffers: report ID 0 followed by the device's 7 bytes.
No device I/O is performed here. Direction polarity is not yet verified.
"""
import math


def stop_constant() -> bytes:
    return bytes.fromhex('00 13 00 00 00 00 00 00')


def disable_autocenter() -> bytes:
    # Formula Force EX revision 2100 uses its own autocenter command.
    return bytes.fromhex('00 fe 03 00 00 00 00 00')


def constant_force(level: int) -> bytes:
    """Signed protocol units, -128..127; 0 stops slot 1."""
    if type(level) is not int or not -128 <= level <= 127:
        raise ValueError('Force must be an integer in -128..127')
    if level == 0:
        return stop_constant()
    return bytes((0, 0x11, 0x08, level + 128, 128, 0, 0, 0))


def weak_pulse(level: int, duration: float, *, extended: bool = False) -> tuple[bytes, ...]:
    """Constrain this diagnostic independently of the full protocol's range."""
    limit, seconds = (16, 0.4) if extended else (8, 0.3)
    if type(level) is not int or not 1 <= abs(level) <= limit:
        raise ValueError(f'Diagnostic force magnitude must be in 1..{limit}')
    if not 0.05 <= duration <= seconds:
        raise ValueError(f'Diagnostic duration must be in 0.05..{seconds} seconds')
    return (stop_constant(), disable_autocenter(), constant_force(level), stop_constant())


def shake_packet(level: int, elapsed: float, duration: float, *, frequency: int = 30,
                 full_force: bool = False) -> bytes:
    """Bench sine, five-second maximum; full command range needs explicit opt-in."""
    limit = 127 if full_force else 16
    if type(level) is not int or not 1 <= level <= limit:
        raise ValueError(f'Shake amplitude must be in 1..{limit}')
    if type(frequency) is not int or frequency not in (20, 30):
        raise ValueError('Supported shake frequencies are 20 and 30 Hz')
    if not 0.05 <= duration <= 5 or not 0 <= elapsed <= duration:
        raise ValueError('Shake duration must be in 0.05..5 seconds, with a valid elapsed time')
    if elapsed == duration:
        return stop_constant()
    return constant_force(round(level * math.sin(2 * math.pi * frequency * elapsed)))
