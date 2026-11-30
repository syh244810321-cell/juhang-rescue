"""Generate deployment-only secrets on the authorized school server; never print them."""
import argparse
import json
import os
from pathlib import Path
import secrets
import subprocess

ROOT = Path('/opt/juhang-rescue')
SHARED = ROOT / 'shared'
DOMAIN = 'juhang.120.26.52.141.sslip.io'
os.umask(0o077)

def run(args, **options):
    subprocess.run(args, check=True, **options)

def secret_file(path, content):
    path.write_text(content, encoding='utf-8')
    path.chmod(0o600)

parser = argparse.ArgumentParser()
parser.add_argument('mode', choices=['tls', 'secrets', 'private', 'activate'])
args = parser.parse_args()
if Path.cwd().resolve().parent != (ROOT / 'releases').resolve():
    raise SystemExit('Run from a specific /opt/juhang-rescue/releases/<version> checkout.')
SHARED.mkdir(parents=True, exist_ok=True)
if args.mode == 'tls':
    acme = SHARED / 'acme'
    acme.mkdir(exist_ok=True)
    acme.chmod(0o755)
    for public_path in (acme / '.well-known', acme / '.well-known/acme-challenge'):
        public_path.mkdir(exist_ok=True)
        public_path.chmod(0o755)
    SHARED.chmod(0o755)  # individual secrets remain 0600; nginx can traverse only public ACME paths
    destination = Path('/etc/nginx/conf.d/juhang-rescue-acme.conf')
    source = Path('deploy/nginx-acme.conf').read_bytes()
    if destination.exists() and destination.read_bytes() != source:
        raise SystemExit('Existing distinct ACME config; refusing to overwrite.')
    destination.write_bytes(source)
    run(['nginx', '-t'])
    run(['systemctl', 'reload', 'nginx'])
    venv = ROOT / 'certbot-venv'
    if not (venv / 'bin/certbot').exists():
        run(['python3', '-m', 'venv', str(venv)])
        run([str(venv / 'bin/pip'), 'install', '--index-url', 'https://pypi.org/simple', 'certbot'])
    run([str(venv / 'bin/certbot'), 'certonly', '--webroot', '-w', str(acme), '-d', DOMAIN,
         '--cert-name', DOMAIN, '--config-dir', str(SHARED / 'letsencrypt'),
         '--work-dir', str(SHARED / 'acme-work'), '--logs-dir', str(SHARED / 'acme-logs'),
         '--non-interactive', '--agree-tos', '--register-unsafely-without-email'], umask=0o022)
    print('Trusted TLS certificate obtained; no credentials printed.')
elif args.mode == 'secrets':
    credentials = SHARED / 'secrets.json'
    if credentials.exists():
        values = json.loads(credentials.read_text())
    else:
        values = {key: secrets.token_urlsafe(32) for key in [
            'DB_PASSWORD', 'DB_ROOT_PASSWORD', 'MQTT_BACKEND_PASSWORD', 'MQTT_DEVICE_PASSWORD',
            'EDGE_DEVICE_TOKEN', 'RELAY_DEVICE_TOKEN', 'LIVEKIT_API_SECRET']}
        values.update(WEB_ADMIN_PASSWORD=secrets.token_urlsafe(18), LIVEKIT_API_KEY='juhang-school',
                      DASHSCOPE_API_KEY='', AMAP_WEB_KEY='')
        secret_file(credentials, json.dumps(values, indent=2))
    # Optional keys may later be supplied privately here; no keys from unrelated projects.
    secret_file(SHARED / 'server.env', '\n'.join(f'{key}={value}' for key, value in values.items()) + '\n')
    secret_file(SHARED / 'livekit.yaml', '\n'.join([
        'port: 7880', 'bind_addresses: ["0.0.0.0"]', 'rtc:', '  tcp_port: 8083',
        '  udp_port: 8085', '  use_external_ip: false', '  node_ip: 120.26.52.141',
        'keys:', '  ' + values['LIVEKIT_API_KEY'] + ': ' + values['LIVEKIT_API_SECRET'],
        'logging:', '  level: warn', '']))
    secret_file(SHARED / 'livekit-private.yaml', '\n'.join([
        'port: 7880', 'bind_addresses: ["0.0.0.0"]', 'rtc:', '  tcp_port: 8083',
        '  use_external_ip: false', '  node_ip: 127.0.0.1',
        'keys:', '  ' + values['LIVEKIT_API_KEY'] + ': ' + values['LIVEKIT_API_SECRET'],
        'logging:', '  level: warn', '']))
    mqtt = SHARED / 'mqtt'
    mqtt.mkdir(exist_ok=True)
    secret_file(mqtt / 'passwords', 'juhang-backend:' + values['MQTT_BACKEND_PASSWORD'] + '\n'
                + 'juhang-device:' + values['MQTT_DEVICE_PASSWORD'] + '\n')
    secret_file(mqtt / 'acl', 'user juhang-backend\ntopic readwrite rescue/#\n'
                + 'user juhang-device\ntopic readwrite rescue/#\n')
    run(['docker', 'run', '--rm', '--user', '0:0', '--entrypoint', 'mosquitto_passwd',
         '-v', str(mqtt) + ':/auth', 'm.daocloud.io/docker.io/library/eclipse-mosquitto:2.0.22',
         '-U', '/auth/passwords'])
    (mqtt / 'passwords').chmod(0o600)
    print('Private deployment credentials generated. Existing credentials are preserved.')
elif args.mode == 'private':
    acme_config = Path('/etc/nginx/conf.d/juhang-rescue-acme.conf')
    if acme_config.exists():
        if acme_config.read_bytes() != Path('deploy/nginx-acme.conf').read_bytes():
            raise SystemExit('Distinct ACME config; refusing to disable.')
        disabled = SHARED / 'disabled-nginx-acme.conf'
        if disabled.exists():
            raise SystemExit('ACME disabled backup exists; inspect before proceeding.')
        acme_config.replace(disabled)  # recoverable; this project only, no public redirect during internal checks
    destination = Path('/etc/nginx/conf.d/juhang-rescue-private.conf')
    source = Path('deploy/nginx-private.conf').read_bytes()
    if destination.exists() and destination.read_bytes() != source:
        raise SystemExit('Existing distinct private config; refusing overwrite.')
    destination.write_bytes(source)
    run(['nginx', '-t'])
    run(['systemctl', 'reload', 'nginx'])
    print('Loopback-only verification proxy ready; this is not a public release.')
elif args.mode == 'activate':
    destination = Path('/etc/nginx/conf.d/juhang-rescue-tls.conf')
    source = Path('deploy/nginx-tls.conf').read_bytes()
    if destination.exists() and destination.read_bytes() != source:
        raise SystemExit('Existing distinct TLS config; refusing to overwrite.')
    destination.write_bytes(source)
    run(['nginx', '-t'])
    run(['systemctl', 'reload', 'nginx'])
    current = ROOT / 'current'
    if current.exists() and not current.is_symlink():
        raise SystemExit('current is not a symlink; refusing replacement.')
    replacement = ROOT / 'current.new'
    if replacement.exists() or replacement.is_symlink():
        raise SystemExit('current.new exists; inspect before retry.')
    replacement.symlink_to(Path.cwd().resolve(), target_is_directory=True)
    replacement.replace(current)
    print('HTTPS proxy active; current points to verified release.')
