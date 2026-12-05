#include "wifi_link.h"

#include <Preferences.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <atomic>
#include <cstring>
#include <errno.h>
#include <lwip/sockets.h>

#include "linebuf.h"

namespace wifiLink {
namespace {
Preferences store;
wifictl::Link link, portalAttempt;
WiFiServer server(7777);
WiFiClient client;
char storedSsid[33]{}, storedPass[64]{}, pendingSsid[33]{}, pendingPass[64]{};
feed::LineBuffer tcpLines;
std::atomic<uint32_t> gotIpGeneration{0}, disconnectEvent{0}, callbackGeneration{0}, stopSequence{0};
uint32_t generation = 0;
uint32_t stopTarget = 0;
bool stationUp = false, stopPending = false;
enum class Stage : uint8_t { Idle, Stopping, Connecting, Up };
Stage stage = Stage::Idle;
uint32_t attemptAt = 0;
bool attempting = false, saveOnSuccess = false, serverStarted = false;
PortalResult portalOutcome = PortalResult::Ready;
const char* reason = "timeout";

void stopServer() {
  client.stop();
  if (serverStarted) server.end();
  serverStarted = false;
  // Drain the previous client's partial line without an 8 KB stack temporary.
  tcpLines.push('\n');
}

class ClientPrint : public Print {
 public:
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* bytes, size_t size) override {
    if (!client || !client.connected()) return 0;
    const uint32_t started = millis();
    size_t sent = 0;
    while (sent < size && (uint32_t)(millis() - started) < 200) {
      int n = ::send(client.fd(), bytes + sent, size - sent, MSG_DONTWAIT);
      if (n > 0) sent += static_cast<size_t>(n);
      else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) yield();
      else break;
    }
    if (sent != size) client.stop();
    return sent;
  }
};
ClientPrint tcpPrint;

void nextGeneration() {
  // A callback snapshots this tag at entry; loop rejects earlier generations.
  generation = (generation + 1) & 0x00ffffffu;
  if (!generation) ++generation;
  callbackGeneration.store(generation);
  gotIpGeneration.store(0); disconnectEvent.store(0);
}

void onEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  const uint32_t tag = callbackGeneration.load();
  if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) gotIpGeneration.store(tag);
  if (event == ARDUINO_EVENT_WIFI_STA_STOP) stopSequence.fetch_add(1);
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED)
    disconnectEvent.store((tag << 8) | info.wifi_sta_disconnected.reason);
}

void stopSta() {
  if (WiFi.getMode() & WIFI_STA) {
    // Carry this barrier across superseding commands, timeouts and Forget.
    if (!stopPending) stopTarget = stopSequence.load() + 1;
    else ++stopTarget;
    stopPending = true;
    WiFi.disconnect(false, false);
    WiFi.enableSTA(false);
  }
}

void invalidateAttempt() {
  nextGeneration();
  stage = Stage::Idle; stationUp = false;
}

void launchAttempt() {
  // STA_STOP is the queue barrier: previous attempt events have drained before
  // a new STA session is started. AP stays up throughout a portal.
  nextGeneration(); stage = Stage::Connecting;
  WiFi.enableSTA(true); WiFi.setSleep(false);
  WiFi.setMinSecurity(pendingPass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN);
  WiFi.begin(pendingSsid, pendingPass);
}

const char* mapReason(int value) {
  if (value == WIFI_REASON_NO_AP_FOUND) return "no_ssid";
  if (value == WIFI_REASON_AUTH_EXPIRE || value == WIFI_REASON_AUTH_LEAVE ||
      value == WIFI_REASON_AUTH_FAIL || value == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
      value == WIFI_REASON_HANDSHAKE_TIMEOUT || value == WIFI_REASON_802_1X_AUTH_FAILED)
    return "auth";
  return "timeout";
}

void startConnect(const char* s, const char* p, uint32_t now, bool candidate) {
  strlcpy(pendingSsid, s, sizeof pendingSsid);
  strlcpy(pendingPass, p, sizeof pendingPass);
  attempting = true; saveOnSuccess = candidate; attemptAt = now;
  invalidateAttempt();
  stopSta();
  if (stopPending) stage = Stage::Stopping;
  else launchAttempt();
}

