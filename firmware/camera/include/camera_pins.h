#pragma once

// GOUUUU / GOOUUU ESP32-S3-CAM V1.5 的常用 OV3660 引脚表。
// 这是首轮自检配置：以实际串口输出的 sensor PID 为最终准据。
#define CAM_PIN_PWDN    -1
#define CAM_PIN_RESET   -1
#define CAM_PIN_XCLK    15
#define CAM_PIN_SIOD     4
#define CAM_PIN_SIOC     5

#define CAM_PIN_Y9      16
#define CAM_PIN_Y8      17
#define CAM_PIN_Y7      18
#define CAM_PIN_Y6      12
#define CAM_PIN_Y5      10
#define CAM_PIN_Y4       8
#define CAM_PIN_Y3       9
#define CAM_PIN_Y2      11
#define CAM_PIN_VSYNC    6
#define CAM_PIN_HREF     7
#define CAM_PIN_PCLK    13

// 板载补光灯；首轮自检不点亮，后续夜间拍摄功能再使用。
#define CAM_PIN_FLASH_LED 3
