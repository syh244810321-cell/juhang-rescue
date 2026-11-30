const fs = require('fs');
const path = require('path');
const {
  AlignmentType, BorderStyle, Document, HeadingLevel, Packer, Paragraph,
  ShadingType, Table, TableCell, TableRow, TextRun, WidthType,
} = require('docx');

const outPath = process.argv[2];
if (!outPath) throw new Error('请提供输出 docx 路径');

const pageWidth = 9026;
const border = { style: BorderStyle.SINGLE, size: 1, color: 'D7E1EC' };
const borders = { top: border, bottom: border, left: border, right: border };
const cell = (text, width, { head = false, code = false } = {}) => new TableCell({
  borders, width: { size: width, type: WidthType.DXA },
  shading: head ? { fill: 'EAF2FF', type: ShadingType.CLEAR } : undefined,
  margins: { top: 85, bottom: 85, left: 120, right: 120 },
  children: [new Paragraph({ children: [new TextRun({ text, bold: head, font: code ? 'Consolas' : 'Microsoft YaHei', size: code ? 18 : 20 })] })],
});
const table = (rows, widths) => new Table({ width: { size: pageWidth, type: WidthType.DXA }, columnWidths: widths, rows });
const heading = (text, level = HeadingLevel.HEADING_1) => new Paragraph({ heading: level, children: [new TextRun(text)] });
const note = (text) => new Paragraph({ spacing: { after: 80 }, children: [new TextRun({ text, color: '526A85', size: 20, font: 'Microsoft YaHei' })] });
const command = (text) => new Paragraph({
  shading: { fill: 'F4F7FB', type: ShadingType.CLEAR },
  spacing: { before: 60, after: 90 },
  indent: { left: 180, right: 180 },
  children: [new TextRun({ text, font: 'Consolas', size: 18, color: '173B65' })],
});

