"""Prepare a fresh working copy; convert only legacy English fields actually named in current entities."""
import json
from pathlib import Path
import subprocess

ROOT = Path('/opt/juhang-rescue')
INCOMING = ROOT / 'shared/incoming/juhang_private_migration_20261010'
COMPOSE = ['docker', 'compose', '--env-file', str(ROOT / 'shared/server.env'),
           '-f', 'compose.yaml', '-f', 'compose.private.yaml']
DATABASE = 'juhang_rescue_cloud'
if Path.cwd().resolve().parent != (ROOT / 'releases').resolve():
    raise SystemExit('Run in a specific project release directory.')

def mysql(database, query=None, dump=None):
    args = COMPOSE + ['exec', '-T', 'db', 'sh', '-c',
        'MYSQL_PWD="$MYSQL_ROOT_PASSWORD" exec mysql --user=root --default-character-set=utf8mb4 --batch --skip-column-names "$@"',
        'mysql', database]
    if query is not None:
        args += ['--execute=' + query]
    result = subprocess.run(args, stdin=dump, capture_output=True, check=False)
    if result.returncode:
        raise SystemExit('Working-copy schema operation failed; originals and archive retained.')
    return result.stdout.decode('utf-8').strip()

mysql('mysql', 'CREATE DATABASE IF NOT EXISTS ' + DATABASE + ' CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci')
if mysql('mysql', "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema='" + DATABASE + "'") != '0':
    raise SystemExit('Working-copy destination not empty; refusing overwrite.')
with (INCOMING / 'local-rescue-command.sql').open('rb') as dump:
    mysql(DATABASE, dump=dump)
mapping = {
    'device_commands': {'request_id':'请求编号', 'device_id':'设备编号', 'command':'指令内容', 'status':'状态', 'created_at':'创建时间', 'executed_at':'执行时间', 'error':'错误信息'},
    'device_presence': {'device_id':'设备编号', 'last_seen_at':'最后在线时间', 'status':'状态', 'device_type':'设备类型'},
    'guidance_messages': {'device_id':'设备编号', 'content':'内容', 'delivery_status':'投递状态', 'created_at':'创建时间', 'published_at':'发布时间'},
    'rescue_events': {'external_event_id':'外部事件编号', 'device_id':'设备编号', 'type':'类型', 'source':'来源', 'status':'状态', 'occurred_at':'发生时间', 'severity':'严重程度', 'summary':'摘要', 'latitude':'纬度', 'longitude':'经度', 'updated_at':'更新时间'}
}
renamed = 0
for table, fields in mapping.items():
    columns = set(mysql('mysql', "SELECT column_name FROM information_schema.columns WHERE table_schema='" + DATABASE + "' AND table_name='" + table + "'").splitlines())
    for before, after in fields.items():
        if before in columns and after in columns:
            raise SystemExit('Ambiguous duplicate field; no data overwritten.')
        if before in columns:
            mysql(DATABASE, 'ALTER TABLE `' + table + '` RENAME COLUMN `' + before + '` TO `' + after + '`')
            renamed += 1
expected = json.loads((INCOMING / 'source-counts.json').read_text(encoding='utf-8-sig'))
for table, count in expected.items():
    if int(mysql(DATABASE, 'SELECT COUNT(*) FROM `' + table + '`')) != count:
        raise SystemExit('Working-copy row count changed; abort.')
mysql('mysql', 'GRANT ALL PRIVILEGES ON ' + DATABASE + ".* TO 'juhang_app'@'%'")
print(json.dumps({'working_database': DATABASE, 'renamed_columns': renamed,
                  'rows_preserved': sum(expected.values()), 'archive_unchanged': True}))
