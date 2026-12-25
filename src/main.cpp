#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>

#include <cstring>

#include "ai/model.h"
#include "ai/ui.h"
#include "alert.h"
#include "center_logic.h"
#include "center_view.h"
#include "controls.h"
#include "diag.h"
#include "feed.h"
#include "fmt.h"
#include "linebuf.h"
#include "menu_logic.h"
#include "route.h"
#include "sys/pet_view.h"
#include "sys/ui.h"
#include "ui_text.h"
#include "wifi_link.h"
#include "wifi_portal.h"
#include "wifi_view.h"
#include "wifictl.h"

enum class Screen : uint8_t { Center, System, Ai, Wifi, Setup };

constexpr int TOUCH_PIN_CLK = 25, TOUCH_PIN_MISO = 39, TOUCH_PIN_MOSI = 32;
constexpr int TOUCH_PIN_CS = 33, TOUCH_PIN_IRQ = 36;
constexpr int LED_R = 4, LED_G = 16, LED_B = 17;
constexpr int RAW_MIN = 200, RAW_MAX = 3800;
constexpr uint32_t LONG_PRESS_MS = 2000, DROPOUT_MS = 80, AI_MAX = 4096;

TFT_eSPI tft;
SPIClass touchSpi(VSPI);
XPT2046_Touchscreen ts(TOUCH_PIN_CS, TOUCH_PIN_IRQ);
Preferences prefs;
static Preferences sysPrefs, aiPrefs;
static uint8_t rotation = 3;
static Screen screen = Screen::Center;
static bool redraw = true;
static Nav nav;
static uint8_t centerTheme = 0;
static uint32_t aiTurn = 0;
static uint32_t forgetAt = 0, usbDataAt = 0, tcpDataAt = 0;
static bool forgetPending = false, haveUsbData = false, haveTcpData = false;

static feed::LineBuffer lines;
static feed::Live live{};
static feed::Minute minuteData{};
static feed::Diag diag{};
static bool everLive = false, haveClock = false;
static uint32_t lastLive = 0;
static int64_t anchorEpoch = 0;
static uint32_t anchorMs = 0;

static aiv::Snapshot snap{};
static bool hasSnap = false, aiDirty = false;
static uint32_t frameMs = 0;
static char rawMinute[8192]{}, rawBadMinute[8192]{}, diagBuf[2048]{};

static void printHeap() {
  Serial.printf("# heap free=%u max=%u\n", static_cast<unsigned>(ESP.getFreeHeap()),
                static_cast<unsigned>(ESP.getMaxAllocHeap()));
}

static void printProtocolLine(Print& out, const char* line) {
  out.print(line);
  out.print('\n');
}

static void copyRawLine(char* dst, size_t cap, const char* line, size_t len) {
  if (cap == 0) return;
  size_t n = len;
  if (n > 0 && line[n - 1] == '\r') n--;
  if (n >= cap) n = cap - 1;
  if (n > 0) std::memcpy(dst, line, n);
  dst[n] = '\0';
}

static void ledOff() {
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  digitalWrite(LED_R, HIGH);
  digitalWrite(LED_G, HIGH);
  digitalWrite(LED_B, HIGH);
}

static void setLed(bool r, bool g, bool b) {
  digitalWrite(LED_R, r ? LOW : HIGH);
  digitalWrite(LED_G, g ? LOW : HIGH);
  digitalWrite(LED_B, b ? LOW : HIGH);
}

static alert::Item alerts[16];
static uint8_t alertCount = 0;
static alert::Led alertLed = alert::Led::Off;

