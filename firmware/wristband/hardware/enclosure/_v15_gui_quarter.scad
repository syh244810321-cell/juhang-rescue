// ============================================================
//  救援服手部终端 —— 外壳 v15（150 × 150 × 100，两件式：body 空盒 + lid 上盖）
//
//  ★ v15 = v14 把内部"清空"（用户 2026-10-18：
//    "我内部不要任何的东西就是一个空盒子，我不用 pcb 板了换拓展版飞线了，你空间不给足我放不下"）
//
//  ★ 与 v14 的差别：删掉了内部所有结构
//    ✗ 45° / 竖直内箱（板台）—— 整块删除
//    ✗ 传感器遮光井 —— 删除
//    ✗ 板边元件的让位缺口（DC-005 / U42 / H1）—— 删除（已经无物可碰）
//    ✗ 表带槽通向腔内的通道 —— 删除（槽直接通进空腔）
//    ✓ 保留：底板、四壁、8 个 M3 柱（只有 Ø6.6，凸进腔内 1.6mm，给上盖拧螺丝）、
//            屏幕窗、传感器窗、两个 Ø22 口、LED 口、GPS 口、表带槽
//
//  ★ 内部净空：145.2 × 145.2 × 95.6（从底板上表面 −34.5 到上盖下表面 61.1）
//    除了 8 个柱子凸出的 1.6mm，整个腔体是空的 —— 随便塞。
//
//  外形 150.0 × 150.0 × 总高 100.0；坐标同上：板平面仍是 z=0 的参考面
// ============================================================

/* ================= 参数区 ================= */
bx        = 100.0;
by        = 100.0;
bt        = 1.6;
clr       = 0.70;    // 板与内壁单边间隙（只用于推导内腔）
wall      = 2.40;
twall     = 2.40;
r_out     = 4.0;
r_in      = 1.6;

OW        = 150.0;   // ★外形长（改这一个数就能整体缩放）
OD        = 150.0;   // ★外形宽
H_TOTAL   = 100.0;   // ★总高
h_bot     = 36.5;    // 板底面 → 外壳最底面（传感器/表带依赖，别乱动）
floor_t   = 2.00;    // 底板厚
pad       = (OW - bx) / 2 - clr - wall;              // 21.9
h_top     = H_TOTAL - bt - twall - h_bot;            // 59.5

// --- 8 个 M3 柱（柱心 = 内壁面内 1.7；沉孔边到外壁 1.10）---
boss_r    = 3.30;
boss_z0   = 0.8;                 // ★v15：1.9 → 0.8。柱从"表带槽上沿(z=0.5)之上 0.3"开始，
                              //   视觉上贴着底不再悬空；再往下就会撞表带通槽(±Y)和 Ø22 口(−X，
                              //   那个口 y 14…36 正好吞掉 y=31.25 的柱)，切口处会出现 0.1 薄刃。
insert_d  = 4.20;
insert_dep= 6.00;
scr_d     = 3.40;
cb_d      = 6.00;
cb_h      = 1.30;

// --- 屏幕窗（用户实测显示区 72 × 55，最终留 75 × 58 给装配容差）---
scr_cx    = 51.2;
scr_cy    = 63.05;
//  ★ 2026-10-18 定稿：显示区 72 × 55 ⇒ 窗开 75.0 × 58.0（单边 +1.5 装配容差）
//    中心仍取板上屏座 (51.2, 63.05)
//    ⇒ 窗 x 13.70…88.70 / y 34.05…92.05
//      盖边距 左 38.70 / 右 36.30 / 前 59.05 / 后 32.95
scr_ax    = 72.0;
scr_ay    = 55.0;
win_mar   = 1.5;                 // 单边余量：72+3 = 75，55+3 = 58
win_r     = 3.0;

// --- 麦克风孔（窗左侧边框）---
mic_cx    = 6.5;                 // ★窗口缩到 72 宽后，盖子上又有位置了 ⇒ 移回 INMP441 正上方
mic_cy    = 46.4;
mic_n     = 1;
mic_pitch = 2.6;
mic_d     = 1.3;

// --- 传感器窗（底板，正中）---
sens_cx   = 50.00;
sens_cy   = 50.00;
//  ★ 2026-10-18 用户给实测模块尺寸：长 22 × 宽 16（MAX30102 心率血氧）
//    窗口按【模块本体 + 单边 0.2 间隙】开 ⇒ 22.4 × 16.4，模块直接坐进窗口、玻璃面与外壳底面平齐
//    圆角改小到 0.8（原来 2.0 会啃掉模块四角）
sens_w    = 22.40;
sens_h    = 16.40;
sens_r    = 0.80;

// --- 侧壁开口 ---
port_d    = 22.0;
port_y    = [25.0, 92.0];
port_z    = -22.0;
led_cy    = 70.00;
led_cz    =  9.0;
led_len   =  4.0;
led_w     = 17.0;
led_r     =  1.2;
gps_cy    = 57.0;
gps_cz    =  9.00;
gps_len   = 40.0;                // ★v15：25 → 40（用户要求再宽 1.5cm，沿壁方向加宽）
gps_h     =  8.0;
strap_w   = 50.0;
strap_h   = 4.0;
strap_z   = -4.5;

// --- 定位唇（上盖）---
lip_h     = 1.60;
lip_gap   = 0.25;
lip_w     = 1.60;

// --- 输出 ---
part      = "both";
explode   = 30.0;

