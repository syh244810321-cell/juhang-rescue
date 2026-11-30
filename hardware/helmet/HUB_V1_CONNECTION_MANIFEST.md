# 救援头盔 HUB 载板 V1：连接清单

> 生成日期：2026-08-16。此清单对应嘉立创 EDA 工程中的第一版已建网络；仅包含已经用实物与当前固件验证过的接口。

## 主控插座

| ESP32-S3 开发板针脚 | HUB 网络 | 远端接口 |
|---|---|---|
| GPIO4 | `GPIO4_WS2812_DIN` | J5-3 |
| GPIO6 | `GPIO6_SOS` | J6-1 |
| GPIO7 | `GPIO7_HEADLAMP_CTRL` | J7-2 |
| GPIO15 / 16 / 17 | `I2S_SPK_BCLK` / `I2S_SPK_LRC` / `I2S_SPK_DIN` | J4-3 / 4 / 5 |
| GPIO11 / 12 / 13 | `I2S_MIC_BCLK` / `I2S_MIC_WS` / `I2S_MIC_SD` | J3-3 / 4 / 5 |
| GPIO1 / 2 | `I2C_MPU_SDA` / `I2C_MPU_SCL` | J2-3 / 4 |
| GPIO19 / 20 | `I2C_BH_SDA` / `I2C_BH_SCL` | J1-3 / 4 |
| GPIO40 / 41 | `UART_CT_TX` / `UART_CT_RX` | J8-1 / 2 |
| 3V3 | `PWR_3V3` | J1/J2/J3 的 1 脚 |
| 5V | `PWR_5V_MAIN` | J4/J5/J7 的 1 脚 |
| GND | `GND` | 所有接口的地脚 |

## 外设插座针序

| 接口 | 针序（1 → n） | 已确定的限制 |
|---|---|---|
| J1 BH1750 | 3V3, GND, SDA, SCL | 与 MPU6050 不共用 I²C 总线 |
| J2 MPU6050 | 3V3, GND, SDA, SCL | 使用 GPIO1/2 |
| J3 INMP441 | 3V3, GND, BCLK, WS, SD | 模块端 L/R 接地；禁止接 5V |
| J4 MAX98357A | 5V, GND, BCLK, LRC, DIN | 扬声器接功放输出，不接 HUB |
| J5 WS2812B | 5V, GND, DIN | 保留原厂三芯线；软件只驱动前 4 颗 |
| J6 SOS | GPIO6, GND | `INPUT_PULLUP`，低电平有效 |
| J7 头灯 MOS 控制 | 5V, GPIO7, GND | 只到 MOS 控制端；COB 功率线不经过 HUB 小插座 |
| J8 CT511N 数据 | ESP_TX, ESP_RX, GND | 严禁加入 5V；CT511N 保留独立 Type-C 供电 |

## 暂未写入 PCB 的项目

- TFT / XPT2046：需要实物插头针序及模块供电电压，不能按普通 ST7789 模块猜测。
- CT511N UART 电平：下单前确认开发板 TX/RX 是否 3.3V 兼容。
- MOS 控制插头：根据实际 MOS 模块输入端标识复核 J7 的 5V / SIG / GND 顺序。
- ESP32 板在 PCB 上的两排针间距、USB-C 净空与安装孔：需要实物卡尺量测后才可画板框、放置排母与确定壳体。
- 最终锁扣连接器系列：当前原理图使用 2.54 mm 通孔接口作第一版可手焊原型；GH1.25 等小连接器需以已购线束公母实物为准后替换封装。

## 小型 PCB 的封装策略（2026-08-16 决策）

- 目标不是把 PCB 缩到小于 ESP32 开发板；该开发板本身约为 **57.15 × 27.94 mm**，这是不可跨越的下限。
- 暂定 HUB 外形目标为约 **65 × 42 mm**，两层板。ESP32 插在中央，所有远端线束从四周边缘侧向引出，USB-C 两端保留插拔净空。
- 低电流信号接口（BH1750、MPU6050、INMP441、SOS、CT511N UART）应使用与既有转接线匹配的 **GH1.25 带扣侧插座**，不采用 2.54 mm 直插排针。
- MAX98357A 的 5V/GND 和 COB/MOS 的功率红黑线不得使用 GH1.25 小线；采用足够线径的两芯硅胶线与适合电流的 2P 电源端子。I2S/控制信号可单独用小型锁扣接口。
- WS2812B 保留原厂三芯线，但 HUB 侧应使用带锁三芯接口或可靠的应力释放，不能长期使用三根裸杜邦线。
- 此尺寸是布局目标而不是下单尺寸；在完成 ESP32 实物排距、屏幕接口、USB-C 净空和头盔顶端 mock-up 前，不得定板框或下单。
