#pragma once
#include <stddef.h>
#include <stdint.h>

namespace route {
enum class Kind : uint8_t { Empty, Ping, Feed, Ai };
Kind classify(const char* line, size_t len);
}
