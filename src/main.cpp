#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <esp_websocket_client.h>

#include "button.h"
#include "display.h"
#include "secrets.h"
#include "stats.h"

static const char *HEADING_PATH = "navigation.headingMagnetic";
static const char *VARIATION_PATH = "navigation.magneticVariation";
static const char *POSITION_PATH = "navigation.position";
static const char *SATELLITES_PATH = "navigation.gnss.satellites";  // used in the fix, not in view
static const uint8_t BUTTON_PIN = 0;  // BOOT
static const uint8_t LED_PIN = 38;
static const uint32_t DEBOUNCE_MS = 30;
static const uint32_t STALE_MS = 5000;
static const uint32_t VARIATION_STALE_MS = 60000;  // published every 10 s and changes slowly
static const uint32_t SERVER_RETRY_MS = 2000;
static const uint32_t SERVER_TIMEOUT_MS = 15000;
static const uint32_t INFO_REFRESH_MS = 1000;
static const size_t MAX_MESSAGE = 8192;
static const uint32_t WIFI_RETRY_MS = 8000;

enum Mode { MODE_HEADING, MODE_HEADING_TRUE, MODE_POSITION, MODE_INFO, MODE_COUNT };
static int mode = MODE_HEADING;

static const struct { const char *label; uint16_t color; } TABS[MODE_COUNT] = {
    {"HDM", TFT_CYAN}, {"HDG", TFT_WHITE}, {"POS", TFT_YELLOW}, {nullptr, TFT_GREEN}};  // info has a gear

// Interrupts and other tasks only post events; all state below belongs to the main task,
// which sleeps until an event arrives or a deadline passes.
enum EventType { EV_BUTTON, EV_WIFI_UP, EV_WIFI_DOWN, EV_SERVER_FOUND, EV_SK_UP, EV_SK_DOWN, EV_SK_MESSAGE };
struct Event {
  EventType type;
  uint32_t value;  // disconnect reason, server address or connection id
  char *text;      // heap allocated, freed by the main task
  uint16_t port;   // of the server that was found
};
static QueueHandle_t events;

struct Deadline {
  bool armed = false;
  uint32_t at = 0;
  void in(uint32_t ms) { armed = true; at = millis() + ms; }
  void clear() { armed = false; }
  uint32_t remaining() const {
    int32_t left = at - millis();
    return !armed ? UINT32_MAX : left > 0 ? left : 0;
  }
  bool expired() {
    if (remaining() > 0) return false;
    armed = false;
    return true;
  }
};
static Deadline wifiRetry, serverRetry, debounce;
static Deadline infoRefresh;  // only armed while the info tab is shown

static Display lcd;
static LGFX_Sprite canvas(&lcd);

static ButtonLogic button;
static Preferences preferences;
static int brightness = DEFAULT_BRIGHTNESS;  // percent, for the backlight and the LED
static int savedBrightness = DEFAULT_BRIGHTNESS;
static bool adjusting = false;  // the button is being held to change the brightness

static bool starting = true;  // until the first Signal K connection
static int wifiAttempts = 0;
static int wifiError = 0;
static bool online = false;

static esp_websocket_client_handle_t ws = nullptr;
static uint32_t connectionId = 0;  // tells events of the current connection from older ones
static bool wsConnected = false;
static bool tryGateway = false;
static bool lookupRunning = false;
static String serverHost;
static uint16_t serverPort = SIGNALK_PORT;

static bool haveHeading = false;
static float headingDeg = 0;
static uint32_t headingAt = 0;

static bool haveVariation = false;
static float variationDeg = 0;  // east positive
static uint32_t variationAt = 0;

static bool havePosition = false;
static double latitude = 0;
static double longitude = 0;
static uint32_t positionAt = 0;

static bool haveSatellites = false;
static int satellites = 0;
static uint32_t satellitesAt = 0;

static MessageRate messages;
static uint32_t drops = 0;  // established server connections lost

// What the info tab shows, read once a second so that arriving data doesn't make it flicker
static struct {
  String updates, total, uptime, drops, signal, channel, chip, memory, server;
} info;

// Unlike millis(), doesn't wrap after 49.7 days
static uint32_t uptimeSeconds() {
  return esp_timer_get_time() / 1000000;
}

