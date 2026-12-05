#pragma once
#include <stdint.h>
#include <stddef.h>

namespace feed {

// Serial line assembler. Bytes are stored verbatim ('\r' and '\0' included);
// parseLine() deals with them.
class LineBuffer {
 public:
  static constexpr size_t CAP = 8192;           // storage bytes, including the NUL
  static constexpr size_t MAX_LINE = CAP - 1;   // 8191: longest line accepted (bytes before '\n')

  LineBuffer();

  // Feed one byte. Returns true when a full line is ready (the byte was '\n').
  // Then line() / length() give it, without '\n', NUL-terminated.
  bool push(char c);
  const char* line() const;
  size_t length() const;
  uint32_t overflows() const;                    // count of lines dropped because they were too long

 private:
  char buf_[CAP];
  size_t len_;
  bool ready_;
  bool tooLong_;
  uint32_t overflows_;
};

}  // namespace feed
