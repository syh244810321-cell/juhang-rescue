"""One explicitly user-approved generic DashScope request. Run on server via SSH.

No business payload, retries, redirects, key output or administrator credentials.
An exclusive report file prevents accidental repetition of this one-shot probe.
"""
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import subprocess
import time
import urllib.error
import urllib.request

REPORT = Path('/opt/juhang-rescue/releases/status-20261020.1/cloud-model-probe-once.json')

def setting(name, default=''):
    result = subprocess.run(['docker', 'exec', 'juhang-school-api-1', 'printenv', name],
                            capture_output=True, text=True, check=False)
    return result.stdout.strip() if result.returncode == 0 else default

endpoint = setting('DASHSCOPE_API_BASE_URL', 'https://dashscope.aliyuncs.com/api/v1').rstrip('/')
assert endpoint == 'https://dashscope.aliyuncs.com/api/v1', 'Unexpected provider; no request made'
key = setting('DASHSCOPE_API_KEY')
assert key, 'No configured model key; no request made'
model = setting('DASHSCOPE_AI_TEXT_MODEL', 'qwen-plus')
assert model and len(model) < 100

class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, request, file, code, message, headers, newurl):
        return None

report = {'time': datetime.now(timezone(timedelta(hours=8))).isoformat(), 'model': model,
          'prompt': '只回答：连接正常', 'businessDataSent': False, 'status': 'started',
          'requestAttempts': 0}
with REPORT.open('x', encoding='utf-8') as output:
    REPORT.chmod(0o600)
    json.dump(report, output, ensure_ascii=False, indent=2)

payload = json.dumps({'model': model, 'input': {'messages': [{'role': 'user', 'content': report['prompt']}]},
                      'parameters': {'max_tokens': 16, 'result_format': 'message'}}).encode()
request = urllib.request.Request(endpoint + '/services/aigc/text-generation/generation', data=payload,
                                 headers={'Content-Type': 'application/json', 'Authorization': 'Bearer ' + key})
opener = urllib.request.build_opener(NoRedirect())
started = time.monotonic()
try:
    report['requestAttempts'] = 1
    with opener.open(request, timeout=25) as response:
        result = json.loads(response.read(65536))
        report['httpStatus'] = response.status
        choices = result.get('output', {}).get('choices', [])
        reply = choices[0].get('message', {}).get('content', '') if choices else result.get('output', {}).get('text', '')
        report['reply'] = reply[:100] if isinstance(reply, str) else ''
        report['generatedReply'] = bool(report['reply'])
        report['status'] = 'passed' if response.status == 200 and report['generatedReply'] else 'unexpected_response'
except urllib.error.HTTPError as error:
    report.update(status='http_error', httpStatus=error.code)
    try:
        code = json.loads(error.read(65536)).get('code', '')
        if isinstance(code, str) and len(code) < 100 and all(c.isalnum() or c in '._-' for c in code):
            report['providerErrorCode'] = code
    except (ValueError, OSError):
        pass
except (OSError, ValueError):
    report['status'] = 'network_or_response_error'
finally:
    report['seconds'] = round(time.monotonic() - started, 2)
    REPORT.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
print(json.dumps(report, ensure_ascii=False, indent=2))
