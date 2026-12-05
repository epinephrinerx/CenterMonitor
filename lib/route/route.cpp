#include "route.h"

#include <ArduinoJson.h>
#include <cstring>

namespace route {
namespace {

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Skip a quoted token without retaining its contents. Return a one-character
// key, including escaped ASCII keys such as "\u006b", 256 for "cm", or zero.
int skipString(const char* line, size_t end, size_t& pos) {
  const char quote = line[pos++];
  size_t count = 0;
  unsigned first = 0;
  unsigned second = 0;
  while (pos < end) {
    unsigned value = static_cast<unsigned char>(line[pos++]);
    if (value == static_cast<unsigned char>(quote)) break;
    if (value == '\\' && pos < end) {
      value = static_cast<unsigned char>(line[pos++]);
      if (value == 'u') {
        value = 0;
        for (int n = 0; n < 4; ++n) {
          if (pos >= end) return 0;
          int digit = hexDigit(line[pos++]);
          if (digit < 0) return 0;
          value = value * 16 + digit;
        }
      }
    }
    if (count == 0) first = value;
    else if (count == 1) second = value;
    ++count;
  }
  if (count == 1 && first < 128) return static_cast<char>(first);
  return count == 2 && first == 'c' && second == 'm' ? 256 : 0;
}

void scanKeys(const char* line, size_t begin, size_t end, bool& hasK, bool& hasV, bool& hasCm) {
  size_t depth = 0;
  bool needKey = false;
  for (size_t pos = begin; pos < end;) {
    char c = line[pos];
    if (c == '{' || c == '[') {
      ++depth;
      if (depth == 1) needKey = true;
      ++pos;
    } else if (c == '}' || c == ']') {
      if (depth == 0 || --depth == 0) break;
      ++pos;
    } else if (c == ',') {
      if (depth == 1) needKey = true;
      ++pos;
    } else if (c == '"' || c == '\'') {
      int key = skipString(line, end, pos);
      if (depth == 1 && needKey) {
        hasK = hasK || key == 'k';
        hasV = hasV || key == 'v';
        hasCm = hasCm || key == 256;
        needKey = false;
      }
    } else if (c == ' ' || c == '\r' || c == '\n' || c == '\t' || c == ':') {
      ++pos;
    } else if (depth == 1 && needKey) {
      // ArduinoJson also accepts unquoted keys.
      const size_t start = pos;
      while (pos < end && line[pos] != ':' && line[pos] != ' ' &&
             line[pos] != '\r' && line[pos] != '\n' && line[pos] != '\t') {
        ++pos;
      }
      if (pos - start == 1) {
        hasK = hasK || line[start] == 'k';
        hasV = hasV || line[start] == 'v';
      }
      if (pos - start == 2 && !std::memcmp(line + start, "cm", 2)) hasCm = true;
      needKey = false;
    } else {
      ++pos;
    }
  }
}

}  // namespace

Kind classify(const char* line, size_t len) {
  size_t a = 0, b = len;
  while (a < b && (line[a] == ' ' || line[a] == '\r')) ++a;
  while (b > a && (line[b - 1] == ' ' || line[b - 1] == '\r')) --b;
  if (a == b) return Kind::Empty;
  if (b - a == 4 && std::memcmp(line + a, "ping", 4) == 0) return Kind::Ping;
  if (line[a] != '{') return Kind::Feed;

  // Validate with the same parser as the consumers, but retain no values.
  JsonDocument doc;
  JsonDocument filter;
  filter.to<JsonObject>();
  DeserializationError err = deserializeJson(
      doc, line + a, b - a, DeserializationOption::Filter(filter));
  if (err) {
    for (size_t i = a; i + 3 < b; ++i) {
      if (line[i] == '"' && line[i + 1] == 'p' && line[i + 2] == '"' &&
          line[i + 3] == ':') {
        return Kind::Ai;
      }
    }
    return Kind::Feed;
  }

  bool hasK = false, hasV = false, hasCm = false;
  scanKeys(line, a, b, hasK, hasV, hasCm);
  if (hasK) return Kind::Feed;
  if (hasV) return Kind::Ai;
  if (hasCm) return Kind::Cmd;
  return Kind::Feed;
}

}  // namespace route
