"""Read-only connectivity checks; never capture, publish telemetry, or print credentials."""
import hashlib
import json
from pathlib import Path
import re
import socket
import ssl
import struct
import urllib.error
import urllib.request
import uuid

ROOT = Path(__file__).resolve().parents[1]
config = (ROOT / 'include/camera_secrets.h').read_text(encoding='utf-8')

def value(name):
    match = re.search(r'^\s*#define\s+' + name + r'\s+([^\r\n]+)', config, re.M)
    assert match, 'Missing configuration field: ' + name
    raw = match.group(1).strip()
    return json.loads(raw) if raw.startswith('"') else raw

host, port = value('CAMERA_API_HOST'), int(value('CAMERA_API_PORT'))
assert value('CAMERA_API_TLS') == 'true' and host == '120.26.52.141' and port == 8081
token = value('CAMERA_EDGE_DEVICE_TOKEN')
assert token
trust = (ROOT / '../../firmware/include/platform_server_trust.h').resolve().read_text()
pem = re.search(r'-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----', trust, re.S).group(0)
context = ssl.create_default_context(cadata=pem)
report = {'httpsCertificateVerified': True, 'captureCommandsSent': 0, 'heartbeatOrTelemetryWritten': False}

def call(path, body=None, headers=None):
    request = urllib.request.Request(f'https://{host}:{port}' + path, data=body, headers=headers or {})
    try:
        with urllib.request.urlopen(request, context=context, timeout=15) as reply:
            return reply.status, reply.read()
    except urllib.error.HTTPError as error:
        return error.code, b''

status, _ = call('/health')
assert status == 200
report['health'] = status
status, _ = call('/api/mission-context', headers={'X-Edge-Device-Token': token})
assert status == 200, 'Mission context device authentication failed'
report['authenticatedMissionRead'] = status
status, _ = call('/api/cameras/camera_01/snapshots', body=b'--verify-empty--\r\n',
                 headers={'Content-Type': 'multipart/form-data; boundary=verify-empty', 'X-Edge-Device-Token': token})
assert status == 400, 'Expected authenticated request to reject absent image'
report['uploadAuthenticatedButMissingImageRejected'] = status

def text(value):
    raw = value.encode()
    return struct.pack('!H', len(raw)) + raw

payload = text('camera-validation-' + uuid.uuid4().hex[:12]) + text(value('CAMERA_MQTT_USERNAME')) + text(value('CAMERA_MQTT_PASSWORD'))
packet = text('MQTT') + b'\x04\xc2\x00\x0a' + payload
size, encoded = len(packet), bytearray()
while True:
    digit = size % 128
    size //= 128
    encoded.append(digit | (128 if size else 0))
    if not size:
        break
with socket.create_connection((value('CAMERA_MQTT_HOST'), int(value('CAMERA_MQTT_PORT'))), timeout=10) as client:
    client.sendall(b'\x10' + encoded + packet)
    response = b''
    while len(response) < 4:
        chunk = client.recv(4 - len(response))
        assert chunk, 'MQTT disconnected before CONNACK'
        response += chunk
    assert response == b'\x20\x02\x00\x00', 'MQTT credentials not accepted'
    client.sendall(b'\xe0\x00')
report['mqttAuthenticationAcceptedNoPublish'] = True

for name, location, marker in [
    ('camera', Path('C:/Users/ASUS/.platformio/build/juhang-camera/esp32-s3-cam/firmware.bin'), b'school-cloud-camera-20261020-r1'),
    ('helmet', Path('C:/Users/ASUS/.platformio/build/rescue-helmet/esp32-s3-n16r8/firmware.bin'), b'school-cloud-20261020-r3'),
]:
    binary = location.read_bytes()
    assert marker in binary, name + ' binary version mismatch'
    report[name] = {'version': marker.decode(), 'bytes': len(binary), 'sha256': hashlib.sha256(binary).hexdigest()}
print(json.dumps(report, indent=2))
