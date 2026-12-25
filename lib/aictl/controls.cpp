#include "controls.h"
#include <stdio.h>
#include <string.h>

// ---------- §1.1 ทิศจอ (R-001) ----------
uint8_t landscapeRotation(uint8_t saved) {
  // แนวนอนมีทิศเดียวที่ใช้: 1 กับ 3 คงค่าเดิม ที่เหลือ (0, 2 และค่าอื่นถึง 255)
  // รวมถึง NVS เดิมที่เคยบันทึกแนวตั้ง → กลับทิศตั้งต้น
  return (saved == 1 || saved == 3) ? saved : ROTATION_LANDSCAPE_DEFAULT;
}

uint8_t flipRotation(uint8_t current) {
  if (current == 1) return 3;
  if (current == 3) return 1;
  // ค่าอื่นทุกค่า = flipRotation(landscapeRotation(current)) ซึ่งเป็น 1 เสมอ
  return 1;
}

// ---------- §1.2 ปุ่มในแถบบน ----------
int rotateBtnX(int screenW) { return screenW - 6 - CLOCK_W - 6 - BTN_W; }

// ---------- ปุ่มส่วนหัว (spec เฟส 12 §2) ----------
int hdrBtnX(int screenW, int n, int i) { return rotateBtnX(screenW) - (n - 1 - i) * BTN_STEP; }

bool hdrOrderValid(const HdrBtn* btns, int n) {
  if (btns == nullptr || n <= 0) return false;
  for (int i = 0; i < n; i++) {
    if (btns[i] < HdrBtn::Home || btns[i] > HdrBtn::Rotate) return false;
    if (i > 0 && btns[i] <= btns[i - 1]) return false;
  }
  return true;
}

HdrBtn hdrHit(int x, int y, int screenW, const HdrBtn* btns, int n) {
  // นอกแถวปุ่ม (รวมกดเลยขอบล่างแถบบนเกิน 1 px) ไม่โดนปุ่มใด
  if (x < 0 || x >= screenW || y < 0 || y > HEADER_H + BTN_HIT_BELOW) return HdrBtn::None;
  if (!hdrOrderValid(btns, n)) return HdrBtn::None;
  const int g = BTN_GAP / 2;    // แบ่งกึ่งกลางช่องว่างระหว่างปุ่ม
  const int s = BTN_HIT_SLACK;  // ขยายปุ่มปลายแถวเผื่อ touch คลาดเล็กน้อย
  for (int i = 0; i < n; i++) {
    const int bx = hdrBtnX(screenW, n, i);
    const int left = i == 0 ? bx - s : bx - g;
    const int right = i == n - 1 ? bx + BTN_W + s : hdrBtnX(screenW, n, i + 1) - g - 1;
    if (x >= left && x <= right) return btns[i];
  }
  return HdrBtn::None;
}

int footY(int screenH) { return screenH - FOOT_H; }

// ---------- §1.3 การเปลี่ยนหน้า (R-002) ----------
bool shouldAutoTurn(bool paused, int pageCount, uint32_t msSinceLastTurn) {
  return !paused && pageCount > 1 && msSinceLastTurn >= PAGE_ROTATE_MS;
}

int pageIndexFor(const uint8_t* pageCats, int pageCount, uint8_t cat) {
  if (pageCats != nullptr && pageCount > 0)
    for (int i = 0; i < pageCount; i++)
      if (pageCats[i] == cat) return i;
  return 0;
}

// ---------- เฟส 12 §12 หน้า gauge ไม่เกิน 3 ต่อหน้า (R-CM-022) ----------
int gaugePageCount(int n) { return n > 0 ? 1 + (n - 1) / GAUGES_PER_PAGE : 1; }

void gaugePageSlice(int n, int part, int& start, int& len) {
  start = len = 0;
  const int parts = gaugePageCount(n);
  if (n <= 0 || part < 0 || part >= parts) return;
  const int base = n / parts, extra = n % parts;
  len = base + (part < extra ? 1 : 0);
  start = part * base + (part < extra ? part : extra);
}

int pageKeep(const uint8_t* cats, const uint8_t* parts, int count, uint8_t prevCat, uint8_t prevPart, uint8_t selCat) {
  if (prevCat == selCat && cats != nullptr && parts != nullptr)
    for (int i = 0; i < count; i++)
      if (cats[i] == prevCat && parts[i] == prevPart) return i;
  return pageIndexFor(cats, count, selCat);
}

