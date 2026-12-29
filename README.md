# Rei Frame

ESP32-S3 SuperMini + 1.54" ST7789（240×240）联网相框固件。
全链路只用 GitHub：Actions 编译、手动审批后签名发布到 Releases、
图片放 `content` 分支，设备拉清单、缓存到 LittleFS 轮播并自动 OTA。
零成本，无外部云存储。国内直连 GitHub 可能延迟升级/换图，失败只延迟不砖。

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

## 编译与发布

- push 到 main 自动触发 `release.yml`：编译、签名、发布全自动，无需人工审批。
  用 `release` Environment Secret `SIGNING_KEY_PEM`（ECDSA P-256 私钥）签名清单，
  创建 Release `fw-<seq>`，资产含 `firmware.bin`、`rei-frame-merged.bin`、`stable.json`。
  只改文档（.md）不触发发布。
- `build.yml` 只在 PR 与手动触发时做编译检查，不带密钥、不发布。
- 设备每 30 分钟拉 `releases/latest/download/stable.json`，验签通过且
  `seq` 大于当前固件内嵌序号才升级；prerelease 不进 latest，设备不自动升。
- 人工回滚：发一个更高 seq 的 Release，资产放旧固件二进制重新签名。
- 签名公钥在 `src/signing_pubkey.h`；私钥绝不进仓库。

## 首次刷机（USB，之后走 OTA）

下载 Release 资产 `rei-frame-merged.bin`，写到 0x0：

```
esptool --chip esp32s3 write-flash 0x0 rei-frame-merged.bin
```

## 配网

首次开机屏幕显示 WiFi Setup：手机连热点 `ReiFrame-Setup`，打开 192.168.4.1 填家里 WiFi。

## 清单格式

固件 `stable.json`（`tools/sign_manifest.py` 生成并签名）：

```json
{"seq":1,"version":"20261229.abc1234","board":"esp32s3-supermini-st7789",
 "url":"https://github.com/buyoumuse/rei-frame/releases/download/fw-1/firmware.bin",
 "size":900000,"sha256":"...","key_id":1,"sig":"<base64 raw r||s>"}
```

图片 `content` 分支 `images/manifest.json`（`tools/publish_images.py img.jpg ...` 发布，
孤儿分支单提交强推）：

```json
{"images":[{"file":"20261229-120000.jpg","sha256":"...","size":26000}]}
```

设备每 10 分钟查图片清单；下载校验 SHA256，OTA 双分区（app0/app1 各 1.5MB），
LittleFS 缓存约 960KB。TLS 用内置根证书包校验，联网拉取前先 NTP 校时。

## 健康检查与回滚

新固件首启处于待验证状态：5 分钟内屏幕、LittleFS、WiFi 全部正常才确认；
超时自动回滚旧版，崩溃/断电由 bootloader 回滚。回滚过的序号记在 NVS，
不再重试，等更高序号的修复版自动发布。
