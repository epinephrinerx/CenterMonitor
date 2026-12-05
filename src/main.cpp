#include <Arduino.h>
#include <Preferences.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>

#include <cstring>

#include "ai/model.h"
#include "ai/ui.h"
#include "alert.h"
#include "center_view.h"
#include "controls.h"
#include "diag.h"
#include "feed.h"
#include "fmt.h"
#include "linebuf.h"
#include "menu_logic.h"
#include "menu_view.h"
#include "route.h"
#include "sys/pet_view.h"
#include "sys/ui.h"

enum class Screen : uint8_t { Menu, Center, System, Ai };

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
static Screen screen = Screen::Menu;
static bool redraw = true;
static uint32_t aiTurn = 0;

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

static void printProtocolLine(const char* line) {
  Serial.print(line);
  Serial.print('\n');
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

static bool diagCommand(const char* line, size_t len) {
  if (len && line[len - 1] == '\r') --len;
  auto eq = [&](const char* command) {
    return len == strlen(command) && !memcmp(line, command, len);
  };
  if (eq("{\"k\":\"diag\"}")) {
    feed::diagSetOverflows(diag, lines.overflows());
    feed::diagReport(diag, millis(), diagBuf, sizeof diagBuf);
    printProtocolLine(diagBuf);
    return true;
  }
  if (eq("{\"k\":\"diag_last\"}")) {
    printProtocolLine(diag.live_raw_last);
    return true;
  }
  if (eq("{\"k\":\"diag_minute\"}")) {
    printProtocolLine(rawMinute);
    return true;
  }
  if (eq("{\"k\":\"diag_minute_bad\"}")) {
    printProtocolLine(rawBadMinute);
    return true;
  }
  if (eq("{\"k\":\"diag_reset\"}")) {
    feed::diagReset(diag, millis(), lines.overflows());
    rawMinute[0] = rawBadMinute[0] = 0;
    printProtocolLine("{\"k\":\"diag_reset\",\"ok\":true}");
    return true;
  }
  return false;
}

static void handleAi(char* s, size_t len) {
  if (len >= AI_MAX) {
    Serial.println("err too_long");
    return;
  }
  while (*s == ' ' || *s == '\r') ++s;
  size_t n = strlen(s);
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\r')) s[--n] = 0;
  if (!n) return;

  static aiv::Snapshot incoming;
  String error;
  if (!aiv::parseFrame(s, incoming, error)) {
    Serial.printf("err %s\n", error.c_str());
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
  Serial.println("ok");
  if (changed) Serial.printf("style %u\n", aiv::uiStyle());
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
  uint32_t bad = diag.minute_shape_bad + diag.minute_shape_partial;
  feed::diagOnLine(diag, line, len, result, live, minuteData, millis());
  feed::diagSetOverflows(diag, lines.overflows());
  if (result.kind == feed::Kind::Live) onLive();
  if (result.kind == feed::Kind::Minute) {
    copyRawLine(rawMinute, sizeof rawMinute, line, len);
    if (!rawBadMinute[0] &&
        (diag.minute_shape_bad + diag.minute_shape_partial) > bad) {
      std::memcpy(rawBadMinute, rawMinute, sizeof rawBadMinute);
    }
  }
}

static void dispatchLine(const char* line, size_t len) {
  if (diagCommand(line, len)) return;
  switch (route::classify(line, len)) {
    case route::Kind::Empty:
      break;
    case route::Kind::Ping:
      printProtocolLine("pong aimonitor-cyd 1");
      break;
    case route::Kind::Ai: {
      if (len >= AI_MAX) {
        Serial.println("err too_long");
        break;
      }
      static char aiLine[4096];
      memcpy(aiLine, line, len);
      aiLine[len] = 0;
      handleAi(aiLine, len);
      break;
    }
    case route::Kind::Feed:
      handleFeed(line, len);
      break;
  }
}

static void pollSerial() {
  while (Serial.available()) {
    int c = Serial.read();
    if (c < 0) break;
    if (!lines.push((char)c)) continue;
    dispatchLine(lines.line(), lines.length());
  }
  feed::diagSetOverflows(diag, lines.overflows());
}

static void goTo(Screen s) {
  if (screen == s) return;
  if (screen == Screen::Ai) aiv::uiReleaseSprites();
  if (screen == Screen::Center) centerLeave();
  screen = s;
  redraw = true;
  if (s == Screen::Center) centerEnter();
  if (s == Screen::System) {
    sysv::uiRotationChanged();
  }
  if (s == Screen::Ai) {
    aiv::uiOrientationChanged();
    aiTurn = millis();
  }
  printHeap();
}

static void renderMenuOrCenter(uint32_t now) {
  char clock[8] = "--:--";
  if (haveClock) {
    char sec[4];
    feed::fmtClock(feed::clockNow(anchorEpoch, anchorMs, now), clock,
                   sizeof clock, sec, sizeof sec);
  } else if (hasSnap && snap.now) {
    uint32_t epoch = snap.now + (now - frameMs) / 1000 + snap.tzMin * 60;
    snprintf(clock, sizeof clock, "%02lu:%02lu",
             (unsigned long)((epoch / 3600) % 24),
             (unsigned long)((epoch / 60) % 60));
  }
  static Src drawnSys = Src::Lost, drawnAi = Src::Lost;
  static char drawnClock[8] = "";
  Src ss = sysState(everLive, lastLive, now);
  Src as = aiState(hasSnap, (now - frameMs) / 1000);
  if (screen == Screen::Center) {
    CenterIn in{everLive ? &live : nullptr, ss, hasSnap ? &snap : nullptr, as,
                now, alerts, alertCount, alertLed};
    centerDraw(in, clock, redraw);
    redraw = false;
    return;
  }
  bool changed = redraw || strcmp(clock, drawnClock) != 0;
  if (screen == Screen::Menu) changed = changed || ss != drawnSys || as != drawnAi;
  if (changed) {
    menuDraw(ss, as, clock);
    drawnSys = ss;
    drawnAi = as;
    strlcpy(drawnClock, clock, sizeof drawnClock);
    redraw = false;
  }
}

static void renderAi(uint32_t now) {
  static uint32_t renderAt = 0;
  if (redraw || aiDirty || now - renderAt >= 1000) {
    uint32_t since = hasSnap ? (now - frameMs) / 1000 : 0;
    aiv::UiState st{hasSnap ? &snap : nullptr,
                    hasSnap ? snap.now + since : 0, since,
                    hasSnap && since >= 180};
    aiv::uiRender(st);
    renderAt = now;
    aiDirty = false;
    redraw = false;
  }
}

static void render(uint32_t now) {
  if (screen == Screen::Menu || screen == Screen::Center) renderMenuOrCenter(now);
  if (screen == Screen::System) sysv::uiTick(now);
  if (screen == Screen::Ai) renderAi(now);
}

static void tapMenu(int x, int y) {
  switch (menuHit(x, y, tft.width())) {
    case MenuHit::Rotate:
      rotate();
      break;
    case MenuHit::Center:
      goTo(Screen::Center);
      break;
    case MenuHit::System:
      goTo(Screen::System);
      break;
    case MenuHit::Ai:
      goTo(Screen::Ai);
      break;
    default:
      break;
  }
}

static void tapSystem(int x, int y) {
  if (sysv::uiHitRotateButton(x, y)) rotate();
  else if (sysv::uiHitFooter(x, y)) sysv::uiToggleDiag();
  else if (sysv::uiIsDiag()) {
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
  switch (aiv::uiHeaderHit(x, y)) {
    case HIT_ROTATE:
      rotate();
      break;
    case HIT_THEME:
      aiv::uiSetLightTheme(!aiv::uiLightTheme());
      aiPrefs.putBool("light", aiv::uiLightTheme());
      break;
    case HIT_PAUSE:
      toggleAiPause();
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

static void shortTap(int x, int y) {
  if (screen == Screen::Menu) tapMenu(x, y);
  else if (screen == Screen::System) {
    if (homeHit(x, y) && y <= 24) goTo(Screen::Menu);
    else tapSystem(x, y);
  } else if (homeHit(x, y)) goTo(Screen::Menu);
  else if (screen == Screen::Ai) tapAi(x, y);
  else if (headerHit(x, y, tft.width()) == HIT_ROTATE) rotate();
  else if (centerHitPet(x, y)) sysv::petViewTap();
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
  restoreRotation();
  restoreViews();
  sysv::uiBegin();
  aiv::uiBegin();
  feed::diagReset(diag, millis(), lines.overflows());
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
