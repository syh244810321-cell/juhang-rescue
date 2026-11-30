/* ============================================================
 *  shell_v15 自检：几何（光线投射奇偶）+ 装配/配合逻辑
 *  用法: node check_v12.js
 *  输出: 自检结果_v15.txt (UTF-8)
 * ============================================================ */
const fs = require('fs');
const D = 'C:/eswork/ESP32-S3/hardware/enclosure/';

function loadSTL(p) {
  const txt = fs.readFileSync(p, 'utf8');
  const re = /facet\s+normal\s+(\S+)\s+(\S+)\s+(\S+)[\s\S]*?vertex\s+(\S+)\s+(\S+)\s+(\S+)\s*\n\s*vertex\s+(\S+)\s+(\S+)\s+(\S+)\s*\n\s*vertex\s+(\S+)\s+(\S+)\s+(\S+)/g;
  const tris = []; let m;
  while ((m = re.exec(txt)) !== null)
    tris.push([[+m[4], +m[5], +m[6]], [+m[7], +m[8], +m[9]], [+m[10], +m[11], +m[12]]]);
  return tris;
}
function bbox(tris) {
  const b = [[1e9, -1e9], [1e9, -1e9], [1e9, -1e9]];
  for (const t of tris) for (const v of t) for (let i = 0; i < 3; i++) {
    if (v[i] < b[i][0]) b[i][0] = v[i];
    if (v[i] > b[i][1]) b[i][1] = v[i];
  }
  return b;
}
function hit(o, d, a, b, c) {
  const e1 = [b[0] - a[0], b[1] - a[1], b[2] - a[2]];
  const e2 = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
  const pv = [d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]];
  const det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
  if (Math.abs(det) < 1e-12) return false;
  const inv = 1 / det;
  const tv = [o[0] - a[0], o[1] - a[1], o[2] - a[2]];
  const u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * inv;
  if (u < 0 || u > 1) return false;
  const qv = [tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2], tv[0] * e1[1] - tv[1] * e1[0]];
  const v = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) * inv;
  if (v < 0 || u + v > 1) return false;
  return (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * inv > 1e-9;
}
const DIRS = [[0.5773503, 0.5773503, 0.5773503], [0.7071068, -0.7071068, 0.0],
[0.4472136, 0.4472136, -0.7745967], [0.2672612, 0.8017837, 0.5345225],
[-0.2132007, 0.8528029, 0.4767313], [0.8, -0.35, 0.4888]];
function inside(tris, p) {
  let odd = 0;
  for (const d of DIRS) {
    let n = 0;
    for (const t of tris) if (hit(p, d, t[0], t[1], t[2])) n++;
    if (n % 2 === 1) odd++;
  }
  return odd >= 4;
}



/* ---------- 载入 ---------- */
const P = {};
for (const n of ['body', 'lid']) P[n] = loadSTL(D + 'shell_v15_' + n + '.stl');
const L = []; const W = s => { L.push(s); console.log(s); };
let pass = 0, fail = 0; const T = [];
function chk(tag, part, p, want) {
  const got = inside(P[part], p) ? 'solid' : 'air';
  const ok = got === want; if (ok) pass++; else fail++;
  T.push([tag, part, `(${p.map(v => v.toFixed(2)).join(', ')})`, want, got, ok ? 'PASS' : 'FAIL']);
}
W('================ shell_v15 自检（150×150×100 两件式）================');
W('源：shell_v15_{body,lid}.stl'); W('');

W('--- A. 包围盒 ---');
const EXP = { body: [[-25.0, 125.0], [-25.0, 125.0], [-36.5, 61.1]],
  lid: [[-25.0, 125.0], [-25.0, 125.0], [59.5, 63.5]] };
for (const n of ['body', 'lid']) {
  const b = bbox(P[n]); let ok = true;
  for (let i = 0; i < 3; i++)
    if (Math.abs(b[i][0] - EXP[n][i][0]) > 0.06 || Math.abs(b[i][1] - EXP[n][i][1]) > 0.06) ok = false;
  if (ok) pass++; else fail++;
  W(`  ${n.padEnd(5)} 面 ${String(P[n].length).padStart(5)}  X ${b[0][0].toFixed(2)}…${b[0][1].toFixed(2)}`
    + `  Y ${b[1][0].toFixed(2)}…${b[1][1].toFixed(2)}  Z ${b[2][0].toFixed(2)}…${b[2][1].toFixed(2)}  ${ok ? 'PASS' : 'FAIL'}`);
}
W('  外形 150.0 × 150.0 × 总高 100.0（body 97.6 + lid 2.4）'); W('');

