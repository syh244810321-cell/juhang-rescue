"""Set the authorized project's model key from stdin; never print credentials.

Run only on the school server. Uses existing images, preserves teammate Compose
overrides, and rolls back the two private config files if activation fails.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
from datetime import datetime, timezone
from urllib.error import HTTPError, URLError
from urllib.request import urlopen

ROOT = Path('/opt/juhang-rescue')
RELEASE = ROOT / 'releases/20261010.1'
SHARED = ROOT / 'shared'
ENV_FILE = SHARED / 'server.env'
SECRETS_FILE = SHARED / 'secrets.json'
os.umask(0o077)


def run(args):
    result = subprocess.run(args, cwd=RELEASE, capture_output=True, text=True, timeout=90)
    if result.returncode:
        raise RuntimeError('Deployment command failed; private output suppressed')
    return result.stdout


def inspect(name):
    return json.loads(run(['docker', 'inspect', name]))[0]


def health():
    with urlopen('http://127.0.0.1:18081/health', timeout=5) as response:
        return json.loads(response.read())


def wait_health(configured):
    deadline = time.monotonic() + 120
    while time.monotonic() < deadline:
        try:
            data = health()
            if data.get('ok') and bool(data.get('configured')) == configured:
                return
        except (URLError, HTTPError, TimeoutError, ConnectionError, json.JSONDecodeError):
            pass
        time.sleep(2)
    raise RuntimeError('Backend health verification timed out')


def replace_private(path, content):
    temporary = path.with_name(path.name + '.voice-config.tmp')
    with temporary.open('xb') as stream:
        stream.write(content)
        stream.flush()
        os.fsync(stream.fileno())
    temporary.chmod(0o600)
    os.replace(temporary, path)
    path.chmod(0o600)


payload = json.load(sys.stdin)
key = payload.get('DASHSCOPE_API_KEY', '')
restore_rejected_key = payload.get('restoreRejectedKey') is True
assert isinstance(key, str) and key.startswith('sk-') and len(key) >= 20
assert not any(character.isspace() for character in key)
assert shutil.disk_usage(ROOT).free >= 200 * 1024 * 1024, 'Insufficient activation headroom'
before = inspect('juhang-school-api-1')
labels = before['Config']['Labels']
assert labels['com.docker.compose.project'] == 'juhang-school'
assert labels['com.docker.compose.project.working_dir'] == str(RELEASE)
assert set(labels['com.docker.compose.project.config_files'].split(',')) == {
    str(RELEASE / 'compose.yaml'), str(RELEASE / 'compose.private.yaml')}
runtime = dict(item.split('=', 1) for item in before['Config']['Env'])
assert not runtime.get('DASHSCOPE_API_KEY') or runtime['DASHSCOPE_API_KEY'] == key, 'Different runtime key exists'
if restore_rejected_key:
    assert runtime.get('DASHSCOPE_API_KEY') == key
    candidates = sorted(SHARED.glob('voice-config-backup-20261019T*'))
    assert candidates and candidates[-1].resolve().parent == SHARED.resolve()
    prior = json.loads((candidates[-1] / 'secrets.json').read_text())
    assert prior.get('DASHSCOPE_API_KEY', '') == '', 'Original key was not blank'
others = {name: inspect(name)['Id'] for name in (
    'juhang-school-db-1', 'juhang-school-mqtt-1', 'juhang-school-livekit-1')}
nginx_file = Path('/etc/nginx/conf.d/juhang-rescue-http.conf')
nginx_bytes = nginx_file.read_bytes()
old_json, old_env = SECRETS_FILE.read_bytes(), ENV_FILE.read_bytes()
values = json.loads(old_json)
assert not values.get('DASHSCOPE_API_KEY') or values['DASHSCOPE_API_KEY'] == key, 'Different stored key exists'
if restore_rejected_key:
    key = ''
lines = old_env.decode().splitlines(keepends=True)
assert sum(line.startswith('DASHSCOPE_API_KEY=') for line in lines) == 1
compose = ['docker', 'compose', '--env-file', str(ENV_FILE),
           '-f', str(RELEASE / 'compose.yaml'), '-f', str(RELEASE / 'compose.private.yaml')]
initial_config = json.loads(run(compose + ['config', '--format', 'json']))
for name, value in initial_config['services']['api']['environment'].items():
    assert str(value) == runtime.get(name), 'Unrelated configuration drift detected'
if runtime.get('DASHSCOPE_API_KEY') == key and values.get('DASHSCOPE_API_KEY') == key:
    wait_health(bool(key))
    print(json.dumps({'alreadyConfigured': True, 'configured': bool(key)}))
    sys.exit(0)

backup = SHARED / ('voice-config-backup-' + datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ'))
backup.mkdir(mode=0o700)
for name, content in [('server.env', old_env), ('secrets.json', old_json)]:
    with (backup / name).open('xb') as stream:
        stream.write(content)
    (backup / name).chmod(0o600)
values['DASHSCOPE_API_KEY'] = key
changed = False
stage = 'private_configuration'
try:
    changed = True
    replace_private(SECRETS_FILE, (json.dumps(values, indent=2) + '\n').encode())
    replace_private(ENV_FILE, ''.join('DASHSCOPE_API_KEY=' + key + '\n'
                    if line.startswith('DASHSCOPE_API_KEY=') else line for line in lines).encode())
    stage = 'configuration_guard'
    updated = json.loads(run(compose + ['config', '--format', 'json']))
    expected = json.loads(json.dumps(initial_config))
    expected['services']['api']['environment']['DASHSCOPE_API_KEY'] = key
    assert updated == expected, 'Unexpected Compose changes'
    stage = 'api_activation'
    print('Private configuration checked; restarting only this project API.', flush=True)
    run(compose + ['up', '-d', '--no-deps', '--no-build', '--pull', 'never', 'api'])
    stage = 'health_verification'
    wait_health(bool(key))
    active = inspect('juhang-school-api-1')
    active_env = dict(item.split('=', 1) for item in active['Config']['Env'])
    assert active_env == {**runtime, 'DASHSCOPE_API_KEY': key}
    assert all(inspect(name)['Id'] == identity for name, identity in others.items())
    assert nginx_file.read_bytes() == nginx_bytes
    print(json.dumps({'configured': bool(key), 'onlyApiRestarted': True,
                      'teammateMediaProxyUnchanged': True, 'otherServicesUnchanged': True,
                      'privateBackupCreated': True, 'rejectedKeyRestored': restore_rejected_key,
                      'liveProviderTestPending': not restore_rejected_key}), flush=True)
except Exception as error:
    if changed:
        replace_private(SECRETS_FILE, old_json)
        replace_private(ENV_FILE, old_env)
        run(compose + ['up', '-d', '--no-deps', '--no-build', '--pull', 'never', 'api'])
        wait_health(bool(runtime.get('DASHSCOPE_API_KEY')))
    print(json.dumps({'configured': False, 'rolledBack': changed,
                      'failedStage': stage, 'errorType': type(error).__name__}), flush=True)
    sys.exit(1)
