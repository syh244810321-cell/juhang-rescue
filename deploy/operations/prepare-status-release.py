"""Package only three backend class replacements and the built Vue entry/assets."""
import hashlib
import io
import json
from pathlib import Path
import tarfile

ROOT = Path(__file__).resolve().parents[1]
EXPECTED = {
    'cn/juhang/rescue/sheb/ShebService.class': 'd63e9340ffa13de5d7a639ec9bc40c92735bd3577d74a01a39e19f8124eedd2c',
    'cn/juhang/rescue/device/DevicePresenceService.class': '4a3073c90f5fd9ac7ddecf7c346605a96c4da1c6141e1b1a0b73185e4651987e',
    'cn/juhang/rescue/device/DeviceOperationalService.class': '3259b749306c292df117ef72459011a180fc023c1642d1900a4a463e0b735255',
}

def digest(data):
    return hashlib.sha256(data).hexdigest()

files = {}
for name in EXPECTED:
    files['classes/' + name] = (ROOT / 'backend/target/classes' / name).read_bytes()
dist = ROOT / 'web-admin/dist'
files['web/index.html'] = (dist / 'index.html').read_bytes()
for item in (dist / 'assets').rglob('*'):
    if item.is_file():
        assert not item.is_symlink()
        files['web/' + item.relative_to(dist).as_posix()] = item.read_bytes()
manifest = {'version': '20261020.1', 'expectedOldClasses': EXPECTED,
            'files': {name: digest(data) for name, data in files.items()}}
files['manifest.json'] = json.dumps(manifest, indent=2).encode()
target = ROOT / 'release/status-20261020.1.tar.gz'
target.parent.mkdir(exist_ok=True)
with tarfile.open(target, 'w:gz') as archive:
    for name, data in sorted(files.items()):
        entry = tarfile.TarInfo(name)
        entry.size = len(data)
        entry.mode = 0o644
        archive.addfile(entry, io.BytesIO(data))
print(json.dumps({'bundle': str(target), 'bytes': target.stat().st_size,
                  'sha256': digest(target.read_bytes()), 'files': len(files)}))
