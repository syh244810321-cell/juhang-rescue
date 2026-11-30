"""Prepare frontend-only map/drag fix; no backend classes or private files."""
import hashlib
import io
import json
from pathlib import Path
import tarfile
import sys

version = sys.argv[1] if len(sys.argv) == 2 else '20261020.2'
assert version in ('20261020.2', '20261020.3', '20261020.4', '20261020.5'), 'Unknown release'

root = Path(__file__).resolve().parents[1]
dist = root / 'web-admin/dist'
paths = [dist / 'index.html'] + [p for p in (dist / 'assets').rglob('*') if p.is_file()]
files = {p.relative_to(dist).as_posix(): p.read_bytes() for p in paths if not p.is_symlink()}
assert len(files) == len(paths)
manifest = {'version': version, 'files': {n: hashlib.sha256(b).hexdigest() for n, b in files.items()}}
files['manifest.json'] = json.dumps(manifest, indent=2).encode()
target = root / f'release/mapfix-web-{version}.tar.gz'
target.parent.mkdir(exist_ok=True)
with tarfile.open(target, 'w:gz') as bundle:
    for name, data in sorted(files.items()):
        member = tarfile.TarInfo(name); member.mode = 0o644; member.size = len(data)
        bundle.addfile(member, io.BytesIO(data))
print(json.dumps({'path': str(target), 'bytes': target.stat().st_size, 'sha256': hashlib.sha256(target.read_bytes()).hexdigest()}))