void failed(uint32_t now, const char* why) {
  const bool candidate = saveOnSuccess;
  attempting = false; saveOnSuccess = false;
  invalidateAttempt();
  memset(pendingPass, 0, sizeof pendingPass);
  stopSta();
  if (link.state() == wifictl::State::Portal) {
    portalAttempt.error(now);
    if (candidate) { reason = why; portalOutcome = PortalResult::Failed; }
    // Keep the result visible while restoring the last known working network.
    if (candidate && storedSsid[0]) {
      portalAttempt.begin(true, now);
      startConnect(storedSsid, storedPass, now, false);
    }
  } else {
    reason = why; link.error(now);
    if (!storedSsid[0]) WiFi.mode(WIFI_OFF);
  }
}

void startServer() {
  if (!serverStarted) { server.begin(); serverStarted = true; }
}
}  // namespace

void begin() {
  store.begin("cmwifi", false);
  store.getString("ssid", storedSsid, sizeof storedSsid);
  store.getString("pass", storedPass, sizeof storedPass);
  WiFi.onEvent(onEvent);
  WiFi.persistent(false); WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false); WiFi.setSleep(false);
  link.begin(storedSsid[0] != 0, millis());
  if (storedSsid[0]) startConnect(storedSsid, storedPass, millis(), false);
  else { stopSta(); WiFi.mode(WIFI_OFF); }
}

void tick(uint32_t now) {
  const uint32_t ipEvent = gotIpGeneration.exchange(0);
  const uint32_t loss = disconnectEvent.exchange(0);
  if (stopPending && static_cast<int32_t>(stopSequence.load() - stopTarget) >= 0) {
    stopPending = false;
    if (stage == Stage::Stopping && attempting) launchAttempt();
  }
  const bool lost = loss && (loss >> 8) == generation;
  const int lostReason = static_cast<int>(loss & 0xff);
  if (lost && (stage == Stage::Connecting || stage == Stage::Up)) {
    stationUp = false;
    stopServer(); MDNS.end();
    if (stage == Stage::Connecting) failed(now, mapReason(lostReason));
    else {
      if (link.state() == wifictl::State::Portal) portalAttempt.lost(now);
      else link.lost(now);
      if (storedSsid[0]) startConnect(storedSsid, storedPass, now, false);
    }
  } else if (ipEvent == generation && attempting && stage == Stage::Connecting) {
    stationUp = true; stage = Stage::Up;
    attempting = false;
    if (saveOnSuccess) {
      strlcpy(storedSsid, pendingSsid, sizeof storedSsid);
      strlcpy(storedPass, pendingPass, sizeof storedPass);
      store.putString("ssid", storedSsid); store.putString("pass", storedPass);
    }
    memset(pendingPass, 0, sizeof pendingPass);
    MDNS.end(); MDNS.begin("centermonitor");
    if (link.state() == wifictl::State::Portal) {
      portalAttempt.connected(now);
      if (saveOnSuccess) {
        portalOutcome = PortalResult::Connected;
        link.portalSucceeded(now);
      }
    } else { link.connected(now); startServer(); }
    saveOnSuccess = false;
  }
  if (link.state() == wifictl::State::Portal) {
    const wifictl::State previousAttempt = portalAttempt.state();
    portalAttempt.tick(now);
    if (attempting && portalAttempt.state() == wifictl::State::Failed) failed(now, "timeout");
    else if (!attempting && previousAttempt == wifictl::State::Failed &&
             portalAttempt.state() == wifictl::State::Connecting && storedSsid[0])
      startConnect(storedSsid, storedPass, now, false);
  } else if (attempting && (uint32_t)(now - attemptAt) > 20000) failed(now, "timeout");
  const wifictl::State before = link.state();
  link.tick(now);
  if (before == wifictl::State::Failed && link.state() == wifictl::State::Connecting) {
    if (storedSsid[0]) startConnect(storedSsid, storedPass, now, false);
  }
  if (before == wifictl::State::Portal && link.state() != wifictl::State::Portal) {
    if (link.state() == wifictl::State::Connected) {
      if (stationUp) startServer();
      else {
        link.lost(now);
        if (!attempting && storedSsid[0]) startConnect(storedSsid, storedPass, now, false);
      }
    }
    else {
      attempting = saveOnSuccess = false;
      invalidateAttempt(); stopSta();
      if (storedSsid[0]) startConnect(storedSsid, storedPass, now, false);
    }
  }
  wifictl::Result result = link.takeResult();
  if (result != wifictl::Result::None) {
    char reply[48];
    if (result == wifictl::Result::Connected) snprintf(reply, sizeof reply, "cm wifi connected %s", ip());
    else snprintf(reply, sizeof reply, "cm wifi failed %s", reason);
    Serial.println(reply); replyTcp(reply);
  }
  if (serverStarted && link.state() == wifictl::State::Connected && server.hasClient()) {
    WiFiClient next = server.accept();
    client.stop(); client = next; client.setNoDelay(true);
    const timeval timeout{0, 200000};
    if (setsockopt(client.fd(), SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout) != 0) {
      client.stop(); return;
    }
    tcpLines.push('\n');
    tcpPrint.println("hello sysmon-esp feed2"); tcpPrint.println("hello aimonitor-cyd 1");
  }
}