static void postEvent(EventType type, uint32_t value = 0, char *text = nullptr, uint16_t port = 0) {
  Event event = {type, value, text, port};
  // Messages can be lost, the next one is never far away. State changes must get through.
  TickType_t wait = type == EV_SK_MESSAGE ? 0 : pdMS_TO_TICKS(1000);
  if (xQueueSend(events, &event, wait) != pdTRUE) free(text);
}

static void scanTest() {
  Serial.println("[wifi] scanning...");
  int n = WiFi.scanNetworks();
  Serial.printf("[wifi] %d networks\n", n);

  canvas.fillScreen(TFT_BLACK);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(TFT_CYAN);
  canvas.drawString("WiFi scan (set secrets.h)", 8, 6, &fonts::FreeSans9pt7b);
  canvas.setTextColor(TFT_WHITE);
  for (int i = 0; i < n; i++) {
    Serial.printf("[wifi] %4d dBm ch%-3d %s\n", (int)WiFi.RSSI(i), (int)WiFi.channel(i), WiFi.SSID(i).c_str());
    if (i < 6) {
      canvas.drawString(String(WiFi.RSSI(i)) + "  " + WiFi.SSID(i), 8, 32 + i * 22, &fonts::FreeSans9pt7b);
    }
  }
  canvas.pushSprite(0, 0);
  WiFi.scanDelete();
}

static void connectWifi() {
  wifiAttempts++;
  wifiRetry.in(WIFI_RETRY_MS);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  // At full power the access point never answers our authentication requests at close range.
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
}

// Replaces auto-reconnect, which gives up on some errors, e.g. when the access point boots after us.
static void retryWifi() {
  Serial.println("[wifi] retrying");
  WiFi.disconnect();
  delay(100);
  connectWifi();
}

static void subscribe() {
  JsonDocument doc;
  doc["context"] = "vessels.self";
  for (const char *path : {HEADING_PATH, VARIATION_PATH, POSITION_PATH, SATELLITES_PATH}) {
    JsonObject sub = doc["subscribe"].add<JsonObject>();
    sub["path"] = path;
    sub["policy"] = "instant";
    sub["minPeriod"] = 200;
  }
  String msg;
  serializeJson(doc, msg);
  esp_websocket_client_send_text(ws, msg.c_str(), msg.length(), pdMS_TO_TICKS(1000));
}

// A null or malformed value means the source has no data.
static void handleHeading(JsonVariant value) {
  haveHeading = value.is<float>();
  if (!haveHeading) return;
  headingDeg = value.as<float>() * RAD_TO_DEG;  // Signal K angles are radians
  headingAt = millis();
  Serial.printf("[signalk] headingMagnetic %.1f deg\n", headingDeg);
}

// Nulls are ignored: a GPS without variation data publishes them alongside the real source.
static void handleVariation(JsonVariant value) {
  if (!value.is<float>()) return;
  variationDeg = value.as<float>() * RAD_TO_DEG;
  variationAt = millis();
  haveVariation = true;
  Serial.printf("[signalk] magneticVariation %.2f deg\n", variationDeg);
}

static void handlePosition(JsonVariant value) {
  havePosition = value["latitude"].is<double>() && value["longitude"].is<double>();
  if (!havePosition) return;
  latitude = value["latitude"];  // unlike angles, positions are already degrees
  longitude = value["longitude"];
  positionAt = millis();
  Serial.printf("[signalk] position %.6f %.6f\n", latitude, longitude);
}

// Nulls are ignored, as another GPS may publish them alongside the real source
static void handleSatellites(JsonVariant value) {
  if (!value.is<int>()) return;
  satellites = value;
  satellitesAt = millis();
  haveSatellites = true;
  Serial.printf("[signalk] satellites %d\n", satellites);
}

static void handleDelta(const char *text) {
  JsonDocument doc;
  if (deserializeJson(doc, text)) {
    Serial.println("[signalk] invalid JSON");
    return;
  }
  if (!doc["updates"].is<JsonArray>()) return;  // the server's greeting
  messages.add(uptimeSeconds());
  for (JsonObject update : doc["updates"].as<JsonArray>()) {
    for (JsonObject v : update["values"].as<JsonArray>()) {
      if (v["path"] == HEADING_PATH) handleHeading(v["value"]);
      if (v["path"] == VARIATION_PATH) handleVariation(v["value"]);
      if (v["path"] == POSITION_PATH) handlePosition(v["value"]);
      if (v["path"] == SATELLITES_PATH) handleSatellites(v["value"]);
    }
  }
}

