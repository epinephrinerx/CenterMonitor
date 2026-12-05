#include "wifi_portal.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <cstring>

#include "wifi_link.h"
#include "wifictl.h"

namespace wifiPortal {
namespace {
DNSServer dns;
WebServer web(80);
bool running = false, handlersReady = false, scanning = false, queued = false;
bool successSeen = false;
uint32_t startedAt = 0, successAt = 0;
char apPass[9]{}, submittedSsid[33]{}, submittedPass[64]{}, result[64]{};
String options;

const char PAGE_START[] PROGMEM = R"HTML(<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1"><title>CenterMonitor WiFi</title></head><body><h2>CenterMonitor WiFi</h2><form method="post" action="/save"><label>SSID <input name="ssid" list="networks" maxlength="32" required></label><datalist id="networks">)HTML";
const char PAGE_END[] PROGMEM = R"HTML(</datalist><p><label>Password <input name="pass" type="password" autocomplete="off" maxlength="63"></label></p><button type="submit">Save</button></form></body></html>)HTML";
const char STATUS_START[] PROGMEM = R"HTML(<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1"><meta http-equiv="refresh" content="2;url=/status"><title>CenterMonitor WiFi</title></head><body><p>)HTML";
const char STATUS_END[] PROGMEM = R"HTML(</p><a href="/">WiFi setup</a></body></html>)HTML";

String escapeHtml(const String& source) {
  String value;
  for (size_t i = 0; i < source.length(); ++i) {
    char c = source[i];
    if (c == '&') value += F("&amp;");
    else if (c == '<') value += F("&lt;");
    else if (c == '>') value += F("&gt;");
    else if (c == '"') value += F("&quot;");
    else if (c == '\'') value += F("&#39;");
    else if (static_cast<unsigned char>(c) >= 0x20) value += c;
  }
  return value;
}

void noCache() { web.sendHeader("Cache-Control", "no-store"); }
void redirect() {
  noCache(); web.sendHeader("Location", "http://192.168.4.1/", true);
  web.send(302, "text/plain", "");
}
void sendStatus() {
  String page = FPSTR(STATUS_START);
  page += resultText(); page += FPSTR(STATUS_END);
  noCache(); web.send(200, "text/html; charset=utf-8", page);
}
void sendForm() {
  String page = FPSTR(PAGE_START);
  page += options; page += FPSTR(PAGE_END);
  // A refresh fills the async scan results without holding the request open.
  if (scanning) web.sendHeader("Refresh", "2;url=/");
  noCache(); web.send(200, "text/html; charset=utf-8", page);
}
void save() {
  if (queued || wifiLink::portalResult() == wifiLink::PortalResult::Connecting || successSeen) {
    sendStatus(); return;
  }
  String s = web.arg("ssid"), p = web.arg("pass");
  if (s.length() > 32 || p.length() > 63) {
    noCache(); web.send(400, "text/plain", "Invalid SSID or password length"); return;
  }
  JsonDocument command;
  command["cm"] = "wifi_set"; command["ssid"] = s; command["pass"] = p;
  String json; serializeJson(command, json);
  const wifictl::Cmd cmd = wifictl::parseCmd(json.c_str(), json.length(), submittedSsid,
                                           sizeof submittedSsid, submittedPass, sizeof submittedPass);
  command.clear(); json = ""; p = "";
  if (cmd.kind != wifictl::Kind::Set) {
    memset(submittedPass, 0, sizeof submittedPass);
    noCache(); web.send(400, "text/plain", "Invalid SSID or password"); return;
  }
  queued = true;
  strlcpy(result, "Connecting...", sizeof result);
  // Begin the connection in tick, after sending this response and finishing any scan.
  sendStatus();
}
void teardown() {
  web.stop(); dns.stop();
  if (scanning) esp_wifi_scan_stop();
  WiFi.scanDelete(); scanning = false; options = "";
  WiFi.softAPdisconnect(true);
  WiFi.mode(wifiLink::state() == wifictl::State::Unset ? WIFI_OFF : WIFI_STA);
  memset(submittedPass, 0, sizeof submittedPass); memset(apPass, 0, sizeof apPass);
  queued = running = false;
}
}  // namespace

bool begin(uint32_t now) {
  if (running) return true;
  wifiLink::enterPortal(now);
  startedAt = now; successAt = 0; successSeen = false; queued = false;
  result[0] = 0; options = "";
  // Rejection sampling keeps every decimal digit equally likely.
  for (int i = 0; i < 8; ++i) {
    uint32_t random;
    do { random = esp_random(); } while (random >= 4294967290u);
    apPass[i] = static_cast<char>('0' + random % 10);
  }
  apPass[8] = 0;
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  if (!WiFi.softAP("CenterMonitor-Setup", apPass)) {
    wifiLink::cancelPortal(now); teardown(); return false;
  }
  dns.start(53, "*", IPAddress(192, 168, 4, 1));
  if (!handlersReady) {
    web.on("/", HTTP_GET, sendForm);
    web.on("/save", HTTP_POST, save);
    web.on("/status", HTTP_GET, sendStatus);
    web.onNotFound(redirect);
    handlersReady = true;
  }
  web.enableDelay(false);
  web.begin(); running = true;
  WiFi.scanDelete();
  scanning = WiFi.scanNetworks(true) == WIFI_SCAN_RUNNING;
  return true;
}

void tick(uint32_t now) {
  if (!running) return;
  if (wifiLink::state() != wifictl::State::Portal) { teardown(); return; }
  dns.processNextRequest(); web.handleClient();
  if (scanning) {
    int count = WiFi.scanComplete();
    if (count != WIFI_SCAN_RUNNING) {
      scanning = false;
      for (int i = 0; i < count; ++i) {
        options += F("<option value=\""); options += escapeHtml(WiFi.SSID(i)); options += F("\"></option>");
      }
      WiFi.scanDelete();
    }
  }
  if (queued && !scanning) {
    queued = false;
    if (!wifiLink::portalSet(submittedSsid, submittedPass, now))
      strlcpy(result, "Failed: timeout", sizeof result);
    memset(submittedPass, 0, sizeof submittedPass);
  }
  if (wifiLink::portalResult() == wifiLink::PortalResult::Connected && !successSeen) {
    successSeen = true; successAt = now;
  }
}
void cancel(uint32_t now) {
  if (!running) return;
  if (scanning) esp_wifi_scan_stop();
  wifiLink::cancelPortal(now); teardown();
}
bool active() { return running; }
const char* apPassword() { return apPass; }
const char* resultText() {
  if (queued) return "Connecting...";
  switch (wifiLink::portalResult()) {
    case wifiLink::PortalResult::Connecting: return "Connecting...";
    case wifiLink::PortalResult::Connected:
      snprintf(result, sizeof result, "Connected %s", wifiLink::ip()); break;
    case wifiLink::PortalResult::Failed:
      snprintf(result, sizeof result, "Failed: %s", wifiLink::failureReason()); break;
    default: break;
  }
  return result;
}
uint32_t remainingSeconds(uint32_t now) {
  const uint32_t duration = successSeen ? 10000 : 300000;
  const uint32_t elapsed = now - (successSeen ? successAt : startedAt);
  return elapsed >= duration ? 0 : (duration - elapsed + 999) / 1000;
}
}  // namespace wifiPortal