static void worseWindow(const aiv::Provider& p, alert::QuotaIn& q) {
  q.sev = 0;
  q.hasPct = false;
  q.pct = 0.0f;
  const uint8_t n = p.count > aiv::MAX_WINDOWS ? aiv::MAX_WINDOWS : p.count;
  for (uint8_t i = 0; i < n; i++) {
    const aiv::QuotaWindow& w = p.w[i];
    const uint8_t sev = aiv::effectiveSeverity(w);
    const bool hasPct = w.hasPct && !isnan(w.pct);
    const bool better = i == 0 || sev > q.sev ||
                        (sev == q.sev && hasPct && (!q.hasPct || w.pct > q.pct));
    if (!better) continue;
    q.sev = sev;
    q.hasPct = hasPct;
    q.pct = hasPct ? w.pct : 0.0f;
  }
}

static void updateAlerts(uint32_t now) {
  alert::SysIn s{everLive, sysState(everLive, lastLive, now) == Src::Lost,
                 live.cpu, live.gpu, live.cpu_temp, live.gpu_temp};
  alert::AiIn a{};
  a.live = hasSnap;
  a.lost = aiState(hasSnap, (now - frameMs) / 1000) == Src::Lost;
  a.count = hasSnap ? min<uint8_t>(snap.count, 6) : 0;
  for (uint8_t i = 0; i < a.count; i++) {
    a.q[i].name = snap.p[i].name;
    a.q[i].stale = snap.p[i].stale;
    worseWindow(snap.p[i], a.q[i]);
  }
  alertCount = alert::collect(s, a, alerts, 16);
  alertLed = alert::ledFor(alerts, alertCount);
  if (alertLed == alert::Led::Red) setLed(1, 0, 0);
  else if (alertLed == alert::Led::Yellow) setLed(1, 1, 0);
  else setLed(0, 0, 0);
}

static void applyRotation(uint8_t r) {
  rotation = r;
  tft.setRotation(r);
  ts.setRotation(r);
  sysv::uiRotationChanged();
  aiv::uiOrientationChanged();
  redraw = true;
}

static void rotate() {
  applyRotation(rotation == 3 ? 1 : 3);
  prefs.putUChar("rot", rotation);
  Serial.printf("rotation %u\n", rotation);
}

static void touchPoint(int& x, int& y) {
  TS_Point p = ts.getPoint();
  x = constrain(map(p.x, RAW_MIN, RAW_MAX, 0, tft.width() - 1),
                0, tft.width() - 1);
  y = constrain(map(p.y, RAW_MIN, RAW_MAX, 0, tft.height() - 1),
                0, tft.height() - 1);
}

static bool diagCommand(Print& out, const char* line, size_t len) {
  if (len && line[len - 1] == '\r') --len;
  auto eq = [&](const char* command) {
    return len == strlen(command) && !memcmp(line, command, len);
  };
  if (eq("{\"k\":\"diag\"}")) {
    feed::diagSetOverflows(diag, lines.overflows());
    feed::diagReport(diag, millis(), diagBuf, sizeof diagBuf);
    printProtocolLine(out, diagBuf);
    return true;
  }
  if (eq("{\"k\":\"diag_last\"}")) {
    printProtocolLine(out, diag.live_raw_last);
    return true;
  }
  if (eq("{\"k\":\"diag_minute\"}")) {
    printProtocolLine(out, rawMinute);
    return true;
  }
  if (eq("{\"k\":\"diag_minute_bad\"}")) {
    printProtocolLine(out, rawBadMinute);
    return true;
  }
  if (eq("{\"k\":\"diag_reset\"}")) {
    feed::diagReset(diag, millis(), lines.overflows());
    rawMinute[0] = rawBadMinute[0] = 0;
    printProtocolLine(out, "{\"k\":\"diag_reset\",\"ok\":true}");
    return true;
  }
  return false;
}

