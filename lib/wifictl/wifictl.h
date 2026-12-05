#pragma once
#include <stddef.h>
#include <stdint.h>

namespace wifictl {
enum class Kind : uint8_t { Set, Status, Forget, Unknown, BadArgs };
struct Cmd { Kind kind; };
Cmd parseCmd(const char* line, size_t len, char* ssid, size_t ssidCap,
             char* pass, size_t passCap);

enum class State : uint8_t { Unset, Connecting, Connected, Failed, Portal };
enum class Result : uint8_t { None, Connected, Failed };
class Link {
 public:
  State state() const { return state_; }
  void begin(bool hasStored, uint32_t now);
  bool set(uint32_t now);
  void connected(uint32_t now);
  void error(uint32_t now);
  void lost(uint32_t now);
  void forget(uint32_t now);
  void enterPortal(uint32_t now, bool hasStored);
  void cancelPortal(uint32_t now);
  void portalSucceeded(uint32_t now);
  void tick(uint32_t now);
  Result takeResult();
 private:
  State state_ = State::Unset;
  Result result_ = Result::None;
  uint32_t since_ = 0;
  bool stored_ = false, resultPending_ = false, portalSuccess_ = false;
};

enum class PageHit : uint8_t { None, Setup, Forget };
PageHit pageHit(int x, int y);
enum class SetupHit : uint8_t { None, Cancel };
SetupHit setupHit(int x, int y);
}
