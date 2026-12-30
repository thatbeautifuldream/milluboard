#include <Arduino.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <MD_Parola.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <atomic>
#include <time.h>

#include "daily_quotes.h"

namespace {
constexpr char kDeviceName[] = "MilluBoard";
constexpr char kHostName[] = "milluboard";
constexpr char kAccessPointPassword[] = "milluboard";
constexpr uint8_t kLedPin = 2;
constexpr uint8_t kMatrixDataPin = 23;  // DIN
constexpr uint8_t kMatrixClockPin = 18; // CLK
constexpr uint8_t kMatrixChipSelectPin = 15; // CS
constexpr uint8_t kMatrixModuleCount = 4;
constexpr uint32_t kMessageDisplayDurationMs = 10000;
constexpr uint8_t kMaxMessageLoops = 5;
constexpr uint16_t kDefaultClockSeconds = 30;
constexpr uint16_t kWeatherDurationMs = 5000;
constexpr uint32_t kWeatherRefreshMs = 15 * 60 * 1000;
constexpr uint32_t kWeatherRetryMs = 60 * 1000;
constexpr long kIndiaUtcOffsetSeconds = 19800;
constexpr long kSecondsPerDay = 86400;
constexpr long kFirstQuoteDay = 20816;  // 29 December 2026
constexpr int kNoTemperature = -999;
constexpr char kWeatherUrl[] =
    "https://api.open-meteo.com/v1/forecast?latitude=12.97&longitude=77.59&current=temperature_2m";

WebServer server(80);
String boardMessage = "MILLU BOARD";
String displayTextBuffer;
bool ledOn = false;

const MD_MAX72XX::fontType_t compactDisplayFont[] PROGMEM = {
  'F', 1, ' ', '^', 8,           // font header
  1, 0,                         // space
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, // ! through ,
  2, 0x08, 0x08,                // -
  0, 0,                         // . and /
  3, 0x7f, 0x41, 0x7f,          // 0
  3, 0x00, 0x7f, 0x00,          // 1
  3, 0x79, 0x49, 0x4f,          // 2
  3, 0x49, 0x49, 0x7f,          // 3
  3, 0x0f, 0x08, 0x7f,          // 4
  3, 0x4f, 0x49, 0x79,          // 5
  3, 0x7f, 0x49, 0x79,          // 6
  3, 0x01, 0x01, 0x7f,           // 7
  3, 0x7f, 0x49, 0x7f,          // 8
  3, 0x4f, 0x49, 0x7f,          // 9
  1, 0x24,                       // colon
  0, 0, 0, 0, 0, 0,              // ; through @
  3, 0x7f, 0x09, 0x7f,           // A
  3, 0x7f, 0x49, 0x36,           // B
  3, 0x3e, 0x41, 0x41,           // C
  0, 0, 0, 0, 0, 0, 0, 0,         // D through K
  3, 0x7f, 0x40, 0x40,           // L
  3, 0x7f, 0x06, 0x7f,           // M
  0, 0,                          // N and O
  3, 0x7f, 0x09, 0x0f,           // P
  0,                             // Q
  3, 0x7f, 0x09, 0x76,           // R
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, // S through ]
  3, 0x07, 0x05, 0x07            // ^ renders as a raised degree sign
};
bool fallbackAccessPoint = false;
bool networkServicesStarted = false;
IPAddress networkServicesIp;
uint32_t messageDisplayUntil = 0;
uint8_t messageLoopsRemaining = 0;
bool bootBannerPending = true;
enum class Slide { Clock, Weather, Quote };
Slide slide = Slide::Clock;
uint32_t clockStartedAt = 0;
uint16_t clockSeconds = kDefaultClockSeconds;
Preferences rotationSettings;
std::atomic<int> bangaloreTemperature{kNoTemperature};
MD_Parola matrix(MD_MAX72XX::FC16_HW, kMatrixDataPin, kMatrixClockPin,
                 kMatrixChipSelectPin, kMatrixModuleCount);
constexpr uint8_t kMaxDashboardClients = 8;
constexpr uint32_t kClientActiveWindowMs = 30000;
IPAddress dashboardClientIps[kMaxDashboardClients];
uint32_t dashboardClientSeenAt[kMaxDashboardClients] = {};

void showBoardMessage() {
  matrix.setZone(0, 0, kMatrixModuleCount - 1);
  matrix.setFont(0, nullptr);
  displayTextBuffer = boardMessage;
  matrix.displayText(displayTextBuffer.c_str(), PA_CENTER, 35, 0,
                     PA_SCROLL_LEFT, PA_SCROLL_LEFT);
}

void startBoardMessage(uint8_t loops) {
  slide = Slide::Clock;
  messageLoopsRemaining = loops;
  messageDisplayUntil = millis() + kMessageDisplayDurationMs;
  showBoardMessage();
}

int fetchBangaloreTemperature() {
  WiFiClientSecure client;
  client.useBuiltinCACertBundle();
  client.setHandshakeTimeout(5);
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  if (!http.begin(client, kWeatherUrl) || http.GET() != HTTP_CODE_OK) return kNoTemperature;

  const String response = http.getString();
  const int current = response.indexOf("\"current\"");
  if (current < 0) return kNoTemperature;
  const int field = response.indexOf("\"temperature_2m\"", current);
  if (field < 0) return kNoTemperature;
  const int colon = response.indexOf(':', field);
  if (colon < 0) return kNoTemperature;
  const char *value = response.c_str() + colon + 1;
  char *end;
  const float temperature = strtof(value, &end);
  if (end == value || !(temperature >= -90 && temperature <= 60)) return kNoTemperature;
  return lroundf(temperature);
}

void refreshBangaloreWeather(void *) {
  uint32_t lastSuccess = 0;
  for (;;) {
    struct tm localTime;
    if (!getLocalTime(&localTime, 0)) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    const int temperature = WiFi.status() == WL_CONNECTED ? fetchBangaloreTemperature() : kNoTemperature;
    if (temperature != kNoTemperature) {
      bangaloreTemperature.store(temperature);
      lastSuccess = millis();
      Serial.printf("Bangalore weather: %d C\n", temperature);
    } else if (millis() - lastSuccess >= 4 * kWeatherRefreshMs) {
      bangaloreTemperature.store(kNoTemperature);
    }
    vTaskDelay(pdMS_TO_TICKS(temperature == kNoTemperature ? kWeatherRetryMs : kWeatherRefreshMs));
  }
}

void showWeather(int temperature) {
  char text[12];
  snprintf(text, sizeof(text), "%d^C%sBLR", temperature, temperature < 0 ? " " : "  ");
  slide = Slide::Weather;
  matrix.setFont(0, compactDisplayFont);
  displayTextBuffer = text;
  matrix.displayText(displayTextBuffer.c_str(), PA_CENTER, 35, kWeatherDurationMs,
                     PA_SCROLL_LEFT, PA_SCROLL_LEFT);
}

void showClock(textEffect_t entrance = PA_PRINT) {
  struct tm localTime;
  char clockText[9] = "--:--";
  if (getLocalTime(&localTime, 0)) {
    strftime(clockText, sizeof(clockText), "%I:%M %p", &localTime);
  }
  if (!messageDisplayUntil && displayTextBuffer == clockText) return;
  messageDisplayUntil = 0;
  matrix.setZone(0, 0, kMatrixModuleCount - 1);
  matrix.setFont(0, compactDisplayFont);
  displayTextBuffer = clockText;
  matrix.displayText(displayTextBuffer.c_str(), PA_CENTER, 35, 0, entrance, PA_NO_EFFECT);
}

const char *dailyQuote() {
  const time_t now = time(nullptr);
  if (now < 1451606400) return nullptr;  // Wait for the clock to sync.
  constexpr long quoteCount = sizeof(kDailyQuotes) / sizeof(kDailyQuotes[0]);
  const long day = (now + kIndiaUtcOffsetSeconds) / kSecondsPerDay - kFirstQuoteDay;
  const long index = (day % quoteCount + quoteCount) % quoteCount;
  return kDailyQuotes[index];
}

void showQuote(const char *quote) {
  slide = Slide::Quote;
  matrix.setFont(0, nullptr);
  displayTextBuffer = quote;
  matrix.displayText(displayTextBuffer.c_str(), PA_CENTER, 55, 0,
                     PA_SCROLL_LEFT, PA_SCROLL_LEFT);
}

void updateDisplayContent() {
  if (messageLoopsRemaining > 0 || slide != Slide::Clock || !matrix.getZoneStatus(0)) return;
  if (messageDisplayUntil != 0 && millis() < messageDisplayUntil) return;
  if (messageDisplayUntil != 0) clockStartedAt = millis();
  if (millis() - clockStartedAt >= clockSeconds * 1000UL) {
    const int temperature = bangaloreTemperature.load();
    if (temperature != kNoTemperature) {
      showWeather(temperature);
      return;
    }
    if (const char *quote = dailyQuote()) {
      showQuote(quote);
      return;
    }
  }
  showClock();
}

bool parseMessageRequest(String &message, uint8_t &loops) {
  const String body = server.arg("plain");
  const String contentType = server.header("Content-Type");
  if (contentType == "text/plain") {
    message = body;
    loops = 1;
    return message.length() >= 1 && message.length() <= 80;
  }
  if (!contentType.startsWith("application/json")) return false;

  const int messageKey = body.indexOf("\"message\"");
  const int messageStart = body.indexOf('"', body.indexOf(':', messageKey) + 1);
  const int messageEnd = body.indexOf('"', messageStart + 1);
  const int loopsKey = body.indexOf("\"loops\"");
  if (messageKey < 0 || messageStart < 0 || messageEnd < 0 || loopsKey < 0) return false;
  message = body.substring(messageStart + 1, messageEnd);
  int loopsStart = body.indexOf(':', loopsKey) + 1;
  while (loopsStart < static_cast<int>(body.length()) && body[loopsStart] == ' ') loopsStart++;
  loops = static_cast<uint8_t>(body.substring(loopsStart).toInt());
  return message.length() >= 1 && message.length() <= 80 && loops >= 1 && loops <= kMaxMessageLoops;
}

const char kOpenApi[] PROGMEM = R"JSON({"openapi":"3.0.3","info":{"title":"MilluBoard API","version":"1.0.0","description":"Open HTTP API for a trusted local network."},"servers":[{"url":"/"}],"paths":{"/api/v1/status":{"get":{"summary":"Get device status","responses":{"200":{"description":"Current status"}}}},"/api/v1/display/message":{"post":{"summary":"Show a temporary display message","requestBody":{"required":true,"content":{"text/plain":{"schema":{"type":"string","minLength":1,"maxLength":80}},"application/json":{"schema":{"type":"object","required":["message"],"properties":{"message":{"type":"string","minLength":1,"maxLength":80},"loops":{"type":"integer","minimum":1,"maximum":5}}}}}},"responses":{"200":{"description":"Updated status"},"400":{"description":"Invalid message"}}}},"/api/v1/led":{"post":{"summary":"Toggle the onboard LED","responses":{"200":{"description":"Updated status"}}}},"/api/v1/display/weather":{"post":{"summary":"Show Bangalore weather, then the daily quote","responses":{"200":{"description":"Updated status"},"409":{"description":"Message playing"},"503":{"description":"Weather unavailable"}}}},"/api/v1/display/quote":{"post":{"summary":"Show the daily quote once","responses":{"200":{"description":"Updated status"},"409":{"description":"Message playing"},"503":{"description":"Clock not synchronized"}}}},"/api/v1/display/rotation":{"post":{"summary":"Set the time the clock shows between rotations","requestBody":{"required":true,"content":{"application/json":{"schema":{"type":"integer","enum":[30,60,120,300]}}}},"responses":{"200":{"description":"Updated status"},"400":{"description":"Unsupported interval"},"500":{"description":"Setting could not be saved"}}}}}})JSON";
const char kDocsPage[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8"><title>MilluBoard API Docs</title></head><body><script id="api-reference" data-url="/openapi.json"></script><script src="https://cdn.jsdelivr.net/npm/@scalar/api-reference"></script></body></html>)HTML";

bool validTextBody(String &value) {
  if (server.hasHeader("Content-Length") && server.header("Content-Length").toInt() > 80) return false;
  if (server.header("Content-Type") != "text/plain") return false;
  value = server.arg("plain");
  if (value.length() < 1 || value.length() > 80) return false;
  for (const char character : value) if (static_cast<uint8_t>(character) < 0x20 && character != '\n' && character != '\r' && character != '\t') return false;
  return true;
}

uint8_t trackDashboardClient() {
  const uint32_t now = millis();
  const IPAddress remoteIp = server.client().remoteIP();
  int8_t availableSlot = -1;
  uint8_t activeClients = 0;
  bool clientAlreadyTracked = false;

  for (uint8_t index = 0; index < kMaxDashboardClients; index++) {
    const bool active = dashboardClientSeenAt[index] != 0 && now - dashboardClientSeenAt[index] <= kClientActiveWindowMs;
    if (active) {
      activeClients++;
      if (dashboardClientIps[index] == remoteIp) {
        dashboardClientSeenAt[index] = now;
        clientAlreadyTracked = true;
      }
    } else if (availableSlot < 0) {
      availableSlot = index;
    }
  }

  if (!clientAlreadyTracked && availableSlot >= 0) {
    dashboardClientIps[availableSlot] = remoteIp;
    dashboardClientSeenAt[availableSlot] = now;
    activeClients++;
  }
  return activeClients;
}

void sendJsonStatus() {
  const uint8_t activeClients = trackDashboardClient();
  String json;
  json.reserve(280 + boardMessage.length());
  json += F("{\"device\":\""); json += kDeviceName;
  json += F("\",\"hostname\":\""); json += kHostName;
  json += F(".local\",\"message\":\"");
  for (const char character : boardMessage) {
    if (character == '"' || character == '\\') json += '\\';
    if (static_cast<uint8_t>(character) >= 0x20) json += character;
  }
  json += F("\",\"uptime_ms\":"); json += millis();
  json += F(",\"free_heap\":"); json += ESP.getFreeHeap();
  json += F(",\"clients\":"); json += activeClients;
  json += F(",\"network_mode\":\""); json += fallbackAccessPoint ? F("access_point") : F("home_wifi"); json += '"';
  json += F(",\"ip\":\""); json += fallbackAccessPoint ? WiFi.softAPIP().toString() : WiFi.localIP().toString(); json += '"';
  json += F(",\"led\":"); json += ledOn ? F("true") : F("false");
  const int temperature = bangaloreTemperature.load();
  json += F(",\"temperature_c\":");
  json += temperature == kNoTemperature ? String("null") : String(temperature);
  json += F(",\"weather_showing\":"); json += slide == Slide::Weather ? F("true") : F("false");
  json += F(",\"rotation_seconds\":"); json += clockSeconds;
  json += F(",\"quote_showing\":"); json += slide == Slide::Quote ? F("true") : F("false");
  json += F(",\"daily_quote\":");
  if (const char *quote = dailyQuote()) {
    json += '"'; json += quote; json += '"';
  } else {
    json += F("null");
  }
  json += F(",\"message_loops\":"); json += messageLoopsRemaining;
  json += '}';
  server.send(200, "application/json", json);
}

void configureRoutes() {
  server.on("/", HTTP_GET, [] {
    File index = LittleFS.open("/index.html", "r");
    if (!index) {
      server.send(500, "application/json", "{\"error\":\"index unavailable\"}");
      return;
    }
    server.streamFile(index, "text/html");
    index.close();
  });
  server.on("/docs", HTTP_GET, [] { server.send_P(200, "text/html", kDocsPage); });
  server.on("/openapi.json", HTTP_GET, [] { server.send_P(200, "application/json", kOpenApi); });
  server.serveStatic("/fonts/", LittleFS, "/fonts/");
  server.serveStatic("/ui/", LittleFS, "/ui/");
  server.on("/api/v1/status", HTTP_GET, sendJsonStatus);
  server.on("/api/v1/display/rotation", HTTP_POST, [] {
    String value = server.arg("plain");
    value.trim();
    if (value != "30" && value != "60" && value != "120" && value != "300") {
      server.send(400, "application/json", "{\"error\":\"Choose 30, 60, 120, or 300 seconds.\"}");
      return;
    }
    const uint16_t seconds = value.toInt();
    if (seconds != clockSeconds) {
      if (!rotationSettings.putUShort("clock-seconds", seconds)) {
        server.send(500, "application/json", "{\"error\":\"Could not save the rotation interval.\"}");
        return;
      }
      clockSeconds = seconds;
      clockStartedAt = millis();
    }
    sendJsonStatus();
  });
  server.on("/api/v1/display/weather", HTTP_POST, [] {
    const int temperature = bangaloreTemperature.load();
    if (temperature == kNoTemperature) {
      server.send(503, "application/json", "{\"error\":\"Weather unavailable. Try again shortly.\"}");
      return;
    }
    if (messageLoopsRemaining > 0) {
      server.send(409, "application/json", "{\"error\":\"Wait for the message to finish.\"}");
      return;
    }
    if (slide != Slide::Weather) showWeather(temperature);
    sendJsonStatus();
  });
  server.on("/api/v1/display/quote", HTTP_POST, [] {
    const char *quote = dailyQuote();
    if (!quote) {
      server.send(503, "application/json", "{\"error\":\"Waiting for the board clock to sync.\"}");
      return;
    }
    if (messageLoopsRemaining > 0) {
      server.send(409, "application/json", "{\"error\":\"Wait for the message to finish.\"}");
      return;
    }
    if (slide != Slide::Quote) showQuote(quote);
    sendJsonStatus();
  });
  server.on("/api/v1/wifi/password", HTTP_GET, [] {
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("X-Content-Type-Options", "nosniff");
    if (fallbackAccessPoint || WiFi.status() != WL_CONNECTED) {
      server.send(403, "text/plain", "The password is available only while the board is connected to home Wi-Fi.");
      return;
    }
#ifdef WIFI_PASSWORD
    const String password = WIFI_PASSWORD;
#else
    const String password = WiFi.psk();
#endif
    if (password.isEmpty()) {
      server.send(409, "text/plain", "No Wi-Fi password is saved on the board.");
      return;
    }
    server.send(200, "text/plain; charset=utf-8", password);
  });
  server.on("/api/v1/display/message", HTTP_POST, [] {
    String nextMessage;
    uint8_t loops = 1;
    if (!parseMessageRequest(nextMessage, loops)) {
      server.send(400, "application/json", "{\"error\":\"use text/plain or JSON {message,loops}; message 1-80 chars, loops 1-5\"}");
      return;
    }
    boardMessage = nextMessage;
    startBoardMessage(loops);
    sendJsonStatus();
  });
  server.on("/api/v1/led", HTTP_POST, [] {
    ledOn = !ledOn;
    digitalWrite(kLedPin, ledOn ? HIGH : LOW);
    sendJsonStatus();
  });
  server.onNotFound([] { server.send(404, "application/json", "{\"error\":\"not found\"}"); });
}

void refreshNetworkServices() {
  if (!fallbackAccessPoint && WiFi.status() != WL_CONNECTED) {
    if (networkServicesStarted) {
      MDNS.end();
      networkServicesStarted = false;
      Serial.println("mDNS: stopped while Wi-Fi is disconnected");
    }
    return;
  }
  const IPAddress currentIp = fallbackAccessPoint ? WiFi.softAPIP() : WiFi.localIP();
  if (currentIp == IPAddress(0, 0, 0, 0) ||
      (networkServicesStarted && currentIp == networkServicesIp)) return;

  if (networkServicesStarted) {
    MDNS.end();
  }
  if (!MDNS.begin(kHostName)) {
    networkServicesStarted = false;
    Serial.println("mDNS: start failed; will retry");
    return;
  }
  MDNS.addService("http", "tcp", 80);
  networkServicesIp = currentIp;
  networkServicesStarted = true;
  Serial.printf("mDNS: active at %s.local (%s)\n", kHostName, currentIp.toString().c_str());
}
}  // namespace

void setup() {
  Serial.begin(115200);
  if (rotationSettings.begin("rotation", false)) {
    clockSeconds = rotationSettings.getUShort("clock-seconds", kDefaultClockSeconds);
  }
  const char *requiredHeaders[] = {"Content-Type", "Content-Length"};
  server.collectHeaders(requiredHeaders, 2);
  pinMode(kLedPin, OUTPUT);
  digitalWrite(kLedPin, LOW);
  matrix.begin();
  matrix.setIntensity(2);
  matrix.displayClear();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setHostname(kHostName);
#ifdef WIFI_SSID
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
#else
  WiFi.begin();
#endif
  Serial.print("Connecting to Wi-Fi");
  const uint32_t connectionStartedAt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - connectionStartedAt < 15000) {
    delay(250);
    Serial.print('.');
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    fallbackAccessPoint = true;
    WiFi.mode(WIFI_AP);
    WiFi.softAP(kDeviceName, kAccessPointPassword);
  }
  configTime(kIndiaUtcOffsetSeconds, 0, "pool.ntp.org", "time.nist.gov");
  if (!LittleFS.begin(true)) {
    Serial.println("LittleFS: mount failed");
  }
  configureRoutes();
  server.begin();
  server.enableDelay(false);
  refreshNetworkServices();
  Serial.println();
  const IPAddress address = fallbackAccessPoint ? WiFi.softAPIP() : WiFi.localIP();
  Serial.println("MilluBoard playground started");
  Serial.printf("Mode: %s\n", fallbackAccessPoint ? "fallback access point" : "home Wi-Fi");
  Serial.printf("Open: http://%s.local or http://%s\n", kHostName, address.toString().c_str());
  Serial.printf("mDNS: %s\n", networkServicesStarted ? "ok" : "pending");
  if (!fallbackAccessPoint) {
    xTaskCreate(refreshBangaloreWeather, "weather", 8192, nullptr, 1, nullptr);
  }
}

void loop() {
  server.handleClient();
  refreshNetworkServices();
  const bool animationFinished = matrix.displayAnimate();
  if (animationFinished && slide != Slide::Clock) {
    const char *quote = slide == Slide::Weather ? dailyQuote() : nullptr;
    if (quote) {
      showQuote(quote);
    } else {
      slide = Slide::Clock;
      clockStartedAt = millis();
      showClock(PA_SCROLL_LEFT);
    }
  } else if (animationFinished && messageLoopsRemaining > 0) {
    messageLoopsRemaining--;
    if (messageLoopsRemaining > 0) showBoardMessage();
    else messageDisplayUntil = millis();
  }
  if (bootBannerPending) {
    bootBannerPending = false;
    startBoardMessage(1);
  }
  static uint32_t lastDisplayUpdate = 0;
  if (millis() - lastDisplayUpdate >= 1000) {
    lastDisplayUpdate = millis();
    updateDisplayContent();
  }
  static uint32_t lastReconnectAttempt = 0;
  if (!fallbackAccessPoint && WiFi.status() != WL_CONNECTED &&
      millis() - lastReconnectAttempt >= 5000) {
    lastReconnectAttempt = millis();
    WiFi.reconnect();
  }
  yield();
}
