#include "diag.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace feed {

namespace {

const char* const kFieldNames[FIELD_COUNT] = {
    "t",            // 0
    "uptime_s",     // 1
    "cpu",          // 2
    "cpu_temp",     // 3
    "cpu_clock_ghz",// 4
    "cpu_name",     // 5
    "gpu",          // 6
    "gpu_temp",     // 7
    "gpu_power_w",  // 8
    "gpu_name",     // 9
    "vram_used_gb", // 10
    "vram_total_gb",// 11
    "ram_used_gb",  // 12
    "ram_total_gb", // 13
    "net_down",     // 14
    "net_up",       // 15
    "disk_read",    // 16
    "disk_write"    // 17
};

void checkInt(int32_t v, int bit, uint32_t& noval, uint32_t& zero) {
  if (v == NO_INT) noval |= (1u << bit);
  else if (v == 0) zero |= (1u << bit);
}

void checkFloat(float v, int bit, uint32_t& noval, uint32_t& zero) {
  if (std::isnan(v)) noval |= (1u << bit);
  else if (v == 0.0f) zero |= (1u << bit);
}

void checkStr(const char* s, int bit, uint32_t& noval) {
  if (s == nullptr || s[0] == '\0') noval |= (1u << bit);
}

struct Buf {
  char* out;
  size_t cap;
  size_t pos;

  void append(const char* s) {
    if (cap == 0 || s == nullptr) return;
    while (*s != '\0' && pos + 1 < cap) {
      out[pos++] = *s++;
    }
    out[pos] = '\0';
  }

  void appendChar(char c) {
    if (cap == 0) return;
    if (pos + 1 < cap) {
      out[pos++] = c;
    }
    out[pos] = '\0';
  }

  void appendU32(uint32_t v) {
    char tmp[16];
    std::snprintf(tmp, sizeof(tmp), "%lu", static_cast<unsigned long>(v));
    append(tmp);
  }

  void appendI32(int32_t v) {
    if (v == NO_INT) {
      append("null");
    } else {
      char tmp[16];
      std::snprintf(tmp, sizeof(tmp), "%ld", static_cast<long>(v));
      append(tmp);
    }
  }

  void appendBool(bool b) { append(b ? "true" : "false"); }

  void appendVerdict(Verdict v) {
    switch (v) {
      case Verdict::Ok:
        append("\"ok\"");
        break;
      case Verdict::Fail:
        append("\"fail\"");
        break;
      case Verdict::NotEnough:
      default:
        append("\"-\"");
        break;
    }
  }

  void appendMaskNames(uint32_t mask) {
    appendChar('[');
    bool first = true;
    for (int i = 0; i < FIELD_COUNT; ++i) {
      if (mask & (1u << i)) {
        if (!first) appendChar(',');
        first = false;
        appendChar('"');
        append(fieldName(i));
        appendChar('"');
      }
    }
    appendChar(']');
  }
};

}  // namespace

const char* fieldName(int bit) {
  if (bit < 0 || bit >= FIELD_COUNT) return "";
  return kFieldNames[bit];
}

void diagReset(Diag& d, uint32_t nowMs, uint32_t overflowsNow) {
  std::memset(&d, 0, sizeof(d));
  d.live_v_last = NO_INT;
  d.minute_v_last = NO_INT;
  d.minute_points_last = NO_INT;
  d.minute_interval_last = NO_INT;
  for (int i = 0; i < MAX_FANS; ++i) {
    d.fan_rpm_last[i] = NO_INT;
  }
  d.reset_ms_ = nowMs;
  d.overflow_base_ = overflowsNow;
}

void diagSetOverflows(Diag& d, uint32_t overflows) {
  d.overflow_n = overflows - d.overflow_base_;
}

