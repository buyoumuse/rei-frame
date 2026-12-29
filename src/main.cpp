// Rei Frame: ESP32-S3 SuperMini + ST7789 240x240
// 纯 GitHub 链路：Releases 存签名固件清单与固件，content 分支存图片清单与 JPG。
// - 拉图片清单，下载 JPG 到 LittleFS 缓存并轮播
// - 拉签名固件清单，验签通过且 seq 更新才 OTA（双分区，失败不砖）
// - 首次使用开 AP 配网，WiFi 凭据存 NVS
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <LovyanGFX.hpp>
#include <mbedtls/md.h>
#include <psa/crypto.h>
#include <esp_ota_ops.h>
#include <mbedtls/base64.h>
#include <time.h>
#include <vector>
#include "config.h"
#include "signing_pubkey.h"

// ---------- 显示 ----------
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI _bus;
  lgfx::Light_PWM _light;
public:
  LGFX() {
    auto bcfg = _bus.config();
    bcfg.spi_host = SPI2_HOST;
    bcfg.spi_mode = 0;
    bcfg.freq_write = 80000000;   // IO MUX 引脚才跑得到；花屏就改 40000000
    bcfg.freq_read = 16000000;
    bcfg.spi_3wire = false;
    bcfg.use_lock = true;
    bcfg.dma_channel = SPI_DMA_CH_AUTO;
    bcfg.pin_sclk = PIN_SCLK;
    bcfg.pin_mosi = PIN_MOSI;
    bcfg.pin_miso = -1;
    bcfg.pin_dc = PIN_DC;
    _bus.config(bcfg);
    _panel.setBus(&_bus);

    auto pcfg = _panel.config();
    pcfg.pin_cs = PIN_CS;
    pcfg.pin_rst = PIN_RST;
    pcfg.pin_busy = -1;
    pcfg.panel_width = 240;
    pcfg.panel_height = 240;
    pcfg.offset_x = 0;
    pcfg.offset_y = 0;
    pcfg.invert = true;           // 多数 1.54" ST7789 模块需要反色，颜色反了改 false
    pcfg.rgb_order = false;
    _panel.config(pcfg);

    auto lcfg = _light.config();
    lcfg.pin_bl = PIN_BL;
    lcfg.invert = false;
    lcfg.freq = 44100;
    lcfg.pwm_channel = 7;
    _light.config(lcfg);
    _panel.setLight(&_light);
    setPanel(&_panel);
  }
};
static LGFX tft;

// ---------- 状态 ----------
static Preferences prefs;
static std::vector<String> g_images;      // LittleFS 中的图片路径
static size_t g_slide_idx = 0;
static uint32_t g_last_slide = 0;
static uint32_t g_last_img_poll = 0;
static uint32_t g_last_fw_poll = 0;
static bool g_wifi_ok = false;

static void statusScreen(const String& line1, const String& line2 = "") {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(12, 96);
  tft.println(line1);
  if (line2.length()) {
    tft.setTextSize(1);
    tft.setCursor(12, 128);
    tft.println(line2);
  }
}

// ---------- 首启健康检查与回滚（P2）----------
// 阻止 Arduino 核心开机自动确认新固件，确认权交给健康检查：
// 屏幕初始化 + LittleFS 挂载 + WiFi 连上，5 分钟内达成才确认；
// 否则回滚旧版。崩溃/看门狗/首启断电由 bootloader 自动回滚
// （预置 bootloader 已启用 CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE）。
extern "C" bool verifyRollbackLater() { return true; }

static bool g_pending_verify = false;
static bool g_fs_ok = false;
static uint32_t g_boot_ms = 0;
#define HEALTH_DEADLINE_MS (5UL * 60UL * 1000UL)

static int otaPrefsGet(const char* key) {
  prefs.begin("ota", true);
  int v = prefs.getInt(key, 0);
  prefs.end();
  return v;
}
static void otaPrefsSet(const char* key, int v) {
  prefs.begin("ota", false);
  prefs.putInt(key, v);
  prefs.end();
}

