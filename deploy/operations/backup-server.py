"""Project-only backups. No credentials or record contents are printed; nothing is deleted."""
import argparse
from datetime import datetime, timezone
import fcntl
import gzip
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile

ROOT = Path('/opt/juhang-rescue')
SHARED = ROOT / 'shared'
BACKUPS = SHARED / 'backups'
DATABASES = ('juhang_rescue_cloud', 'juhang_local_20261010')
os.umask(0o077)

def docker_sql(database, sql=None, input_data=None):
    command = ['docker', 'exec', '-i', 'juhang-school-db-1', 'sh', '-c',
               'MYSQL_PWD="$MYSQL_ROOT_PASSWORD" exec mysql -uroot --batch --skip-column-names "$@"',
               'mysql', database]
    if sql is not None:
        command.append('--execute=' + sql)
    result = subprocess.run(command, input=input_data, capture_output=True)
    if result.returncode:
        raise RuntimeError('Project database command failed; inspect privately.')
    return result.stdout

def counts(database):
    tables = docker_sql(database, 'SHOW TABLES').decode().splitlines()
    result = {}
    for table in tables:
        quoted = table.replace('`', '``')
        result[table] = int(docker_sql(database, 'SELECT COUNT(*) FROM `' + quoted + '`').strip())
    return result

def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()

parser = argparse.ArgumentParser()
parser.add_argument('--restore-check', action='store_true', help='Validate latest backup in a NEW retained audit database.')
args = parser.parse_args()
if os.geteuid() != 0 or not SHARED.is_dir():
    raise SystemExit('Run on the authorized project server as root.')
BACKUPS.mkdir(mode=0o700, exist_ok=True)
if BACKUPS.is_symlink() or BACKUPS.resolve().parent != SHARED.resolve():
    raise SystemExit('Unexpected backup path.')
BACKUPS.chmod(0o700)
with (SHARED / 'backup.lock').open('a') as lock:
    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    if args.restore_check:
        completed = sorted(p for p in BACKUPS.glob('*') if p.is_dir() and (p / 'manifest.json').is_file())
        if not completed:
            raise SystemExit('No completed backup.')
        backup = completed[-1]
        manifest = json.loads((backup / 'manifest.json').read_text())
        for name, expected in manifest['sha256'].items():
            path = backup / name
            if path.resolve().parent != backup.resolve() or sha256(path) != expected:
                raise SystemExit('Backup checksum mismatch.')
        audit_db = 'juhang_restore_check_' + datetime.now(timezone.utc).strftime('%Y%m%d%H%M%S')
        docker_sql('mysql', 'CREATE DATABASE `' + audit_db + '` CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci')
        with gzip.open(backup / 'juhang_rescue_cloud.sql.gz', 'rb') as stream:
            docker_sql(audit_db, input_data=stream.read())
        if counts(audit_db) != manifest['counts']['juhang_rescue_cloud']:
            raise SystemExit('Restore row-count mismatch; audit database retained.')
        with tarfile.open(backup / 'media.tar.gz', 'r:gz') as archive:
            media_files = sum(1 for member in archive if member.isfile())
        report = {'database': audit_db, 'tableCountsMatch': True, 'allChecksumsMatch': True,
                  'mediaArchiveReadable': True, 'mediaFiles': media_files, 'auditDatabaseRetained': True}
        (SHARED / 'restore-check.json').write_text(json.dumps(report, indent=2) + '\n')
        print(json.dumps(report))
    else:
        if len(list(BACKUPS.iterdir())) >= 14:
            raise SystemExit('14 backups/partial attempts retained: review capacity manually; no automatic deletion.')
        if shutil.disk_usage(SHARED).free < 5 * 1024**3:
            raise SystemExit('Less than 5 GiB free; backup skipped without deleting anything.')
        backup = BACKUPS / datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ')
        backup.mkdir(mode=0o700)
        manifest = {'createdUtc': datetime.now(timezone.utc).isoformat(), 'counts': {}, 'sha256': {},
                    'containsPrivateData': True, 'crossComponentAtomicSnapshot': False}
        for database in DATABASES:
            before = counts(database)
            target = backup / (database + '.sql.gz')
            command = ['docker', 'exec', 'juhang-school-db-1', 'sh', '-c',
                       'MYSQL_PWD="$MYSQL_ROOT_PASSWORD" exec mysqldump -uroot --single-transaction '
                       '--no-tablespaces --skip-lock-tables --set-gtid-purged=OFF --hex-blob '
                       '--default-character-set=utf8mb4 "$@"', 'mysqldump', database]
            with target.open('xb') as raw, gzip.GzipFile(fileobj=raw, mode='wb') as output:
                process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                shutil.copyfileobj(process.stdout, output)
                error = process.stderr.read()
                if process.wait() != 0:
                    raise RuntimeError('Database export failed; partial backup retained for inspection.')
            if counts(database) != before:
                raise RuntimeError('Table counts changed during backup; partial backup retained, retry in quiet window.')
            manifest['counts'][database] = before
        inspection = json.loads(subprocess.run(['docker', 'inspect', 'juhang-school-api-1'],
                               capture_output=True, check=True).stdout)[0]
        media = next(m for m in inspection['Mounts'] if m['Destination'] == '/data' and m['Type'] == 'volume')
        if not media['Name'].startswith('juhang-school_'):
            raise SystemExit('Unexpected media volume ownership.')
        media_root = Path(media['Source']).resolve()
        if not media_root.is_dir() or not str(media_root).startswith('/var/lib/docker/volumes/juhang-school_'):
            raise SystemExit('Unexpected media path.')
        with tarfile.open(backup / 'media.tar.gz', 'x:gz', dereference=False) as archive:
            archive.add(media_root, arcname='media')
        # Only this deployment's generated configuration. NEVER include other projects or SSH keys.
        with tarfile.open(backup / 'project-private-config.tar.gz', 'x:gz', dereference=False) as archive:
            for name in ('secrets.json', 'server.env', 'livekit.yaml', 'livekit-private.yaml', 'mqtt'):
                archive.add(SHARED / name, arcname=name)
        for path in backup.iterdir():
            manifest['sha256'][path.name] = sha256(path)
            path.chmod(0o600)
        (backup / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
        (SHARED / 'backup-status.json').write_text(json.dumps({'lastBackupUtc': manifest['createdUtc'],
            'path': str(backup), 'completed': True, 'automaticDeletion': False}) + '\n')
        print(json.dumps({'backupCompleted': True, 'databases': len(DATABASES), 'privatePermissions': '0700/0600',
                          'mediaBackedUp': True, 'automaticDeletion': False}))
