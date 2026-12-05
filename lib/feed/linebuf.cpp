#include "linebuf.h"

namespace feed {

// Out-of-class definitions for the static constexpr members (C++11).
constexpr size_t LineBuffer::CAP;
constexpr size_t LineBuffer::MAX_LINE;

LineBuffer::LineBuffer() : len_(0), ready_(false), tooLong_(false), overflows_(0) {
  buf_[0] = '\0';
}

bool LineBuffer::push(char c) {
  if (ready_) {           // the previous line has been consumed: start a new one
    ready_ = false;
    len_ = 0;
    buf_[0] = '\0';
  }

  if (tooLong_) {         // dropping bytes until the line ends
    if (c == '\n') {
      tooLong_ = false;
      ++overflows_;
    }
    return false;
  }

  if (c == '\n') {
    buf_[len_] = '\0';
    ready_ = true;
    return true;
  }

  if (len_ + 1 >= CAP) {  // this byte would make the line 8192 bytes long
    tooLong_ = true;
    len_ = 0;
    buf_[0] = '\0';
    return false;
  }

  buf_[len_++] = c;
  return false;
}

const char* LineBuffer::line() const { return buf_; }

size_t LineBuffer::length() const { return len_; }

uint32_t LineBuffer::overflows() const { return overflows_; }

}  // namespace feed