static void healthCheckInit() {
  g_boot_ms = millis();
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (running && esp_ota_get_state_partition(running, &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    g_pending_verify = true;
    Serial.printf("OTA: pending verify, seq=%d, deadline 5min\n", FW_SEQ);
  }
}

static void healthConfirm(const char* why) {
  if (!g_pending_verify) return;
  g_pending_verify = false;
  otaPrefsSet("last_good", FW_SEQ);
  esp_ota_mark_app_valid_cancel_rollback();
  Serial.printf("OTA: confirmed valid (%s), seq=%d\n", why, FW_SEQ);
}

// loop 里调用：达成条件确认，超时回滚。
static void healthCheckTick() {
  if (!g_pending_verify) return;
  if (g_fs_ok && g_wifi_ok) { healthConfirm("fs+wifi ok"); return; }
  if (millis() - g_boot_ms > HEALTH_DEADLINE_MS) {
    Serial.println("OTA: health check timeout, rollback");
    statusScreen("Rollback", "health check failed");
    delay(500);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}

// ---------- 工具 ----------
static String sha256Hex(const uint8_t* data, size_t len) {
  uint8_t out[32];
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0);
  mbedtls_md_starts(&ctx);
  mbedtls_md_update(&ctx, data, len);
  mbedtls_md_finish(&ctx, out);
  mbedtls_md_free(&ctx);
  char hex[65];
  for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", out[i]);
  hex[64] = 0;
  return String(hex);
}

// TLS：用内置根证书包校验。证书校验需要正确时间，先 NTP 校时；
// 校时失败则本轮不联网拉取（签名仍是固件的最终防线，但不降级为不校验）。
static bool g_time_synced = false;
static bool syncTime() {
  if (g_time_synced) return true;
  configTime(8 * 3600, 0, "ntp.aliyun.com", "pool.ntp.org", "time.windows.com");
  struct tm tm;
  for (int i = 0; i < 20; i++) {
    if (getLocalTime(&tm, 500) && tm.tm_year > 124) {  // 2025 年之后
      g_time_synced = true;
      Serial.println("NTP synced");
      return true;
    }
  }
  Serial.println("NTP sync failed, skip network fetch this round");
  return false;
}

static void secureClient(WiFiClientSecure& client) {
  client.useBuiltinCACertBundle();  // Mozilla 根证书包，约 +70KB Flash
}

// GET 到内存（清单用）。返回空串表示失败。
static String httpGetString(const String& url) {
  if (!syncTime()) return "";
  WiFiClientSecure client;
  secureClient(client);
  HTTPClient http;
  http.setTimeout(15000);
  if (!http.begin(client, url)) return "";
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  int code = http.GET();
  String body = (code == 200) ? http.getString() : "";
  http.end();
  return body;
}

// 下载文件到 LittleFS，校验 SHA256 后才落盘为正式文件。
static bool downloadToFS(const String& url, const String& path, const String& expectSha) {
  if (!syncTime()) return false;
  WiFiClientSecure client;
  secureClient(client);
  HTTPClient http;
  http.setTimeout(20000);
  if (!http.begin(client, url)) return false;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (http.GET() != 200) { http.end(); return false; }
  int len = http.getSize();
  if (len <= 0 || len > 512 * 1024) { http.end(); return false; }

  uint8_t* buf = (uint8_t*)ps_malloc(len);
  if (!buf) buf = (uint8_t*)malloc(len);
  if (!buf) { http.end(); return false; }

  WiFiClient* stream = http.getStreamPtr();
  int got = 0;
  uint32_t t0 = millis();
  while (got < len && millis() - t0 < 30000) {
    int avail = stream->available();
    if (avail > 0) {
      int n = stream->readBytes(buf + got, min(avail, len - got));
      got += n;
    } else {
      delay(5);
    }
  }
  http.end();
  if (got != len) { free(buf); return false; }

  if (expectSha.length() == 64 && !sha256Hex(buf, len).equalsIgnoreCase(expectSha)) {
    free(buf);
    return false;
  }
  String tmp = path + ".tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) { free(buf); return false; }
  f.write(buf, len);
  f.close();
  free(buf);
  LittleFS.remove(path);
  return LittleFS.rename(tmp, path);
}

// ---------- 图片清单 ----------
static void refreshImageListFromFS() {
  g_images.clear();
  File dir = LittleFS.open("/img");
  if (!dir) return;
  File f = dir.openNextFile();
  while (f) {
    String name = f.name();
    if (name.endsWith(".jpg")) g_images.push_back(String("/img/") + name);
    f = dir.openNextFile();
  }
}

static void pollImages() {
  String url = IMAGE_MANIFEST_URL;
  String body = httpGetString(url);
  if (!body.length()) return;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return;

  LittleFS.mkdir("/img");
  std::vector<String> keep;
  for (JsonObject img : doc["images"].as<JsonArray>()) {
    String file = img["file"] | "";
    String sha = img["sha256"] | "";
    if (!file.length()) continue;
    String path = "/img/" + file;
    keep.push_back(path);
    if (!LittleFS.exists(path)) {
      String defaultUrl = String(IMAGE_BASE_URL) + file;
      String imgUrl = img["url"] | defaultUrl.c_str();
      Serial.printf("download %s\n", file.c_str());
      downloadToFS(imgUrl, path, sha);
    }
  }
  // 清理清单外的旧图，控制缓存占用
  refreshImageListFromFS();
  for (auto& p : g_images) {
    bool inKeep = false;
    for (auto& k : keep) if (k == p) inKeep = true;
    if (!inKeep) LittleFS.remove(p);
  }
  refreshImageListFromFS();
  Serial.printf("images cached: %u\n", (unsigned)g_images.size());
}

// ---------- OTA ----------
// 清单签名验证：ECDSA P-256，签名覆盖规范化字符串，
// 与 tools/sign_manifest.py 的 canonical() 必须一致。
static bool verifyManifestSig(int seq, const String& version, const String& board,
                              const String& url, int size, const String& sha,
                              int keyId, const String& sigB64) {
  const SigningKey* key = nullptr;
  for (auto& k : SIGNING_KEYS) if (k.key_id == keyId) key = &k;
  if (!key) { Serial.printf("OTA: unknown key_id %d\n", keyId); return false; }

  String payload = "rei-frame-v1\n" + String(seq) + "\n" + version + "\n" + board +
                   "\n" + url + "\n" + String(size) + "\n" + sha + "\n" + String(keyId);

  uint8_t sig[64];
  size_t sigLen = 0;
  if (mbedtls_base64_decode(sig, sizeof(sig), &sigLen,
                            (const uint8_t*)sigB64.c_str(), sigB64.length()) != 0 ||
      sigLen != 64) {
    Serial.println("OTA: bad signature encoding");
    return false;
  }

  if (psa_crypto_init() != PSA_SUCCESS) return false;
  uint8_t point[65];
  point[0] = 0x04;
  memcpy(point + 1, key->x, 32);
  memcpy(point + 33, key->y, 32);

  psa_key_attributes_t attrs = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attrs, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
  psa_set_key_bits(&attrs, 256);
  psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_VERIFY_MESSAGE);
  psa_set_key_algorithm(&attrs, PSA_ALG_ECDSA(PSA_ALG_SHA_256));

  mbedtls_svc_key_id_t keyIdPsa = 0;
  psa_status_t st = psa_import_key(&attrs, point, sizeof(point), &keyIdPsa);
  psa_reset_key_attributes(&attrs);
  if (st != PSA_SUCCESS) { Serial.println("OTA: pubkey import failed"); return false; }

  st = psa_verify_message(keyIdPsa, PSA_ALG_ECDSA(PSA_ALG_SHA_256),
                          (const uint8_t*)payload.c_str(), payload.length(),
                          sig, sizeof(sig));
  psa_destroy_key(keyIdPsa);
  if (st != PSA_SUCCESS) Serial.println("OTA: signature verification failed");
  return st == PSA_SUCCESS;
}

