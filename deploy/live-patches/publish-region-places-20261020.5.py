"""One-class API patch. Read-only JAR mount avoids an extra Docker image on a small disk.
No environment, image, database, port, certificate or unrelated service changes.
"""
import hashlib, json, re, shutil, subprocess, sys, time, urllib.request, zipfile
from pathlib import Path

ROOT = Path('/opt/juhang-rescue')
RELEASE = ROOT / 'releases/region-names-20261020.5'
BASE = ROOT / 'releases/status-20261020.1/app.jar'
PATCH = ROOT / 'shared/GeocodeController-20261020.5.class'
JAR = RELEASE / 'app.jar'
COMPOSE = ROOT / 'releases/20261010.1/compose.yaml'
NGINX = Path('/etc/nginx/conf.d/juhang-rescue-http.conf')
ENTRY = 'BOOT-INF/classes/cn/juhang/rescue/geocode/GeocodeController.class'
EXPECTED_JAR = 'ffef725908e229b1d170d18ecc1ea42fdae84e37a055f1ee6c1786807908c39f'
EXPECTED_CLASS = 'db759e85260fec3430e022493681b2f94274208c39130070192e3af285f1e9b0'
NEW_CLASS = 'c0f458e3746ef4eaa21691a5443efc039b3790954454cecd26779af4eee20216'
COMMAND = ['docker','compose','-p','juhang-school','--env-file',str(ROOT/'shared/server.env'),'-f',str(COMPOSE),'-f',str(COMPOSE.parent/'compose.private.yaml')]
def run(args): return subprocess.check_output(args, text=True, stderr=subprocess.PIPE).strip()
def digest(data): return hashlib.sha256(data).hexdigest()
def filehash(path):
    with open(path,'rb') as stream: return hashlib.file_digest(stream,'sha256').hexdigest()
def inspect(): return json.loads(run(['docker','inspect','juhang-school-api-1']))[0]
def containers(): return dict(line.split(':',1) for line in run(['docker','ps','--format','{{.Names}}:{{.ID}}']).splitlines())
def wait_health():
    for _ in range(50):
        try:
            with urllib.request.urlopen('http://127.0.0.1:18081/health',timeout=3) as response:
                if response.status == 200: return
        except OSError: pass
        time.sleep(1)
    raise RuntimeError('API health did not recover')