void diagOnLine(Diag& d, const char* line, size_t len, Result r,
                const Live& live, const Minute& minute, uint32_t nowMs) {
  const uint32_t wireLen = static_cast<uint32_t>(len + 1);
  bool isLive = false;

  switch (r.kind) {
    case Kind::Empty:
      d.empty_n++;
      break;

    case Kind::Error:
      if (r.error != nullptr) {
        if (std::strcmp(r.error, "not_json") == 0) d.err_not_json++;
        else if (std::strcmp(r.error, "bad_json") == 0) d.err_bad_json++;
        else if (std::strcmp(r.error, "no_kind") == 0) d.err_no_kind++;
      }
      break;

    case Kind::Ignored:
      d.other_n++;
      break;

    case Kind::Live: {
      isLive = true;
      d.live_n++;
      d.live_len_last = wireLen;
      if (wireLen > d.live_len_max) d.live_len_max = wireLen;
      if (wireLen > 512) d.live_over_512++;

      d.live_v_last = live.v;
      if (live.v != 2) d.live_v_bad++;

      size_t copyLen = len;
      if (copyLen > 0 && line != nullptr && line[copyLen - 1] == '\r') {
        copyLen--;
      }
      if (copyLen > 512) copyLen = 512;
      if (copyLen > 0 && line != nullptr) {
        std::memcpy(d.live_raw_last, line, copyLen);
      }
      d.live_raw_last[copyLen] = '\0';

      if (d.has_live_) {
        const uint32_t gap = nowMs - d.last_live_ms_;
        d.live_gap_last = gap;
        if (d.live_n == 2 || gap < d.live_gap_min) d.live_gap_min = gap;
        if (gap > d.live_gap_max) d.live_gap_max = gap;
        if (gap > 1500) d.live_gap_over++;
        if (gap < 800) d.live_gap_under++;
      }
      d.last_live_ms_ = nowMs;
      d.has_live_ = true;

      std::memcpy(d.last_live_t_, live.t, TIME_LEN);
      d.last_live_t_[TIME_LEN - 1] = '\0';

      uint32_t noval = 0;
      uint32_t zero = 0;
      checkStr(live.t, 0, noval);
      checkInt(live.uptime_s, 1, noval, zero);
      checkInt(live.cpu, 2, noval, zero);
      checkInt(live.cpu_temp, 3, noval, zero);
      checkFloat(live.cpu_clock_ghz, 4, noval, zero);
      checkStr(live.cpu_name, 5, noval);
      checkInt(live.gpu, 6, noval, zero);
      checkInt(live.gpu_temp, 7, noval, zero);
      checkFloat(live.gpu_power_w, 8, noval, zero);
      checkStr(live.gpu_name, 9, noval);
      checkFloat(live.vram_used_gb, 10, noval, zero);
      checkFloat(live.vram_total_gb, 11, noval, zero);
      checkFloat(live.ram_used_gb, 12, noval, zero);
      checkFloat(live.ram_total_gb, 13, noval, zero);
      checkFloat(live.net_down, 14, noval, zero);
      checkFloat(live.net_up, 15, noval, zero);
      checkFloat(live.disk_read, 16, noval, zero);
      checkFloat(live.disk_write, 17, noval, zero);

      d.noval_mask_last = noval;
      d.zero_mask_last = zero;
      d.noval_mask_any |= noval;

      d.fan_count_last = live.fan_count;
      for (int i = 0; i < MAX_FANS; ++i) {
        d.fan_rpm_last[i] = (i < live.fan_count) ? live.fans[i].rpm : NO_INT;
      }
      break;
    }

    case Kind::Minute: {
      d.minute_n++;
      d.minute_len_last = wireLen;
      if (wireLen > d.minute_len_max) d.minute_len_max = wireLen;

      d.minute_v_last = minute.v;
      if (minute.v != 2) d.minute_v_bad++;
      if (minute.points != 60 || minute.interval_s != 1 || !minute.arrays_full) {
        d.minute_shape_bad++;
      }
      if (minute.disk_total > minute.disk_count) {
        d.minute_shape_partial++;
      }

      d.minute_points_last = minute.points;
      d.minute_interval_last = minute.interval_s;
      d.minute_disk_count_last = minute.disk_count;
      d.minute_disk_total_last = minute.disk_total;
      d.minute_full_last = minute.arrays_full;

      if (d.has_minute_) {
        const uint32_t gap = nowMs - d.last_minute_ms_;
        d.minute_gap_last = gap;
        if (d.minute_n == 2 || gap < d.minute_gap_min) d.minute_gap_min = gap;
        if (gap > d.minute_gap_max) d.minute_gap_max = gap;
        if (gap < 59000 || gap > 61000) d.minute_gap_off++;
      }
      d.last_minute_ms_ = nowMs;
      d.has_minute_ = true;

      if (d.prev_was_live_ && (nowMs - d.last_live_ms_) <= 1000) {
        d.order_ok++;
      } else {
        d.order_bad++;
      }

      if (d.last_live_t_[0] != '\0' && minute.t[0] != '\0') {
        if (std::strcmp(d.last_live_t_, minute.t) == 0) d.t_match++;
        else d.t_differ++;
      }
      break;
    }
  }

  d.prev_was_live_ = isLive;
}

Verdict verdictLive(const Diag& d) {
  if (d.live_n < 60) return Verdict::NotEnough;
  if (d.live_gap_over == 0 && d.live_gap_under == 0 &&
      d.live_over_512 == 0 && d.live_v_bad == 0) {
    return Verdict::Ok;
  }
  return Verdict::Fail;
}

Verdict verdictMinute(const Diag& d) {
  if (d.minute_n < 2) return Verdict::NotEnough;
  if (d.minute_gap_off == 0 && d.minute_v_bad == 0 && d.minute_shape_bad == 0) {
    if (d.minute_shape_partial > 0) return Verdict::NotEnough;
    return Verdict::Ok;
  }
  return Verdict::Fail;
}

Verdict verdictOrder(const Diag& d) {
  if (d.minute_n < 1) return Verdict::NotEnough;
  return d.order_bad == 0 ? Verdict::Ok : Verdict::Fail;
}