static void pollFirmware() {
  String body = httpGetString(FW_MANIFEST_URL);
  if (!body.length()) return;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return;
  int seq = doc["seq"] | 0;
  String ver = doc["version"] | "";
  String board = doc["board"] | "";
  String fwUrl = doc["url"] | "";
  String sha = doc["sha256"] | "";
  int size = doc["size"] | 0;
  int keyId = doc["key_id"] | 0;
  String sig = doc["sig"] | "";

  // 只升不降：seq 必须大于当前固件内嵌序号，防重放与版本横跳
  if (seq <= FW_SEQ) return;
  // 回滚过的坏版本不重试，等更高 seq 的修复版
  if (seq <= otaPrefsGet("attempted")) {
    Serial.printf("OTA: seq %d already attempted/rolled back, skip\n", seq);
    return;
  }
  if (board != BOARD_ID || !fwUrl.length() || sha.length() != 64 ||
      size <= 0 || size > 0x180000) {
    Serial.println("OTA: manifest fields invalid");
    return;
  }
  if (!verifyManifestSig(seq, ver, board, fwUrl, size, sha, keyId, sig)) return;

  Serial.printf("OTA seq %d -> %d (%s, %d bytes)\n", FW_SEQ, seq, ver.c_str(), size);
  statusScreen("Updating...", ver);

  WiFiClientSecure client;
  secureClient(client);
  HTTPClient http;
  http.setTimeout(20000);
  if (!http.begin(client, fwUrl)) return;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (http.GET() != 200) { http.end(); return; }
  if (!Update.begin(size)) { http.end(); return; }

  WiFiClient* stream = http.getStreamPtr();
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0);
  mbedtls_md_starts(&ctx);

  uint8_t buf[4096];
  int got = 0;
  int lastPct = -1;
  uint32_t lastData = millis();  // 按无数据停滞判超时，国内慢链路不误杀
  bool writeOk = true;
  while (got < size) {
    int avail = stream->available();
    if (avail <= 0) {
      if (millis() - lastData > 30000) { writeOk = false; break; }
      delay(5);
      continue;
    }
    int n = stream->readBytes(buf, min(avail, (int)sizeof(buf)));
    if (n <= 0) continue;
    lastData = millis();
    mbedtls_md_update(&ctx, buf, n);
    if (Update.write(buf, n) != (size_t)n) { writeOk = false; break; }
    got += n;
    int pct = got * 100 / size;
    if (pct != lastPct && pct % 5 == 0) {
      lastPct = pct;
      statusScreen("Updating...", ver + " " + String(pct) + "%");
    }
  }
  http.end();
  uint8_t out[32];
  mbedtls_md_finish(&ctx, out);
  mbedtls_md_free(&ctx);
  char hex[65];
  for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", out[i]);
  hex[64] = 0;

  if (!writeOk || got != size || !String(hex).equalsIgnoreCase(sha)) {
    Serial.println("OTA aborted: download incomplete or hash mismatch");
    Update.abort();
    return;
  }
  // end(false)：没写满不许强行完成。end(true) 的 true 是 evenIfRemaining。
  if (Update.end(false) && Update.isFinished()) {
    otaPrefsSet("attempted", seq);
    Serial.println("OTA ok, reboot");
    statusScreen("Updated", ver);
    delay(500);
    ESP.restart();
  } else {
    Serial.printf("OTA end failed: %s\n", Update.errorString());
    Update.abort();
  }
}

