"""Prepare a reversible FH5 Steam RawGameController profile extension.

Reads the installed archive; writes only within the selected output directory.
Retains every original entry and extends one known, already-loaded profile file.
Reference: Forza Support, FH5: Wheel input on Steam.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import xml.etree.ElementTree as ET
import zipfile

TARGET_ENTRY = 'DefaultRawGameControllerMappingProfileLogitechDrivingForce.xml'
DEVICE = '0x046dc294'
PROFILE_ID = 'b0a15e21-4efe-4f85-b521-c294046d2100'


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def make_profile(gas_axis, brake_axis):
    root = ET.Element('RawGameControllerInputMappingProfile', {
        'Version': '1', 'Id': PROFILE_ID,
        # Reuse an existing localized label. The additional profile targets only C294.
        'UserFacingName': 'IDS_DefaultWheelProfile_LogitechDrivingForceGT_Name',
        'IsDefaultProfile': '1', 'PrimaryDeviceVidPid': DEVICE,
        'FFBDeviceVidPid': DEVICE, 'FFBMotorIndex': '0',
    })
    def context(name):
        return ET.SubElement(root, 'Context', {'Version': '1', 'Context': name})
    def value(parent, command, kind, index, **attributes):
        return ET.SubElement(parent, 'Value', dict(Version='1', Key=command,
            VidPid=DEVICE, InputType=kind, Index=str(index), **attributes))
    racing = context('INPUTCONTEXT_RACING')
    value(racing, 'INPUTCMD_STEERING', 'Axis', 0, InvertAxis='false',
          DeadzonesAroundCenter='true', InnerDeadzone='0.00', OuterDeadzone='1.00')
    value(racing, 'INPUTCMD_GAS', 'Axis', gas_axis, InvertAxis='true', InnerDeadzone='0.00', OuterDeadzone='1.00')
    value(racing, 'INPUTCMD_BRAKE', 'Axis', brake_axis, InvertAxis='true', InnerDeadzone='0.00', OuterDeadzone='1.00')
    for command, button in {
        'INPUTCMD_CLUTCH': 11, 'INPUTCMD_SHIFTUP': 4, 'INPUTCMD_SHIFTDOWN': 5,
        'INPUTCMD_MULLIGAN': 3, 'INPUTCMD_HANDBRAKE': 0, 'INPUTCMD_PAUSE_GAME': 9,
        'INPUTCMD_SWITCH_CAMERA': 6, 'INPUTCMD_HORN': 7, 'INPUTCMD_ACTIVATE': 8,
    }.items():
        value(racing, command, 'Button', button)
    for command, direction in {
        'INPUTCMD_ANNA_ACTIVATE': 'Up', 'INPUTCMD_TELEMETRY_TOGGLE': 'Down',
        'INPUTCMD_TELEMETRY_PREV': 'Left', 'INPUTCMD_TELEMETRY_NEXT': 'Right',
    }.items():
        value(racing, command, 'Switch', 0, SwitchPosition=direction)
    ui = context('INPUTCONTEXT_RACING_UI')
    for command, direction in {
        'INPUTCMD_ANNA_ACTIVATE': 'Up', 'INPUTCMD_PHOTO_MODE_TOGGLE': 'Down',
        'INPUTCMD_QUICKCHAT_ACTIVATE': 'Left', 'INPUTCMD_RADIO_RIGHT': 'Right',
    }.items():
        value(ui, command, 'Switch', 0, SwitchPosition=direction)
    anna = context('INPUTCONTEXT_ANNA')
    for index, direction in enumerate(('Up', 'Left', 'Right', 'Down'), 1):
        value(anna, f'INPUTCMD_ANNA_ITEM_{index}', 'Switch', 0, SwitchPosition=direction)
    ET.indent(root, space='  ')
    return ET.tostring(root, encoding='unicode')


def prepare(source, output, gas_axis=2, brake_axis=3):
    if gas_axis == brake_axis or gas_axis not in (1, 2, 3) or brake_axis not in (1, 2, 3):
        raise ValueError('Pedal indices must be distinct axis indices in 1..3')
    output.mkdir(parents=True, exist_ok=True)
    backup = output / 'inputmappingprofiles.original.zip'
    patched = output / 'inputmappingprofiles.zip'
    if source.resolve() in (backup.resolve(), patched.resolve()):
        raise ValueError('The source must be separate from output/backup files')
    if backup.exists():
        raise FileExistsError('Backup already exists; choose a fresh output directory')
    shutil.copy2(source, backup)
    profile = make_profile(gas_axis, brake_axis)
    # Validate our addition separately: the game's original templates contain
    # malformed comments/attributes, which this patch deliberately leaves intact.
    fragment = ET.fromstring(profile)
    assert fragment.attrib['PrimaryDeviceVidPid'] == DEVICE
    with zipfile.ZipFile(backup) as original:
        if len(set(original.namelist())) != len(original.namelist()):
            raise ValueError('Duplicate archive entry names are unsupported')
        entry = original.read(TARGET_ENTRY)
        text = entry.decode('utf-8-sig')
        if PROFILE_ID in text or DEVICE in text.lower():
            raise ValueError('This archive already contains a Formula Force EX extension')
        closing = text.rfind('</Profiles>')
        if closing < 0 or 'PrimaryDeviceVidPid="0x046dc29a"' not in text:
            raise ValueError('Unexpected Driving Force template')
        addition = ('\n<!-- Formula Force EX compatibility profile -->\n' + profile + '\n').encode('utf-8')
        # Byte-level insertion preserves all original bytes, including newline format.
        closing_bytes = entry.rfind(b'</Profiles>')
        modified = entry[:closing_bytes] + addition + entry[closing_bytes:]
        with zipfile.ZipFile(patched, 'w') as archive:
            archive.comment = original.comment
            for info in original.infolist():
                archive.writestr(info, modified if info.filename == TARGET_ENTRY else original.read(info.filename))
    with zipfile.ZipFile(backup) as original, zipfile.ZipFile(patched) as archive:
        if original.namelist() != archive.namelist() or archive.testzip() is not None:
            raise ValueError('Archive integrity/name verification failed')
        changed = [name for name in original.namelist() if original.read(name) != archive.read(name)]
        if changed != [TARGET_ENTRY]:
            raise ValueError(f'Unexpected archive changes: {changed}')
    plan = dict(schema=1, source=str(source.resolve()), backup=str(backup.resolve()),
                patched=str(patched.resolve()), original_sha256=sha256(backup),
                patched_sha256=sha256(patched), changed_entries=changed, profile_id=PROFILE_ID,
                device=DEVICE, gas_axis=gas_axis, brake_axis=brake_axis,
                pedal_assignment='Initial mapping; verify in-game and adjust if needed.')
    (output / 'plan.json').write_text(json.dumps(plan, indent=2), encoding='utf-8')
    print(json.dumps({key: plan[key] for key in ('changed_entries', 'device', 'gas_axis', 'brake_axis')}, indent=2))
    print(f'Prepared and verified: {patched}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--gas-axis', type=int, default=2)
    parser.add_argument('--brake-axis', type=int, default=3)
    args = parser.parse_args()
    prepare(args.source, args.output, args.gas_axis, args.brake_axis)
