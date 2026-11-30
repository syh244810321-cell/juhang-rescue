import zipfile, pathlib, sys

src = pathlib.Path('dist')
out = pathlib.Path(sys.argv[1])
if out.exists():
    out.unlink()
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for p in sorted(src.rglob('*')):
        if p.is_file():
            z.write(p, p.relative_to(src).as_posix())
print('zipped', out, out.stat().st_size, 'bytes')
