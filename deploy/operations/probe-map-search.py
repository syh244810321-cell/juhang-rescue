"""Read-only map-search diagnostic. No device positions, commands or secrets printed."""
import json
from pathlib import Path
import ssl
import sys
import urllib.request
import urllib.parse
import urllib.error

context = ssl.create_default_context(cafile='/opt/juhang-rescue/deploy/tls/jh.crt')
base = 'https://120.26.52.141:8081'
credentials = json.load(sys.stdin)
def call(path, body=None, token=None):
    headers = {'Content-Type': 'application/json'}
    if token: headers['Authorization'] = 'Bearer ' + token
    request = urllib.request.Request(base + path, data=None if body is None else json.dumps(body).encode(), headers=headers)
    try:
        with urllib.request.urlopen(request, context=context, timeout=25) as response:
            data = response.read()
            return response.status, json.loads(data) if data else {}
    except urllib.error.HTTPError as error:
        return error.code, {}

token = None
report = {'deviceDataSent': False, 'hardwareCommandsSent': 0, 'queries': []}
try:
    status, session = call('/api/auth/login', credentials)
    report['loginStatus'] = status
    if status == 200:
        token = session['token']
        for keyword in ([] if '--region' in sys.argv else ['鹿城区', '龙湾区', '温州医科大学', '温州市人民医院']):
            status, result = call('/api/geocode/search?keyword=' + urllib.parse.quote(keyword), token=token)
            report['queries'].append(dict(keyword=keyword, httpStatus=status, serviceStatus=result.get('status'), message=result.get('message'), resultCount=len(result.get('results', [])), firstNames=[item.get('name') for item in result.get('results', [])[:3]]))
        if '--region' in sys.argv:
            # Public Yandang demonstration extent, NOT a user's mission/device location.
            params = dict(west='121.011179',south='28.352778',east='121.055321',north='28.394902',coordinateSystem='GCJ-02')
            query = '/api/geocode/region-places?' + urllib.parse.urlencode(params)
            report['withoutConsentStatus'], _ = call(query, token=token)
            report['anonymousStatus'], _ = call(query + '&onlineAllowed=true')
            status, result = call(query + '&onlineAllowed=true', token=token)
            report['publicDemoRegion'] = dict(httpStatus=status,serviceStatus=result.get('status'),resultCount=len(result.get('results',[])),firstNames=[p.get('name') for p in result.get('results',[])[:12]],message=result.get('message'))
            record = {'boundsWgs84':dict(west=121.007,south=28.356,east=121.051,north=28.398),'response':result,'publicDemoOnly':True}
            Path('/opt/juhang-rescue/releases/region-names-20261020.5/public-demo-result.json').write_text(json.dumps(record,ensure_ascii=False))
finally:
    if token:
        status, _ = call('/api/auth/logout', {}, token)
        report['testSessionLoggedOut'] = status in (200, 204)
print(json.dumps(report, ensure_ascii=False))
