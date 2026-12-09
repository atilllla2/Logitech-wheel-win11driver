"""Package the confirmed EX binaries without modifying the installed package."""
import hashlib
import json
from pathlib import Path
import shutil
import zipfile

ROOT = Path(__file__).resolve().parents[1]
VERSION = '0.2.6-alpha'
GUIDE = '''Logitech Formula Force EX - 0.2.6-alpha

Windows 11 x64, x64 es x86 jatekokhoz. Kiserleti, nem hivatalos Logitech driver.
Ezen valtozat mukodeset egy Formula Force EX-en a Forza Horizon 5 Steam
valtozataval visszaigazoltak: bemenet, erohatas es folyamatos kep.
A gyari Logitech szuroillesztok a teszt alatt telepitve voltak. Meg ne
torold oket. Mukodes nelkuluk es bekapcsolt HVCI mellett nincs igazolva.

1. Csomagold ki AZ EGESZ ZIP-et egy sajat, irhato mappaba.
2. Zard be a jatekokat es a kormanytesztelo alkalmazasokat.
3. 01-Telepites.cmd: regisztralja az EX DLL-eket, menti a korabbi
   felhasznaloi beallitasokat. A motorkimenet alapbol KIKAPCSOLVA marad.
4. 02-Onellenorzes.cmd: hardver nelkuli szoftveres teszt, majd a 12
   DirectInput-effektus ellenorzese letiltott motorkimenettel.
5. 03-Bemeneti-teszt.cmd: 20 masodperces kormany/pedal/gomb teszt.
6. Rogzitsd a kormanyt. 04-FFB-bekapcsolas.cmd: kifejezett bekapcsolas,
   kezdeti 32-es parancskorlattal. Inditsd ujra a jatekot, es kezdj
   alacsony jatekbeli FFB-erosseggel. A 32 nem igazolt biztonsagi hatar.
7. 05-FFB-kikapcsolas.cmd: kovetkezo jatekinditastol kikapcsolja az FFB-t.
8. 06-Visszaallitas.cmd: a csomag telepitese elotti felhasznaloi
   COM/OEM/beallitas-mentest allitja vissza. Zard be elotte a jatekokat.

A mappat ne mozgasd vagy torold, amig a DLL-je regisztralva van.
Tartsd meg az installation-backup.json fajlt. A visszaallitas a mentett
OEM-fa regi kalibracios ertekeit is visszahozhatja.

A tesztelt gepen 127-es korlat mukodott. Ha kesobb masik korlatot akarsz,
a csomag mappajabol Windows PowerShellben, bezart jatekok mellett:
  .\\Set-FexOutput.ps1 -Action Enable -Limit 127
A 0..127 a parancstartomany, nem mert nyomatek. Tartosan nagy erovel vagy
eroltetett razatassal a motor/mechanika tulterhelheto. Nincs igazolt
firmware-watchdog vagy kalibralt hovedelem. Ha a motor nem all le,
huzd ki a motortapot. Ne hasznalj ehhez a kormanyhoz masik tapot.

A diagnosztikai naplozas alapbol ki van kapcsolva. A gyari es jatekbeli
FFB-programok bezarasa megelozi az eszkozfoglalasi utkozeseket. A ketmotoros
joysticktesztek nem egyenertuek az egytengelyes kormany tesztelesevel.

Forza Horizon 5 Steam: ha nincs bemenet vagy nem rendelhetok hozza a
tengelyek, kulon bemeneti profil-kiegeszites is kellhet. A Forza mappaban
levo keszito szkripthez Python 3.10+ szukseges; leiras a GitHub README-ben.
A csomag nem tartalmaz es nem ir felul automatikusan jatekarchivumot.
A driverhez es a fenti CMD-tesztekhez nem kell Python/Visual Studio/WDK.

Masolatok, naplok vagy jelentések nem toltodnek fel automatikusan.
'''.replace('jelentések', 'jelentesek')