Verdict verdictErrors(const Diag& d) {
  if (d.live_n + d.minute_n == 0) return Verdict::NotEnough;
  if (d.err_not_json == 0 && d.err_bad_json == 0 && d.err_no_kind == 0 &&
      d.overflow_n == 0) {
    return Verdict::Ok;
  }
  return Verdict::Fail;
}

size_t diagReport(const Diag& d, uint32_t nowMs, char* out, size_t cap) {
  if (cap == 0 || out == nullptr) return 0;
  out[0] = '\0';
  Buf b{out, cap, 0};

  const uint32_t ageS = (nowMs - d.reset_ms_) / 1000u;

  b.append("{\"k\":\"diag\",\"age_s\":");
  b.appendU32(ageS);

  b.append(",\"live\":{\"n\":");
  b.appendU32(d.live_n);
  b.append(",\"gap_last\":");
  b.appendU32(d.live_gap_last);
  b.append(",\"gap_min\":");
  b.appendU32(d.live_gap_min);
  b.append(",\"gap_max\":");
  b.appendU32(d.live_gap_max);
  b.append(",\"gap_over\":");
  b.appendU32(d.live_gap_over);
  b.append(",\"gap_under\":");
  b.appendU32(d.live_gap_under);
  b.append(",\"len_last\":");
  b.appendU32(d.live_len_last);
  b.append(",\"len_max\":");
  b.appendU32(d.live_len_max);
  b.append(",\"over_512\":");
  b.appendU32(d.live_over_512);
  b.append(",\"v\":");
  b.appendI32(d.live_v_last);
  b.append(",\"v_bad\":");
  b.appendU32(d.live_v_bad);
  b.appendChar('}');

  b.append(",\"minute\":{\"n\":");
  b.appendU32(d.minute_n);
  b.append(",\"gap_last\":");
  b.appendU32(d.minute_gap_last);
  b.append(",\"gap_min\":");
  b.appendU32(d.minute_gap_min);
  b.append(",\"gap_max\":");
  b.appendU32(d.minute_gap_max);
  b.append(",\"gap_off\":");
  b.appendU32(d.minute_gap_off);
  b.append(",\"len_last\":");
  b.appendU32(d.minute_len_last);
  b.append(",\"len_max\":");
  b.appendU32(d.minute_len_max);
  b.append(",\"v\":");
  b.appendI32(d.minute_v_last);
  b.append(",\"v_bad\":");
  b.appendU32(d.minute_v_bad);
  b.append(",\"shape_bad\":");
  b.appendU32(d.minute_shape_bad);
  b.append(",\"shape_partial\":");
  b.appendU32(d.minute_shape_partial);
  b.append(",\"points\":");
  b.appendI32(d.minute_points_last);
  b.append(",\"interval_s\":");
  b.appendI32(d.minute_interval_last);
  b.append(",\"disks\":");
  b.appendU32(d.minute_disk_count_last);
  b.append(",\"disk_total\":");
  b.appendU32(d.minute_disk_total_last);
  b.append(",\"full\":");
  b.appendBool(d.minute_full_last);
  b.appendChar('}');

  b.append(",\"order\":{\"ok\":");
  b.appendU32(d.order_ok);
  b.append(",\"bad\":");
  b.appendU32(d.order_bad);
  b.append(",\"t_match\":");
  b.appendU32(d.t_match);
  b.append(",\"t_differ\":");
  b.appendU32(d.t_differ);
  b.appendChar('}');

  b.append(",\"errors\":{\"not_json\":");
  b.appendU32(d.err_not_json);
  b.append(",\"bad_json\":");
  b.appendU32(d.err_bad_json);
  b.append(",\"no_kind\":");
  b.appendU32(d.err_no_kind);
  b.append(",\"overflow\":");
  b.appendU32(d.overflow_n);
  b.appendChar('}');

  b.append(",\"other\":");
  b.appendU32(d.other_n);
  b.append(",\"empty\":");
  b.appendU32(d.empty_n);

  b.append(",\"noval\":");
  b.appendMaskNames(d.noval_mask_last);
  b.append(",\"noval_any\":");
  b.appendMaskNames(d.noval_mask_any);
  b.append(",\"zero\":");
  b.appendMaskNames(d.zero_mask_last);

  b.append(",\"fans\":[");
  for (uint8_t i = 0; i < d.fan_count_last && i < MAX_FANS; ++i) {
    if (i > 0) b.appendChar(',');
    b.appendI32(d.fan_rpm_last[i]);
  }
  b.appendChar(']');

  b.append(",\"verdict\":{\"live\":");
  b.appendVerdict(verdictLive(d));
  b.append(",\"minute\":");
  b.appendVerdict(verdictMinute(d));
  b.append(",\"order\":");
  b.appendVerdict(verdictOrder(d));
  b.append(",\"errors\":");
  b.appendVerdict(verdictErrors(d));
  b.append("}}");

  return b.pos;
}

}  // namespace feed
