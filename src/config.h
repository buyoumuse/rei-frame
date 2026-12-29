#pragma once

// ===== 纯 GitHub 链路（2026-12-29 拍板）=====
// 固件清单：最新 Release 的 stable.json（签名清单，见 tools/sign_manifest.py）
// 图片清单：content 分支 raw 地址（P3 建分支后生效，之前设备用本地缓存）
#define FW_MANIFEST_URL \
  "https://github.com/buyoumuse/rei-frame/releases/latest/download/stable.json"
#define IMAGE_MANIFEST_URL \
  "https://raw.githubusercontent.com/buyoumuse/rei-frame/content/images/manifest.json"
#define IMAGE_BASE_URL \
  "https://raw.githubusercontent.com/buyoumuse/rei-frame/content/images/"

// 清单里的 board 字段必须与此一致，防止刷错设备固件
#define BOARD_ID "esp32s3-supermini-st7789"

#ifndef FW_VERSION
#define FW_VERSION "0.2.0-dev"
#endif
// 单调递增发布序号，release 构建时由 CI 注入；设备只接受更大的 seq
#ifndef FW_SEQ
#define FW_SEQ 0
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