// ---------- เฟส 2 §1.1 รูปแบบการแสดงผล (R-003) ----------
uint8_t styleFromField(bool present, const char* value) {
  if (!present) return STYLE_KEEP;
  if (value != nullptr && strcmp(value, "bar") == 0) return STYLE_BAR;
  return STYLE_GAUGE;
}

uint8_t sanitizeStyle(uint8_t stored) {
  return stored == STYLE_BAR ? STYLE_BAR : STYLE_GAUGE;
}

// ---------- เฟส 2 §1.2 เลย์เอาต์แถวของแบบแถบ ----------
BarRows barRows(int n, int bodyH) {
  if (n <= 0 || bodyH <= 0) return {0, 0, false, false, false};
  int rows = n > BAR_ROWS_MAX ? BAR_ROWS_MAX : n;
  int rowH = bodyH / rows;
  if (rowH > 80) rowH = 80;
  return {rows, rowH, rowH >= 65, rowH >= 70, rowH < 48};
}

int barFillWidth(int trackW, bool hasPct, float pct, int minW) {
  if (!hasPct || trackW <= 0) return 0;
  float p = (pct > 0.0f) ? (pct > 100.0f ? 100.0f : pct) : 0.0f;
  int w = (int)(trackW * p / 100.0f + 0.5f);
  if (p > 0.0f && w < minW) w = minW;
  if (w > trackW) w = trackW;
  return w;
}

// ---------- เฟส 2 §1.3 ข้อความนับถอยหลัง ----------
bool countdownText(uint32_t reset, uint32_t now, bool session, char* unit, char* compact, size_t n) {
  if (unit == nullptr || compact == nullptr || n == 0) return false;
  if (reset == 0 || now == 0) return false;

  if (session) {
    unsigned long t = reset > now ? (unsigned long)(reset - now) : 0UL;
    snprintf(unit, n, "%luh %02lum %02lus", t / 3600, (t % 3600) / 60, t % 60);
    snprintf(compact, n, "%luh %02lum %02lus", t / 3600, (t % 3600) / 60, t % 60);
    return true;
  }

  if (reset <= now) {
    snprintf(unit, n, "reset now");
    snprintf(compact, n, "now");
    return true;
  }

  unsigned long t = (unsigned long)(reset - now);
  unsigned long d = t / 86400, h = (t % 86400) / 3600, m = (t % 3600) / 60, sec = t % 60;
  if (d > 0) {
    snprintf(unit, n, "%lud %02luh %02lum", d, h, m);
    snprintf(compact, n, "%lud %02lu:%02lu", d, h, m);
  } else if (h > 0) {
    snprintf(unit, n, "%luh %02lum %02lus", h, m, sec);
    snprintf(compact, n, "%lu:%02lu:%02lu", h, m, sec);
  } else {
    snprintf(unit, n, "%lum %02lus", m, sec);
    snprintf(compact, n, "%lu:%02lu", m, sec);
  }
  return true;
}

// ---------- เฟส 2A §5 เลือกหน้าต่างของหมวด ----------
namespace {
char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

bool equalsNoCase(const char* s, const char* word) {
  for (; *s && *word; s++, word++)
    if (lower(*s) != *word) return false;
  return *s == '\0' && *word == '\0';
}

bool containsNoCase(const char* s, const char* word) {
  const size_t n = strlen(word);
  for (; *s; s++) {
    size_t i = 0;
    while (i < n && s[i] && lower(s[i]) == word[i]) i++;
    if (i == n) return true;
  }
  return false;
}
}  // namespace

int pickWindow(const char* const* titles, uint8_t n, uint8_t cat) {
  static const char* const WORDS[2] = {"session", "weekly"};
  if (titles == nullptr || n == 0 || cat > 1) return -1;
  const char* word = WORDS[cat];
  for (uint8_t i = 0; i < n; i++)
    if (titles[i] != nullptr && equalsNoCase(titles[i], word)) return i;
  for (uint8_t i = 0; i < n; i++)
    if (titles[i] != nullptr && containsNoCase(titles[i], word)) return i;
  return -1;
}