// Runs in the WebSocket client's task
static void onWsEvent(void *arg, esp_event_base_t, int32_t id, void *data) {
  static char *message = nullptr;
  const uint32_t connection = (uint32_t)arg;
  auto *event = (esp_websocket_event_data_t *)data;
  switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
      postEvent(EV_SK_UP, connection);
      break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_CLOSED:
      postEvent(EV_SK_DOWN, connection);
      break;
    case WEBSOCKET_EVENT_DATA: {
      // A message can arrive in several pieces
      if (event->op_code != 0x1 || event->payload_len <= 0 || event->payload_len > (int)MAX_MESSAGE) break;
      if (event->payload_offset == 0) {
        free(message);
        message = (char *)malloc(event->payload_len + 1);
      }
      if (!message) break;
      memcpy(message + event->payload_offset, event->data_ptr, event->data_len);
      if (event->payload_offset + event->data_len < event->payload_len) break;
      message[event->payload_len] = 0;
      postEvent(EV_SK_MESSAGE, connection, message);
      message = nullptr;
      break;
    }
    default:
      break;
  }
}

static void stopServer() {
  if (wsConnected) drops++;
  if (ws) esp_websocket_client_destroy(ws);
  ws = nullptr;
  wsConnected = false;
  connectionId++;
}

static void startServer() {
  Serial.printf("[signalk] trying %s:%d\n", serverHost.c_str(), serverPort);
  String uri = "ws://" + serverHost + ":" + serverPort + "/signalk/v1/stream?subscribe=none";
  esp_websocket_client_config_t cfg = {};
  cfg.uri = uri.c_str();
  cfg.disable_auto_reconnect = true;  // we may need to look for the server again
  cfg.network_timeout_ms = 5000;
  cfg.ping_interval_sec = 10;
  cfg.pingpong_timeout_sec = 5;
  serverRetry.in(SERVER_TIMEOUT_MS);
  ws = esp_websocket_client_init(&cfg);
  if (!ws) return;
  esp_websocket_register_events(ws, WEBSOCKET_EVENT_ANY, onWsEvent, (void *)connectionId);
  esp_websocket_client_start(ws);
}

// The mDNS query blocks for a few seconds, so it gets its own short-lived task
static void lookupTask(void *) {
  uint32_t address = 0;
  uint16_t port = 0;
  if (MDNS.queryService("signalk-ws", "tcp") > 0) {
    address = MDNS.address(0);
    port = MDNS.port(0);
  }
  postEvent(EV_SERVER_FOUND, address, nullptr, port);
  vTaskDelete(nullptr);
}

static void connectServer() {
  if (serverHost.isEmpty()) {
    serverPort = SIGNALK_PORT;  // unless the lookup finds another
    if (strlen(SIGNALK_HOST)) {
      serverHost = SIGNALK_HOST;
    } else if (tryGateway) {
      serverHost = WiFi.gatewayIP().toString();
    } else {
      if (!lookupRunning) {
        lookupRunning = xTaskCreate(lookupTask, "lookup", 4096, nullptr, 1, nullptr) == pdPASS;
        if (!lookupRunning) serverRetry.in(SERVER_RETRY_MS);
      }
      return;
    }
  }
  startServer();
}

// Go back to the same server after a lost connection, but look elsewhere if it never answered
static void serverDown() {
  if (wsConnected) {
    Serial.println("[signalk] disconnected");
  } else {
    serverHost = "";
    tryGateway = !tryGateway;
  }
  stopServer();
  serverRetry.in(SERVER_RETRY_MS);
}

// The colours below are for the default brightness
static void setLed(int red, int green, int blue) {
  const auto dim = [](int value) { return (value * brightness + DEFAULT_BRIGHTNESS / 2) / DEFAULT_BRIGHTNESS; };
  rgbLedWrite(LED_PIN, dim(red), dim(green), dim(blue));
}

static void updateLed() {
  // Colours with equal red and green, as the LED's red/green order is undocumented
  switch (mode) {
    case MODE_HEADING:      setLed(0, 0, 40); break;    // blue
    case MODE_HEADING_TRUE: setLed(30, 30, 30); break;  // white
    case MODE_POSITION:     setLed(40, 40, 0); break;   // yellow
    case MODE_INFO:         setLed(0, 0, 0); break;
  }
}