bool set(const char* s, const char* p, uint32_t now) {
  if (!link.set(now)) return false;
  reason = "timeout"; stopServer(); MDNS.end();
  startConnect(s, p, now, true);
  return true;
}
void enterPortal(uint32_t now) {
  stopServer(); MDNS.end(); attempting = saveOnSuccess = false;
  invalidateAttempt();
  memset(pendingPass, 0, sizeof pendingPass);
  link.enterPortal(now, storedSsid[0] != 0); portalOutcome = PortalResult::Ready;
  WiFi.mode(WIFI_AP_STA); WiFi.setSleep(false); WiFi.disconnect(false, false);
}
bool portalSet(const char* s, const char* p, uint32_t now) {
  if (link.state() != wifictl::State::Portal || portalOutcome == PortalResult::Connected) return false;
  portalAttempt.begin(false, now); portalAttempt.set(now);
  portalOutcome = PortalResult::Connecting; reason = "timeout";
  startConnect(s, p, now, true);
  return true;
}
void cancelPortal(uint32_t now) {
  if (link.state() != wifictl::State::Portal) return;
  link.cancelPortal(now); attempting = saveOnSuccess = false;
  invalidateAttempt();
  memset(pendingPass, 0, sizeof pendingPass); stopSta();
  if (storedSsid[0]) startConnect(storedSsid, storedPass, now, false);
}
void forget(uint32_t now) {
  link.forget(now); store.remove("ssid"); store.remove("pass");
  memset(storedSsid, 0, sizeof storedSsid); memset(storedPass, 0, sizeof storedPass);
  memset(pendingSsid, 0, sizeof pendingSsid); memset(pendingPass, 0, sizeof pendingPass);
  attempting = saveOnSuccess = false; invalidateAttempt();
  stopServer(); MDNS.end(); stopSta();
  WiFi.mode(WIFI_OFF);
}
wifictl::State state() { return link.state(); }
const char* ssid() { return attempting ? pendingSsid : storedSsid; }
const char* ip() {
  static char value[16];
  if (stationUp) WiFi.localIP().toString().toCharArray(value, sizeof value);
  else strlcpy(value, "-", sizeof value);
  return value;
}
int rssi() { return stationUp ? WiFi.RSSI() : 0; }
bool hasTcp() { return client && client.connected(); }
PortalResult portalResult() { return portalOutcome; }
const char* failureReason() { return reason; }
void pollTcp(void (*dispatch)(Print&, const char*, size_t)) {
  unsigned budget = 4096;
  while (budget-- && client && client.available()) {
    int c = client.read(); if (c < 0) break;
    if (tcpLines.push(static_cast<char>(c))) dispatch(tcpPrint, tcpLines.line(), tcpLines.length());
  }
  if (client && !client.connected()) client.stop();
}
void replyTcp(const char* line) { if (hasTcp()) { tcpPrint.print(line); tcpPrint.print('\n'); } }
}  // namespace wifiLink