static void handleAi(Print& out, char* s, size_t len) {
  if (len >= AI_MAX) {
    out.println("err too_long");
    return;
  }
  while (*s == ' ' || *s == '\r') ++s;
  size_t n = strlen(s);
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\r')) s[--n] = 0;
  if (!n) return;

  static aiv::Snapshot incoming;
  String error;
  if (!aiv::parseFrame(s, incoming, error)) {
    out.printf("err %s\n", error.c_str());
    return;
  }
  bool changed = incoming.style != STYLE_KEEP &&
                 incoming.style != aiv::uiStyle();
  if (changed) {
    aiv::uiSetStyle(incoming.style);
    aiPrefs.putUChar("style", incoming.style);
  }
  snap = incoming;
  hasSnap = true;
  frameMs = millis();
  aiDirty = true;
  out.println("ok");
  if (changed) out.printf("style %u\n", aiv::uiStyle());
}

static void onLive() {
  lastLive = millis();
  everLive = true;
  int64_t t;
  if (feed::parseTime(live.t, t)) {
    anchorEpoch = t;
    anchorMs = lastLive;
    haveClock = true;
  }
  int64_t epoch = haveClock ? feed::clockNow(anchorEpoch, anchorMs, lastLive) : 0;
  sysv::uiSetClock(epoch, haveClock);
  sysv::uiOnLive(live);
  sysv::petViewTick(&live, feed::linkStatus(everLive, lastLive, lastLive), lastLive);
}

static void handleFeed(const char* line, size_t len) {
  auto result = feed::parseLine(line, len, live, minuteData);
  bool privateCommand = false;
  if (result.kind == feed::Kind::Live || result.kind == feed::Kind::Minute) {
    JsonDocument filtered, filter;
    filter["cm"] = true;
    if (!deserializeJson(filtered, line, len, DeserializationOption::Filter(filter))) {
      JsonVariantConst command = filtered["cm"];
      privateCommand = !command.isUnbound();
    }
  }
  uint32_t bad = diag.minute_shape_bad + diag.minute_shape_partial;
  feed::diagOnLine(diag, line, len, result, live, minuteData, millis());
  if (privateCommand && result.kind == feed::Kind::Live)
    strlcpy(diag.live_raw_last, "{\"cm\":\"redacted\"}", sizeof diag.live_raw_last);
  feed::diagSetOverflows(diag, lines.overflows());
  if (result.kind == feed::Kind::Live) onLive();
  if (result.kind == feed::Kind::Minute) {
    if (privateCommand) strlcpy(rawMinute, "{\"cm\":\"redacted\"}", sizeof rawMinute);
    else copyRawLine(rawMinute, sizeof rawMinute, line, len);
    if (!rawBadMinute[0] &&
        (diag.minute_shape_bad + diag.minute_shape_partial) > bad) {
      std::memcpy(rawBadMinute, rawMinute, sizeof rawBadMinute);
    }
  }
}

