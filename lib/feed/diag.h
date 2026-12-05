#pragma once
#include <stddef.h>
#include <stdint.h>

#include "feed.h"

namespace feed {

struct Diag {
  uint32_t live_n, minute_n, other_n, empty_n;          // counted by Result kind
  uint32_t err_not_json, err_bad_json, err_no_kind;     // Kind::Error by error string
  uint32_t overflow_n;                                  // copied from LineBuffer::overflows()
  // gaps between consecutive lines of the same kind, ms; 0 until two lines were seen
  uint32_t live_gap_last, live_gap_min, live_gap_max, live_gap_over;   // over = gaps > 1500 ms
  uint32_t live_gap_under;                              // gaps < 800 ms
  uint32_t live_v_bad, minute_v_bad;                    // lines whose v is not 2 (incl. no value)
  uint32_t minute_shape_bad;                            // minute lines with points != 60, interval_s != 1 or !arrays_full
  uint32_t minute_shape_partial;                        // minute lines with disk_total > disk_count (disks past 8 not checked)
  uint32_t minute_gap_last, minute_gap_min, minute_gap_max, minute_gap_off;  // off = gaps outside 59000..61000
  uint32_t live_len_last, live_len_max, live_over_512;  // wire length: len + 1 (the '\n'), '\r' included
  uint32_t minute_len_last, minute_len_max;
  int32_t live_v_last, minute_v_last;                   // NO_INT until seen / when missing
  int32_t minute_points_last, minute_interval_last;     // NO_INT until seen
  uint8_t minute_disk_count_last, minute_disk_total_last;
  bool minute_full_last;
  uint32_t order_ok, order_bad;    // per minute line, §3.3
  uint32_t t_match, t_differ;      // per minute line, §3.3
  uint32_t noval_mask_last, zero_mask_last;   // §3.4, from the last live line
  uint32_t noval_mask_any;                    // OR of noval_mask over every live line
  uint8_t fan_count_last;
  int32_t fan_rpm_last[MAX_FANS];             // NO_INT for unused slots
  char live_raw_last[513];                    // last live line as received (after stripping '\r'), cut to 512 bytes

  // Private bookkeeping
  uint32_t reset_ms_;
  uint32_t overflow_base_;
  uint32_t last_live_ms_;
  uint32_t last_minute_ms_;
  bool has_live_;
  bool has_minute_;
  bool prev_was_live_;
  char last_live_t_[TIME_LEN];
};

void diagReset(Diag& d, uint32_t nowMs, uint32_t overflowsNow);   // overflowsNow = LineBuffer::overflows() at reset
// Call for every complete line, after parseLine, with the same `line`/`len` passed to parseLine
// (raw bytes, may end with '\r'). `live` / `minute` are the objects parseLine wrote to; read only the one
// matching r.kind.
void diagOnLine(Diag& d, const char* line, size_t len, Result r, const Live& live, const Minute& minute,
                uint32_t nowMs);
void diagSetOverflows(Diag& d, uint32_t overflows);

enum class Verdict : uint8_t { NotEnough, Ok, Fail };
Verdict verdictLive(const Diag& d);     // §3.5
Verdict verdictMinute(const Diag& d);
Verdict verdictOrder(const Diag& d);
Verdict verdictErrors(const Diag& d);

// One JSON object, no '\n', NUL-terminated, at most cap bytes (§4). Returns bytes written without the NUL.
size_t diagReport(const Diag& d, uint32_t nowMs, char* out, size_t cap);

// Field names in mask bit order (§3.4), for the page and the report.
constexpr int FIELD_COUNT = 18;
const char* fieldName(int bit);

}  // namespace feed
