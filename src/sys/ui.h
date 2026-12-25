#pragma once
#include <stdint.h>
#include <TFT_eSPI.h>

#include "diag.h"
#include "feed.h"
#include "fmt.h"   // feed::Link

namespace sysv {
// Screen layout of phase 1 (R-ESP-001 §6). Every area owns a sprite; this
// module paces its own redraws from uiTick(). main.cpp feeds it data.

void uiBegin();                                  // initialize state only; no sprites, no TFT writes (§11 rule 16)
void uiEnter();                                  // allocate all sprites when the SYS screen is shown
void uiEnterPet();                               // pet sprite only (Center screen)
void uiLeave();                                  // free every sprite; data keeps updating
void uiTick(uint32_t nowMs);                     // paced redraws; call every loop
void uiOnLive(const feed::Live& live);           // status + header refresh
void uiOnLink(feed::Link link);                  // status refresh when the link changes
void uiSetClock(int64_t epoch, bool valid);      // wall clock shown in header/footer/message
void uiRotationChanged();                        // redraw everything on the next uiTick after a rotation
// §6.1a rotate button hit rect (R-ESP-004). x and y are in the current
// rotation's screen coordinates, as produced by main.cpp's touchPoint().
bool uiHitRotateButton(int x, int y);
bool uiHitWifiButton(int x, int y);  // ปุ่มไม่วาดในหน้า Diag: ผู้เรียกไม่ใช้ตอน uiIsDiag()

// Diagnostic page (R-ESP-003 §5).
void uiSetDiagSource(const feed::Diag* d);
void uiToggleDiag();
void uiDiagNextSubPage();
bool uiIsDiag();
bool uiHitFooter(int x, int y);
bool uiHitDiagPage(int x, int y);

// Pet sprite 160x140 for the Center screen; nullptr when it could not be allocated.
TFT_eSprite* uiPetSprite();
}  // namespace sysv