// ---------- 配网 ----------
static bool connectWiFi() {
  prefs.begin("wifi", true);
  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  prefs.end();
  if (!ssid.length()) return false;
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(250);
  return WiFi.status() == WL_CONNECTED;
}

static void provisioning() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP("ReiFrame-Setup");
  statusScreen("WiFi Setup", "Join AP: ReiFrame-Setup\nOpen 192.168.4.1");
  WebServer server(80);
  server.on("/", [&]() {
    server.send(200, "text/html; charset=utf-8",
      "<form method='POST' action='/save'>"
      "SSID <input name='ssid'><br>Password <input name='pass' type='password'><br>"
      "<input type='submit' value='Save'></form>");
  });
  server.on("/save", HTTP_POST, [&]() {
    prefs.begin("wifi", false);
    prefs.putString("ssid", server.arg("ssid"));
    prefs.putString("pass", server.arg("pass"));
    prefs.end();
    server.send(200, "text/plain", "Saved. Rebooting.");
    delay(500);
    ESP.restart();
  });
  server.begin();
  while (true) { server.handleClient(); delay(10); }
}

// ---------- 主流程 ----------
void setup() {
  Serial.begin(115200);
  tft.init();
  tft.setRotation(0);
  tft.setBrightness(200);
  statusScreen("Rei Frame", FW_VERSION);

  g_fs_ok = LittleFS.begin(true);
  if (!g_fs_ok) Serial.println("LittleFS mount failed");
  healthCheckInit();
  refreshImageListFromFS();

  g_wifi_ok = connectWiFi();
  if (!g_wifi_ok) {
    if (g_images.empty()) {
      // 没缓存又没网，只能先配网；能走到配网说明屏幕/FS/AP 正常，
      // 无凭据不是固件的错，确认新固件避免回滚死循环
      if (g_fs_ok) healthConfirm("provisioning reachable");
      provisioning();
    }
    // 有缓存则离线轮播，后台每 10 分钟重试联网（loop 里处理）
  } else {
    if (g_fs_ok) healthConfirm("fs+wifi ok");
    pollImages();
    pollFirmware();
    g_last_img_poll = g_last_fw_poll = millis();
  }
  g_last_slide = 0;  // 立即显示第一张
}

void loop() {
  uint32_t now = millis();

  static uint32_t last_wifi_retry = 0;
  if (!g_wifi_ok && now - last_wifi_retry > 60000UL) {
    last_wifi_retry = now;
    g_wifi_ok = connectWiFi();
    if (g_wifi_ok) {
      if (g_fs_ok) healthConfirm("fs+wifi ok");
      pollImages(); pollFirmware(); g_last_img_poll = g_last_fw_poll = now;
    }
  }
  healthCheckTick();
  if (g_wifi_ok && now - g_last_img_poll > IMAGE_POLL_MS) {
    g_last_img_poll = now;
    pollImages();
  }
  if (g_wifi_ok && now - g_last_fw_poll > FIRMWARE_POLL_MS) {
    g_last_fw_poll = now;
    pollFirmware();
  }

  if (now - g_last_slide > SLIDE_MS || g_last_slide == 0) {
    g_last_slide = now;
    if (!g_images.empty()) {
      if (g_slide_idx >= g_images.size()) g_slide_idx = 0;
      tft.drawJpgFile(LittleFS, g_images[g_slide_idx].c_str(), 0, 0);
      g_slide_idx++;
    } else {
      statusScreen("No image yet", g_wifi_ok ? "Waiting for manifest" : "Offline");
    }
  }
  delay(50);
}
