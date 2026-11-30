#pragma once

// Pins are intentionally reserved before wiring. Confirm the physical wiring
// before enabling the hardware tests below.
// GPIO5 is intentionally free after removing the redundant active buzzer.
constexpr int PIN_SIGNAL_STRIP = 4;
constexpr int PIN_SOS_BUTTON = 6;
constexpr int PIN_HEADLAMP_MOS = 7;
// BH1750 light sensor uses the first I2C bus, wired to the RIGHT-side headers
// (GPIO19 SDA / GPIO20 SCL) so the left side stays free of extra wiring. The
// MPU6050 keeps its own second bus (GPIO1/2) so the two sensors share no data
// pins. If GPIO19/20 do not respond on a board where native USB takes them,
// fall back to 20/21.
constexpr int PIN_I2C_SDA = 19;
constexpr int PIN_I2C_SCL = 20;
constexpr int PIN_MPU_SDA = 1;
constexpr int PIN_MPU_SCL = 2;

// CT511N 4G+GPS module on Serial2 (UART1), wired to the RIGHT-side headers so
// the left side stays clear: GPIO40 = ESP32 TX -> CT511N RX, GPIO41 = ESP32 RX
// <- CT511N TX. (Avoid 45/48: strapping pin / onboard LED.) The module is
// powered by its own 5V/2A supply (never from the ESP32), common ground only.
constexpr int PIN_CT511N_TX = 40;
constexpr int PIN_CT511N_RX = 41;

// The teammate deployment exposes the same MQTT broker to both Wi-Fi and 4G.
// The modem keeps a separate client ID so it never disconnects the Wi-Fi client.
constexpr char CT511N_BROKER_HOST[] = "120.26.52.141";
constexpr uint16_t CT511N_BROKER_PORT = 8087;
constexpr char CT511N_MQTT_CLIENT_ID[] = "helmet_01_gnss";
constexpr bool CT511N_4G_GNSS_UPLINK_ENABLED = true;
// APN for the SIM's data connection. Empty = module default. China Unicom IoT
// cards are usually "wonet" (or "cmiot" for China Mobile). Check the SIM card.
constexpr char CT511N_APN[] = "wonet";

// I2S audio output for the MAX98357A amplifier.
constexpr int PIN_AUDIO_BCLK = 15;
constexpr int PIN_AUDIO_LRC = 16;
constexpr int PIN_AUDIO_DIN = 17;

// I2S input for the INMP441 microphone.
constexpr int PIN_MIC_BCLK = 11;
constexpr int PIN_MIC_WS = 12;
constexpr int PIN_MIC_SD = 13;

// SSD1306 OLED status screen (128x64, I2C, 4-pin) on the expansion board.
// GPIO38/39 are chosen because GPIO33-37 are occupied by the 8 MB Octal PSRAM
// and every other pin is already used. Software I2C (U8g2) so it never touches
// the BH1750/MPU6050 I2C buses.
constexpr int PIN_OLED_SCL = 38;
constexpr int PIN_OLED_SDA = 39;

constexpr unsigned long SOS_HOLD_MS = 3000;   // 长按 3s 触发 SOS
constexpr unsigned long SOS_CANCEL_MS = 2000; // SOS 激活后再长按 2s 取消

// --- MPU6050 fall detection ---------------------------------------------
// The stock default accel range is ±2g (16384 LSB/g), which saturates at 2g
// and makes any impact threshold above that unreachable. Fall impacts peak at
// 5-8g, so the driver configures ±8g (AFS_SEL=2, 4096 LSB/g) at init.
constexpr uint8_t MPU_ACCEL_RANGE_REG = 0x10;    // ACCEL_CONFIG: AFS_SEL=2 -> ±8g
constexpr float MPU_ACCEL_LSB_PER_G = 4096.0f;
constexpr uint8_t MPU_GYRO_RANGE_REG = 0x08;     // GYRO_CONFIG: FS_SEL=1 -> ±500 dps
constexpr float MPU_GYRO_LSB_PER_DPS = 65.5f;

// Fall detection is a 3-stage state machine (free fall -> impact -> tilted),
// sampled on its own FreeRTOS task so TTS playback in the main loop can never
// miss a fall. It is the ONLY trigger: a genuine fall has all three phases, so
// the thresholds stay strict to reject bumps/running (which lack the free-fall
// phase). There is deliberately no standalone single-impact trigger — a
// separate path would force lower thresholds and cause false prompts. Values
// are initial references from published head-worn IMU work and MUST be
// re-calibrated with real drops on the demo helmet.
constexpr unsigned long FALL_SAMPLE_MS = 20;         // 50 Hz
// Relaxed descent threshold: a real fall rarely reaches full weightlessness
// (mag ~0), so 0.5 g missed falls; 0.8 g catches the descent phase of most
// falls without making the whole machine trigger on head movements (which still
// need an impact + tilt + stillness to confirm).
constexpr float FALL_FREE_FALL_TH_G = 0.8f;          // accel magnitude below -> candidate
constexpr float FALL_IMPACT_TH_G = 3.0f;             // accel magnitude above -> impact
constexpr float FALL_TILT_TH_DEG = 60.0f;            // |roll| or |pitch| above -> lying down
// Post-impact confirmation: the helmet must stay TILTED and STILL (low gyro)
// for this long. A bump that makes you keep moving never confirms; a real fall
// leaves the wearer lying still.
constexpr float FALL_STILL_GYRO_DPS = 60.0f;         // |gyro| below this = not moving
constexpr unsigned long FALL_STILL_DWELL_MS = 500;   // tilted + still this long -> confirm
constexpr unsigned long FALL_FREE_FALL_TIMEOUT_MS = 1200;  // no impact after this -> reset
constexpr unsigned long FALL_IMPACT_TIMEOUT_MS = 2000;     // no tilt/still after this -> reset
constexpr unsigned long FALL_COOLDOWN_MS = 30000;          // re-arm delay after a fall event
constexpr bool FALL_TELEMETRY_ENABLED = true;              // ~1 Hz serial state dump
// Complementary-filter fusion weight (0..1): 1 = gyro only, 0 = accel only.
constexpr float FALL_FILTER_ALPHA = 0.98f;

// Headlamp auto thresholds: turn on only below 10 lux (truly dark — a phone
// screen or indoor lighting stays above this, so the lamp no longer fires on
// slight shade), turn off once it is clearly brighter at 25 lux. The hysteresis
// and the 3-read debounce stop flicker at the boundary.
constexpr float HEADLAMP_ON_LUX = 10.0f;
constexpr float HEADLAMP_OFF_LUX = 25.0f;
// Auto mode: the light sensor must read dark for this many consecutive reads
// (1 s apart) before the headlamp switches on, so brief shadows or a bridge
// underpass do not flash the lamp on.
constexpr uint8_t HEADLAMP_DARK_DEBOUNCE_READS = 3;

// Rescue signal strip: only the first four pixels are driven. The physical
// strip is longer and will be trimmed to four; extra pixels receive no data and
// keep their last-latched colour until then.
constexpr uint16_t SIGNAL_STRIP_PIXELS = 4;
