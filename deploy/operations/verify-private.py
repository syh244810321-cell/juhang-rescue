"""Non-hardware deployment checks. Never print passwords, tokens, record bodies or secret configs."""
import json
from pathlib import Path
import socket
import struct
import subprocess
from urllib.error import HTTPError
from urllib.parse import urlencode
from urllib.request import Request, urlopen

ROOT = Path('/opt/juhang-rescue')
values = json.loads((ROOT / 'shared/secrets.json').read_text())
base = 'http://127.0.0.1:18089'
report = {}

def request(path, token=None, body=None):
    headers = {'Host': '127.0.0.1:14321', 'Origin': 'http://127.0.0.1:14321'}
    if token:
        headers['Authorization'] = 'Bearer ' + token
    data = None
    if body is not None:
        data = json.dumps(body).encode()
        headers['Content-Type'] = 'application/json'
    try:
        with urlopen(Request(base + path, data=data, headers=headers), timeout=20) as response:
            return response.status, response.read()
    except HTTPError as error:
        return error.code, b''

status, page = request('/')
report['website'] = status
assert status == 200 and b'id="app"' in page
status, _ = request('/api/devices/latest')
report['anonymous_data_denied'] = status in (401, 403)
assert report['anonymous_data_denied']
status, response = request('/api/auth/login', body={'username': 'admin', 'password': values['WEB_ADMIN_PASSWORD']})
assert status == 200
token = json.loads(response)['token']
report['admin_login'] = status
for path in ['/api/auth/me', '/api/auth/admin/accounts', '/api/devices/latest',
             '/api/devices/presence', '/api/devices/operational', '/api/events',
             '/api/dispatches', '/api/guidance', '/api/rescue-tasks',
             '/api/livekit/meeting/list', '/api/module-catalog']:
    status, data = request(path, token=token)
    report[path] = status
    assert status == 200, 'Authenticated data read failed: ' + path
status, _ = request('/api/telemetry', token=token, body={})
report['browser_cannot_impersonate_hardware'] = status in (401, 403)
assert report['browser_cannot_impersonate_hardware']
status, data = request('/api/cameras/helmets/helmet_01/snapshots', token=token)
assert status == 200
snapshots = json.loads(data)
report['snapshots_visible'] = len(snapshots)
for snapshot in snapshots:
    status, image = request(snapshot['imageUrl'], token=token)
    assert status == 200 and len(image) > 0
report['snapshot_files_readable'] = True

status, data = request('/api/livekit/token', token=token,
    body={'roomId': 'deployment-check', 'clientType': 'web', 'callType': 'video',
          'startWithMic': False, 'startWithCamera': False})
assert status == 200
media = json.loads(data)
report['livekit_token_enabled'] = media['enabled']
report['livekit_url_matches_local_proxy'] = media['url'] == 'ws://127.0.0.1:14321'
assert report['livekit_token_enabled'] and report['livekit_url_matches_local_proxy']
status, _ = request('/rtc/validate?' + urlencode({'access_token': media['token']}))
report['livekit_signal_token_validation'] = status
assert status == 200

# Authenticate directly over this project's Docker bridge. No device telemetry is injected.
inspection = subprocess.run(['docker', 'inspect', 'juhang-school-mqtt-1'], capture_output=True, check=True)
broker = next(iter(json.loads(inspection.stdout)[0]['NetworkSettings']['Networks'].values()))['IPAddress']
def mqtt_string(value):
    encoded = value.encode()
    return struct.pack('!H', len(encoded)) + encoded
def remaining_length(size):
    result = bytearray()
    while True:
        digit = size % 128
        size //= 128
        result.append(digit | (128 if size else 0))
        if not size:
            return bytes(result)
def mqtt_login(password):
    payload = mqtt_string('MQTT') + b'\x04\xc2\x00\x1e' + mqtt_string('deployment-check') + mqtt_string('juhang-backend') + mqtt_string(password)
    with socket.create_connection((broker, 1883), timeout=5) as connection:
        connection.sendall(b'\x10' + remaining_length(len(payload)) + payload)
        reply = connection.recv(4)
        assert len(reply) == 4 and reply[:2] == b'\x20\x02'
        if reply[-1] == 0:
            connection.sendall(b'\xe0\x00')
        return reply[-1]
report['mqtt_valid_auth'] = mqtt_login(values['MQTT_BACKEND_PASSWORD']) == 0
report['mqtt_invalid_auth_denied'] = mqtt_login('invalid-deployment-check') != 0
assert report['mqtt_valid_auth'] and report['mqtt_invalid_auth_denied']
request('/api/auth/logout', token=token, body={})
report['hardware_commands_sent'] = 0
report['public_release'] = False
counts = json.loads((ROOT / 'shared/incoming/juhang_private_migration_20261010/source-counts.json').read_text(encoding='utf-8-sig'))
compose = ['docker', 'compose', '--env-file', str(ROOT / 'shared/server.env'),
           '-f', 'compose.yaml', '-f', 'compose.private.yaml']
for database in ('juhang_local_20261010', 'juhang_rescue_cloud'):
    for table, expected in counts.items():
        result = subprocess.run(compose + ['exec', '-T', 'db', 'sh', '-c',
            'MYSQL_PWD="$MYSQL_ROOT_PASSWORD" exec mysql --user=root --batch --skip-column-names "$@"',
            'mysql', database, '--execute=SELECT COUNT(*) FROM `' + table + '`'],
            capture_output=True, check=True)
        assert int(result.stdout.strip()) == expected, 'Preserved source table row count mismatch'
report['archive_and_working_copy_all_source_rows_preserved'] = True
(ROOT / 'shared/private-verification.json').write_text(json.dumps(report, indent=2))
print(json.dumps(report))