const doc = new Document({
  styles: {
    default: { document: { run: { font: 'Microsoft YaHei', size: 20 } } },
    paragraphStyles: [
      { id: 'Heading1', name: 'Heading 1', basedOn: 'Normal', next: 'Normal', quickFormat: true, run: { font: 'Microsoft YaHei', size: 30, bold: true, color: '173B65' }, paragraph: { spacing: { before: 220, after: 100 }, outlineLevel: 0 } },
      { id: 'Heading2', name: 'Heading 2', basedOn: 'Normal', next: 'Normal', quickFormat: true, run: { font: 'Microsoft YaHei', size: 24, bold: true, color: '245C9E' }, paragraph: { spacing: { before: 160, after: 80 }, outlineLevel: 1 } },
    ],
  },
  sections: [{
    properties: { page: { size: { width: 11906, height: 16838 }, margin: { top: 900, right: 1440, bottom: 900, left: 1440 } } },
    children: [
      new Paragraph({ alignment: AlignmentType.CENTER, spacing: { after: 80 }, children: [new TextRun({ text: '炬航救援协同指挥平台', bold: true, size: 36, color: '173B65', font: 'Microsoft YaHei' })] }),
      new Paragraph({ alignment: AlignmentType.CENTER, spacing: { after: 220 }, children: [new TextRun({ text: '手动启动服务与本地联调命令速查', color: '58708C', size: 21, font: 'Microsoft YaHei' })] }),
      note('默认项目根目录：C:\\Users\\ASUS\\Documents\\esp32竞赛选题\\救援头盔。命令请在 PowerShell 中执行；首次启动通常按“MQTT → 后端 → 网页端”的顺序。'),

      heading('一、最省事：一键启动演示服务'),
      note('此脚本会尝试启动本机 Mosquitto 和已构建的 Spring Boot JAR；花生壳客户端仍需手动保持在线。脚本中可能含本机配置，不建议直接发送给外部。'),
      command('cd "C:\\Users\\ASUS\\Documents\\esp32竞赛选题\\救援头盔"'),
      command('.\\start-demo.ps1'),

      heading('二、分别手动启动'),
      heading('1. MQTT（设备遥测、SOS、控制指令）', HeadingLevel.HEADING_2),
      table([
        new TableRow({ children: [cell('用途', 1850, { head: true }), cell('命令', 7176, { head: true })] }),
        new TableRow({ children: [cell('启动 Mosquitto', 1850), cell('Start-Process "D:\\Mosquitto\\mosquitto.exe" -ArgumentList "-c","D:\\Mosquitto\\mosquitto.conf"', 7176, { code: true })] }),
        new TableRow({ children: [cell('检查端口', 1850), cell('Test-NetConnection 127.0.0.1 -Port 1883', 7176, { code: true })] }),
        new TableRow({ children: [cell('自动看门狗（可选）', 1850), cell('cd "C:\\Users\\ASUS\\Documents\\esp32竞赛选题\\救援头盔"\n.\\mosquitto-watchdog.ps1', 7176, { code: true })] }),
      ], [1850, 7176]),
      note('公网演示：确认花生壳客户端已启动且 MQTT 隧道在线；它不是由脚本自动启动。'),

      heading('2. Spring Boot 后端（端口 8080）', HeadingLevel.HEADING_2),
      command('cd "C:\\Users\\ASUS\\Documents\\esp32竞赛选题\\救援头盔\\协同指挥平台\\backend"'),
      command('mvn spring-boot:run'),
      note('启动后访问：http://127.0.0.1:8080 。如使用 MySQL，请先启动本机 MySQL 服务并确保 rescue_command 数据库及连接配置可用。演示期间不要把 DASHSCOPE、MQTT、LiveKit 等密钥写进文档或聊天记录。'),

      heading('3. Vue 指挥中心网站（默认端口 5173 / 实际以终端为准）', HeadingLevel.HEADING_2),
      command('cd "C:\\Users\\ASUS\\Documents\\esp32竞赛选题\\救援头盔\\协同指挥平台\\web-admin"'),
      command('npm install    # 仅第一次或依赖变化后执行'),
      command('npm run dev -- --host 0.0.0.0'),
      note('电脑本机浏览器建议打开 http://127.0.0.1:5173，以便浏览器允许麦克风；手机访问时用电脑局域网 IP。'),

      heading('4. uni-app 移动端', HeadingLevel.HEADING_2),
      note('用 HBuilderX 打开协同指挥平台/mobile-app。真机前先修改 common/config.js：MOBILE_API_BASE 填电脑局域网 API 地址或队友的 HTTPS 地址；LIVE_ROOM_WEB_URL 填 HTTPS 网页地址。随后选择“运行 → 运行到 Android App 基座”。'),

      heading('三、音视频与设备音频联调'),
      table([
        new TableRow({ children: [cell('场景', 2350, { head: true }), cell('操作', 6676, { head: true })] }),
        new TableRow({ children: [cell('网站 ↔ 头盔 ESP32-S3', 2350), cell('电脑、主控、摄像头连同一热点。检查 firmware/include/edge_media_secrets.h 中 EDGE_MEDIA_BASE_URL 指向电脑后端，例如 http://电脑局域网IP:8080。网站登录后进入“音视频会议”，点击“接入双向设备语音”。', 6676)] }),
        new TableRow({ children: [cell('网页 / App LiveKit 会议', 2350), cell('后端需先配置 LIVEKIT_URL、LIVEKIT_API_KEY、LIVEKIT_API_SECRET。网页/App 浏览器采集麦克风和摄像头必须使用 localhost 或 HTTPS；HTTP 花生壳地址不能授权 H5 麦克风。', 6676)] }),
        new TableRow({ children: [cell('临时 HTTPS 演示（可选）', 2350), cell('cpolar http 5173\n或\ncloudflared tunnel --url http://localhost:5173', 6676, { code: true })] }),
      ], [2350, 6676]),

      heading('四、ESP32-S3 主控固件'),
      command('cd "C:\\Users\\ASUS\\Documents\\esp32竞赛选题\\救援头盔\\firmware"'),
      command('& "C:\\Users\\ASUS\\.platformio\\penv\\Scripts\\pio.exe" run -e esp32-s3-n16r8'),
      command('& "C:\\Users\\ASUS\\.platformio\\penv\\Scripts\\pio.exe" run -e esp32-s3-n16r8 -t upload'),
      note('烧录前确认 platformio.ini 的 upload_port 是主控实际 COM 口。音频、语音和对讲改动请先编译成功，再烧录；不要误烧录到独立 ESP32-S3-CAM 摄像头板。'),

      heading('五、快速排查'),
      table([
        new TableRow({ children: [cell('现象', 2800, { head: true }), cell('先检查', 6226, { head: true })] }),
        new TableRow({ children: [cell('网站打不开 / 登录 500', 2800), cell('后端终端是否仍在运行；8080 是否监听；再查看后端控制台日志。', 6226)] }),
        new TableRow({ children: [cell('设备显示离线', 2800), cell('热点连接、MQTT 1883、花生壳 MQTT 隧道、设备端 MQTT 日志。', 6226)] }),
        new TableRow({ children: [cell('网页没有麦克风权限', 2800), cell('本机请用 127.0.0.1；手机 H5 请使用 HTTPS 地址，在浏览器站点设置中允许麦克风。', 6226)] }),
        new TableRow({ children: [cell('ESP32 没有网页声音', 2800), cell('EDGE_MEDIA_BASE_URL 是否是电脑当前局域网 IP；电脑、防火墙、热点与后端 8080 是否可达；串口查看 [EDGE-MEDIA] 日志。', 6226)] }),
      ], [2800, 6226]),
    ],
  }],
});

Packer.toBuffer(doc).then(buffer => {
  fs.mkdirSync(path.dirname(outPath), { recursive: true });
  fs.writeFileSync(outPath, buffer);
  console.log(outPath);
});
