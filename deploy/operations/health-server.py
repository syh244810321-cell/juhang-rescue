"""Read-only service health; sanitized output, no login or hardware commands."""
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shutil
import subprocess
from urllib.error import HTTPError, URLError
from urllib.request import urlopen

os.umask(0o077)
http_enabled = Path('/etc/nginx/conf.d/juhang-rescue-http.conf').is_file()
report = {'checkedUtc': datetime.now(timezone.utc).isoformat(), 'publicRelease': http_enabled,
          'transport': 'HTTP' if http_enabled else 'private-preview', 'trustedTls': False, 'containers': {}}
for service in ('db', 'api', 'mqtt', 'livekit'):
    result = subprocess.run(['docker', 'inspect', '--format', '{{json .State}}', 'juhang-school-' + service + '-1'],
                            capture_output=True)
    state = json.loads(result.stdout) if result.returncode == 0 else {}
    report['containers'][service] = {'running': bool(state.get('Running')),
                                     'health': state.get('Health', {}).get('Status', 'not-configured')}
try:
    with urlopen('http://127.0.0.1:18089/', timeout=10) as response:
        report['websiteStatus'] = response.status
except (HTTPError, URLError, TimeoutError):
    report['websiteStatus'] = 0
report['diskFreeGiB'] = round(shutil.disk_usage('/opt/juhang-rescue').free / 1024**3, 2)
status = Path('/opt/juhang-rescue/shared/backup-status.json')
report['backupCompleted'] = status.is_file() and json.loads(status.read_text()).get('completed', False)
if status.is_file():
    last = datetime.fromisoformat(json.loads(status.read_text())['lastBackupUtc'])
    report['backupAgeHours'] = round((datetime.now(timezone.utc) - last).total_seconds() / 3600, 2)
report['healthy'] = (all(x['running'] and x['health'] != 'unhealthy' for x in report['containers'].values())
                     and report['websiteStatus'] == 200 and report['diskFreeGiB'] >= 5
                     and report['backupCompleted'] and report.get('backupAgeHours', 999) < 48)
Path('/opt/juhang-rescue/shared/health-status.json').write_text(json.dumps(report, indent=2) + '\n')
print(json.dumps(report))
raise SystemExit(0 if report['healthy'] else 1)