static void setMode(int newMode) {
  mode = newMode;
  updateLed();
}

static void setBrightness(int percent) {
  brightness = percent;
  lcd.setBrightness(brightness * 255 / 100);
  updateLed();
  Serial.printf("[display] brightness %d%%\n", brightness);
}

static volatile bool buttonPosted = false;

static void IRAM_ATTR onButtonEdge() {
  if (buttonPosted) return;  // a bouncing contact must not flood the queue
  Event event = {EV_BUTTON, 0, nullptr};
  BaseType_t wake = pdFALSE;
  buttonPosted = xQueueSendFromISR(events, &event, &wake) == pdTRUE;
  portYIELD_FROM_ISR(wake);
}

// A short press selects the next tab, holding cycles the brightness
static void handleButton(bool settled) {
  switch (button.update(digitalRead(BUTTON_PIN) == LOW, settled, millis())) {
    case ButtonLogic::Action::SHORT_PRESS:
      setMode((mode + 1) % MODE_COUNT);
      break;
    case ButtonLogic::Action::STEP:
      adjusting = true;
      setBrightness(nextBrightness(brightness));
      break;
    case ButtonLogic::Action::HOLD_END:
      adjusting = false;
      if (brightness != savedBrightness && preferences.putInt("brightness", brightness)) {
        savedBrightness = brightness;
      }
      break;
    case ButtonLogic::Action::NONE:
      break;
  }
}

static String formatHeading(float degrees) {
  char text[8];
  snprintf(text, sizeof(text), "%03d", ((int)lroundf(degrees) % 360 + 360) % 360);
  return text;
}

// 19 pixels across
static void drawGear(int cx, int cy, uint16_t color, uint16_t background) {
  for (int i = 0; i < 8; i++) {
    const float angle = i * PI / 4;
    canvas.drawWideLine(cx, cy, cx + lroundf(8 * cosf(angle)), cy + lroundf(8 * sinf(angle)), 1.5f, color);
  }
  canvas.fillSmoothCircle(cx, cy, 6, color);
  canvas.fillSmoothCircle(cx, cy, 3, background);
}

// Flat panes: the active one merges with the content below, the others recede
static void drawTabs() {
  const int height = 28;
  const int infoWidth = 38;  // the gear and 10 pixels on each side
  const int textWidth = (canvas.width() - infoWidth) / MODE_INFO;
  const uint16_t inactive = canvas.color565(40, 44, 52);
  canvas.setTextDatum(middle_center);
  for (int i = 0; i < MODE_COUNT; i++) {
    const int x = i * textWidth;
    const int width = i == MODE_INFO ? canvas.width() - x : textWidth;
    if (i == mode) {
      canvas.fillRect(x, 0, width, 3, TABS[i].color);
      canvas.setTextColor(TABS[i].color);
    } else {
      canvas.fillRect(x, 0, width, height, inactive);
      canvas.setTextColor(TFT_LIGHTGREY);
    }
    if (i == MODE_INFO) {
      drawGear(x + width / 2, height / 2 + 1, i == mode ? TABS[i].color : TFT_LIGHTGREY, i == mode ? TFT_BLACK : inactive);
      continue;
    }
    canvas.drawString(TABS[i].label, x + width / 2, height / 2 + 1, &fonts::FreeSansBold9pt7b);
  }
}

static void drawHeading(const String &text, bool fresh) {
  const int cx = canvas.width() / 2;
  canvas.setTextSize(2);
  canvas.drawString(text, cx, 34, &fonts::Font7);
  canvas.setTextSize(1);
  if (fresh) {
    canvas.drawCircle(cx + 112, 42, 7, TFT_WHITE);
    canvas.drawCircle(cx + 112, 42, 6, TFT_WHITE);
  }
}

static long toMilliMinutes(double degrees) {
  return lround(degrees * 60000);
}

// Degrees and decimal minutes, as on charts and GPS plotters
static void drawCoordinate(double value, int degDigits, char hemisphere, int y) {
  long total = labs(toMilliMinutes(value));
  char deg[8], min[16];
  snprintf(deg, sizeof(deg), "%0*ld", degDigits, total / 60000);
  snprintf(min, sizeof(min), "%06.3f' %c", total % 60000 / 1000.0, hemisphere);
  canvas.setTextDatum(top_right);
  canvas.drawString(deg, 88, y, &fonts::FreeSansBold24pt7b);
  canvas.drawString(min, 312, y, &fonts::FreeSansBold24pt7b);
  canvas.drawCircle(96, y + 6, 5, TFT_WHITE);
  canvas.drawCircle(96, y + 6, 4, TFT_WHITE);
}

