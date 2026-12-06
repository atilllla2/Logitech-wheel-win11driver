"""Original packet encoder for the legacy Logitech 7-byte wheel protocol.

Protocol reference: Linux hid-lg4ff.c, lg4ff_play and
lg4ff_set_autocenter_ffex (https://github.com/torvalds/linux).
Returns Windows HID buffers: report ID 0 followed by the device's 7 bytes.
No device I/O is performed here. Direction polarity is not yet verified.
"""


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


def weak_pulse(level: int, duration: float) -> tuple[bytes, ...]:
    """Constrain this diagnostic independently of the full protocol's range."""
    if type(level) is not int or not 1 <= abs(level) <= 8:
        raise ValueError('Diagnostic force must be in -8..-1 or 1..8')
    if not 0.05 <= duration <= 0.3:
        raise ValueError('Diagnostic duration must be in 0.05..0.3 seconds')
    return (stop_constant(), disable_autocenter(), constant_force(level), stop_constant())
