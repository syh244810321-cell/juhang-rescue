const fs = require('fs');
const enc = 'C:/eswork/ESP32-S3/hardware/enclosure/';
const s = fs.readFileSync(enc + 'shell_v15.scad', 'utf8');
const re = /if\s*\(part[\s\S]*$/;
fs.writeFileSync(enc + '_v15_body.scad', s.replace(re, 'body();'));
fs.writeFileSync(enc + '_v15_lid.scad',  s.replace(re, 'lid();'));
const ALL = 'union(){ body(); lid(); }';
fs.writeFileSync(enc + '_v15_asm.scad',
  s.replace(re, 'body();\ntranslate([0, 0, 30.0]) lid();'));
fs.writeFileSync(enc + '_v15_closed.scad', s.replace(re, ALL + ';'));
fs.writeFileSync(enc + '_v15_sectX.scad',
  s.replace(re, 'difference(){\n  ' + ALL + '\n  translate([-200, -200, -60]) cube([250, 500, 800]);\n}'));
fs.writeFileSync(enc + '_v15_sectY.scad',
  s.replace(re, 'difference(){\n  ' + ALL + '\n  translate([-200, -200, -60]) cube([500, 250, 800]);\n}'));
fs.writeFileSync(enc + '_v15_quarter.scad',
  s.replace(re, 'difference(){\n  ' + ALL +
    '\n  translate([-220, -200, -60]) cube([270, 500, 800]);' +
    '\n  translate([-200, -200, -60]) cube([500, 250, 800]);\n}'));
const GUI = [
  ['_v15_gui.scad',        '_v15_asm.scad',    '\n$vpt=[50,50,-10]; $vpr=[62,0,25]; $vpd=620;\n'],
  ['_v15_gui_closed.scad', '_v15_closed.scad', '\n$vpt=[50,50,-5]; $vpr=[62,0,-25]; $vpd=600;\n'],
];
for (const [out, from, vp] of GUI)
  fs.writeFileSync(enc + out, fs.readFileSync(enc + from, 'utf8') + vp);
console.log('ok v13 variants');