static void drawPosition(bool fresh) {
  if (!fresh) {
    canvas.drawString("---", canvas.width() / 2, 60, &fonts::FreeSansBold24pt7b);
    return;
  }
  drawCoordinate(latitude, 2, latitude < 0 ? 'S' : 'N', 42);
  drawCoordinate(longitude, 3, longitude < 0 ? 'W' : 'E', 92);
}

static void readInfo() {
  const uint32_t now = uptimeSeconds();
  char uptime[16];
  formatUptime(now, uptime, sizeof(uptime));
  const float celsius = temperatureRead();
  info.updates = String(messages.perSecond(now)) + " /s";
  info.total = String(messages.total);
  info.uptime = uptime;
  info.drops = String(drops);
  info.signal = online ? String(WiFi.RSSI()) + " dBm" : String("---");
  info.channel = online ? String(WiFi.channel()) : String("---");
  info.chip = isnan(celsius) ? String("---") : String(lroundf(celsius));
  info.memory = String(ESP.getFreeHeap() * 100ULL / ESP.getHeapSize()) + "% free";
  info.server = serverHost.isEmpty() ? String("---") : serverHost;
}

// Returns where the value ends
static int drawInfoItem(int column, int row, const char *label, const String &value) {
  const int x = column ? 162 : 10;
  const int valueX = x + (column ? 74 : 62);  // the total needs room to grow
  const int y = 36 + row * 22;
  canvas.setTextDatum(top_left);
  canvas.setTextColor(TFT_DARKGREY);
  canvas.drawString(label, x, y, &fonts::FreeSans9pt7b);
  canvas.setTextColor(TFT_WHITE);
  return valueX + canvas.drawString(value, valueX, y, &fonts::FreeSans9pt7b);
}

static void drawInfo() {
  drawInfoItem(0, 0, "Upd", info.updates);
  drawInfoItem(0, 1, "Total", info.total);
  drawInfoItem(0, 2, "Uptime", info.uptime);
  drawInfoItem(0, 3, "Drops", info.drops);
  drawInfoItem(0, 4, "Server", info.server);
  drawInfoItem(1, 0, "Signal", info.signal);
  drawInfoItem(1, 1, "Channel", info.channel);
  const int end = drawInfoItem(1, 2, "Chip", info.chip);
  if (info.chip != "---") {  // the font has no degree sign
    canvas.drawCircle(end + 4, 36 + 2 * 22 + 4, 2, TFT_WHITE);
    canvas.drawString("C", end + 9, 36 + 2 * 22, &fonts::FreeSans9pt7b);
  }
  drawInfoItem(1, 3, "Memory", info.memory);
}

static void drawSplashRow(int row, const char *label, const String &value) {
  const int y = 48 + row * 24;
  canvas.setTextDatum(top_left);
  canvas.setTextColor(TFT_DARKGREY);
  canvas.drawString(label, 24, y, &fonts::FreeSans9pt7b);
  canvas.setTextColor(TFT_WHITE);
  canvas.drawString(value, 104, y, &fonts::FreeSans9pt7b);
}

static void drawSplash() {
  canvas.fillScreen(TFT_BLACK);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(TFT_CYAN);
  canvas.drawString("SIGNAL K DISPLAY", 24, 12, &fonts::FreeSansBold9pt7b);

  drawSplashRow(0, "WiFi", WIFI_SSID);
  if (online) {
    drawSplashRow(1, "Signal", String(WiFi.RSSI()) + " dBm");
    drawSplashRow(2, "IP", WiFi.localIP().toString());
    drawSplashRow(3, "Server", serverHost.isEmpty() ? String("searching...") : serverHost);
  } else {
    drawSplashRow(1, "Attempt", String(wifiAttempts));
    drawSplashRow(2, "Error", wifiError ? String(wifiError) + " " + WiFi.disconnectReasonName((wifi_err_reason_t)wifiError)
                                        : String("none"));
  }
  drawSplashRow(4, "Uptime", String(millis() / 1000) + " s");
  canvas.pushSprite(0, 0);
}

