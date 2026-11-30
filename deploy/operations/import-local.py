"""Import a verified LOCAL backup into empty project databases. Never overwrite existing tables."""
import json
from pathlib import Path
import re
import subprocess

ROOT = Path('/opt/juhang-rescue')
INCOMING = ROOT / 'shared/incoming/juhang_private_migration_20261010'
COMPOSE = ['docker', 'compose', '--env-file', str(ROOT / 'shared/server.env'),
           '-f', 'compose.yaml', '-f', 'compose.private.yaml']

if Path.cwd().resolve().parent != (ROOT / 'releases').resolve():
    raise SystemExit('Run in a specific project release directory.')
expected = json.loads((INCOMING / 'source-counts.json').read_text(encoding='utf-8-sig'))
for table in expected:
    if not re.fullmatch(r'[a-zA-Z0-9_]+', table):
        raise SystemExit('Unexpected source identifier.')

def mysql(database, query=None, dump=None):
    args = COMPOSE + ['exec', '-T', 'db', 'sh', '-c',
        'MYSQL_PWD="$MYSQL_ROOT_PASSWORD" exec mysql --user=root --default-character-set=utf8mb4 --batch --skip-column-names "$@"',
        'mysql', database]
    if query is not None:
        args += ['--execute=' + query]
    result = subprocess.run(args, stdin=dump, capture_output=True, check=False)
    if result.returncode:
        raise SystemExit('Project database operation failed; backup retained; inspect server privately.')
    return result.stdout.decode('utf-8').strip()

archive = 'juhang_local_20261010'
mysql('mysql', 'CREATE DATABASE IF NOT EXISTS ' + archive + ' CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci')
for destination in (archive, 'juhang_rescue'):
    existing = mysql('mysql', "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema='" + destination + "'")
    if existing != '0':
        raise SystemExit('Destination has tables; refusing re-import or overwrite: ' + destination)
for destination in (archive, 'juhang_rescue'):
    with (INCOMING / 'local-rescue-command.sql').open('rb') as dump:
        mysql(destination, dump=dump)
    for table, count in expected.items():
        if int(mysql(destination, 'SELECT COUNT(*) FROM `' + table + '`')) != count:
            raise SystemExit('Imported row-count mismatch; keep all backups and stop.')

subprocess.run(['docker', 'volume', 'create', 'juhang-school_juhang-media'], check=True, capture_output=True)
subprocess.run(['docker', 'run', '--rm', '--user', '0:0', '--entrypoint', 'sh',
    '-v', str(INCOMING / 'camera') + ':/incoming:ro',
    '-v', 'juhang-school_juhang-media:/data', 'juhang-school-api:20261010.1',
    '-c', 'mkdir -p /data/camera /data/tts-out && cp -an /incoming/. /data/camera/ && chown -R 10001:10001 /data'],
    check=True, capture_output=True)
files = mysql('juhang_rescue', 'SELECT media_path FROM camera_snapshots').splitlines()
missing = sum(not (INCOMING / 'camera' / name).is_file() for name in files)
if missing:
    raise SystemExit('Some database image files are missing; retained archive is intact; inspect privately.')
print(json.dumps({'source': 'local-rescue-command, NOT old Alibaba cloud',
    'verified_tables': len(expected), 'verified_rows': sum(expected.values()),
    'referenced_images_found': len(files), 'archive_database': archive,
    'working_database': 'juhang_rescue', 'original_source_unchanged': True}))
