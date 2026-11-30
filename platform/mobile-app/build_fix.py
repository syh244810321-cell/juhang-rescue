import re, pathlib, sys

root = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path('dist')
cnt = 0
for p in root.rglob('*'):
    if p.is_file() and p.suffix in ('.html', '.js', '.css', '.json'):
        try:
            t = p.read_text(encoding='utf-8')
        except Exception:
            continue
        t2 = re.sub(r'("/)static/', r'"/h5/static/', t)
        if t2 != t:
            p.write_text(t2, encoding='utf-8')
            cnt += 1
print('rewrote', cnt, 'files under', root)
