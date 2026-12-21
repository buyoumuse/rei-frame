#pragma once

// ===== 改这里：你的 OSS 公共读地址 =====
// 形如 https://your-bucket.oss-cn-hangzhou.aliyuncs.com/rei-frame
// 末尾不要带斜杠。清单固定为 $OSS_BASE_URL/images/manifest.json
// 固件清单固定为 $OSS_BASE_URL/firmware/firmware.json
#ifndef OSS_BASE_URL
#define OSS_BASE_URL "https://YOUR-BUCKET.oss-cn-hangzhou.aliyuncs.com/rei-frame"
#endif

#ifndef FW_VERSION
#define FW_VERSION "0.1.0-dev"
#endif

// 轮询间隔（毫秒）
#define IMAGE_POLL_MS    (60UL * 60UL * 1000UL)   // 图片清单：1 小时
#define FIRMWARE_POLL_MS (6UL * 60UL * 60UL * 1000UL) // 固件清单：6 小时
#define SLIDE_MS         15000UL                  // 每张图显示 15 秒

// ST7789 接线（SPI2 IO MUX，80MHz）
#define PIN_SCLK 12
#define PIN_MOSI 11
#define PIN_CS   10
#define PIN_DC   9
#define PIN_RST  8
#define PIN_BL   7
// MISO 不接，软件里设 -1
