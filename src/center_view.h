// หน้า Center (R-CM-002, spec เฟส 2A §3, §11 และเฟส 10): pet, alert, SystemMonitor, AIMonitor
#pragma once
#include <stdint.h>

#include "ai/model.h"
#include "alert.h"
#include "feed.h"
#include "menu_logic.h"

struct CenterIn {
  const feed::Live* live;    // nullptr = ยังไม่เคยได้รับ
  Src sys;
  const aiv::Snapshot* snap;  // nullptr = ยังไม่เคยได้รับ
  Src ai;
  uint32_t now;
  const alert::Item* alerts;
  uint8_t alertCount;
  alert::Led led;
  uint8_t theme;  // 0–3 (center_logic)
  const char* date;  // บรรทัดล่างสุด
};

void centerEnter();  // จอง sprite โลโก้ 14x14
void centerLeave();  // คืน sprite
// เรียกทุกรอบ loop: full = วาดใหม่ทั้งหน้า (เข้าหน้า/หมุนจอ) ไม่เช่นนั้นวาดเฉพาะช่องที่เปลี่ยน
void centerDraw(const CenterIn& in, const char* clockText, bool full);