static void dispatchLine(Print& out, const char* line, size_t len, bool tcp = false) {
  size_t first = 0;
  while (first < len && (line[first] == ' ' || line[first] == '\r')) ++first;
  if (len >= first && len - first >= 4 && !memcmp(line + first, "{\"cm", 4) && len >= 4096) {
    out.println("cm err too_long"); return;
  }
  if (diagCommand(out, line, len)) return;
  const route::Kind kind = route::classify(line, len);
  if (kind == route::Kind::Feed || kind == route::Kind::Ai) {
    if (tcp) { haveTcpData = true; tcpDataAt = millis(); }
    else { haveUsbData = true; usbDataAt = millis(); }
  }
  switch (kind) {
    case route::Kind::Empty:
      break;
    case route::Kind::Ping:
      printProtocolLine(out, "pong aimonitor-cyd 1");
      break;
    case route::Kind::Ai: {
      if (len >= AI_MAX) {
        out.println("err too_long");
        break;
      }
      static char aiLine[4096];
      memcpy(aiLine, line, len);
      aiLine[len] = 0;
      handleAi(out, aiLine, len);
      break;
    }
    case route::Kind::Feed:
      handleFeed(line, len);
      break;
    case route::Kind::Cmd: {
      if (tcp) { out.println("cm err usb_only"); break; }
      char cmdSsid[33]{}, cmdPass[64]{};
      wifictl::Cmd cmd = wifictl::parseCmd(line, len, cmdSsid, sizeof cmdSsid,
                                           cmdPass, sizeof cmdPass);
      if (cmd.kind == wifictl::Kind::Set) {
        if (wifiLink::set(cmdSsid, cmdPass, millis())) out.println("cm wifi_set ok");
        else out.println("cm wifi_set err busy");
      } else if (cmd.kind == wifictl::Kind::Status) {
        const char* status = "unset";
        switch (wifiLink::state()) {
          case wifictl::State::Connecting: status = "connecting"; break;
          case wifictl::State::Connected: status = "connected"; break;
          case wifictl::State::Failed: status = "failed"; break;
          case wifictl::State::Portal: status = "portal"; break;
          default: break;
        }
        char safeSsid[33]{}; strlcpy(safeSsid, wifiLink::ssid(), sizeof safeSsid);
        for (char* p = safeSsid; *p; ++p) if (*p == ' ') *p = '_';
        if (!safeSsid[0]) strlcpy(safeSsid, "-", sizeof safeSsid);
        if (wifiLink::state() == wifictl::State::Connected)
          out.printf("cm wifi %s ssid=%s ip=%s rssi=%d\n", status, safeSsid,
                     wifiLink::ip(), wifiLink::rssi());
        else out.printf("cm wifi %s ssid=%s ip=- rssi=-\n", status, safeSsid);
      } else if (cmd.kind == wifictl::Kind::Forget) {
        wifiLink::forget(millis()); out.println("cm wifi_forget ok");
      } else if (cmd.kind == wifictl::Kind::BadArgs) out.println("cm wifi_set err bad_args");
      else out.println("cm err unknown");
      memset(cmdPass, 0, sizeof cmdPass);
      break;
    }
  }
}

static void pollSerial() {
  while (Serial.available()) {
    int c = Serial.read();
    if (c < 0) break;
    if (!lines.push((char)c)) continue;
    dispatchLine(Serial, lines.line(), lines.length());
  }
  feed::diagSetOverflows(diag, lines.overflows());
}

// Screen กับ Page เรียงเหมือนกัน; Setup ไม่อยู่ใน Page และไม่แตะ Nav
static_assert(static_cast<int>(Screen::Center) == static_cast<int>(Page::Center) &&
                  static_cast<int>(Screen::System) == static_cast<int>(Page::System) &&
                  static_cast<int>(Screen::Ai) == static_cast<int>(Page::Ai) &&
                  static_cast<int>(Screen::Wifi) == static_cast<int>(Page::Wifi),
              "Screen/Page order");

static void goTo(Screen s) {
  if (screen == s) return;
  if (screen != Screen::Setup && s != Screen::Setup)
    navEnter(nav, static_cast<Page>(screen), static_cast<Page>(s));
  if (screen == Screen::Ai) aiv::uiReleaseSprites();
  if (screen == Screen::Center) { centerLeave(); sysv::uiLeave(); }
  if (screen == Screen::System) sysv::uiLeave();
  uiRelease(tft);
  uiResetFallbackLog();
  screen = s;
  forgetPending = false;
  redraw = true;
  if (s == Screen::Center) { centerEnter(); sysv::uiEnterPet(); }
  if (s == Screen::System) sysv::uiEnter();
  if (s == Screen::Ai) {
    aiv::uiOrientationChanged();
    aiTurn = millis();
  }
  printHeap();
}

static void goHome() {
  if (screen == Screen::Setup) return;
  goTo(static_cast<Screen>(navHome(nav, static_cast<Page>(screen))));
}

static void clockText(uint32_t now, char* clock, size_t cap) {
  strlcpy(clock, "--:--", cap);
  if (haveClock) {
    char sec[4];
    feed::fmtClock(feed::clockNow(anchorEpoch, anchorMs, now), clock,
                   cap, sec, sizeof sec);
  } else if (hasSnap && snap.now) {
    uint32_t epoch = snap.now + (now - frameMs) / 1000 + snap.tzMin * 60;
    snprintf(clock, cap, "%02lu:%02lu",
             (unsigned long)((epoch / 3600) % 24),
             (unsigned long)((epoch / 60) % 60));
  }
}

