#include <Arduino.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <MD_Parola.h>
#include <WebServer.h>
#include <WiFi.h>
#include <time.h>

namespace {
constexpr char kDeviceName[] = "MilluBoard";
constexpr char kHostName[] = "milluboard";
constexpr char kAccessPointPassword[] = "milluboard";
constexpr uint8_t kLedPin = 2;
constexpr uint8_t kBootButtonPin = 0;
constexpr uint8_t kMatrixDataPin = 23;  // DIN
constexpr uint8_t kMatrixClockPin = 18; // CLK
constexpr uint8_t kMatrixChipSelectPin = 15; // CS
constexpr uint8_t kMatrixModuleCount = 4;
constexpr uint32_t kMessageDisplayDurationMs = 10000;
constexpr uint8_t kMaxMessageLoops = 5;

WebServer server(80);
String boardMessage = "MILLU BOARD";
String displayTextBuffer;
bool ledOn = false;
bool showSeconds = false;
bool showAmPm = true;
bool bootButtonState = HIGH;
uint32_t bootButtonChangedAt = 0;

const MD_MAX72XX::fontType_t compactClockFont[] PROGMEM = {
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  1, 0,                         // space
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, // ! through /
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
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,             // B through L
  3, 0x7f, 0x06, 0x7f,           // M
  0, 0,                              // N and O
  3, 0x7f, 0x09, 0x0f            // P
};
bool fallbackAccessPoint = false;
bool networkServicesStarted = false;
IPAddress networkServicesIp;
uint32_t messageDisplayUntil = 0;
uint8_t messageLoopsRemaining = 0;
bool bootBannerPending = true;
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
  messageLoopsRemaining = loops;
  messageDisplayUntil = millis() + kMessageDisplayDurationMs;
  showBoardMessage();
}

const char *clockFormat() {
  if (showSeconds) return "%I:%M:%S";
  return showAmPm ? "%I:%M %p" : "%I:%M";
}

void showClock() {
  struct tm localTime;
  char clockText[9] = "--:--";
  if (getLocalTime(&localTime, 100)) {
    strftime(clockText, sizeof(clockText), clockFormat(), &localTime);
  }
  matrix.setZone(0, 0, kMatrixModuleCount - 1);
  matrix.setFont(0, compactClockFont);
  displayTextBuffer = clockText;
  matrix.displayText(displayTextBuffer.c_str(), PA_CENTER, 35, 0, PA_PRINT, PA_NO_EFFECT);
}

void updateDisplayContent() {
  if (messageLoopsRemaining > 0) return;
  if (messageDisplayUntil != 0 && millis() < messageDisplayUntil) return;
  if (messageDisplayUntil != 0) {
    messageDisplayUntil = 0;
    showClock();
    return;
  }
  struct tm localTime;
  if (!getLocalTime(&localTime, 0)) return;
  char clockText[9];
  strftime(clockText, sizeof(clockText), clockFormat(), &localTime);
  if (displayTextBuffer != clockText) showClock();
}

void handleBootButton() {
  const bool pressed = digitalRead(kBootButtonPin) == LOW;
  const bool previous = bootButtonState == LOW;
  if (pressed == previous) return;
  if (millis() - bootButtonChangedAt < 35) return;

  bootButtonChangedAt = millis();
  bootButtonState = pressed ? LOW : HIGH;
  if (pressed) {
    showSeconds = !showSeconds;
    if (messageDisplayUntil == 0) showClock();
  }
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

const char kOpenApi[] PROGMEM = R"JSON({"openapi":"3.0.3","info":{"title":"MilluBoard API","version":"1.0.0","description":"Open HTTP API for a trusted local network."},"servers":[{"url":"/"}],"paths":{"/api/v1/status":{"get":{"summary":"Get device status","responses":{"200":{"description":"Current status"}}}},"/api/v1/display/message":{"post":{"summary":"Show a temporary display message","requestBody":{"required":true,"content":{"text/plain":{"schema":{"type":"string","minLength":1,"maxLength":80}},"application/json":{"schema":{"type":"object","required":["message"],"properties":{"message":{"type":"string","minLength":1,"maxLength":80},"loops":{"type":"integer","minimum":1,"maximum":5}}}}}},"responses":{"200":{"description":"Updated status"},"400":{"description":"Invalid message"}}}},"/api/v1/led":{"post":{"summary":"Toggle the onboard LED","responses":{"200":{"description":"Updated status"}}}},"/api/v1/clock/mode":{"post":{"summary":"Set the clock format","requestBody":{"required":true,"content":{"text/plain":{"schema":{"type":"string","enum":["ampm","seconds"]}}}},"responses":{"200":{"description":"Updated status"},"400":{"description":"Invalid mode"}}}}}})JSON";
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
  json.reserve(180 + boardMessage.length());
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
  json += F(",\"clock_seconds\":"); json += showSeconds ? F("true") : F("false");
  json += F(",\"clock_ampm\":"); json += showAmPm ? F("true") : F("false");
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
  server.on("/api/v1/status", HTTP_GET, sendJsonStatus);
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
  server.on("/api/v1/clock/seconds", HTTP_POST, [] {
    const String value = server.arg("plain");
    if (value != "true" && value != "false") {
      server.send(400, "application/json", "{\"error\":\"body must be true or false\"}");
      return;
    }
    showSeconds = value == "true";
    if (messageDisplayUntil == 0) showClock();
    sendJsonStatus();
  });
  server.on("/api/v1/clock/ampm", HTTP_POST, [] {
    const String value = server.arg("plain");
    if (value != "true" && value != "false") {
      server.send(400, "application/json", "{\"error\":\"body must be true or false\"}");
      return;
    }
    showAmPm = value == "true";
    if (messageDisplayUntil == 0) showClock();
    sendJsonStatus();
  });
  server.on("/api/v1/clock/mode", HTTP_POST, [] {
    const String value = server.arg("plain");
    if (value != "seconds" && value != "ampm") {
      server.send(400, "application/json", "{\"error\":\"mode must be seconds or ampm\"}");
      return;
    }
    showSeconds = value == "seconds";
    showAmPm = !showSeconds;
    if (messageDisplayUntil == 0) showClock();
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
  const char *requiredHeaders[] = {"Content-Type", "Content-Length"};
  server.collectHeaders(requiredHeaders, 2);
  pinMode(kLedPin, OUTPUT);
  pinMode(kBootButtonPin, INPUT_PULLUP);
  bootButtonState = digitalRead(kBootButtonPin);
  bootButtonChangedAt = millis();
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
  configTime(19800, 0, "pool.ntp.org", "time.nist.gov");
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

}

void loop() {
  server.handleClient();
  refreshNetworkServices();
  const bool messageFinished = matrix.displayAnimate();
  if (messageFinished && messageLoopsRemaining > 0) {
    messageLoopsRemaining--;
    if (messageLoopsRemaining > 0) showBoardMessage();
    else messageDisplayUntil = millis();
  }
  handleBootButton();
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
