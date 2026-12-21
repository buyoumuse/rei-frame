# Rei Frame

ESP32-S3 SuperMini + 1.54" ST7789（240×240）联网相框固件。
Muse 定期生成图片上传阿里云 OSS，设备拉取清单、缓存到 LittleFS 并轮播；
固件由 GitHub Actions 编译，产物发布到同一 OSS，设备自动 OTA。

## 接线（80MHz，SPI2 IO MUX）

| ST7789 | ESP32-S3 |
|---|---|
| SCL | GPIO12 |
| SDA | GPIO11 |
| CS | GPIO10 |
| DC | GPIO9 |
| RES | GPIO8 |
| BLK | GPIO7 |
| VCC | 3V3 |
| GND | GND |

MISO 不接。按屏幕模块丝印对信号名，不要按排针位置猜。
花屏时把 `src/main.cpp` 里 `freq_write` 改为 40000000。

## 一次性配置

1. 阿里云 OSS：建桶（公有读私有写），建 RAM 子账号，只授权该桶读写，生成 AccessKey。
2. GitHub 仓库 Settings → Secrets and variables → Actions：
   - Secrets：`OSS_ACCESS_KEY_ID`、`OSS_ACCESS_KEY_SECRET`
   - Variables：`OSS_BUCKET`、`OSS_ENDPOINT`（如 `oss-cn-hangzhou.aliyuncs.com`）、
     `OSS_PREFIX`（如 `rei-frame`）、
     `OSS_BASE_URL`（如 `https://bucket.oss-cn-hangzhou.aliyuncs.com/rei-frame`）
3. 推送到 main，Actions 自动编译并发布固件到 OSS。

## 首次刷机（USB，之后走 OTA）

下载 Actions 产物 `rei-frame-merged.bin`，用 esptool 或网页刷机工具写到 0x0：

```
esptool.py --chip esp32s3 write_flash 0x0 rei-frame-merged.bin
```

## 配网

首次开机屏幕显示 WiFi Setup：手机连热点 `ReiFrame-Setup`，打开 192.168.4.1 填家里 WiFi。

## 清单格式

图片 `images/manifest.json`（Muse 用 `tools/publish_image.py` 更新）：

```json
{"images":[{"file":"20261221-120000.jpg","url":"https://.../images/20261221-120000.jpg","sha256":"...","size":26000}]}
```

固件 `firmware/firmware.json`（CI 用 `tools/publish_firmware.py` 更新）：

```json
{"version":"20261221.abc1234","url":"https://.../firmware/firmware-20261221.abc1234.bin","sha256":"...","size":900000}
```

设备每小时查图片清单、每 6 小时查固件清单；下载均校验 SHA256，
OTA 双分区（app0/app1 各 1.5MB），LittleFS 缓存约 960KB。