// แหล่งเวลาเดียวกับ clockText
static void dateText(uint32_t now, char* out, size_t cap) {
  int64_t epoch;
  if (haveClock) {
    epoch = feed::clockNow(anchorEpoch, anchorMs, now);
  } else if (hasSnap && snap.now) {
    epoch = static_cast<int64_t>(snap.now) + static_cast<int64_t>((now - frameMs) / 1000) +
            static_cast<int64_t>(snap.tzMin) * 60;
  } else {
    strlcpy(out, "--- -- --- ----", cap);
    return;
  }
  feed::fmtDate(epoch, out, cap);
}

static void renderCenter(uint32_t now, const char* date) {
  char clock[8]; clockText(now, clock, sizeof clock);
  CenterIn in{everLive ? &live : nullptr, sysState(everLive, lastLive, now),
              hasSnap ? &snap : nullptr, aiState(hasSnap, (now - frameMs) / 1000),
              now, alerts, alertCount, alertLed, centerTheme, date};
  centerDraw(in, clock, redraw);
  redraw = false;
}

static void renderAi(uint32_t now, const char* date) {
  static uint32_t renderAt = 0;
  if (redraw || aiDirty || now - renderAt >= 1000) {
    uint32_t since = hasSnap ? (now - frameMs) / 1000 : 0;
    aiv::UiState st{hasSnap ? &snap : nullptr,
                    hasSnap ? snap.now + since : 0, since,
                    hasSnap && since >= 180, date};
    aiv::uiRender(st);
    renderAt = now;
    aiDirty = false;
    redraw = false;
  }
}

static void render(uint32_t now) {
  char date[24]; dateText(now, date, sizeof date);
  sysv::uiSetDate(date);
  if (screen == Screen::Center) renderCenter(now, date);
  if (screen == Screen::System) sysv::uiTick(now);
  if (screen == Screen::Ai) renderAi(now, date);
  if (screen == Screen::Wifi) {
    char clock[8]; clockText(now, clock, sizeof clock);
    const bool usb = haveUsbData && (uint32_t)(now - usbDataAt) <= 10000;
    const bool tcp = haveTcpData && (uint32_t)(now - tcpDataAt) <= 10000;
    if (forgetPending && (uint32_t)(now - forgetAt) >= 5000) forgetPending = false;
    wifiDraw(wifiLink::state(), wifiLink::ssid(), wifiLink::ip(), wifiLink::rssi(),
             usb ? (tcp ? "USB+WiFi" : "USB") : (tcp ? "WiFi" : "none"),
             clock, forgetPending, redraw, date);
    redraw = false;
  }
  if (screen == Screen::Setup) {
    wifiSetupDraw(wifiPortal::apPassword(), wifiPortal::resultText(),
                  wifiPortal::remainingSeconds(now), redraw, date);
    redraw = false;
  }
}

static void tapSystem(int x, int y) {
  const bool diag = sysv::uiIsDiag();
  if (y <= HEADER_H + BTN_HIT_BELOW) {  // ส่วนหัว: ไม่โดนปุ่มก็ไม่ส่งต่อให้ pet
    switch (hdrHit(x, y, tft.width(), diag ? HDR_DIAG : HDR_SYS, diag ? HDR_DIAG_N : HDR_SYS_N)) {
      case HdrBtn::Home:
        goHome();
        break;
      case HdrBtn::Wifi:
        goTo(Screen::Wifi);
        break;
      case HdrBtn::Theme: {
        const bool light = !sysv::uiLightTheme();
        sysv::uiSetLightTheme(light);
        sysPrefs.putBool("light", light);
        break;
      }
      case HdrBtn::Rotate:
        rotate();
        break;
      default:
        break;
    }
  } else if (sysv::uiHitFooter(x, y)) sysv::uiToggleDiag();
  else if (diag) {
    if (sysv::uiHitDiagPage(x, y)) sysv::uiDiagNextSubPage();
  } else sysv::petViewTap();
}

