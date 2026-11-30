"""Publish only the authorized map frontend; retain old backend and Nginx config."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import tarfile
import time
import urllib.request

ROOT = Path('/opt/juhang-rescue')
RELEASE = ROOT / 'releases/web-map-20261012.2'
CHECKOUT = ROOT / 'releases/20261010.1'
CONFIG = Path('/etc/nginx/conf.d/juhang-rescue-http.conf')
OLD_CONFIG_HASH = 'eb5b65bd4ec6826d81c05d0c0418c28a4b884d89f38779d01913687d02463c97'
ARCHIVE = ROOT / 'shared/map-web-20261012.2.tar.gz'
BACKUP = ROOT / 'shared/map-web-20261012.2-nginx.conf.backup'
SOURCE = CHECKOUT / 'deploy/nginx-http.conf'

if hashlib.sha256(CONFIG.read_bytes()).hexdigest() != OLD_CONFIG_HASH:
    raise SystemExit('Public config changed; refusing to overwrite.')
if BACKUP.exists() and hashlib.sha256(BACKUP.read_bytes()).hexdigest() != OLD_CONFIG_HASH:
    raise SystemExit('Existing backup is not the expected old config.')
with tarfile.open(ARCHIVE, 'r:gz') as bundle:
    for member in bundle.getmembers():
        path = Path(member.name)
        parts = tuple(part for part in path.parts if part != '.')
        if not parts:
            if member.isdir():
                continue
            raise SystemExit('Unexpected root member')
        if path.is_absolute() or '..' in parts or parts[0] not in ('assets', 'cesium', 'index.html'):
            raise SystemExit('Unexpected archive member')
        if not (member.isfile() or member.isdir()):
            raise SystemExit('Links/devices are not permitted')
    public = RELEASE / 'public'
    if RELEASE.exists():
        # Resume a verified staging directory after an automatic rollback.
        for member in bundle.getmembers():
            if member.isfile():
                target = public / member.name
                if target.is_symlink() or not target.is_file():
                    raise SystemExit('Staging file missing or linked; inspect manually.')
                if hashlib.sha256(target.read_bytes()).digest() != hashlib.sha256(bundle.extractfile(member).read()).digest():
                    raise SystemExit('Staging differs from upload; refusing replacement.')
    else:
        public.mkdir(parents=True, mode=0o755)
        bundle.extractall(public)
for path in RELEASE.rglob('*'):
    path.chmod(0o755 if path.is_dir() else 0o644)
RELEASE.chmod(0o755)
if not (public / 'index.html').is_file():
    raise SystemExit('Frontend index missing; no config change applied')
if not BACKUP.exists():
    shutil.copy2(CONFIG, BACKUP)
    BACKUP.chmod(0o600)
try:
    shutil.copyfile(SOURCE, CONFIG)
    CONFIG.chmod(0o644)
    subprocess.run(['nginx', '-t'], check=True)
    subprocess.run(['systemctl', 'reload', 'nginx'], check=True)
    # Nginx reload returns before new workers necessarily own the listener.
    expected = (public / 'index.html').read_bytes()
    request = urllib.request.Request('http://127.0.0.1:8081/', headers={'Host': '120.26.52.141:8081'})
    for attempt in range(20):
        with urllib.request.urlopen(request, timeout=5) as response:
            if response.read() == expected:
                break
        time.sleep(0.25)
    else:
        raise RuntimeError('Served index does not match new build after worker handover')
    print('Map frontend 20261012.2 active; old Nginx config retained; backend not restarted.')
except Exception:
    shutil.copy2(BACKUP, CONFIG)
    CONFIG.chmod(0o644)
    subprocess.run(['nginx', '-t'], check=True)
    subprocess.run(['systemctl', 'reload', 'nginx'], check=True)
    raise
