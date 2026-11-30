"""HTTP entry + temporary image round-trip. Never print credentials or record contents."""
import json
from pathlib import Path
import secrets
from urllib.error import HTTPError
from urllib.request import Request, urlopen

values = json.loads(Path('/opt/juhang-rescue/shared/secrets.json').read_text())
base = 'http://127.0.0.1:8081'
report = {'trustedTls': False, 'hardwareCommandsSent': 0}
token = None
created = None

def call(path, method='GET', body=None, headers=None):
    request_headers = {'Host': '120.26.52.141:8081', 'Origin': 'http://120.26.52.141:8081'}
    if headers:
        request_headers.update(headers)
    try:
        with urlopen(Request(base + path, data=body, headers=request_headers, method=method), timeout=20) as reply:
            return reply.status, reply.read()
    except HTTPError as error:
        return error.code, b''

try:
    status, page = call('/')
    assert status == 200 and b'id="app"' in page
    report['website'] = status
    status, _ = call('/api/devices/latest')
    assert status in (401, 403)
    report['anonymousBusinessDataDenied'] = True
    status, body = call('/api/auth/login', method='POST',
        body=json.dumps({'username': 'admin', 'password': values['WEB_ADMIN_PASSWORD']}).encode(),
        headers={'Content-Type': 'application/json'})
    assert status == 200
    token = json.loads(body)['token']
    auth = {'Authorization': 'Bearer ' + token}
    report['login'] = status
    status, body = call('/api/cameras/helmets/helmet_01/snapshots', headers=auth)
    assert status == 200
    before = json.loads(body)
    before_ids = {row['id'] for row in before}
    assert before, 'No existing image available for round-trip check'
    status, image = call(before[0]['imageUrl'], headers=auth)
    assert status == 200 and len(image) > 0
    boundary = 'juhang-upload-check-' + secrets.token_hex(12)
    multipart = (('--' + boundary + '\r\nContent-Disposition: form-data; name="image"; filename="connectivity-check.jpg"\r\n'
                  'Content-Type: image/jpeg\r\n\r\n').encode() + image + ('\r\n--' + boundary + '--\r\n').encode())
    upload_headers = {'Content-Type': 'multipart/form-data; boundary=' + boundary}
    status, _ = call('/api/cameras/camera_01/snapshots', method='POST', body=multipart, headers=upload_headers)
    assert status in (401, 403)
    report['unauthenticatedUploadDenied'] = True
    upload_headers['X-Edge-Device-Token'] = values['EDGE_DEVICE_TOKEN']
    status, body = call('/api/cameras/camera_01/snapshots', method='POST', body=multipart, headers=upload_headers)
    assert status == 201
    created = json.loads(body)
    report['authenticatedMultipartUpload'] = status
    status, received = call(created['imageUrl'], headers=auth)
    assert status == 200 and received == image
    report['uploadedImageReadableAndBytesMatch'] = True
    status, _ = call('/rtc')
    assert status == 503
    report['realTimeMediaDeferred'] = True
finally:
    if created and token:
        status, _ = call('/api/cameras/camera_01/snapshots/' + str(created['id']), method='DELETE',
                         headers={'Authorization': 'Bearer ' + token})
        report['onlyCreatedTestSnapshotRemoved'] = status == 204
        assert status == 204, 'Test snapshot cleanup failed; inspect its recorded ID privately'
        status, body = call('/api/cameras/helmets/helmet_01/snapshots', headers={'Authorization': 'Bearer ' + token})
        assert status == 200 and {row['id'] for row in json.loads(body)} == before_ids
        report['originalSnapshotsUnchanged'] = True
    if token:
        call('/api/auth/logout', method='POST', body=b'{}', headers={'Authorization': 'Bearer ' + token,
                                                                  'Content-Type': 'application/json'})
Path('/opt/juhang-rescue/shared/http-verification.json').write_text(json.dumps(report, indent=2) + '\n')
print(json.dumps(report))