static void toggleAiPause() {
  bool paused = !aiv::uiPaused();
  aiv::uiSetPaused(paused);
  aiPrefs.putBool("pause", paused);
  if (paused) {
    if (aiv::uiShowingData()) aiv::uiSelectCategory(aiv::uiShownCategory());
    aiPrefs.putUChar("pcat", aiv::uiSelectedCategory());
  } else aiTurn = millis();
}

static void tapAi(int x, int y) {
  switch (hdrHit(x, y, tft.width(), HDR_AI, HDR_AI_N)) {
    case HdrBtn::Home:
      goHome();
      break;
    case HdrBtn::Rotate:
      rotate();
      break;
    case HdrBtn::Theme:
      aiv::uiSetLightTheme(!aiv::uiLightTheme());
      aiPrefs.putBool("light", aiv::uiLightTheme());
      break;
    case HdrBtn::Pause:
      toggleAiPause();
      break;
    case HdrBtn::Wifi:
      goTo(Screen::Wifi);
      break;
    default: {
      uint8_t before = aiv::uiShownCategory();
      aiv::uiNextPage();
      aiTurn = millis();
      if (aiv::uiPaused() && aiv::uiShownCategory() != before) {
        aiPrefs.putUChar("pcat", aiv::uiShownCategory());
      }
      break;
    }
  }
  redraw = true;
}

static void tapCenter(int x, int y) {
  switch (centerHit(x, y, tft.width())) {
    case CenterHit::Rotate:
      rotate();
      break;
    case CenterHit::Theme:
      centerTheme = centerThemeNext(centerTheme);
      prefs.putUChar("ctheme", centerTheme);
      redraw = true;
      break;
    case CenterHit::Wifi:
      goTo(Screen::Wifi);
      break;
    case CenterHit::Pet:
      sysv::petViewTap();
      break;
    case CenterHit::System:
      goTo(Screen::System);
      break;
    case CenterHit::Ai:
      goTo(Screen::Ai);
      break;
    default:
      break;
  }
}

static void shortTap(int x, int y) {
  if (screen == Screen::Setup) {
    if (wifictl::setupHit(x, y) == wifictl::SetupHit::Cancel) {
      wifiPortal::cancel(millis()); goTo(Screen::Wifi);
    }
  } else if (screen == Screen::System) tapSystem(x, y);
  else if (screen == Screen::Center) tapCenter(x, y);
  else if (screen == Screen::Wifi) {
    const uint32_t now = millis();
    const HdrBtn btn = hdrHit(x, y, tft.width(), HDR_WIFI, HDR_WIFI_N);
    if (btn == HdrBtn::Home) goHome();
    else if (btn == HdrBtn::Rotate) rotate();
    else if (wifictl::pageHit(x, y) == wifictl::PageHit::Setup) {
      forgetPending = false;
      if (wifiPortal::begin(now)) goTo(Screen::Setup);
    } else if (wifictl::pageHit(x, y) == wifictl::PageHit::Forget &&
               wifiLink::state() != wifictl::State::Unset) {
      if (forgetPending && (uint32_t)(now - forgetAt) < 5000) {
        wifiLink::forget(now); forgetPending = false;
      } else { forgetPending = true; forgetAt = now; }
    }
  } else if (screen == Screen::Ai) tapAi(x, y);
}

