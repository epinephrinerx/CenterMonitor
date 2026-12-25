#pragma once

#include <TFT_eSPI.h>
#include <cstdint>

enum class Face : uint8_t { Small, Body, Title, Num, NumBig };

int16_t uiDrawString(TFT_eSPI& gfx, const char* s, int32_t x, int32_t y, Face f);
int16_t uiTextWidth(TFT_eSPI& gfx, const char* s, Face f);
int16_t uiFontHeight(TFT_eSPI& gfx, Face f);
int uiYOffset(TFT_eSPI& gfx, Face f);
void uiRelease(TFT_eSPI& gfx);
void uiResetFallbackLog();