/* ================= 派生量 ================= */
ow     = OW;
od     = OD;
ox1    = -(clr + pad + wall);          // −25.0
oy1    = -(clr + pad + wall);
cav_w  = bx + 2 * (clr + pad);         // 145.2
cav_x1 = -(clr + pad);                 // −22.6
cav_x2 = bx + clr + pad;               // 122.6
z_ceil = bt + h_top;                   // 61.1
z_top  = z_ceil + twall;               // 63.5
bot_z0 = -h_bot + floor_t;             // −34.5
wall_h = z_ceil - bot_z0;              // 95.6

screw_pos = [[cav_x1 + 1.7,  31.25],
             [cav_x2 - 1.7,  30.00],   // ★GPS 口加宽到 y 37…77 后，两根柱从 38 / 74 挪到 30 / 84
             [cav_x2 - 1.7,  84.00],
             [ 25.0, cav_x1 + 1.7],
             [ 75.0, cav_x1 + 1.7],
             [ 24.0, cav_x2 - 1.7],
             [ 50.0, cav_x2 - 1.7],
             [ 72.0, cav_x2 - 1.7]];

$fn = 64;

module rrect(w, h, r) {
  rr = max(0.01, min(r, min(w, h) / 2 - 0.01));
  hull() {
    translate([-(w / 2 - rr), -(h / 2 - rr)]) circle(rr);
    translate([ (w / 2 - rr), -(h / 2 - rr)]) circle(rr);
    translate([-(w / 2 - rr),  (h / 2 - rr)]) circle(rr);
    translate([ (w / 2 - rr),  (h / 2 - rr)]) circle(rr);
  }
}
module plate(w, h, r) { translate([bx / 2, by / 2]) rrect(w, h, r); }
module cavity() { plate(cav_w, cav_w, r_in); }

/* ================= 壳体 body ================= */
module body_floor() {
  translate([0, 0, -h_bot])
    linear_extrude(height = floor_t) plate(ow, od, r_out);
}
module body_shell() {
  translate([0, 0, bot_z0])
    linear_extrude(height = wall_h)
      difference() { plate(ow, od, r_out); cavity(); }
}
module body_bosses() {
  for (p = screw_pos)
    intersection() {
      translate([p[0], p[1], boss_z0])
        linear_extrude(height = z_ceil - boss_z0) circle(boss_r);
      translate([0, 0, boss_z0 - 1])
        linear_extrude(height = z_ceil - boss_z0 + 2) plate(ow, od, r_out);
    }
}
module cut_sensor_win() {
  translate([sens_cx, sens_cy, -h_bot - 1])
    linear_extrude(height = floor_t + 2) rrect(sens_w, sens_h, sens_r);
}
module cut_ports() {                 // 两个 Ø22：只开到内箱外壁（线走外侧沟槽）
  for (y = port_y)
    translate([ox1 - 1, y, port_z]) rotate([0, 90, 0])
      cylinder(d = port_d, h = wall + 3);   // 直接通进空腔
}
module cut_led() {
  translate([ox1 - 1, led_cy, led_cz])
    rotate([0, 90, 0]) linear_extrude(height = wall + 3) rrect(led_len, led_w, led_r);
}
module cut_gps() {
  translate([cav_x2 + wall + 1, gps_cy, gps_cz])
    rotate([0, -90, 0]) linear_extrude(height = wall + 2) rrect(gps_h, gps_len, 3);
}
module cut_straps() {                // ±Y 壁表带通槽（直接通进空腔）
  translate([bx / 2, cav_x2 + wall + 1, strap_z])
    rotate([90, 0, 0]) linear_extrude(height = wall + 2) rrect(strap_w, strap_h, strap_h / 2);
  translate([bx / 2, oy1 - 1, strap_z])
    rotate([-90, 0, 0]) linear_extrude(height = wall + 2) rrect(strap_w, strap_h, strap_h / 2);
}
module body() {
  difference() {
    union() { body_floor(); body_shell(); body_bosses(); }
    cut_sensor_win();
    cut_ports();
    cut_led();
    cut_gps();
    cut_straps();
    for (p = screw_pos)
      translate([p[0], p[1], z_ceil - insert_dep])
        cylinder(d = insert_d, h = insert_dep + 1);
  }
}

/* ================= 上盖 lid ================= */
module lid() {
  difference() {
    union() {
      translate([0, 0, z_ceil]) linear_extrude(height = twall) plate(ow, od, r_out);
      translate([0, 0, z_ceil - lip_h])
        linear_extrude(height = lip_h + 0.5)
          difference() {
            offset(delta = -lip_gap) cavity();
            offset(delta = -(lip_gap + lip_w)) cavity();
            for (p = screw_pos) translate(p) circle(boss_r + 0.3);
          }
    }
    cut_screen();
    cut_mic();
    for (p = screw_pos) {
      translate([p[0], p[1], z_ceil - 1]) cylinder(d = scr_d, h = twall + 2);
      translate([p[0], p[1], z_top - cb_h]) cylinder(d = cb_d, h = cb_h + 1);
    }
  }
}
module cut_screen() {
  translate([scr_cx, scr_cy, z_ceil - 1])
    linear_extrude(height = twall + 2)
      rrect(scr_ax + 2 * win_mar, scr_ay + 2 * win_mar, win_r);
}
module cut_mic() {
  for (i = [-mic_n : mic_n], j = [-mic_n : mic_n])
    translate([mic_cx + i * mic_pitch, mic_cy + j * mic_pitch, z_ceil - 1])
      cylinder(d = mic_d, h = twall + 2);
}

/* ================= 总装 ================= */
// ===== GUI：四分之一剖 =====
difference() {
  union() { body(); lid(); }
  translate([-260, -260, -60]) cube([310, 620, 900]);
  translate([-260, -260, -60]) cube([620, 310, 900]);
}
$vpt=[74,74,2]; $vpr=[62,0,-28]; $vpd=620;
