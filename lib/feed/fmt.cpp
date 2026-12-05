#include "fmt.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace feed {
namespace {

void writeTrunc(char* out, size_t cap, const char* s) {
  if (cap == 0) return;
  size_t n = s == nullptr ? 0 : std::strlen(s);
  if (n > cap - 1) n = cap - 1;
  if (n > 0) std::memcpy(out, s, n);
  out[n] = '\0';
}

int64_t floorDiv(int64_t a, int64_t b) {
  int64_t q = a / b;
  if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
  return q;
}

bool isLeap(int y) {
  return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

int daysInMonth(int y, int m) {
  static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && isLeap(y)) return 29;
  return kDays[m - 1];
}

int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy =
      static_cast<unsigned>((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

void civilFromDays(int64_t z, int& y, int& m, int& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe =
      (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  m = static_cast<int>(mp) + (mp < 10 ? 3 : -9);
  y = static_cast<int>(yoe + era * 400) + (m <= 2 ? 1 : 0);
}

// Remove every occurrence of `needle`, in place.
void removeAll(char* s, const char* needle) {
  const size_t nlen = std::strlen(needle);
  if (nlen == 0) return;
  char* p = s;
  while ((p = std::strstr(p, needle)) != nullptr) {
    std::memmove(p, p + nlen, std::strlen(p + nlen) + 1);
  }
}

void cutAt(char* s, const char* needle) {
  char* p = std::strstr(s, needle);
  if (p != nullptr) *p = '\0';
}

// Drop a trailing " N-Core Processor" or any non-empty prefix of it starting
// at " N-" (§5). N is 1–3 digits.
void dropCoreSuffix(char* s) {
  static const char kTail[] = "-Core Processor";
  const size_t len = std::strlen(s);
  for (size_t i = 0; i < len; ++i) {
    if (s[i] != ' ') continue;
    size_t j = i + 1;
    int digits = 0;
    while (j < len && s[j] >= '0' && s[j] <= '9' && digits < 3) {
      ++j;
      ++digits;
    }
    if (digits == 0) continue;
    size_t k = 0;
    while (j + k < len && kTail[k] != '\0' && s[j + k] == kTail[k]) ++k;
    if (k > 0 && j + k == len) {
      s[i] = '\0';
      return;
    }
  }
}

// Trim, collapse runs of spaces, run asciiSafe, truncate to 20 bytes.
void postName(char* s, char* out, size_t cap) {
  char* p = s;
  while (*p == ' ') ++p;
  size_t len = std::strlen(p);
  while (len > 0 && p[len - 1] == ' ') p[--len] = '\0';

  size_t w = 0;
  for (size_t r = 0; r < len; ++r) {
    if (p[r] == ' ' && w > 0 && p[w - 1] == ' ') continue;
    p[w++] = p[r];
  }
  p[w] = '\0';

  char safe[256];
  asciiSafe(p, safe, sizeof safe);

  size_t n = std::strlen(safe);
  if (n > 20) n = 20;
  char limited[256];
  std::memcpy(limited, safe, n);
  limited[n] = '\0';
  writeTrunc(out, cap, limited);
}

}  // namespace

bool parseTime(const char* t, int64_t& out) {
  if (t == nullptr || std::strlen(t) != 19) return false;
  if (t[4] != '-' || t[7] != '-' || t[10] != 'T' || t[13] != ':' || t[16] != ':')
    return false;

  int v[6] = {0, 0, 0, 0, 0, 0};
  const size_t pos[6] = {0, 5, 8, 11, 14, 17};
  const int width[6] = {4, 2, 2, 2, 2, 2};
  for (int i = 0; i < 6; ++i) {
    for (int k = 0; k < width[i]; ++k) {
      const char c = t[pos[i] + k];
      if (c < '0' || c > '9') return false;
      v[i] = v[i] * 10 + (c - '0');
    }
  }
  const int y = v[0], mo = v[1], d = v[2], h = v[3], mi = v[4], s = v[5];

  if (y < 1970 || y > 2099) return false;
  if (mo < 1 || mo > 12) return false;
  if (d < 1 || d > daysInMonth(y, mo)) return false;
  if (h > 23 || mi > 59 || s > 59) return false;

  const int64_t days = daysFromCivil(y, mo, d);
  out = days * 86400 + h * 3600 + mi * 60 + s;
  return true;
}

int64_t clockNow(int64_t anchorEpoch, uint32_t anchorMs, uint32_t nowMs) {
  const uint32_t dt = nowMs - anchorMs;
  return anchorEpoch + static_cast<int64_t>(dt / 1000u);
}

void fmtClock(int64_t epoch, char* hhmm, size_t cap1, char* ss, size_t cap2) {
  const int64_t secOfDay = epoch - floorDiv(epoch, 86400) * 86400;
  const int h = static_cast<int>(secOfDay / 3600);
  const int mi = static_cast<int>((secOfDay / 60) % 60);
  const int s = static_cast<int>(secOfDay % 60);
  char tmp[16];
  std::snprintf(tmp, sizeof tmp, "%02d:%02d", h, mi);
  writeTrunc(hhmm, cap1, tmp);
  std::snprintf(tmp, sizeof tmp, "%02d", s);
  writeTrunc(ss, cap2, tmp);
}

void fmtDate(int64_t epoch, char* out, size_t cap) {
  static const char* const kDays[7] = {"SUN", "MON", "TUE", "WED",
                                       "THU", "FRI", "SAT"};
  static const char* const kMonths[12] = {"JAN", "FEB", "MAR", "APR",
                                          "MAY", "JUN", "JUL", "AUG",
                                          "SEP", "OCT", "NOV", "DEC"};
  const int64_t days = floorDiv(epoch, 86400);
  int y = 1970, mo = 1, d = 1;
  civilFromDays(days, y, mo, d);
  int wd = static_cast<int>((days + 4) % 7);
  if (wd < 0) wd += 7;
  char tmp[32];
  std::snprintf(tmp, sizeof tmp, "%s %02d %s %04d", kDays[wd], d,
                kMonths[mo - 1], y);
  writeTrunc(out, cap, tmp);
}

void fmtUptime(int32_t s, char* out, size_t cap) {
  char tmp[32];
  if (s == NO_INT || s < 0) {
    writeTrunc(out, cap, "--:--:--");
    return;
  }
  if (s >= 360000) {
    const int32_t days = s / 86400;
    const int32_t rem = s % 86400;
    std::snprintf(tmp, sizeof tmp, "%dd %02d:%02d", static_cast<int>(days),
                  static_cast<int>(rem / 3600),
                  static_cast<int>((rem / 60) % 60));
  } else {
    std::snprintf(tmp, sizeof tmp, "%02d:%02d:%02d",
                  static_cast<int>(s / 3600),
                  static_cast<int>((s / 60) % 60),
                  static_cast<int>(s % 60));
  }
  writeTrunc(out, cap, tmp);
}

void fmtInt(int32_t v, char* out, size_t cap) {
  if (v == NO_INT) {
    writeTrunc(out, cap, "--");
    return;
  }
  char tmp[16];
  std::snprintf(tmp, sizeof tmp, "%ld", static_cast<long>(v));
  writeTrunc(out, cap, tmp);
}

void fmtThousands(int32_t v, char* out, size_t cap) {
  if (v == NO_INT) {
    writeTrunc(out, cap, "--");
    return;
  }
  const bool neg = v < 0;
  const int64_t mag = neg ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);

  char digits[16];
  int n = 0;
  int64_t rest = mag;
  do {
    digits[n++] = static_cast<char>('0' + (rest % 10));
    rest /= 10;
  } while (rest > 0);

  char tmp[24];
  int w = 0;
  if (neg) tmp[w++] = '-';
  for (int i = n - 1; i >= 0; --i) {
    tmp[w++] = digits[i];
    if (i > 0 && i % 3 == 0) tmp[w++] = ',';
  }
  tmp[w] = '\0';
  writeTrunc(out, cap, tmp);
}

void fmtFixed(float v, int decimals, char* out, size_t cap) {
  if (decimals < 0) decimals = 0;
  if (decimals > 3) decimals = 3;
  if (!std::isfinite(v)) {
    writeTrunc(out, cap, "--");
    return;
  }
  char tmp[128];
  std::snprintf(tmp, sizeof tmp, "%.*f", decimals, static_cast<double>(v));
  if (tmp[0] == '-') {  // never "-0.00"
    bool allZero = true;
    for (const char* p = tmp + 1; *p != '\0'; ++p) {
      if (*p != '0' && *p != '.') {
        allZero = false;
        break;
      }
    }
    if (allZero) std::memmove(tmp, tmp + 1, std::strlen(tmp));
  }
  writeTrunc(out, cap, tmp);
}

void fmtUsedTotal(float used, float total, char* out, size_t cap) {
  if (!std::isfinite(used) || !std::isfinite(total) || used < 0 || total <= 0) {
    writeTrunc(out, cap, "--");
    return;
  }
  char a[32];
  char b[32];
  std::snprintf(a, sizeof a, "%.1f", static_cast<double>(used));
  const long ti = std::lround(static_cast<double>(total));
  if (std::fabs(static_cast<double>(total) - static_cast<double>(ti)) <= 0.05) {
    std::snprintf(b, sizeof b, "%ld", ti);
  } else {
    std::snprintf(b, sizeof b, "%.1f", static_cast<double>(total));
  }
  char tmp[72];
  std::snprintf(tmp, sizeof tmp, "%s/%s", a, b);
  writeTrunc(out, cap, tmp);
}

float usedRatio(float used, float total) {
  if (!std::isfinite(used) || !std::isfinite(total)) return NAN;
  if (used < 0 || total <= 0) return NAN;
  const float r = used / total;
  return r > 1.0f ? 1.0f : r;
}

void fmtFans(const Live& l, char* out, size_t cap) {
  if (l.fan_count == 0) {
    writeTrunc(out, cap, "--");
    return;
  }
  char tmp[64];
  size_t w = 0;
  const uint8_t n = l.fan_count > MAX_FANS ? MAX_FANS : l.fan_count;
  for (uint8_t i = 0; i < n; ++i) {
    if (i > 0 && w + 1 < sizeof tmp) tmp[w++] = '/';
    char num[16];
    std::snprintf(num, sizeof num, "%ld", static_cast<long>(l.fans[i].rpm));
    for (const char* p = num; *p != '\0' && w + 1 < sizeof tmp; ++p) tmp[w++] = *p;
  }
  tmp[w] = '\0';
  writeTrunc(out, cap, tmp);
}

void shortCpuName(const char* in, char* out, size_t cap) {
  char work[256];
  writeTrunc(work, sizeof work, in == nullptr ? "" : in);
  cutAt(work, " @");
  cutAt(work, " with ");
  dropCoreSuffix(work);
  removeAll(work, "AMD ");
  removeAll(work, "Intel(R) Core(TM) ");
  removeAll(work, "Intel(R) ");
  removeAll(work, "(R)");
  removeAll(work, "(TM)");
  removeAll(work, " CPU");
  postName(work, out, cap);
}

void shortGpuName(const char* in, char* out, size_t cap) {
  char work[256];
  writeTrunc(work, sizeof work, in == nullptr ? "" : in);
  removeAll(work, "NVIDIA GeForce ");
  removeAll(work, "NVIDIA ");
  removeAll(work, "AMD ");
  removeAll(work, "Intel(R) ");
  removeAll(work, "(R)");
  removeAll(work, "(TM)");
  removeAll(work, " Graphics");
  postName(work, out, cap);
}

void asciiSafe(const char* in, char* out, size_t cap) {
  if (cap == 0) return;
  size_t w = 0;
  if (in != nullptr) {
    for (size_t r = 0; in[r] != '\0'; ++r) {
      if (w + 1 >= cap) break;
      const unsigned char b = static_cast<unsigned char>(in[r]);
      if (b < 0x20) {
        out[w++] = ' ';
        continue;
      }
      if (b < 0x80) {
        out[w++] = static_cast<char>(b);
        continue;
      }
      size_t seq = 0;
      if (b >= 0xC2 && b <= 0xDF) seq = 2;
      else if (b >= 0xE0 && b <= 0xEF) seq = 3;
      else if (b >= 0xF0 && b <= 0xF4) seq = 4;
      if (seq == 0) {
        out[w++] = '?';
        continue;
      }
      bool valid = true;
      for (size_t k = 1; k < seq; ++k) {
        const unsigned char c = static_cast<unsigned char>(in[r + k]);
        if (c == '\0' || (c & 0xC0) != 0x80) {
          valid = false;
          break;
        }
      }
      out[w++] = '?';
      if (valid) r += seq - 1;
    }
  }
  out[w] = '\0';
}

Link linkStatus(bool everLive, uint32_t lastLiveMs, uint32_t nowMs) {
  if (!everLive) return Link::Waiting;
  const uint32_t dt = nowMs - lastLiveMs;
  return dt <= LINK_LOST_MS ? Link::Ok : Link::Lost;
}

}  // namespace feed