static void handleTouch(uint32_t now) {
  static uint32_t contact = 0, start = 0;
  static bool was = false, longDone = false;
  static int pressX = 0, pressY = 0;

  if (ts.tirqTouched() && ts.touched()) contact = now;
  bool down = contact && (uint32_t)(now - contact) < DROPOUT_MS;
  if (!down) contact = 0;
  if (down && !was) {
    start = now;
    longDone = false;
    touchPoint(pressX, pressY);  // Decide the short tap at release.
  } else if (down && !longDone && now - start >= LONG_PRESS_MS) {
    longDone = true;
    rotate();
  } else if (!down && was && !longDone) {
    shortTap(pressX, pressY);
  }
  was = down;
}

static void restoreRotation() {
  bool hasSharedRot = prefs.isKey("rot");
  uint8_t r = prefs.getUChar("rot", 0);
  if (!hasSharedRot) {
    uint8_t ar = aiPrefs.getUChar("rot", 255);
    uint8_t sr = sysPrefs.getUChar("rot", 255);
    r = (ar == 1 || ar == 3) ? ar : (sr == 1 || sr == 3) ? sr : 3;
    prefs.putUChar("rot", r);
  } else if (r != 1 && r != 3) r = 3;
  applyRotation(r);
}

static void restoreViews() {
  sysv::petViewBegin();
  sysv::uiSetDiagSource(&diag);
  aiv::uiSetLightTheme(aiPrefs.getBool("light", false));
  sysv::uiSetLightTheme(sysPrefs.getBool("light", false));
  aiv::uiSetPaused(aiPrefs.getBool("pause", false));
  if (aiv::uiPaused()) aiv::uiSelectCategory(aiPrefs.getUChar("pcat", 0));
  aiv::uiSetStyle(aiPrefs.getUChar("style", STYLE_GAUGE));
}

void setup() {
  Serial.setRxBufferSize(8192);
  Serial.begin(115200);
  Serial.println("hello sysmon-esp feed2");
  Serial.println("hello aimonitor-cyd 1");
  ledOff();
  tft.init();
  touchSpi.begin(TOUCH_PIN_CLK, TOUCH_PIN_MISO, TOUCH_PIN_MOSI, TOUCH_PIN_CS);
  ts.begin(touchSpi);

  prefs.begin("centermon", false);
  sysPrefs.begin("sysmonesp", false);
  aiPrefs.begin("aimonitor", false);
  wifiLink::begin();
  restoreRotation();
  restoreViews();
  centerTheme = centerThemeSanitize(prefs.getUChar("ctheme", 0));
  sysv::uiBegin();
  aiv::uiBegin();
  feed::diagReset(diag, millis(), lines.overflows());
  // บูตเข้าหน้า Center ตรง ๆ (goTo คืนทันทีเมื่อ screen ตรงอยู่แล้ว)
  centerEnter();
  sysv::uiEnterPet();
  redraw = true;
  printHeap();
}

static void tickSecond(uint32_t now) {
  auto link = feed::linkStatus(everLive, lastLive, now);
  sysv::petViewTick(everLive ? &live : nullptr, link, now);
  sysv::uiOnLink(link);
  if (haveClock) {
    sysv::uiSetClock(feed::clockNow(anchorEpoch, anchorMs, now), true);
  }
  updateAlerts(now);
}

void loop() {
  pollSerial();
  uint32_t now = millis();
  wifiLink::tick(now);
  wifiPortal::tick(now);
  if (screen == Screen::Setup && !wifiPortal::active()) goTo(Screen::Wifi);
  wifiLink::pollTcp([](Print& out, const char* line, size_t len) {
    dispatchLine(out, line, len, true);
  });
  static uint32_t second = 0;
  if (now - second >= 1000) {
    second = now;
    tickSecond(now);
  }
  handleTouch(now);
  now = millis();  // Touch handlers may reset aiTurn after the earlier sample.
  if (screen == Screen::Ai &&
      shouldAutoTurn(aiv::uiPaused(), aiv::uiPageCount(), now - aiTurn)) {
    aiv::uiNextPage();
    aiTurn = now;
    redraw = true;
  }
  render(now);
}
