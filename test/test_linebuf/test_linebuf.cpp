// test/test_linebuf/test_linebuf.cpp
// Unity tests for feed::LineBuffer (spec R-ESP-001 phase 1, §4)
// Author: Test Author

#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <unity.h>
#include <cstring>
#include <new>
#include "linebuf.h"

alignas(feed::LineBuffer) static unsigned char s_lbMem[sizeof(feed::LineBuffer)];
static feed::LineBuffer* s_lb = nullptr;

static feed::LineBuffer& freshBuffer() {
  if (s_lb != nullptr) {
    s_lb->~LineBuffer();
    s_lb = nullptr;
  }
  s_lb = new (s_lbMem) feed::LineBuffer();
  return *s_lb;
}

void setUp() {}
void tearDown() {
  if (s_lb != nullptr) {
    s_lb->~LineBuffer();
    s_lb = nullptr;
  }
}

// Spec §4: "Feed one byte. Returns true when a full line is ready (the byte was '\n').
// Then line() / length() give it, without '\n', NUL-terminated."
void test_linebuf_empty_line() {
  feed::LineBuffer& lb = freshBuffer();
  // Push immediate newline: length before \n is 0.
  bool ready = lb.push('\n');
  // Source: §4: push('\n') returns true on full line.
  TEST_ASSERT_TRUE(ready);
  // Source: §4: line() without '\n', NUL-terminated -> ""
  TEST_ASSERT_EQUAL_STRING("", lb.line());
  // Source: §4: length() is bytes before '\n' -> 0
  TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)lb.length());
  // Source: §4: overflows() initial -> 0
  TEST_ASSERT_EQUAL_UINT32(0, lb.overflows());
}

// Spec §4: Normal line assembly and character handling
void test_linebuf_normal_line() {
  feed::LineBuffer& lb = freshBuffer();
  const char* text = "hello world";
  size_t text_len = strlen(text); // 11 bytes

  // Source: §4: "Returns true when a full line is ready (the byte was '\n')"
  // All bytes before '\n' must return false.
  for (size_t i = 0; i < text_len; ++i) {
    TEST_ASSERT_FALSE(lb.push(text[i]));
  }

  // The terminating newline must return true.
  TEST_ASSERT_TRUE(lb.push('\n'));
  // Source: §4: line() gives content without '\n', NUL-terminated -> "hello world"
  TEST_ASSERT_EQUAL_STRING("hello world", lb.line());
  // Hand calc / Source: §4: length is 11 bytes
  TEST_ASSERT_EQUAL_UINT32(11, (uint32_t)lb.length());
  TEST_ASSERT_EQUAL_UINT32(0, lb.overflows());
}

// Spec §4: "\r and \0 are stored like any other byte. parseLine handles both."
void test_linebuf_crlf_retained() {
  feed::LineBuffer& lb = freshBuffer();
  const char* text = "status\r";
  size_t text_len = strlen(text); // 7 bytes (including '\r')

  for (size_t i = 0; i < text_len; ++i) {
    TEST_ASSERT_FALSE(lb.push(text[i]));
  }
  TEST_ASSERT_TRUE(lb.push('\n'));

  // Source: §4: \r is stored like any other byte; only '\n' is stripped.
  TEST_ASSERT_EQUAL_STRING("status\r", lb.line());
  // Hand calc: "status\r" length is 6 + 1 = 7 bytes
  TEST_ASSERT_EQUAL_UINT32(7, (uint32_t)lb.length());
  TEST_ASSERT_EQUAL_UINT32(0, lb.overflows());
}

// Spec §4: "\r and \0 are stored like any other byte."
void test_linebuf_embedded_nul() {
  feed::LineBuffer& lb = freshBuffer();
  // Push 'A', '\0', 'B', '\n'
  TEST_ASSERT_FALSE(lb.push('A'));
  TEST_ASSERT_FALSE(lb.push('\0'));
  TEST_ASSERT_FALSE(lb.push('B'));
  TEST_ASSERT_TRUE(lb.push('\n'));

  // Hand calc: 3 bytes before '\n' -> length == 3
  TEST_ASSERT_EQUAL_UINT32(3, (uint32_t)lb.length());
  const char* buf = lb.line();
  // Verify exact bytes stored
  TEST_ASSERT_EQUAL_INT8('A', buf[0]);
  TEST_ASSERT_EQUAL_INT8('\0', buf[1]);
  TEST_ASSERT_EQUAL_INT8('B', buf[2]);
  TEST_ASSERT_EQUAL_INT8('\0', buf[3]); // NUL terminator added at line end
  TEST_ASSERT_EQUAL_UINT32(0, lb.overflows());
}

// Spec §4: "After push returns true, the next push starts a new line. line() stays valid until that next push."
void test_linebuf_consecutive_lines() {
  feed::LineBuffer& lb = freshBuffer();

  // First line: "first\n"
  for (const char* p = "first"; *p; ++p) {
    TEST_ASSERT_FALSE(lb.push(*p));
  }
  TEST_ASSERT_TRUE(lb.push('\n'));
  TEST_ASSERT_EQUAL_STRING("first", lb.line());
  TEST_ASSERT_EQUAL_UINT32(5, (uint32_t)lb.length());

  // Second line starts on next push: "second\n"
  for (const char* p = "second"; *p; ++p) {
    TEST_ASSERT_FALSE(lb.push(*p));
  }
  TEST_ASSERT_TRUE(lb.push('\n'));
  // Source: §4: New line replaces old line
  TEST_ASSERT_EQUAL_STRING("second", lb.line());
  TEST_ASSERT_EQUAL_UINT32(6, (uint32_t)lb.length());
  TEST_ASSERT_EQUAL_UINT32(0, lb.overflows());
}