// Milliseconds until a reading is too old to show, 0 if it already is
static uint32_t freshFor(bool have, uint32_t at, uint32_t maxAge) {
  const uint32_t age = millis() - at;
  return wsConnected && have && age < maxAge ? maxAge - age : 0;
}

static void draw() {
  if (starting) {
    drawSplash();
    return;
  }

  const int cx = canvas.width() / 2;
  const bool headingFresh = freshFor(haveHeading, headingAt, STALE_MS) > 0;
  const bool variationFresh = freshFor(haveVariation, variationAt, VARIATION_STALE_MS) > 0;
  bool fresh = headingFresh;
  const char *missing = "heading";
  String value;
  if (mode == MODE_HEADING_TRUE) {
    fresh = headingFresh && variationFresh;
    if (headingFresh) missing = "variation";
  } else if (mode == MODE_POSITION) {
    fresh = freshFor(havePosition, positionAt, STALE_MS) > 0;
    missing = "position";
    value = String(toMilliMinutes(latitude)) + "," + toMilliMinutes(longitude);
  }
  if (mode == MODE_INFO) {
    if (!infoRefresh.armed || infoRefresh.expired()) {
      readInfo();
      infoRefresh.in(INFO_REFRESH_MS - millis() % INFO_REFRESH_MS);  // in step with the uptime
    }
    fresh = true;
    for (const String &item : {info.updates, info.total, info.uptime, info.drops, info.signal, info.channel,
                               info.chip, info.memory, info.server}) {
      value += item + ",";
    }
  } else {
    infoRefresh.clear();
  }
  if (mode == MODE_HEADING || mode == MODE_HEADING_TRUE) {
    value = formatHeading(headingDeg + (mode == MODE_HEADING_TRUE ? variationDeg : 0));
  }
  if (!fresh) value = "---";

  String status;
  uint16_t color = TFT_ORANGE;
  if (!online) {
    status = String("WiFi: connecting to ") + WIFI_SSID;
  } else if (!wsConnected) {
    status = "Signal K: connecting to " + serverHost;
  } else if (!fresh) {
    status = String("Signal K: no ") + missing + " data";
  } else if (mode == MODE_INFO) {
    status = String(ESP.getChipModel()) + "   " + ESP.getCpuFreqMHz() + " MHz   " +
             ESP.getFlashChipSize() / (1024 * 1024) + " MB";
    color = TFT_LIGHTGREY;
  } else if (mode != MODE_POSITION && variationFresh) {
    status = "Variation " + String(fabsf(variationDeg), 1) + (variationDeg < 0 ? " W" : " E");
    color = TFT_GREEN;
  } else if (mode == MODE_POSITION && freshFor(haveSatellites, satellitesAt, STALE_MS) > 0) {
    status = String(satellites) + (satellites == 1 ? " satellite" : " satellites");
    color = TFT_GREEN;
  } else {
    status = serverHost;
    color = TFT_GREEN;
  }
  if (adjusting) {
    status = "Brightness " + String(brightness) + "%";
    color = TFT_WHITE;
  }
  // Most updates don't change what is shown
  static String shown;
  String view = String(mode) + "|" + value + "|" + status;
  if (view == shown) return;
  shown = view;

  canvas.fillScreen(TFT_BLACK);
  drawTabs();
  canvas.setTextDatum(top_center);
  canvas.setTextColor(fresh ? TFT_WHITE : TFT_DARKGREY);
  switch (mode) {
    case MODE_HEADING:      drawHeading(value, fresh); break;
    case MODE_HEADING_TRUE: drawHeading(value, fresh); break;
    case MODE_POSITION:     drawPosition(fresh); break;
    case MODE_INFO:         drawInfo(); break;
  }
  canvas.setTextColor(color);
  canvas.setTextDatum(bottom_center);
  canvas.drawString(status, cx, canvas.height() - 6, &fonts::FreeSans9pt7b);
  canvas.pushSprite(0, 0);
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // don't stall when no USB host is reading
  Serial.printf("\n[boot] PSRAM %u bytes, flash %u bytes\n", ESP.getPsramSize(), ESP.getFlashChipSize());

  events = xQueueCreate(32, sizeof(Event));
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  preferences.begin("display");
  savedBrightness = validBrightness(preferences.getInt("brightness", DEFAULT_BRIGHTNESS));
  setBrightness(savedBrightness);  // before init(), which turns on the backlight

  bool lcdOk = lcd.init();
  lcd.setRotation(1);
  canvas.setColorDepth(16);
  canvas.setPsram(true);
  bool canvasOk = canvas.createSprite(lcd.width(), lcd.height()) != nullptr;
  Serial.printf("[lcd] init %s, canvas %dx%d %s\n", lcdOk ? "ok" : "FAILED", (int)canvas.width(),
                (int)canvas.height(), canvasOk ? "ok" : "FAILED");
  drawSplash();

  WiFi.mode(WIFI_STA);
  if (!strlen(WIFI_SSID)) return;

  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    int reason = info.wifi_sta_disconnected.reason;
    Serial.printf("[wifi] disconnected, reason %d (%s)\n", reason,
                  WiFi.disconnectReasonName((wifi_err_reason_t)reason));
    postEvent(EV_WIFI_DOWN, reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) {
    Serial.printf("[wifi] connected, IP %s, gateway %s\n", WiFi.localIP().toString().c_str(),
                  WiFi.gatewayIP().toString().c_str());
    postEvent(EV_WIFI_UP);
  }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  WiFi.setAutoReconnect(false);
  WiFi.setMinSecurity(WIFI_AUTH_WPA_PSK);  // the OpenPlotter access point only offers WPA, not WPA2
  MDNS.begin("signalk-display");
  attachInterrupt(BUTTON_PIN, onButtonEdge, CHANGE);
  connectWifi();
}

