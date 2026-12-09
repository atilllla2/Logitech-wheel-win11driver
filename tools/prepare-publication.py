"""Stage an explicit public source/package allowlist; exclude local captures and backups."""
import hashlib
import json
from pathlib import Path
import re
import shutil

ROOT = Path(__file__).resolve().parents[1]
STAGE = ROOT / 'artifacts' / 'github-publication'
EXTENSIONS = {'.cpp', '.hpp', '.def', '.py', '.ps1', '.txt'}
SECRET = re.compile(r'(?:gh[pousr]_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|'
                    r'AKIA[0-9A-Z]{16}|-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----|'
                    r'[A-Z]:[\\/]+Users[\\/]+)', re.IGNORECASE)


def main():
    paths = [ROOT / name for name in ('.gitignore', 'CMakeLists.txt', 'README.md')]
    for folder in ('native', 'src', 'tests', 'tools', 'docs'):
        paths.extend(p for p in (ROOT / folder).rglob('*') if p.is_file() and p.suffix.lower() in EXTENSIONS)
    rows = []
    for path in sorted(set(paths)):
        raw = path.read_bytes()
        if SECRET.search(raw.decode('utf-8-sig')):
            raise ValueError(f'Potential private path/credential in {path.relative_to(ROOT)}; review before publishing')
        relative = path.relative_to(ROOT).as_posix()
        destination = STAGE / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, destination)
        rows.append((relative, destination, False))
    for name in ('LogitechG27-0.2.0-alpha.zip', 'FormulaForceEX-0.2.6-alpha.zip'):
        package = ROOT / 'artifacts' / name
        relative = f'downloads/{name}'
        destination = STAGE / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(package, destination)
        rows.append((relative, destination, True))
    manifest = []
    for relative, local, binary in rows:
        data = local.read_bytes()
        manifest.append(dict(path=relative, local=str(local), binary=binary, size=len(data),
            sha256=hashlib.sha256(data).hexdigest(),
            git_sha=hashlib.sha1(b'blob ' + str(len(data)).encode('ascii') + b'\0' + data).hexdigest()))
    result = dict(repository='atilllla2/Logitech-wheel-win11driver', visibility='public',
                  files=manifest, source_scan='passed', hardware_tested_g27=False)
    target = ROOT / 'artifacts' / 'publication-manifest.json'
    target.write_text(json.dumps(result, indent=2), encoding='utf-8')
    print(f'Publication staged: {len(manifest)} files, {sum(row["size"] for row in manifest)} bytes')
    print('Local notes, registry backups, old Logitech binaries, game archives and test reports are excluded.')


if __name__ == '__main__':
    main()
