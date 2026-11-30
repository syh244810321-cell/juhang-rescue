"""Install ONLY project-owned systemd maintenance units. No public port or proxy changes."""
from pathlib import Path
import os
import subprocess

release = Path.cwd().resolve()
if os.geteuid() != 0 or release.parent != Path('/opt/juhang-rescue/releases'):
    raise SystemExit('Run as root from this project release.')
units = {
    'juhang-rescue-backup.service': '[Unit]\nDescription=Juhang private project backup\nAfter=docker.service\nRequires=docker.service\n[Service]\nType=oneshot\nUMask=0077\nWorkingDirectory=' + str(release) + '\nExecStart=/usr/bin/python3 ' + str(release / 'deploy/backup-server.py') + '\nTimeoutStartSec=900\nNice=10\n',
    'juhang-rescue-backup.timer': '[Unit]\nDescription=Juhang daily backup schedule\n[Timer]\nOnCalendar=*-*-* 03:30:00\nRandomizedDelaySec=300\nPersistent=true\n[Install]\nWantedBy=timers.target\n',
    'juhang-rescue-health.service': '[Unit]\nDescription=Juhang read-only service health\nAfter=docker.service\n[Service]\nType=oneshot\nUMask=0077\nWorkingDirectory=' + str(release) + '\nExecStart=/usr/bin/python3 ' + str(release / 'deploy/health-server.py') + '\nTimeoutStartSec=60\n',
    'juhang-rescue-health.timer': '[Unit]\nDescription=Juhang health status every five minutes\n[Timer]\nOnBootSec=5min\nOnUnitActiveSec=5min\n[Install]\nWantedBy=timers.target\n'
}
paths = []
for name, source in units.items():
    path = Path('/etc/systemd/system') / name
    if path.is_symlink() or (path.exists() and path.read_text() != source):
        raise SystemExit('Distinct existing project unit: refusing overwrite.')
    paths.append(path)
for path in paths:
    path.write_text(units[path.name])
    path.chmod(0o644)
subprocess.run(['systemd-analyze', 'verify'] + [str(p) for p in paths], check=True)
subprocess.run(['systemctl', 'daemon-reload'], check=True)
subprocess.run(['systemctl', 'enable', '--now', 'juhang-rescue-backup.timer', 'juhang-rescue-health.timer'], check=True)
print('Project-only backup and health timers enabled; no public endpoints changed.')