def main():
    package = ROOT / 'artifacts' / f'fex-public-{VERSION}'
    if (package / 'installation-backup.json').exists():
        raise RuntimeError('Refusing to overwrite an installed publication package')
    files = []

    def copy(source, relative):
        target = package / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
        files.append(target)

    def write(relative, text):
        target = package / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(text.replace('\r\n', '\n').replace('\n', '\r\n').encode('ascii'))
        files.append(target)

    for arch, build in (('x64', 'x64'), ('x86', 'Win32')):
        source = ROOT / 'build' / f'native-{build}' / 'Release'
        # Publish exactly the motor-tested DLLs, never a later unverified build.
        confirmed = ROOT / 'artifacts' / 'fex-confirmed-working-20261207' / arch / 'fexff.dll'
        if source.joinpath('fexff.dll').read_bytes() != confirmed.read_bytes():
            raise RuntimeError(f'{arch} build differs from the confirmed working DLL')
        for name in ('fexff.dll', 'fex_tool.exe', 'fex_gamecheck.exe', 'fex_wgi_probe.exe'):
            copy(source / name, f'{arch}/{name}')
        copy(source / 'fex_com_tests.exe', f'{arch}/fex_selftest.exe')
    copy(ROOT / 'tools' / 'register-driver.ps1', 'Register-Fex.ps1')
    copy(ROOT / 'tools' / 'set-fex-output.ps1', 'Set-FexOutput.ps1')
    for name in ('prepare-forza-profile.py', 'apply-forza-profile.ps1'):
        copy(ROOT / 'tools' / name, f'Forza/{name}')
    commands = {
        '01-Telepites.cmd': 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Register-Fex.ps1" -Action Install',
        '02-Onellenorzes.cmd': '"%~dp0x64\\fex_selftest.exe" "%~dp0x64\\fexff.dll"\nif errorlevel 1 exit /b 1\n"%~dp0x86\\fex_selftest.exe" "%~dp0x86\\fexff.dll"\nif errorlevel 1 exit /b 1\n"%~dp0x64\\fex_gamecheck.exe" --exercise\nif errorlevel 1 exit /b 1\n"%~dp0x86\\fex_gamecheck.exe" --exercise',
        '03-Bemeneti-teszt.cmd': '"%~dp0x64\\fex_gamecheck.exe" --inputs',
        '04-FFB-bekapcsolas.cmd': 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Set-FexOutput.ps1" -Action Enable -Limit 32',
        '05-FFB-kikapcsolas.cmd': 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Set-FexOutput.ps1" -Action Disable',
        '06-Visszaallitas.cmd': 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Register-Fex.ps1" -Action Uninstall',
    }
    for name, command in commands.items():
        write(name, '@echo off\n' + command + '\necho.\npause\n')
    write('KEZDD-ITT.txt', GUIDE)
    status = dict(version=VERSION, driver_version='0x00000206', model='Formula Force EX',
                  hardware_tested=True, fh5_steam_force_and_performance_user_confirmed=True,
                  tested_with_logitech_filters=True, without_vendor_filters_verified=False,
                  hvci_verified=False, hardware_enabled_by_default=False,
                  default_output_limit=8, explicit_enable_initial_limit=32, default_trace=False)
    write('validation-status.json', json.dumps(status, indent=2) + '\n')
    hashes = [dict(file=f.relative_to(package).as_posix(), sha256=hashlib.sha256(f.read_bytes()).hexdigest()) for f in files]
    write('sha256.json', json.dumps(hashes, indent=2) + '\n')
    target = ROOT / 'artifacts' / f'FormulaForceEX-{VERSION}.zip'
    with zipfile.ZipFile(target, 'w', compression=zipfile.ZIP_DEFLATED) as archive:
        for file in files:
            archive.write(file, file.relative_to(package).as_posix())
    with zipfile.ZipFile(target) as archive:
        assert archive.testzip() is None
        for row in hashes:
            assert hashlib.sha256(archive.read(row['file'])).hexdigest() == row['sha256']
    print(f'EX publication package: {target.name}, {target.stat().st_size} bytes, {len(files)} files; CRC/SHA256 verified')


if __name__ == '__main__':
    main()
