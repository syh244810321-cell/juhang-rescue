#include "signal_strip.h"

#include <Arduino.h>
#include <esp32-hal-rmt.h>

#include "config.h"

namespace {
enum class SignalMode { Off, Warning, Emergency };

struct Rgb {
  uint8_t red;
  uint8_t green;
  uint8_t blue;
};

// The Arduino ESP32 core's RMT driver generates the precise WS2812B waveform,
// so this module needs no extra library. At 10 MHz each RMT tick is 100 ns.
rmt_data_t ledData[SIGNAL_STRIP_PIXELS * 24];
bool rmtReady = false;
SignalMode activeMode = SignalMode::Off;
uint16_t lastFrame = UINT16_MAX;

constexpr Rgb kOff{0, 0, 0};
constexpr Rgb kWarningAmber{90, 35, 0};
constexpr Rgb kWarningGreen{0, 90, 8};
constexpr Rgb kEmergencyRed{110, 0, 0};

Rgb blend(Rgb from, Rgb to, uint8_t amount) {
  const auto channel = [amount](uint8_t start, uint8_t end) {
    return static_cast<uint8_t>(
        (static_cast<uint16_t>(start) * (255U - amount) +
         static_cast<uint16_t>(end) * amount) /
        255U);
  };
  return Rgb{channel(from.red, to.red), channel(from.green, to.green),
             channel(from.blue, to.blue)};
}

void encodeByte(uint8_t value, size_t* offset) {
  for (int bit = 7; bit >= 0; --bit) {
    const bool one = (value & (1U << bit)) != 0;
    ledData[*offset].level0 = 1;
    ledData[*offset].duration0 = one ? 8 : 4;
    ledData[*offset].level1 = 0;
    ledData[*offset].duration1 = one ? 4 : 8;
    ++(*offset);
  }
}

void showAll(Rgb color) {
  if (!rmtReady) return;
  size_t offset = 0;
  for (uint16_t index = 0; index < SIGNAL_STRIP_PIXELS; ++index) {
    // WS2812B transmits green, red, blue in that wire order.
    encodeByte(color.green, &offset);
    encodeByte(color.red, &offset);
    encodeByte(color.blue, &offset);
  }
  if (!rmtWrite(PIN_SIGNAL_STRIP, ledData, offset, RMT_WAIT_FOR_EVER)) {
    Serial.println("WS2812B write failed.");
  }
}

void invalidateFrame() {
  lastFrame = UINT16_MAX;
}
}  // namespace

void initSignalStrip() {
  rmtReady = rmtInit(PIN_SIGNAL_STRIP, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 10000000);
  if (!rmtReady) {
    Serial.printf("WS2812B RMT init failed on GPIO%d.\n", PIN_SIGNAL_STRIP);
    return;
  }
  showAll(kOff);
  Serial.printf("WS2812B rescue signal ready: GPIO%d, %u pixels.\n",
                PIN_SIGNAL_STRIP, SIGNAL_STRIP_PIXELS);
}

void setSignalStripWarning(bool enabled) {
  // A routine command must never hide an active emergency signal.
  if (activeMode == SignalMode::Emergency) return;
  activeMode = enabled ? SignalMode::Warning : SignalMode::Off;
  invalidateFrame();
}

void setSignalStripEmergency(bool enabled) {
  activeMode = enabled ? SignalMode::Emergency : SignalMode::Off;
  invalidateFrame();
}

bool isSignalStripEmergency() {
  return activeMode == SignalMode::Emergency;
}
bool isSignalStripActive() { return activeMode != SignalMode::Off; }
bool signalStripDriverReady() { return rmtReady; }

void updateSignalStrip() {
  const unsigned long now = millis();
  uint16_t frame = 0;
  Rgb color = kOff;

  switch (activeMode) {
    case SignalMode::Warning: {
      // A continuous amber <-> green transition stays visible to nearby
      // teammates without the uncomfortable strobe effect of a beacon.
      constexpr unsigned long kHalfCycleMs = 1400UL;
      const unsigned long phase = now % (kHalfCycleMs * 2UL);
      const unsigned long rising =
          phase <= kHalfCycleMs ? phase : (kHalfCycleMs * 2UL - phase);
      const uint8_t amount = static_cast<uint8_t>((rising * 255UL) / kHalfCycleMs);
      frame = static_cast<uint16_t>(phase / 40UL) + 1U;
      color = blend(kWarningAmber, kWarningGreen, amount);
      break;
    }
    case SignalMode::Emergency: {
      // Red double flash: flash, pause, flash, long pause, repeat.
      const unsigned long phase = now % 1000UL;
      const bool on = phase < 150UL || (phase >= 300UL && phase < 450UL);
      frame = on ? 3 : 4;
      color = on ? kEmergencyRed : kOff;
      break;
    }
    case SignalMode::Off:
    default:
      frame = 0;
      color = kOff;
      break;
  }

  if (frame != lastFrame) {
    showAll(color);
    lastFrame = frame;
  }
}

void runSignalStripSelfTest() {
  // This is only a bench test. It returns to the current rescue mode after
  // showing that every pixel and the GRB color order are wired correctly.
  showAll(Rgb{80, 0, 0});
  delay(350);
  showAll(Rgb{0, 80, 0});
  delay(350);
  showAll(Rgb{0, 0, 80});
  delay(350);
  showAll(kOff);
  invalidateFrame();
}
