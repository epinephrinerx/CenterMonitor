#pragma once
#include <Arduino.h>
#include <Print.h>
#include "wifictl.h"

namespace wifiLink {
void begin();
void tick(uint32_t now);
bool set(const char* ssid, const char* pass, uint32_t now);
void enterPortal(uint32_t now);
void cancelPortal(uint32_t now);
bool portalSet(const char* ssid, const char* pass, uint32_t now);
enum class PortalResult : uint8_t { Ready, Connecting, Connected, Failed };
PortalResult portalResult();
const char* failureReason();
void forget(uint32_t now);
wifictl::State state();
const char* ssid();
const char* ip();
int rssi();
bool hasTcp();
void pollTcp(void (*dispatch)(Print&, const char*, size_t));
void replyTcp(const char* line);
}