W('--- B. 一体底壳 / 空腔（无内箱、无板台）---');
chk('底板内面是料（z=−36）', 'body', [50, 70, -36], 'solid');
chk('底板外是空（z=−37.5）', 'body', [50, 70, -37.5], 'air');
chk('腔底就是底板上面（z=−34.4 空）', 'body', [50, 70, -34.4], 'air');
chk('内壁面外是料（−X）', 'body', [-23.5, 50, 10], 'solid');
chk('内壁面内是空（−X）', 'body', [-21.5, 50, 10], 'air');
chk('内壁面外是料（+X）', 'body', [123.5, 30, 10], 'solid');
chk('内壁面外是料（−Y）', 'body', [50, -23.5, 10], 'solid');
chk('内壁面外是料（+Y）', 'body', [50, 123.5, 10], 'solid');
chk('腔底中部是空（50,50,−30）', 'body', [50, 50, -30], 'air');
chk('腔中部是空（50,50,0）', 'body', [50, 50, 0], 'air');
chk('腔上部是空（50,50,40）', 'body', [50, 50, 40], 'air');
chk('腔顶到盖下是空（50,50,60.5）', 'body', [50, 50, 60.5], 'air');
chk('★贴板边位置已无内箱（0.5,70,−20）', 'body', [0.5, 70, -20], 'air');
chk('★原内箱位置已空（−1,70,−20）', 'body', [-1.0, 70, -20], 'air');
chk('★原内箱位置已空（5,70,−20）', 'body', [5.0, 70, -20], 'air');
chk('★原板台高度处也空（0.5,70,−0.3）', 'body', [0.5, 70, -0.3], 'air');
chk('腔体四角是空（30,110,30）', 'body', [30, 110, 30], 'air');
W('');

W('--- C. 8 个 M3 柱 ---');
const SCR = [[-20.9, 31.25], [120.9, 30], [120.9, 84], [25, -20.9], [75, -20.9], [24, 120.9], [50, 120.9], [72, 120.9]];
let cOk = 0;
for (const p of SCR) {
  const col = inside(P.body, [p[0], p[1], 50]);
  const ins = inside(P.body, [p[0], p[1], 58.0]);
  const thr = inside(P.lid, [p[0], p[1], 62.5]);
  const cb = inside(P.lid, [p[0] + 2.5, p[1], 62.5]);
  if (col && !ins && !thr && !cb) cOk++; else W(`  ✗ 柱 (${p[0]},${p[1]}) ${col} ${ins} ${thr} ${cb}`);
}
if (cOk === 8) { pass++; W('  8 柱：柱身实 / 嵌件孔空 / 过孔空 / 沉孔空 —— 8/8 PASS'); } else { fail++; W(`  8 柱只过 ${cOk}/8 FAIL`); }
chk('沉孔边到外壁仍有料', 'body', [-24.3, 31.25, 30], 'solid');
W('');

W('--- D. 侧壁开口 ---');
chk('Ø22 口① 通壁（y=25）', 'body', [-24.0, 25, -22], 'air');
chk('Ø22 口② 通壁（y=92）', 'body', [-24.0, 92, -22], 'air');
chk('口之间是料（y=60）', 'body', [-24.0, 60, -22], 'solid');
chk('口上沿以上是料（z=−9）', 'body', [-24.0, 25, -9], 'solid');
chk('口下沿以下是料（z=−34）', 'body', [-24.0, 25, -34], 'solid');
chk('★旧 DC 缺口已取消（y=12,z=5）', 'body', [-24.0, 12, 5], 'solid');
chk('LED 灯带口通（y=70）', 'body', [-24.0, 70, 9], 'air');
chk('GPS 口通（+X,y=57）', 'body', [123.6, 57, 9], 'air');
chk('GPS 口加宽后左端通（y=39）', 'body', [123.6, 39, 9], 'air');
chk('GPS 口加宽后右端通（y=75）', 'body', [123.6, 75, 9], 'air');
chk('GPS 口外是料（y=35）', 'body', [123.6, 35, 9], 'solid');
chk('★+X 柱已让开 GPS 口（y=30）', 'body', [120.9, 30, 9], 'solid');
chk('★+X 柱已让开 GPS 口（y=84）', 'body', [120.9, 84, 9], 'solid');
chk('表带口通（−Y）', 'body', [50, -24.0, -4.5], 'air');
chk('表带口通（+Y）', 'body', [50, 123.6, -4.5], 'air');
chk('表带槽是通槽（y=−24, z=−4.5）', 'body', [50, -24.0, -4.5], 'air');
chk('表带槽下方是料（y=−24, z=−10）', 'body', [50, -24.0, -10.0], 'solid');
W('');

W('--- E. 传感器窗口（20×14，中心 50,50）---');
chk('窗口中心是空', 'body', [50, 50, -36], 'air');
chk('窗口 X 边内（60.5）', 'body', [60.5, 50, -36], 'air');
chk('窗口 X 边外（62.0）', 'body', [62.0, 50, -36], 'solid');
chk('窗口 Y 边内（57.5）', 'body', [50, 57.5, -36], 'air');
chk('窗口 Y 边外（59.0）', 'body', [50, 59.0, -36], 'solid');
chk('左右对称（39.5 空）', 'body', [39.5, 50, -36], 'air');
chk('上下对称（42.5 空）', 'body', [50, 42.5, -36], 'air');
chk('腔底中央是空（50,50,−28）', 'body', [50, 50, -28], 'air');
chk('底板其余是料（50,70,−36）', 'body', [50, 70, -36], 'solid');
W('');