assert sys.argv[1:] in (['--inspect'],['--publish'])
assert filehash(BASE) == EXPECTED_JAR
assert run(['docker','exec','juhang-school-api-1','sha256sum','/app/app.jar']).split()[0] == EXPECTED_JAR
assert filehash(NGINX) == '47857030bcfb8217d74fc7157a8a6069ea4c9d87c55db06b231f6f2705debb31'
with zipfile.ZipFile(BASE) as source: assert digest(source.read(ENTRY)) == EXPECTED_CLASS
assert filehash(PATCH) == NEW_CLASS
assert shutil.disk_usage(ROOT).free > 330 * 1048576, 'Need 330MiB free for one 87MiB JAR plus safety margin'
before = inspect(); other = containers(); old_compose = COMPOSE.read_bytes()
old_model = json.loads(run(COMMAND + ['config','--format','json']))
assert before['Config']['Image'] == 'juhang-school-api:status-20261020.1'
assert not any(v['target']=='/app/app.jar' for v in old_model['services']['api'].get('volumes',[]))
print(json.dumps({'runtimeJarAndControllerVerified':True,'patchBytes':PATCH.stat().st_size,'baseJarReused':True,'diskFreeMB':shutil.disk_usage(ROOT).free//1048576}),flush=True)
if sys.argv[1:] == ['--inspect']: sys.exit(0)
if RELEASE.exists():
    assert not (RELEASE/'verification.json').exists(), 'Release already published'
    assert (RELEASE/'compose.yaml.backup').read_bytes()==old_compose, 'Do not resume against changed config'
else:
    RELEASE.mkdir(mode=0o755)
    with zipfile.ZipFile(BASE) as source, zipfile.ZipFile(JAR,'w') as target:
        assert len(source.namelist())==len(set(source.namelist()))
        for info in source.infolist(): target.writestr(info,PATCH.read_bytes() if info.filename==ENTRY else source.read(info.filename))
    JAR.chmod(0o644)
with zipfile.ZipFile(BASE) as old, zipfile.ZipFile(JAR) as new:
    assert old.namelist()==new.namelist()
    assert [n for n in old.namelist() if old.read(n)!=new.read(n)]==[ENTRY]
    assert all(old.getinfo(n).compress_type==new.getinfo(n).compress_type for n in old.namelist())
backup = RELEASE / 'compose.yaml.backup'; backup.write_bytes(old_compose); backup.chmod(0o600)
lines = old_compose.decode().splitlines(keepends=True)
start = next(i for i,line in enumerate(lines) if line.rstrip()=='  api:')
end = next((i for i in range(start+1,len(lines)) if re.match(r'^\S|^  [A-Za-z0-9_-]+:',lines[i])),len(lines))
index = next((i for i in range(start+1,end) if re.match(r'^    volumes:',lines[i])),None)
mounts = list(old_model['services']['api'].get('volumes',[]))
mounts.append({'type':'bind','source':str(JAR),'target':'/app/app.jar','read_only':True,'bind':{'create_host_path':False}})
# A JSON list is valid YAML; handles both existing inline and block-list syntax.
mount_line = '    volumes: ' + json.dumps(mounts) + '\n'
if index is None: lines.insert(start+1,mount_line)
else:
    last = next((i for i in range(index+1,end) if re.match(r'^    [A-Za-z0-9_-]+:',lines[i])),end)
    lines[index:last] = [mount_line]
changed = False
try:
    assert COMPOSE.read_bytes()==old_compose
    COMPOSE.write_text(''.join(lines)); changed=True
    model = json.loads(run(COMMAND + ['config','--format','json']))
    volumes = model['services']['api'].get('volumes',[])
    added = [v for v in volumes if v['target']=='/app/app.jar']
    assert len(added)==1 and added[0]['source']==str(JAR) and added[0].get('read_only') is True
    volumes.remove(added[0])
    if not volumes and 'volumes' not in old_model['services']['api']: model['services']['api'].pop('volumes',None)
    assert model==old_model, 'Compose changed beyond the one read-only file mount'
    run(COMMAND + ['up','-d','--no-deps','--no-build','--pull','never','api']); wait_health()
    after=inspect()
    before_env = dict(item.split('=',1) for item in before['Config']['Env'])
    after_env = dict(item.split('=',1) for item in after['Config']['Env'])
    assert after_env==before_env, 'Runtime environment values changed; restore instead of publishing'
    assert after['HostConfig']['PortBindings']==before['HostConfig']['PortBindings']
    assert run(['docker','exec','juhang-school-api-1','sha256sum','/app/app.jar']).split()[0]==filehash(JAR)
    assert all(containers().get(name)==identifier for name,identifier in other.items() if name!='juhang-school-api-1')
    assert filehash(NGINX)=='47857030bcfb8217d74fc7157a8a6069ea4c9d87c55db06b231f6f2705debb31'
    report={'version':'20261020.5','patchedClasses':[ENTRY],'newJarHash':filehash(JAR),'apiImageUnchanged':True,'readOnlyJarMount':True,'otherContainersUnchanged':True,'environmentAndPortsUnchanged':True,'databaseMigration':False,'diskFreeMB':shutil.disk_usage(ROOT).free//1048576}
    (RELEASE/'verification.json').write_text(json.dumps(report,indent=2)); print(json.dumps(report),flush=True)
except BaseException:
    if changed:
        COMPOSE.write_bytes(old_compose); run(COMMAND+['up','-d','--no-deps','--no-build','--pull','never','api']); wait_health()
        print('Restored previous API configuration; staged JAR retained.',flush=True)
    raise