// Spec §4: "A line of up to MAX_LINE (8191) bytes before its \n is accepted."
void test_linebuf_max_line_accepted() {
  feed::LineBuffer& lb = freshBuffer();
  // Push exactly 8191 bytes ('x')
  // Hand calc / Source: §4: MAX_LINE = CAP - 1 = 8192 - 1 = 8191
  for (size_t i = 0; i < feed::LineBuffer::MAX_LINE; ++i) {
    TEST_ASSERT_FALSE(lb.push('x'));
  }
  // 8192nd byte is '\n' -> accepted, push returns true
  TEST_ASSERT_TRUE(lb.push('\n'));
  TEST_ASSERT_EQUAL_UINT32(feed::LineBuffer::MAX_LINE, (uint32_t)lb.length());
  TEST_ASSERT_EQUAL_UINT32(0, lb.overflows());
  // Verify first and last bytes of line
  TEST_ASSERT_EQUAL_INT8('x', lb.line()[0]);
  TEST_ASSERT_EQUAL_INT8('x', lb.line()[feed::LineBuffer::MAX_LINE - 1]);
  TEST_ASSERT_EQUAL_INT8('\0', lb.line()[feed::LineBuffer::MAX_LINE]);
}

// Spec §4: "A byte that would make the line 8192 bytes long marks the line as too long.
// Discard the stored bytes and every byte up to and including the next \n.
// That \n increments overflows() by one, and push returns false for it."
void test_linebuf_overflow_at_8192_bytes() {
  feed::LineBuffer& lb = freshBuffer();

  // Push 8191 bytes (valid up to this point)
  for (size_t i = 0; i < feed::LineBuffer::MAX_LINE; ++i) {
    TEST_ASSERT_FALSE(lb.push('A'));
  }
  TEST_ASSERT_EQUAL_UINT32(0, lb.overflows());

  // 8192nd byte before '\n' -> marks line as too long; returns false
  // Source: §4: "A byte that would make the line 8192 bytes long marks the line as too long."
  TEST_ASSERT_FALSE(lb.push('A'));

  // Subsequent bytes up to '\n' are discarded and return false
  for (int i = 0; i < 100; ++i) {
    TEST_ASSERT_FALSE(lb.push('Z'));
  }
  // overflows() not incremented until '\n' arrives
  TEST_ASSERT_EQUAL_UINT32(0, lb.overflows());

  // The terminating '\n' arrives: increments overflows() by 1, and push returns false for it!
  // Source: §4: "That \n increments overflows() by one, and push returns false for it."
  bool res = lb.push('\n');
  TEST_ASSERT_FALSE(res);
  TEST_ASSERT_EQUAL_UINT32(1, lb.overflows());
}

// Spec §4: Recovery after overflow line
void test_linebuf_recovery_after_overflow() {
  feed::LineBuffer& lb = freshBuffer();

  // Trigger overflow (8192 bytes + '\n')
  for (size_t i = 0; i < 8192; ++i) {
    lb.push('M');
  }
  lb.push('\n'); // overflow counted
  TEST_ASSERT_EQUAL_UINT32(1, lb.overflows());

  // Next line should be assembled normally
  const char* next = "normal line";
  for (const char* p = next; *p; ++p) {
    TEST_ASSERT_FALSE(lb.push(*p));
  }
  // Source: §4: terminating '\n' returns true for valid line
  TEST_ASSERT_TRUE(lb.push('\n'));
  TEST_ASSERT_EQUAL_STRING("normal line", lb.line());
  // Hand calc: strlen("normal line") = 11
  TEST_ASSERT_EQUAL_UINT32(11, (uint32_t)lb.length());
  // Overflows counter remains 1
  TEST_ASSERT_EQUAL_UINT32(1, lb.overflows());
}

// Spec §4: Multiple overflows increment overflows() counter
void test_linebuf_multiple_overflows() {
  feed::LineBuffer& lb = freshBuffer();

  // First overflow line
  for (size_t i = 0; i < 8192; ++i) {
    lb.push('1');
  }
  TEST_ASSERT_FALSE(lb.push('\n'));
  TEST_ASSERT_EQUAL_UINT32(1, lb.overflows());

  // Second overflow line
  for (size_t i = 0; i < 8195; ++i) {
    lb.push('2');
  }
  TEST_ASSERT_FALSE(lb.push('\n'));
  // Source: §4: each overflow line increments overflows() by one -> 2
  TEST_ASSERT_EQUAL_UINT32(2, lb.overflows());
}

static int runAllTests() {
  UNITY_BEGIN();
  RUN_TEST(test_linebuf_empty_line);
  RUN_TEST(test_linebuf_normal_line);
  RUN_TEST(test_linebuf_crlf_retained);
  RUN_TEST(test_linebuf_embedded_nul);
  RUN_TEST(test_linebuf_consecutive_lines);
  RUN_TEST(test_linebuf_max_line_accepted);
  RUN_TEST(test_linebuf_overflow_at_8192_bytes);
  RUN_TEST(test_linebuf_recovery_after_overflow);
  RUN_TEST(test_linebuf_multiple_overflows);
  return UNITY_END();
}

#ifdef ARDUINO
void setup() {
  delay(2000);
  runAllTests();
}

void loop() {}
#else
int main(int, char**) { return runAllTests(); }
#endif
