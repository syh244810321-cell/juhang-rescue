"""Post-release read-only business checks; no external model calls.

Optional web login credentials arrive on stdin, never read administrator secrets.
No camera, telemetry or hardware commands; no model credentials read or sent.
"""
import collections
import hashlib
import json
from pathlib import Path
import re
import ssl
import subprocess
import sys
import time
import urllib.error
import urllib.request

ROOT = Path('/opt/juhang-rescue')
context = ssl.create_default_context(cafile=str(ROOT / 'deploy/tls/jh.crt'))
base = 'https://120.26.52.141:8081'

def call(path, body=None, auth=None):
    headers = {'Content-Type': 'application/json'}
    if auth:
        headers['Authorization'] = 'Bearer ' + auth
    try:
        with urllib.request.urlopen(urllib.request.Request(base + path, data=body, headers=headers), context=context, timeout=20) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as error:
        return error.code, b''

report = {'hardwareCommandsSent': 0, 'telemetryOrPhotosWritten': False}
status, index = call('/')
assert status == 200
expected = (ROOT / 'releases/web-status-20261020.1/public/index.html').read_bytes()
assert index == expected
for asset in re.findall(rb'(?:src|href)="(/assets/[^\"]+)"', index):
    path = asset.decode()
    status, content = call(path)
    assert status == 200 and content == (ROOT / 'releases/web-status-20261020.1/public' / path.lstrip('/')).read_bytes()
report['publicEntryAndAssetsMatchBuild'] = True
status, _ = call('/api/devices/operational')
assert status == 401
report['anonymousBusinessAccessDenied'] = True
credentials = json.load(sys.stdin)
token = None
try:
    status, body = call('/api/auth/login', json.dumps(credentials).encode())
    report['webLoginStatus'] = status
    if status == 200:
        token = json.loads(body)['token']
        status, body = call('/api/devices/operational', auth=token)
        assert status == 200
        rows = json.loads(body)
        report['operationalReadStatus'] = status
        report['connectivityCounts'] = dict(collections.Counter(row['connectivityStatus'] for row in rows))
        report['freshnessCounts'] = dict(collections.Counter(row['dataFreshness'] for row in rows))
        status, body = call('/api/sheb', auth=token)
        assert status == 200
        report['selfCheckHistoryReadable'] = True
        report['currentReadOnlySnapshot'] = [
            {key: row.get(key) for key in ('deviceId', 'connectivityStatus', 'dataFreshness', 'telemetryAgeSeconds', 'moduleHealth')}
            for row in rows]
finally:
    if token:
        status, _ = call('/api/auth/logout', b'{}', token)
        report['testSessionLoggedOut'] = status in (200, 204)

report['cloudModelRequestPerformed'] = False
(ROOT / 'releases/status-20261020.1/post-verification.json').write_text(json.dumps(report, indent=2))
print(json.dumps(report, indent=2))
