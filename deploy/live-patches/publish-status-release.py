"""Minimal, guarded API class patch + frontend release. No database/schema writes.

First run --inspect to capture the ACTUAL running JAR and inspect compatibility.
Run --publish only after reviewing the inspect result. On failure restore config
and API image; keep staged files, backups and the old image for manual recovery.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import ssl
import subprocess
import sys
import tarfile
import time
import urllib.error
import urllib.request
import zipfile

ROOT = Path('/opt/juhang-rescue')
RELEASE = ROOT / 'releases/status-20261020.1'
CHECKOUT = ROOT / 'releases/20261010.1'
OLD_WEB = ROOT / 'releases/web-map-20261012.2/public'
WEB = ROOT / 'releases/web-status-20261020.1/public'
NGINX = Path('/etc/nginx/conf.d/juhang-rescue-http.conf')
OLD_NGINX_HASH = 'c6429814436f0a84c85421efae7b720ed04b8bb066cf73d2452c7722f0a4ad97'
RUNNING_JAR_HASH = '21c73d2c01fb76db2ef4fae542f2571d5b52b4fbf753ac4f462c8bba6f6f7991'
OLD_IMAGE = 'juhang-school-api:20261010.1'
NEW_IMAGE = 'juhang-school-api:status-20261020.1'
COMPOSE = CHECKOUT / 'compose.yaml'
COMMAND = ['docker', 'compose', '-p', 'juhang-school', '--env-file', str(ROOT / 'shared/server.env'),
           '-f', str(COMPOSE), '-f', str(CHECKOUT / 'compose.private.yaml')]

def sha(data):
    return hashlib.sha256(data).hexdigest()

def run(args):
    return subprocess.run(args, check=True, capture_output=True, text=True).stdout.strip()

def api_inspect():
    return json.loads(run(['docker', 'inspect', 'juhang-school-api-1']))[0]

def containers():
    return dict(line.split(':', 1) for line in run(['docker', 'ps', '--format', '{{.Names}}:{{.ID}}']).splitlines())

def health():
    with urllib.request.urlopen('http://127.0.0.1:18081/health', timeout=5) as response:
        return response.status == 200

def wait_health():
    for _ in range(60):
        try:
            if health():
                return
        except (OSError, urllib.error.URLError):
            pass
        time.sleep(1)
    raise RuntimeError('API health did not recover')

if sys.argv[1:] not in (['--inspect'], ['--publish']):
    raise SystemExit('Use --inspect or --publish')
assert sha(NGINX.read_bytes()) == OLD_NGINX_HASH, 'Nginx changed; stop and review'
assert shutil.disk_usage(ROOT).free > 700 * 1024 * 1024, 'Insufficient disk headroom'
api_before = api_inspect()
assert api_before['Config']['Image'] == OLD_IMAGE
assert run(['docker', 'exec', 'juhang-school-api-1', 'sha256sum', '/app/app.jar']).split()[0] == RUNNING_JAR_HASH
RELEASE.mkdir(mode=0o755, exist_ok=True)
original = RELEASE / 'running-original.jar'
if not original.exists():
    run(['docker', 'cp', 'juhang-school-api-1:/app/app.jar', str(original)])
assert sha(original.read_bytes()) == RUNNING_JAR_HASH
bundle_path = ROOT / 'shared/status-20261020.1.tar.gz'
files = {}
with tarfile.open(bundle_path, 'r:gz') as bundle:
    for entry in bundle.getmembers():
        name = entry.name
        assert entry.isfile() and not entry.issym() and not entry.islnk()
        assert not name.startswith('/') and '..' not in Path(name).parts and '\\' not in name
        assert name == 'manifest.json' or name.startswith('classes/cn/juhang/rescue/') or name == 'web/index.html' or name.startswith('web/assets/')
        assert name not in files and entry.size < 30 * 1024 * 1024
        files[name] = bundle.extractfile(entry).read()
manifest = json.loads(files.pop('manifest.json'))
assert manifest['version'] == '20261020.1'
assert {name: sha(data) for name, data in files.items()} == manifest['files']
expected_names = {'cn/juhang/rescue/sheb/ShebService.class', 'cn/juhang/rescue/device/DevicePresenceService.class', 'cn/juhang/rescue/device/DeviceOperationalService.class'}
assert set(manifest['expectedOldClasses']) == expected_names
assert {name[8:] for name in files if name.startswith('classes/')} == expected_names
with zipfile.ZipFile(original) as actual, zipfile.ZipFile(CHECKOUT / 'release/rescue-command-backend.jar') as host:
    for name, expected in manifest['expectedOldClasses'].items():
        assert sha(actual.read('BOOT-INF/classes/' + name)) == expected, 'Runtime class changed: ' + name
    changed_classes = [name for name in actual.namelist() if name.startswith('BOOT-INF/classes/') and name.endswith('.class')
                       and (name not in host.namelist() or sha(actual.read(name)) != sha(host.read(name)))]
print(json.dumps({'runtimeJarVerified': True, 'runtimeVsHostChangedClasses': changed_classes,
                  'replacements': sorted(expected_names), 'diskFreeMB': shutil.disk_usage(ROOT).free // 1048576}), flush=True)
if sys.argv[1] == '--inspect':
    raise SystemExit(0)

before_containers = containers()
old_compose = COMPOSE.read_bytes()
old_nginx = NGINX.read_bytes()
compose_text = old_compose.decode()
assert compose_text.count(OLD_IMAGE) == 1 and NEW_IMAGE not in compose_text
old_model = json.loads(run(COMMAND + ['config', '--format', 'json']))
assert old_model['services']['api']['image'] == OLD_IMAGE
assert not WEB.parent.exists(), 'Staging already exists; inspect before resuming'
shutil.copytree(OLD_WEB, WEB, copy_function=os.link)
for name, data in files.items():
    if not name.startswith('web/'):
        continue
    target = WEB / name[4:]
    assert not target.is_symlink()
    target.parent.mkdir(parents=True, exist_ok=True)
    temp = target.with_name(target.name + '.status-new')
    assert not temp.exists()
    temp.write_bytes(data)
    temp.chmod(0o644)
    os.replace(temp, target)  # Never overwrite bytes in an old-release hardlink.
for path in [WEB.parent, WEB]:
    path.chmod(0o755)

patched = RELEASE / 'app.jar'
with zipfile.ZipFile(original) as source, zipfile.ZipFile(patched, 'w') as target:
    assert len(source.namelist()) == len(set(source.namelist()))
    for info in source.infolist():
        replacement = 'classes/' + info.filename[len('BOOT-INF/classes/'):] if info.filename.startswith('BOOT-INF/classes/') else ''
        target.writestr(info, files[replacement] if replacement in files else source.read(info.filename))
with zipfile.ZipFile(original) as old, zipfile.ZipFile(patched) as new:
    assert old.namelist() == new.namelist()
    differences = [name for name in old.namelist() if old.read(name) != new.read(name)]
    assert set(differences) == {'BOOT-INF/classes/' + name for name in expected_names}
    assert all(old.getinfo(name).compress_type == new.getinfo(name).compress_type for name in old.namelist())
(RELEASE / 'Dockerfile').write_text('FROM ' + OLD_IMAGE + '\nCOPY app.jar /app/app.jar\nLABEL cn.juhang.status.version="20261020.1"\n')
run(['docker', 'build', '--pull=false', '--network=none', '-t', NEW_IMAGE, str(RELEASE)])
for name, data in [('compose.yaml.backup', old_compose), ('nginx.conf.backup', old_nginx)]:
    backup = RELEASE / name
    assert not backup.exists()
    backup.write_bytes(data)
    backup.chmod(0o600)
changed = False
try:
    assert sha(NGINX.read_bytes()) == OLD_NGINX_HASH and COMPOSE.read_bytes() == old_compose
    changed = True
    COMPOSE.write_text(compose_text.replace(OLD_IMAGE, NEW_IMAGE))
    new_model = json.loads(run(COMMAND + ['config', '--format', 'json']))
    new_model['services']['api']['image'] = OLD_IMAGE
    assert new_model == old_model, 'Compose changed beyond API image'
    run(COMMAND + ['up', '-d', '--no-deps', '--no-build', '--pull', 'never', 'api'])
    wait_health()
    api_after = api_inspect()
    assert dict(item.split('=', 1) for item in api_after['Config']['Env']) == dict(item.split('=', 1) for item in api_before['Config']['Env']), 'Runtime environment changed'
    assert api_after['HostConfig']['PortBindings'] == api_before['HostConfig']['PortBindings']
    assert api_after['Mounts'] == api_before['Mounts']
    for name, container in before_containers.items():
        if name != 'juhang-school-api-1':
            assert containers().get(name) == container, 'Unrelated container changed: ' + name
    assert run(['docker', 'exec', 'juhang-school-api-1', 'sha256sum', '/app/app.jar']).split()[0] == sha(patched.read_bytes())
    assert old_nginx.decode().count(str(OLD_WEB)) == 4
    NGINX.write_text(old_nginx.decode().replace(str(OLD_WEB), str(WEB)).replace('school-cloud-http-map-20261012.2', 'school-cloud-status-20261020.1'))
    run(['nginx', '-t'])
    run(['systemctl', 'reload', 'nginx'])
    context = ssl.create_default_context(cafile=str(ROOT / 'deploy/tls/jh.crt'))
    expected_index = (WEB / 'index.html').read_bytes()
    for _ in range(20):
        with urllib.request.urlopen('https://120.26.52.141:8081/', context=context, timeout=10) as response:
            if response.read() == expected_index:
                break
        time.sleep(.25)
    else:
        raise RuntimeError('Public HTTPS index mismatch')
    for part in ('/health', '/h5/'):
        with urllib.request.urlopen('https://120.26.52.141:8081' + part, context=context, timeout=10) as response:
            assert response.status == 200
    report = {'version': manifest['version'], 'apiImage': NEW_IMAGE, 'patchedClasses': differences,
              'apiEnvironmentUnchanged': True, 'otherContainersUnchanged': True,
              'publicHttpsIndexVerified': True, 'h5Available': True, 'databaseMigration': False,
              'originalRuntimeJarSha256': RUNNING_JAR_HASH, 'newJarSha256': sha(patched.read_bytes()),
              'diskFreeMB': shutil.disk_usage(ROOT).free // 1048576}
    (RELEASE / 'verification.json').write_text(json.dumps(report, indent=2))
    print(json.dumps(report), flush=True)
except BaseException:
    if changed:
        COMPOSE.write_bytes(old_compose)
        NGINX.write_bytes(old_nginx)
        run(COMMAND + ['up', '-d', '--no-deps', '--no-build', '--pull', 'never', 'api'])
        wait_health()
        run(['nginx', '-t'])
        run(['systemctl', 'reload', 'nginx'])
        print('Rolled back API image and Nginx; staged files retained.', flush=True)
    raise
