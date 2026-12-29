#pragma once
#include <stdint.h>
#include <stddef.h>
#include "feed.h"
#include "fmt.h"

namespace pet {

enum class Mood : uint8_t { Waiting, Asleep, Chill, Vibing, Grinding, Cooking, Meltdown };

constexpr int32_t AURA_START = 1000;      // when NVS has no value
constexpr int32_t AURA_MIN = 0;
constexpr int32_t AURA_MAX = 999999;
constexpr uint32_t AURA_STEP_MS = 10000;  // one AURA step per 10 s of Ok link
constexpr uint32_t MOOD_HOLD_MS = 5000;   // hysteresis, §3.2
constexpr uint32_t PAGE_MS = 30000;       // auto page advance
constexpr uint32_t SAVE_MS = 60000;       // NVS write spacing
constexpr size_t MSG_LEN = 128;

// Drawing size as num/den: {1,1} is full size. num or den <= 0 (a zero-initialised Scale) is {1,1}.
struct Scale { int num; int den; };
int32_t scaled(int32_t v, Scale k);       // rounds half away from zero: scaled(-v) == -scaled(v)

const char* moodWord(Mood m);             // §3.1 table, lower case
Mood rawMood(const feed::Live* live, feed::Link link);   // §3.1, no hysteresis
int32_t auraDelta(Mood m);                // §3.3
int level(int32_t aura);                  // §3.4
const char* rank(int32_t aura);           // §3.4
uint8_t pageCount(Mood m);                // number of templates for m, §4.2
const char* templateFor(Mood m, uint8_t index);          // index 0-based; nullptr when out of range
// Render `tpl` with values from `live` (§4.1). live == nullptr → every token renders "--".
// Writes at most cap bytes incl. NUL, truncating at a byte boundary. cap 0 → writes nothing.
void render(const char* tpl, const feed::Live* live, char* out, size_t cap);

class Engine {
 public:
  void begin(int32_t aura, uint32_t nowMs);   // aura is clamped to [AURA_MIN, AURA_MAX]
  void tick(const feed::Live* live, feed::Link link, uint32_t nowMs);
  void tap();                                  // §3.5

  Mood mood() const;
  int32_t aura() const;
  const char* message() const;    // never nullptr; "" before the first tick
  uint8_t page() const;           // 1-based; 0 before the first tick
  uint8_t pages() const;          // pageCount(mood()); 0 before the first tick
  int32_t lastDelta() const;      // last non-zero AURA change, 0 if none yet
  // The engine keeps its own copy (a feed::Live member) of the last non-null `live` passed to tick().
  // It never keeps the pointer. Rendering in tick() and tap() uses that copy (§3.5).
  uint32_t lastDeltaMs() const;   // nowMs of the tick that applied lastDelta
  bool needsSave(uint32_t nowMs) const;   // §3.6
  void markSaved(uint32_t nowMs);

 private:
  void renderCurrent();

  int32_t aura_ = AURA_START;
  int32_t savedAura_ = AURA_START;
  uint32_t lastSaveMs_ = 0;

  Mood mood_ = Mood::Waiting;
  Mood candidate_ = Mood::Waiting;
  bool hasCandidate_ = false;
  uint32_t candidateMs_ = 0;

  bool hasTicked_ = false;
  uint32_t lastTickMs_ = 0;
  bool lastTickOk_ = false;
  uint32_t okTimeMs_ = 0;

  int32_t lastDelta_ = 0;
  uint32_t lastDeltaMs_ = 0;

  uint8_t page_ = 0;
  uint32_t pageMs_ = 0;
  bool tapPending_ = false;

  feed::Live liveCopy_{};
  bool hasLive_ = false;
  char message_[MSG_LEN] = "";
};

}  // namespace pet
