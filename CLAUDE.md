# Repository instructions for Claude Code

ใช้เอกสารเดียวกับเครื่องมืออื่นเพื่อป้องกันกฎขัดกัน:

- `docs/AI_WORKFLOW.md` — workflow, authority, handoff และ Definition of Done
- `docs/ARCHITECTURE.md` — system boundaries, dependency rules และ data flow
- `docs/TESTING.md` — commands และ verification policy

อ่านเฉพาะเอกสารที่เกี่ยวข้องกับงาน ไม่ต้องอ่านทุกไฟล์สำหรับการแก้ไขเล็กน้อย

กติกาหลัก:

- รักษา diff ให้เล็ก ตรง scope และสอดคล้องกับรูปแบบเดิม
- ตรวจ Git status/diff และรักษา uncommitted work ของผู้อื่น
- อย่าแก้ generated files โดยตรงหรือเพิ่ม dependency โดยไม่มีเหตุผล
- รัน targeted checks ก่อน แล้วขยายตามความเสี่ยงตาม `TESTING.md`
- อย่าอ้างว่า test ผ่านหากไม่ได้รันจริง
- ห้าม deploy, publish, ลบข้อมูล, เปลี่ยน production หรือเปิดเผย secrets โดยไม่มีคำสั่งชัดเจน
- เมื่อทำหน้าที่ reviewer อย่าแก้โค้ด ให้รายงานเฉพาะ findings ที่พิสูจน์ได้ พร้อมไฟล์/บรรทัด ผลกระทบ และวิธี reproduce
- เมื่อทำหน้าที่ Test Author ใช้หลักเดียวกับ reviewer: **ห้ามแก้โค้ด production เด็ดขาด** แก้ได้เฉพาะเทสต์ของตัวเอง · ห้ามอ่านโค้ดที่ implement แล้วก่อนเขียนเทสต์ · เมื่อเทสต์กับโค้ดขัดกัน ผู้ชี้ขาดคือ spec ไม่ใช่อย่างใดอย่างหนึ่ง (`AI_WORKFLOW.md` §5.6)
- เมื่อทำหน้าที่ Inspector: **รายงานอย่างเดียว ห้ามแก้ไฟล์ใด ๆ ทั้งโค้ด เทสต์ และ spec** · ขั้น A ตรวจ spec ก่อนเขียน (เห็น spec อย่างเดียว) · ขั้น B ตรวจเทสต์ + mutant ของตัวเอง · รายงานกลับ Coding Owner เสมอ เป็นผู้ตัดสิน (`AI_WORKFLOW.md` §5.7)
- เมื่อทำหน้าที่ Session หลัก (ประสานงาน): ส่งงาน ตรวจสถานะจริงจากหลักฐาน และรายงานตาม §5.9 · **ห้ามทำงานแทนบทบาทใด** และห้ามตัดสิน spec · ส่งต่อ findings ครบทุกข้อ (`AI_WORKFLOW.md` §5.10)
- เมื่อส่งมอบ ให้สรุปผล ไฟล์ที่เปลี่ยน คำสั่งที่รัน ผลลัพธ์ และความเสี่ยงที่เหลือ

เมื่อทำงานร่วมกับ coding agent ตัวอื่น ให้มี writing owner หนึ่งตัวต่อ task/branch (ระบุว่าเป็น Writing Owner 1, 2 หรือ 3 ตาม `AI_WORKFLOW.md` §1) และใช้ commit SHA หรือ diff พร้อม handoff contract ใน `AI_WORKFLOW.md`

