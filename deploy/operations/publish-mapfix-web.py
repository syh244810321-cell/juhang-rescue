"""Frontend-only release with original assets/config preserved and guarded rollback."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import ssl
import subprocess
import tarfile
import time
import urllib.request
import sys

VERSION = sys.argv[1] if len(sys.argv) == 2 else '20261020.2'
assert VERSION in ('20261020.2', '20261020.3', '20261020.4', '20261020.5'), 'Unknown release'

ROOT = Path('/opt/juhang-rescue')
OLD = ROOT / ('releases/web-mapfix-20261020.2/public' if VERSION == '20261020.3' else 'releases/web-status-20261020.1/public')
RELEASE = ROOT / f'releases/web-mapfix-{VERSION}'
PUBLIC = RELEASE / 'public'
CONFIG = Path('/etc/nginx/conf.d/juhang-rescue-http.conf')
EXPECTED_CONFIG = '15b5fc191e3a4f46d34e83dc9dab729287762194c37b1427038f7ac92cab7bef' if VERSION == '20261020.3' else '140c38f6992ae9e52a0c260593cc4db44a626859dbac51ea9eb21f2190a3c697'
if VERSION == '20261020.4':
    OLD = ROOT / 'releases/web-mapfix-20261020.3/public'
    EXPECTED_CONFIG = '3be49606c88ee6dca0d07a691dd4e03c653dd67aae1d0d9ec0e911ea9ef03620'
if VERSION == '20261020.5':
    OLD = ROOT / 'releases/web-mapfix-20261020.4/public'
    EXPECTED_CONFIG = '47857030bcfb8217d74fc7157a8a6069ea4c9d87c55db06b231f6f2705debb31'

def sha(data): return hashlib.sha256(data).hexdigest()
def run(args): return subprocess.check_output(args, text=True).strip()
def containers(): return run(['docker', 'ps', '--format', '{{.Names}}:{{.ID}}'])

old_config = CONFIG.read_bytes()
assert sha(old_config) == EXPECTED_CONFIG, 'Config changed; review first'
assert shutil.disk_usage(ROOT).free > 100 * 1048576, 'Less than 100MB free; do not publish'
assert not RELEASE.exists(), 'Release already exists; inspect instead of overwriting'
old_index = (OLD / 'index.html').read_bytes()
before = containers()
files = {}
with tarfile.open(ROOT / f'shared/mapfix-web-{VERSION}.tar.gz', 'r:gz') as bundle:
    for member in bundle.getmembers():
        name = member.name
        assert member.isfile() and not name.startswith('/') and '..' not in Path(name).parts and '\\' not in name
        assert name in ('manifest.json', 'index.html') or name.startswith('assets/')
        assert name not in files and member.size < 30 * 1048576
        files[name] = bundle.extractfile(member).read()
manifest = json.loads(files.pop('manifest.json'))
assert manifest['version'] == VERSION
assert manifest['files'] == {name: sha(data) for name, data in files.items()}
shutil.copytree(OLD, PUBLIC, copy_function=os.link)
for name, data in files.items():
    target = PUBLIC / name
    assert not target.is_symlink()
    if target.is_file() and target.read_bytes() == data: continue
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_name(target.name + '.new-' + VERSION)
    assert not temporary.exists()
    temporary.write_bytes(data); temporary.chmod(0o644)
    os.replace(temporary, target)
RELEASE.chmod(0o755); PUBLIC.chmod(0o755)
backup = RELEASE / 'nginx.conf.backup'
backup.write_bytes(old_config); backup.chmod(0o600)
ctx = ssl.create_default_context(cafile=str(ROOT / 'deploy/tls/jh.crt'))

def get(path):
    with urllib.request.urlopen('https://120.26.52.141:8081' + path, context=ctx, timeout=10) as response:
        assert response.status == 200
        return response.read()

try:
    assert CONFIG.read_bytes() == old_config
    text = old_config.decode()
    assert text.count(str(OLD)) == 4
    old_header = 'school-cloud-mapfix-20261020.2' if VERSION == '20261020.3' else 'school-cloud-status-20261020.1'
    if VERSION == '20261020.4': old_header = 'school-cloud-mapfix-20261020.3'
    if VERSION == '20261020.5': old_header = 'school-cloud-mapfix-20261020.4'
    assert text.count(old_header) == 1
    CONFIG.write_text(text.replace(str(OLD), str(PUBLIC)).replace(old_header, 'school-cloud-mapfix-' + VERSION))
    subprocess.run(['nginx', '-t'], check=True)
    subprocess.run(['systemctl', 'reload', 'nginx'], check=True)
    for _ in range(20):
        if get('/') == files['index.html']: break
        time.sleep(.25)
    else: raise RuntimeError('Public index did not switch')
    for asset in re.findall(rb'(?:src|href)="(/assets/[^\"]+)"', files['index.html']):
        assert get(asset.decode()) == files[asset.decode().lstrip('/')]
    get('/health'); get('/h5/')
    assert containers() == before, 'A container changed during frontend-only release'
    assert (OLD / 'index.html').read_bytes() == old_index, 'Old release changed'
    report = {'version': manifest['version'], 'frontendOnly': True, 'publicIndexAndEntryAssetsVerified': True,
              'healthAndH5Available': True, 'allContainersUnchanged': True, 'oldReleaseIntact': True,
              'oldConfigHash': sha(old_config), 'newConfigHash': sha(CONFIG.read_bytes()),
              'diskFreeMB': shutil.disk_usage(ROOT).free // 1048576}
    (RELEASE / 'verification.json').write_text(json.dumps(report, indent=2))
    print(json.dumps(report))
except BaseException:
    CONFIG.write_bytes(old_config)
    subprocess.run(['nginx', '-t'], check=True)
    subprocess.run(['systemctl', 'reload', 'nginx'], check=True)
    print('Restored original Nginx config; old release retained.')
    raise
