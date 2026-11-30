#pragma once

#include <lvgl.h>

// Generated from Noto Sans SC, but only with the fixed UI
// text in this project. Keeping the two subsets in flash avoids a multi-MB
// full Chinese font while providing anti-aliased labels on the TFT.
LV_FONT_DECLARE(helmet_font_18);
LV_FONT_DECLARE(helmet_font_24);