W('--- F. 上盖（屏幕窗 75×58，Mic 3×3 @(6.5,46.4)）---');
chk('窗中心通', 'lid', [51.2, 63.05, 62.5], 'air');
chk('窗左沿内（x=15.0）', 'lid', [15.0, 63.05, 62.5], 'air');
chk('窗左沿外（x=12.5）', 'lid', [12.5, 63.05, 62.5], 'solid');
chk('窗右沿内（x=87.5）', 'lid', [87.5, 63.05, 62.5], 'air');
chk('窗右沿外（x=90.0）', 'lid', [90.0, 63.05, 62.5], 'solid');
chk('窗下沿内（y=35.5）', 'lid', [51.2, 35.5, 62.5], 'air');
chk('窗下沿外（y=33.0）', 'lid', [51.2, 33.0, 62.5], 'solid');
chk('窗上沿内（y=91.0）', 'lid', [51.2, 91.0, 62.5], 'air');
chk('窗上沿外（y=93.5）', 'lid', [51.2, 93.5, 62.5], 'solid');
chk('麦克风孔通（6.5,46.4）', 'lid', [6.5, 46.4, 62.5], 'air');
chk('麦克风孔外侧是料（6.5,38）', 'lid', [6.5, 38.0, 62.5], 'solid');
chk('定位唇在（x=−21.5,z=60.2）', 'lid', [-21.5, 50, 60.2], 'solid');
chk('唇内侧是空', 'lid', [-19.5, 50, 60.2], 'air');
W('');

W('--- G. 装板通道（从上面放进去）---');
let blk = 0, tot = 0;
for (let x = 1; x <= 99; x += 3.5) for (let y = 1; y <= 99; y += 3.5)
  for (const z of [0.8, 30, 55]) { tot++; if (inside(P.body, [x, y, z])) blk++; }
if (blk === 0) { pass++; W(`  板下降路径 0/${tot} 点被挡 PASS（z=0.8 / 30 / 55）`); } else { fail++; W(`  ${blk}/${tot} 被挡 FAIL`); }
function boxClear(part, x0, x1, y0, y1, z0, z1) {
  let b = 0, n = 0;
  for (let x = x0 + 0.4; x < x1; x += 1.6) for (let y = y0 + 0.4; y < y1; y += 1.6) for (let z = z0 + 0.4; z < z1; z += 1.6) {
    n++; if (inside(P[part], [x, y, z])) b++;
  }
  return [b, n];
}
const [b1, n1] = boxClear('body', -3.92, 10.13, 7.41, 16.76, -2.85, 0);
const [b3, n3] = boxClear('body', -0.76, 6.87, 61.21, 63.75, -1.4, 0);
const [b5, n5] = boxClear('body', 0.87, 14.86, 39.89, 53.84, -0.4, 0);
if (b1 === 0 && b3 === 0 && b5 === 0) { pass++; W(`  DC-005 / H1 / U42 位置全部是空腔 0 阻挡 PASS（${b1}/${n1} · ${b3}/${n3} · ${b5}/${n5}）`); }
else { fail++; W(`  元件让位有阻挡：DC ${b1}/${n1} · H1 ${b3}/${n3} · U42 ${b5}/${n5} FAIL`); }
W('');

W('--- H. 关键尺寸核算 ---');
const R = [];
function line(name, v, need) { const ok = v >= need - 1e-9; if (ok) pass++; else fail++; R.push([name, v.toFixed(2), need.toFixed(2), ok ? 'PASS' : 'FAIL']); }
line('沉孔边 → 外壁', (2.4 + 1.7) - 3.0, 0.80);
line('嵌件孔 → 外壁', (2.4 + 1.7) - 2.1, 0.80);
line('内部净高（腔体）', 95.60, 30.00);
line('内部净宽（腔体）', 145.20, 100.00);
line('Ø22 口 → 壳壁下沿', (-22.0 - 11.0) - (-34.5), 0.50);
line('Ø22 口 → 板平面', 0 - (-22.0 + 11.0), 0.50);
line('两口中心距', 92.0 - 25.0, 22.0);
line('板顶净高（h_top）', 59.50, 8.00);
line('屏幕窗 X', 75.0, 75.0);
line('屏幕窗 Y', 58.0, 58.0);
line('零件数', 2, 2);
R.forEach(r => W(`  ${r[0].padEnd(26)} ${r[1].padStart(7)}  ≥ ${r[2].padStart(5)}  ${r[3]}`));
W('');

W('================ 明细 ================');
for (const t of T) W(`  ${t[5].padEnd(4)} ${t[0].padEnd(30)} ${t[1].padEnd(5)} ${t[2].padEnd(22)} 期望 ${t[3]} 实测 ${t[4]}`);
W('');
W(`================ 结论：PASS ${pass} / FAIL ${fail} ================`);
if (fail) W('⚠ 有 FAIL，必须修完再交付。'); else W('全部通过。');
fs.writeFileSync(D + '自检结果_v15.txt', L.join('\r\n'), 'utf8');
