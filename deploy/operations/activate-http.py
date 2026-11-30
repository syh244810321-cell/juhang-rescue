"""Activate exactly this project's user-authorized IP/HTTP entry; never alter another project."""
from pathlib import Path
import json
import socket
import subprocess

release = Path.cwd().resolve()
if release != Path('/opt/juhang-rescue/releases/20261010.1'):
    raise SystemExit('Unexpected release path.')
source = (release / 'deploy/nginx-http.conf').read_bytes()
destination = Path('/etc/nginx/conf.d/juhang-rescue-http.conf')
if destination.is_symlink() or (destination.exists() and destination.read_bytes() != source):
    raise SystemExit('Distinct existing config; refusing overwrite.')
if not destination.exists():
    with socket.socket() as check:
        try:
            check.bind(('0.0.0.0', 8081))
        except OSError:
            raise SystemExit('8081 already occupied; refusing interference.')
    destination.write_bytes(source)
    destination.chmod(0o644)
result = subprocess.run(['nginx', '-t'], capture_output=True)
if result.returncode:
    disabled = Path('/opt/juhang-rescue/shared/failed-http-config-20261012.conf')
    if disabled.exists():
        raise SystemExit('Validation failed; do not reload, inspect project config privately.')
    destination.replace(disabled)
    raise SystemExit('Validation failed; project config recoverably disabled. Existing running nginx unchanged.')
subprocess.run(['systemctl', 'reload', 'nginx'], check=True)
print(json.dumps({'httpConfigured': True, 'port': 8081, 'trustedTls': False,
                  'publicAccessStillRequiresExternalVerification': True, 'otherProjectsChanged': False}))
