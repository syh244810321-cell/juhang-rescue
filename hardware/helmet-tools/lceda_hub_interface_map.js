// 嘉立创 EDA 专业版：高级 -> 运行脚本 -> 导入。
// 坐标单位为 mil。此脚本只创建可视化接口框架，不创建 PCB、BOM 或最终封装。
// 重复运行前，请在 EDA 中撤销上一次生成结果，避免重复对象。

;(async () => {
  const box = async (x, y, title, detail) => {
    await eda.sch_PrimitiveRectangle.create(x, y, 4800, 620, 40, 0, '#2F75B5', 'none', 1, null, null);
    await eda.sch_PrimitiveText.create(x + 120, y + 170, title, 0, '#17365D', null, 90, true, false, false, null);
    await eda.sch_PrimitiveText.create(x + 120, y + 400, detail, 0, '#333333', null, 55, false, false, false, null);
  };

  await eda.sch_PrimitiveText.create(700, 420, '救援头盔 ESP32-S3 载板 V1 — 接口逻辑框架', 0, '#17365D', null, 150, true, false, false, null);
  await eda.sch_PrimitiveText.create(700, 720, '仅作接口规划；最终封装、针序、电平与外形须实物核对后才能下单。', 0, '#C00000', null, 70, false, false, false, null);

  await box(700, 1100, '显示/触摸接口（J_DISPLAY，针数待核对）', 'TFT: GPIO38/39/47/5/14/18；Touch: GPIO8/9/10/21；电源 + GND');
  await box(700, 1900, 'BH1750（J3，4P）', 'VCC / GND / SDA GPIO19 / SCL GPIO20');
  await box(700, 2700, 'MPU6050（J_MPU，4P）', 'VCC / GND / SDA GPIO1 / SCL GPIO2；不与 BH1750 共 I2C');
  await box(700, 3500, 'INMP441（J_MIC，5P）', '3.3V / GND / BCLK GPIO11 / WS GPIO12 / SD GPIO13');
  await box(700, 4300, 'MAX98357A 功放（J_AUDIO，5P）', '5V / GND / BCLK GPIO15 / LRC GPIO16 / DIN GPIO17');
  await box(700, 5100, '状态灯与 SOS', 'WS2812: 5V/GND/DIN GPIO4；SOS: GPIO6/GND，低电平有效');

  await box(6000, 1100, '头灯 MOS 控制（J_LAMP_CTL，3P）', 'GPIO7 / 控制侧 VCC / GND；COB 红黑功率线不走此接口');
  await box(6000, 1900, 'CT511N 数据接口（J_CT，3P）', 'ESP TX GPIO40 → CT RX；ESP RX GPIO41 ← CT TX；GND；CT 独立 Type-C 供电');
  await box(6000, 2700, '电源边界', '主控 USB-C 5V 供 HUB 低压外设；CT511N、摄像头各自独立 5V；全部硬连线共地');
  await box(6000, 3500, '主控插座', '两排各 22Pin 排母；排距、USB-C 净空与板外形待实物 HW678 V0.0 测量');
  await box(6000, 4300, '线束与封装', '信号用锁扣线束；功率用红黑硅胶线/适当端子；GH 公母方向待实物核对');

  await eda.sys_MessageBox.showInformationMessage('接口逻辑框架已生成。');
})();
