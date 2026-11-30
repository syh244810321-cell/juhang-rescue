#pragma once

// 2.8-inch 240x320 ST7789 display and XPT2046 touch controller. Display and
// touch use two separately wired SPI buses, matching the one-to-one wiring.
void tft_display_init();
void tft_display_update(const char* statusText);
