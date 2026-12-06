# Logitech legacy wheel driver — experimental

User-mode DirectInput force feedback driver for Logitech Formula Force EX and
Logitech G27 on Windows 11 x64. Includes x64/x86 DLLs, diagnostics and reversible
per-user registration. **Alpha software, not an official Logitech release.**

| Model | Native USB ID | Validation status |
|---|---|---|
| Formula Force EX | `046d:c294`, revision `2100` | Inputs and DirectInput callbacks tested on hardware; user confirmed FH5 input with the profile extension |
| G27 | `046d:c29b`, revision family `123x` | Builds and software simulations passed; physical G27 testing is pending |

The original Logitech kernel filters were still installed during the EX tests.
Operation without those filters, physical FFB and operation with memory integrity
(HVCI) enabled are **not yet verified**. Do not remove the vendor driver based
only on this project's software test results.

## G27 test package

The standalone package is produced as `LogitechG27-0.2.0-alpha.zip`. No Python,
Visual Studio or WDK is needed on the tester's PC. Extract the entire archive
to a writable folder and read `KEZDD-ITT.txt` first.

1. `01-Tesztjelentes.cmd`: software self-tests and read-only recognition report.
2. `02-Telepites.cmd`: back up existing per-user settings and register the G27 DLLs.
3. `03-Bemeneti-teszt.cmd`: 20-second wheel/pedal/shifter/button input test.
4. `04-Effektus-API-teszt.cmd`: all 12 effect callbacks, with hardware output disabled.
5. `05-Visszaallitas.cmd`: restore the saved per-user registry trees.
6. `06-Rovid-motorproba.cmd`: optional, separately confirmed 200 ms weak pulse.

The installer sets `HardwareEnabled=0`. API tests do not activate the motor.
The optional direct pulse test is a separate, explicit hardware operation. It
does not enable continuous game FFB. Secure the wheel, clear its movement and
keep power accessible: no firmware watchdog has been verified, so a process or
USB failure could leave force active.

The G27 registration uses its own CLSID, OEM key and configuration, separate
from Formula Force EX. It changes no security settings and removes no kernel
driver. Keep the installation folder and its `installation-backup.json` until
uninstallation. Restoring the complete saved OEM tree can also restore old
calibration values.

G27 native mode and steering range are explicit operations, never automatic:

```powershell
.\x64\g27_tool.exe --list
.\x64\g27_tool.exe --native          # dry run
.\x64\g27_tool.exe --range 900       # dry run
```

Adding `--execute` performs the operation. Native-mode switching can disconnect
and re-enumerate the USB device and may cause the wheel to calibrate. Only a G27
identified by the `123x` revision family is eligible; a G25, G29 or EX is rejected.
The physical results remain to be tested on a G27.

The report stays local and is not uploaded automatically. Review it before
sharing; it contains device and driver diagnostics. The Hungarian tester guide
is also in [docs/G27-KEZDD-ITT.txt](docs/G27-KEZDD-ITT.txt).

## Implementation

Implements constant, ramp, square, sine, triangle, sawtooth up/down, spring,
damper, inertia, friction and single-channel custom force. Supports 32 effect
slots, gain, envelopes, delay, iteration, mixing, pause/continue, actuator
enable/mute, stop/reset and device detach. Button-triggered effects are not
implemented. Custom buffers are owned copies, limited to 4096 samples.

The software scheduler targets 4 ms; Windows is not a real-time scheduler.
Condition effects use filtered estimates of position, velocity and acceleration
from the HID X usage. They produce zero before a valid input sample. Their
physical scaling and polarity are not calibrated. Hardware output is capped at
±8 protocol units in this alpha; this is not a measured torque guarantee.

The G27 HID input length and steering range come from its descriptor instead
of assuming the EX's 8-byte/10-bit format. The G27 uses its own autocenter-off
command. Compatible-mode identity, range command construction and model
isolation have software tests, but no G27 hardware result is claimed.

## Building and tests

Install Visual Studio 2022 Build Tools with MSVC x86/x64, C++ CMake tools and a
Windows SDK. From PowerShell in the repository:

```powershell
& .\tools\build-native.ps1
& .\tools\package-g27.ps1
```

The build script locates Visual Studio using `vswhere`, builds both architectures
and runs CTest. Tests cover effect timing, mixing, envelopes, condition/custom
effects, COM lifetime/unloading, simulated callbacks for both models, USB model
isolation, descriptor range normalization and model-specific packets.

Optional Python diagnostic/regression tools need Python 3.10+ and no external
packages:

```powershell
python -m unittest discover -s tests -v
python tools/hid_probe.py
```

The Python HID probe currently targets the EX. Use the native G27 diagnostics
for a G27. Hardware replay tests use local captures under ignored `artifacts/`
and skip if the captures are absent.

## Forza Horizon 5

The G27 has an existing supported profile; do not apply the EX's C294 patch to
it. Test native G27 mode and select the G27 wheel profile first.

The Steam EX profile extension is prepared by
`tools/prepare-forza-profile.py` and applied/restored using
`tools/apply-forza-profile.ps1`. It preserves the original game archive and
checks hashes before replacement. The EX extension uses the existing Driving
Force GT localized label while adding a separate C294 profile. A user confirmed
that it enabled FH5 inputs. Pedal assignments still require checking in-game.
No proprietary game profile archives are included in this repository. A game
update or Steam file verification can replace the modified archive.

## Technical references

- [Logitech LGS 5.10 supported device IDs](https://support.logi.com/hc/en-in/articles/360023375193-Logitech-game-devices-compatible-with-Logitech-Gaming-Software-5-10)
- [Upstream Linux Logitech wheel protocol reference](https://github.com/torvalds/linux/blob/master/drivers/hid/hid-lg4ff.c)
- [Microsoft DirectInput effect driver interface](https://learn.microsoft.com/en-us/windows/win32/api/dinputd/nn-dinputd-idirectinputeffectdriver)
- [Microsoft periodic effect phases](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418719(v=vs.85))
- [Microsoft condition effect parameters](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416601(v=vs.85))
- [Forza wheel input profiles on Steam](https://support.forza.net/hc/en-us/articles/4409461535251-FH5-Wheel-input-on-Steam)

The Linux reference is GPL-2.0-or-later. No Linux driver source, proprietary
Logitech binaries, firmware or game asset archives are bundled here.
