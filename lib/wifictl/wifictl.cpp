#include "wifictl.h"
#include <ArduinoJson.h>
#include <cstring>

namespace wifictl {
Cmd parseCmd(const char* line, size_t len, char* ssid, size_t ssidCap,
             char* pass, size_t passCap) {
  if (ssid && ssidCap) ssid[0] = 0;
  if (pass && passCap) pass[0] = 0;
  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, line, len);
  if (error) {
    // A recognized wifi_set with truncated/invalid arguments must never become Set.
    JsonVariantConst partialCommand = doc["cm"];
    return {partialCommand.as<JsonString>() == JsonString("wifi_set") ? Kind::BadArgs : Kind::Unknown};
  }
  if (!doc.is<JsonObject>()) return {Kind::Unknown};
  JsonVariantConst cv = doc["cm"];
  if (!cv.is<const char*>()) return {Kind::Unknown};
  const char* command = cv.as<const char*>();
  if (cv.as<JsonString>().size() != strlen(command)) return {Kind::Unknown};
  if (!strcmp(command, "wifi_status")) return {Kind::Status};
  if (!strcmp(command, "wifi_forget")) return {Kind::Forget};
  if (strcmp(command, "wifi_set")) return {Kind::Unknown};
  JsonVariantConst sv = doc["ssid"], pv = doc["pass"];
  if (!sv.is<const char*>() || (pv.isNull() && !pv.isUnbound()) ||
      (!pv.isNull() && !pv.is<const char*>())) return {Kind::BadArgs};
  const JsonString decodedSsid = sv.as<JsonString>();
  const JsonString decodedPass = pv.isNull() ? JsonString("") : pv.as<JsonString>();
  const char* s = decodedSsid.c_str();
  const char* p = decodedPass.c_str();
  const size_t sn = decodedSsid.size(), pn = decodedPass.size();
  if (sn < 1 || sn > 32 || (pn != 0 && (pn < 8 || pn > 63)) ||
      !ssid || !pass || ssidCap < sn + 1 || passCap < pn + 1) return {Kind::BadArgs};
  for (size_t i = 0; i < sn; ++i) if ((unsigned char)s[i] < 0x20) return {Kind::BadArgs};
  for (size_t i = 0; i < pn; ++i) if ((unsigned char)p[i] < 0x20) return {Kind::BadArgs};
  memcpy(ssid, s, sn); ssid[sn] = 0;
  memcpy(pass, p, pn); pass[pn] = 0;
  return {Kind::Set};
}

void Link::begin(bool hasStored, uint32_t now) {
  stored_ = hasStored; resultPending_ = portalSuccess_ = false;
  result_ = Result::None;
  since_ = now; state_ = hasStored ? State::Connecting : State::Unset;
}
bool Link::set(uint32_t now) {
  if (state_ == State::Portal) return false;
  state_ = State::Connecting; since_ = now;
  resultPending_ = true; result_ = Result::None; portalSuccess_ = false;
  return true;
}
void Link::connected(uint32_t now) {
  state_ = State::Connected; since_ = now; stored_ = true;
  if (resultPending_) { result_ = Result::Connected; resultPending_ = false; }
}
void Link::error(uint32_t now) {
  state_ = State::Failed; since_ = now;
  if (resultPending_) { result_ = Result::Failed; resultPending_ = false; }
}
void Link::lost(uint32_t now) { state_ = State::Connecting; since_ = now; }
void Link::forget(uint32_t now) {
  state_ = State::Unset; since_ = now; stored_ = false;
  resultPending_ = portalSuccess_ = false; result_ = Result::None;
}
void Link::enterPortal(uint32_t now, bool hasStored) {
  state_ = State::Portal; since_ = now; stored_ = hasStored;
  resultPending_ = portalSuccess_ = false; result_ = Result::None;
}
void Link::cancelPortal(uint32_t now) {
  if (state_ != State::Portal) return;
  state_ = stored_ ? State::Connecting : State::Unset; since_ = now;
}
void Link::portalSucceeded(uint32_t now) {
  if (state_ != State::Portal) return;
  stored_ = true; portalSuccess_ = true; since_ = now;
}
void Link::tick(uint32_t now) {
  if (state_ == State::Connecting && (uint32_t)(now - since_) > 20000) error(now);
  else if (state_ == State::Failed && stored_ && (uint32_t)(now - since_) > 30000) {
    state_ = State::Connecting; since_ = now;
  } else if (state_ == State::Portal) {
    if (portalSuccess_ && (uint32_t)(now - since_) > 10000) {
      state_ = State::Connected; portalSuccess_ = false;
    } else if (!portalSuccess_ && (uint32_t)(now - since_) > 300000) cancelPortal(now);
  }
}
Result Link::takeResult() { Result r = result_; result_ = Result::None; return r; }

PageHit pageHit(int x, int y) {
  if (x >= 5 && x <= 158 && y >= 187 && y <= 235) return PageHit::Setup;
  if (x >= 161 && x <= 314 && y >= 187 && y <= 235) return PageHit::Forget;
  return PageHit::None;
}
SetupHit setupHit(int x, int y) {
  return x >= 5 && x <= 314 && y >= 187 && y <= 235 ? SetupHit::Cancel : SetupHit::None;
}
}