static void handleEvent(const Event &event) {
  switch (event.type) {
    case EV_BUTTON:
      buttonPosted = false;
      handleButton(false);
      debounce.in(DEBOUNCE_MS);
      break;
    case EV_WIFI_UP:
      online = true;
      wifiRetry.clear();
      stopServer();
      connectServer();
      break;
    case EV_WIFI_DOWN:
      // Skip the disconnects we cause ourselves when retrying
      if (event.value != WIFI_REASON_AUTH_LEAVE && event.value != WIFI_REASON_ASSOC_LEAVE &&
          event.value != WIFI_REASON_STA_LEAVING) {
        wifiError = event.value;
      }
      if (!online) break;  // a failed attempt, wifiRetry is already running
      online = false;
      stopServer();
      serverRetry.clear();
      serverHost = "";
      tryGateway = false;
      wifiRetry.in(1000);
      break;
    case EV_SERVER_FOUND:
      lookupRunning = false;
      if (!online || ws) break;
      serverHost = (event.value ? IPAddress(event.value) : WiFi.gatewayIP()).toString();
      if (event.value && event.port) serverPort = event.port;
      startServer();
      break;
    case EV_SK_UP:
      if (event.value != connectionId) break;
      Serial.printf("[signalk] connected to %s\n", serverHost.c_str());
      wsConnected = true;
      starting = false;
      serverRetry.clear();
      subscribe();
      break;
    case EV_SK_DOWN:
      if (event.value == connectionId) serverDown();
      break;
    case EV_SK_MESSAGE:
      if (event.value == connectionId) handleDelta(event.text);
      break;
  }
  free(event.text);
}

// Time until something changes without an event: a retry, or a reading going stale
static TickType_t timeToNextDeadline() {
  uint32_t wait = min(min(wifiRetry.remaining(), serverRetry.remaining()), debounce.remaining());
  wait = min(min(wait, infoRefresh.remaining()), button.wait(millis()));
  for (uint32_t left : {freshFor(haveHeading, headingAt, STALE_MS), freshFor(havePosition, positionAt, STALE_MS),
                        freshFor(haveVariation, variationAt, VARIATION_STALE_MS),
                        freshFor(haveSatellites, satellitesAt, STALE_MS)}) {
    if (left) wait = min(wait, left);
  }
  if (starting) wait = min(wait, (uint32_t)(1000 - millis() % 1000));  // uptime on the splash screen
  return wait == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait);
}

void loop() {
  if (!strlen(WIFI_SSID)) {
    scanTest();
    delay(10000);
    return;
  }

  Event event;
  if (xQueueReceive(events, &event, timeToNextDeadline()) == pdTRUE) handleEvent(event);
  if (debounce.expired()) handleButton(true);
  if (button.wait(millis()) == 0) handleButton(false);
  if (wifiRetry.expired()) retryWifi();
  if (serverRetry.expired()) {
    if (ws) {
      serverDown();
    } else {
      connectServer();
    }
  }
  draw();
}
