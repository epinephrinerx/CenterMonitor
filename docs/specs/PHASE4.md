# PHASE 4 — WiFi (R-CM-005)

Spec นี้เป็นตัวชี้ขาดของเฟส 4 · อ้างอิง `Requirements.md` R-CM-005 · ต่อยอด PHASE1 (route/serial), PHASE2B/3 (bridge)

**กฎความลับ:** รหัสผ่าน WiFi ห้ามปรากฏบนจอ ใน log (`# …`), ในคำตอบของบอร์ด, ใน config ของ bridge หรือ log ของ bridge · เก็บเฉพาะ NVS ของบอร์ด

## 1. ไฟล์

| ไฟล์ | งาน |
|---|---|
| `lib/wifictl/wifictl.h/.cpp` (ใหม่, pure) | แยก/ตรวจคำสั่ง `cm` (§2), state machine การเชื่อมต่อและ portal (§4), hit test หน้า WiFi (§5) |
| `lib/route` | เพิ่ม `Kind::Cmd` (§2) |
| `lib/menu` | เพิ่ม `MenuHit::Wifi` (§5) |
| `src/wifi_link.*` (ใหม่) | WiFi STA, mDNS, TCP server, NVS `cmwifi` |
| `src/wifi_portal.*` (ใหม่) | captive portal (AP + DNS + web) |
| `src/wifi_view.*` (ใหม่) | หน้า WiFi และหน้าจอ Setup mode |
| `src/main.cpp` · `src/menu_view.*` | ช่องทางที่สอง, ปุ่ม WiFi, หน้าใหม่ |
| `tools/bridge/` | ปลายทางบอร์ดแบบ TCP, ส่วน WiFi ใน Settings, การจัดการคำตอบ `cm` (§6) |
| `test/test_wifictl/`, เพิ่มใน `test/test_route/`, `test/test_menu/`, `tools/bridge/tests/` (Test Author) | §2–§6 |

## 2. คำสั่งตั้งค่า (protocol `cm`)

- บรรทัด JSON ที่ถูกต้อง มีคีย์บนสุด `"cm"` และ**ไม่มี** `"k"` และ `"v"` → `route::Kind::Cmd` (ลำดับ: เช็ก Cmd หลัง Ping ก่อนกติกา JSON เดิม) · มี `k` หรือ `v` ด้วย → ตามกติกาเดิม
- รับคำสั่งเฉพาะจาก **USB serial** · มาทาง TCP → ตอบ `cm err usb_only`
- คำสั่ง (คำตอบลงท้าย `\n` ช่องทางเดียวกับคำสั่ง):

| คำสั่ง | ตอบทันที | ภายหลัง |
|---|---|---|
| `{"cm":"wifi_set","ssid":"<s>","pass":"<p>"}` | `cm wifi_set ok` หรือ `cm wifi_set err bad_args` | `cm wifi connected <ip>` หรือ `cm wifi failed <reason>` (reason: `no_ssid` · `auth` · `timeout`) ส่งไปทั้งสองช่องทาง |
| `{"cm":"wifi_status"}` | `cm wifi <state> ssid=<ssid> ip=<ip> rssi=<n>` (state: `unset` · `connecting` · `connected` · `failed` · `portal`; ค่าที่ไม่มีเป็น `-`) | — |
| `{"cm":"wifi_forget"}` | `cm wifi_forget ok` | — |
| อื่น ๆ / `cm` ไม่ใช่สตริง | `cm err unknown` | — |

- `wifi_set` ตรวจ: `ssid` สตริง 1–32 ไบต์ · `pass` สตริงว่าง (เครือข่ายเปิด) หรือ 8–63 ไบต์ · ไม่ใช่สตริง/ยาวผิด → `bad_args` ไม่บันทึก
- `ssid` ในคำตอบ: แทนช่องว่างด้วย `_` และตัดที่ 32 ไบต์ · ห้ามมีรหัสผ่านในคำตอบใด ๆ
- pure API: `wifictl::Cmd parseCmd(const char* line, size_t len, char* ssid, size_t ssidCap, char* pass, size_t passCap)` คืน `{Kind: Set|Status|Forget|Unknown|BadArgs}`

## 3. ช่องทาง TCP (firmware)

- NVS namespace `cmwifi` คีย์ `ssid`, `pass` · บูตแล้วมีค่า → ต่อเอง
- เชื่อม: timeout 20 s → `failed` · ล้มแล้วลองใหม่เองทุก 30 s (สถานะยังเป็น `failed` จนต่อได้) · หลุดหลังต่อได้ → `connecting` แล้วลองใหม่
- ต่อได้: mDNS `centermonitor` (`centermonitor.local`) + TCP server พอร์ต **7777** รับครั้งละ 1 การเชื่อมต่อ · มีการเชื่อมต่อใหม่ → ปิดตัวเก่า ใช้ตัวใหม่ · ต่อแล้วส่ง `hello sysmon-esp feed2` และ `hello aimonitor-cyd 1` ให้ client
- แต่ละช่องทางมี `feed::LineBuffer` ของตัวเอง · ทุกบรรทัดผ่าน dispatch เดิม (route, diag, AI, feed) โดย**คำตอบออกช่องทางที่บรรทัดนั้นเข้ามา** (`Print&` ส่งเข้า dispatch แทน `Serial` ตรง ๆ) · บรรทัดที่ไม่ได้ตอบคำสั่ง (`# log`, `rotation N`) ออก Serial อย่างเดียว · บรรทัด AI > 4095 ไบต์ทาง TCP → `err too_long` เหมือน serial
- เขียน TCP ไม่บล็อกนาน: client เขียนไม่ได้ภายใน 200 ms → ปิด client
- ไม่มีการยืนยันตัวตนหรือเข้ารหัส (ตาม R-CM-005 "ไม่รวม")

## 4. Captive portal

- เข้าจากปุ่ม `Setup mode` หน้า WiFi · AP `CenterMonitor-Setup` WPA2 รหัส 8 หลักสุ่มใหม่ทุกครั้ง (แสดงบนจอ — รหัส AP ไม่ใช่รหัส WiFi บ้าน) · DNS ตอบทุกชื่อเป็น 192.168.4.1 · web server หน้าเดียว: รายการ SSID ที่สแกนได้ + ช่องพิมพ์ SSID เอง + ช่องรหัส (`type=password`) + ปุ่ม Save
- Save → ตรวจตามกติกา `wifi_set` → บันทึก → ต่อ (AP+STA) → หน้าผล "Connected <ip>" หรือ "Failed: <reason>" (ไม่ echo รหัส) · สำเร็จ → ปิด AP หลัง 10 s แล้วกลับหน้า WiFi
- ครบ **5 นาที** นับจากเข้าโหมดโดยไม่สำเร็จ หรือกด `Cancel` บนจอ → ปิด AP กลับสถานะเดิม (ค่าเดิมใน NVS ไม่เปลี่ยน)
- ระหว่าง portal TCP server ปิด · USB ยังทำงานปกติ
- pure: state machine `wifictl::Link` (ตาราง state × event → state, timeout 20 s/30 s/5 min/10 s) ให้เทสต์ native ได้

## 5. หน้าบนบอร์ด

- **เมนู:** ปุ่ม WiFi (ไอคอนคลื่นเวกเตอร์) ที่ `themeBtnX(screenW)` ขนาด `BTN_W×BTN_H` ที่ `BTN_Y` · `menuHit` คืน `MenuHit::Wifi` เมื่อ `headerHit(x,y,w) == HIT_THEME` (พื้นที่เดียวกับปุ่ม theme ของ AI) · ปุ่มอื่นไม่เปลี่ยน
- **หน้า WiFi:** header เหมือน Center (Home, `WiFi`, นาฬิกา, ⟳) · เนื้อหาฟอนต์ 2 เริ่ม y 36 บรรทัดละ 22 px: `Status` (Not set / Connecting / Connected / Failed / Setup mode) · `SSID` · `IP` · `Signal <rssi> dBm` · `Data` (`USB`, `WiFi`, `USB+WiFi`, `none` — ช่องทางที่ได้รับบรรทัดภายใน 10 s)
  - ปุ่มล่าง: `Setup mode` x 8–155, y 190–232 · `Forget WiFi` x 164–311, y 190–232 (slack 3 px แบบเมนู) · Forget แตะครั้งแรก → ปุ่มเปลี่ยนเป็น `Tap again` 5 s · แตะซ้ำภายใน 5 s → ลบ NVS ตัดการเชื่อมต่อ สถานะ `Not set`
  - pure hit test: `wifictl::PageHit pageHit(int x, int y)` → `None|Setup|Forget`
- **หน้า Setup mode:** `Join WiFi: CenterMonitor-Setup` · `Password: <8 หลัก>` · `Open http://192.168.4.1` · นับถอยหลัง `m:ss` · ปุ่ม `Cancel` (x 8–311, y 190–232)
- ทุกหน้า data ยังรับต่อ (เหมือนเดิม) · วาดแบบไม่กระพริบ

## 6. Bridge

- config เพิ่ม `board_mode` (`"usb"` ค่าเริ่ม | `"wifi"`), `board_host` (`"centermonitor.local"`), `board_tcp_port` (7777) · ไม่มีรหัสผ่าน
- `board_mode == "wifi"` → ปลายทางบอร์ดเป็น TCP socket ที่มีอินเทอร์เฟซเดียวกับ serial port ที่ core ใช้ (open/read/write/close, timeout เดียวกัน) · ต่อไม่ได้/หลุด → ต่อใหม่ทุก `reconnect_interval` เหมือน serial · Flash ทำได้เฉพาะ USB
- `route_reply`: บรรทัดขึ้นต้น `cm ` → `"bridge"` (ไม่ส่งไป sys/ai) แล้วส่งให้ callback `on_cmd_reply(line)` ของ Bridge · กติกาอื่นเหมือนเดิม
- `Bridge.send_cmd(obj) -> bool`: ส่ง JSON หนึ่งบรรทัดไปบอร์ด (เฉพาะโหมด usb และบอร์ดต่ออยู่) · ไม่ log เนื้อหา
- **Settings ส่วน WiFi:** ปลายทางบอร์ด USB/WiFi (+ host, port) · ส่วนตั้ง WiFi บอร์ด: SSID (combobox จาก `netsh wlan show networks` — ล้ม/ว่างได้ พิมพ์เองได้) + รหัส (ซ่อนด้วย `*`) + ปุ่ม `Send to board` (ใช้ได้เมื่อโหมด usb และบอร์ดต่ออยู่) → `send_cmd(wifi_set)` → รอ `cm wifi connected|failed` สูงสุด 30 s แสดงผล · ปุ่ม `Board status` → `wifi_status` · ล้างช่องรหัสหลังส่ง
- tray tooltip/เมนูแสดงปลายทาง `Board: COM5` หรือ `Board: centermonitor.local`

## 7. Definition of Done

build ผ่าน ไม่มี warning รายงาน RAM/Flash % · native + pytest ผ่าน (TCP server จำลองใน pytest) · บนบอร์ดตามเกณฑ์ R-CM-005 (ผู้ใช้ตรวจ)

## 11. คำตัดสิน Coding Owner

หลัง Inspector ขั้น A (13 ข้อ) — ข้อในส่วนนี้ชนะ §1–§7

1. ห้ามบล็อก `loop()`: สแกน async (`scanNetworks(true)`), เชื่อม STA แบบไม่รอ ขับด้วย `wifictl::Link` · `POST /save` ตรวจค่าแล้วตอบหน้า "Connecting…" ทันที (หน้า refresh ไป `/status` ทุก 2 s) · ยอมรับว่าโทรศัพท์อาจหลุดจาก AP ตอน STA เปลี่ยน channel — ผลแสดงบนจอบอร์ดด้วยเสมอ
2. **ค่าใน NVS เปลี่ยนเมื่อเชื่อมสำเร็จเท่านั้น** ทั้งทาง portal และ USB `wifi_set` (ทดลองด้วยค่าใน RAM ก่อน) · ล้ม → ค่าเดิมยังอยู่ และกลับไปต่อค่าเดิม (ถ้ามี) · `cm wifi_set ok` = รับคำสั่งแล้ว ไม่ใช่บันทึกแล้ว
3. TCP: รับ client ใหม่ด้วย `server.hasClient()` + `server.accept()` แล้วปิดตัวเก่า · กำหนดเวลาเขียน 200 ms ด้วย `SO_SNDTIMEO` (ไม่ใช้ `setTimeout` ที่เป็นวินาที) · `setNoDelay(true)`
4. Bridge TCP: `connect_timeout` 3 s (รวม resolve ชื่อ) แยกจาก read timeout · เปิด TCP keepalive (idle 5 s, interval 2 s, count 3) · `recv()==b""` = หลุด → ปิดแล้วต่อใหม่ · read timeout = ไม่มีข้อมูล (ไม่ใช่หลุด) · ไม่ได้รับไบต์ใดเลย 120 s ในโหมด wifi → ถือว่าหลุด ต่อใหม่
5. `wifictl::Link` (เวลาใช้ผลต่าง unsigned ของ millis):
   - `unset` —set→ `connecting` · `connecting` —ok→ `connected` · `connecting` —20 s/err→ `failed`
   - `failed` —30 s นับจากเข้าสถานะ failed→ `connecting` (ใช้ค่าใน NVS) · `connected` —หลุด→ `connecting` (20 s → `failed` ตามปกติ)
   - `wifi_set` ได้ในทุกสถานะยกเว้น `portal` (ตอบ `cm wifi_set err busy`) · `wifi_forget` ทุกสถานะ (ใน `portal` = ปิด portal ด้วย) → `unset`
   - `portal` ออก (Cancel/timeout/สำเร็จ) → มีค่าใน NVS ? `connecting` : `unset`
   - ผลภายหลังของ `wifi_set` (`cm wifi connected|failed`) ส่งครั้งเดียวต่อคำสั่ง · การต่อใหม่เองไม่ส่ง `cm` ใด ๆ
6. ความลับ: `/save` เป็น `POST` เท่านั้น ช่องรหัส `autocomplete="off"` ไม่เติมค่าเดิม · ห้าม log บรรทัด `cm` ดิบในทุกเส้นทาง (firmware และ bridge) — log ได้เฉพาะชนิดคำสั่ง · รหัส AP ใช้ `esp_random()`
7. ทุก path ที่ไม่รู้จักตอบ `302` ไป `http://192.168.4.1/` (ครอบ `/generate_204`, `/hotspot-detect.html`, `/connecttest.txt`, `/ncsi.txt`) · ออกจาก portal: `web.stop()`, `dns.stop()`, `softAPdisconnect(true)`, `WiFi.mode(WIFI_STA)` (หรือ `WIFI_OFF` ถ้า `unset`)
8. `WiFi.setAutoReconnect(false)` · `WiFi.setSleep(false)` · เหตุผลล้มจาก disconnect reason: `NO_AP_FOUND` → `no_ssid` · `AUTH_*`/`4WAY_HANDSHAKE_TIMEOUT`/`HANDSHAKE_TIMEOUT` → `auth` · อื่น/หมดเวลา → `timeout` · event callback แค่เก็บค่าลงตัวแปร atomic/volatile แล้ว `loop()` อ่านไปป้อน `Link` · เริ่ม mDNS ใหม่ทุกครั้งที่ได้ IP
9. Bridge UI: `Send to board`/`Board status`/`netsh` ทำใน worker thread (UI อัปเดตผ่าน queue ที่ thread ของหน้าต่าง poll) · หยุดรอทันทีเมื่อได้ `cm wifi_set err …`, `cm err …` หรือบอร์ดหลุด · `send_cmd` ใช้ lock เดียวกับการเขียนบอร์ด · netsh decode ด้วย code page ของ console (`locale.getpreferredencoding()`), ล้ม → รายการว่าง · โหมด wifi: ปุ่ม WiFi setup และ Flash ปิดใช้ พร้อมข้อความ "USB only"
10. ถ้า flash เกิน 90% ของ app partition อนุญาตเปลี่ยน `board_build.partitions = huge_app.csv` (ไม่มี OTA ตาม R-CM-005) · ต้องปรับ offset/size ใน manifest และ `load_manifest` ของเฟส 3 ให้ตรง (บันทึกในรายงาน) · HTML ของ portal เก็บเป็น `PROGMEM`
11. หน้า Setup mode ไม่มี header มีแต่ `Cancel` · pure `wifictl::SetupHit setupHit(int x, int y)` → `None|Cancel` · Forget ในสถานะ `unset` ไม่ทำอะไร · แตะ Setup ระหว่างรอ `Tap again` → ยกเลิกการรอยืนยันแล้วเข้า Setup
12. `Kind::Cmd` ต้องเป็น JSON object · ความยาวบรรทัด ≥ 4096 ไบต์ทาง serial/TCP → `cm err too_long` (สำหรับบรรทัดที่ขึ้นต้น `{"cm"`) · `wifi_set` ไม่มี `pass` = ว่าง (เครือข่ายเปิด) · ssid หรือ pass มีอักขระ < 0x20 → `bad_args` · cap ไม่พอ → `bad_args` · bridge: `route_reply` เทียบ `b"cm "` หลัง strip แบบ PHASE2B · `board_mode` ไม่ถูกต้อง → `"usb"`, `board_tcp_port` นอก 1–65535 → 7777
13. `Data` นับเฉพาะบรรทัด Feed และ Ai · "ไม่มี warning" นับเฉพาะไฟล์ใน `src/` และ `lib/`
14. API ที่ยืนยัน (ตามเทสต์ของ Test Author) — namespace `wifictl` ใน `lib/wifictl/wifictl.h`:
    - `enum class Kind {Set, Status, Forget, Unknown, BadArgs}` · `struct Cmd { Kind kind; }` · `Cmd parseCmd(const char*, size_t, char* ssid, size_t ssidCap, char* pass, size_t passCap)` — cap รวม NUL (ssid 33, pass 64)
    - `enum class State {Unset, Connecting, Connected, Failed, Portal}` · `enum class Result {None, Connected, Failed}`
    - `class Link`: `state()`, `begin(bool hasStored, uint32_t now)` (มีค่า → Connecting เงียบ), `bool set(now)` (false เมื่ออยู่ Portal), `connected(now)`, `error(now)`, `lost(now)`, `forget(now)`, `enterPortal(now, bool hasStored)`, `cancelPortal(now)`, `portalSucceeded(now)` (AP ปิดหลัง 10 s แล้ว state เป็น Connected — ข้อนี้แทน §11.5 กรณี "สำเร็จ"), `tick(now)`, `Result takeResult()` (คืนผลของ `wifi_set` ครั้งเดียว)
    - `enum class PageHit {None, Setup, Forget}` · `PageHit pageHit(int x, int y)` · `enum class SetupHit {None, Cancel}` · `SetupHit setupHit(int x, int y)`
    - Bridge: `Bridge.on_cmd_reply` เป็น attribute callable (รับ bytes) exception ใน callback ไม่ทำให้ bridge ตาย · `send_cmd(obj)` เขียน `json.dumps(obj) + "\n"` ใต้ `_board_write_lock` · โหมด wifi กำหนดผ่าน config เท่านั้น และห้ามเปิด serial board · ต่อไม่ได้ → `status()["board_error"]` มีค่า `board_connected` False · config ที่บันทึกห้ามมีคีย์ที่มีคำว่า `pass`
    - 120 s no-data: ค่าคงที่ `NO_DATA_TIMEOUT` ระดับ module ใน `core.py` (เทสต์ monkeypatch ได้)
15. (หลังรีวิวโค้ด) **ยกเลิกกติกา 120 s no-data ใน §11.4 และ `NO_DATA_TIMEOUT` ใน §11.14** — firmware ไม่ตอบบรรทัด Feed จึงเงียบได้ตามปกติ · ตรวจบอร์ดหลุดด้วย TCP keepalive (§11.4) และ EOF/ข้อผิดพลาดเท่านั้น
16. สถานะเชื่อมต่อของ firmware ยึด event `GOT_IP`/`DISCONNECTED` ของตัวเอง (มี attempt generation) ไม่ใช้ `WiFi.isConnected()` เป็นตัวกรอง · `failed` โดยไม่มีค่าใน NVS → ไม่ลองใหม่ (คง `failed` วิทยุ `WIFI_OFF`) · resolve+connect ของ bridge ต้องหยุดได้เมื่อ `stop()` และรวมเวลาไม่เกิน `CONNECT_TIMEOUT` · `reconfigure()` ต้องไม่ทิ้ง bridge ไว้ในสถานะหยุด · เขียน TCP ใช้ timeout 2 s (`BOARD_WRITE_TIMEOUT`) แยกจาก read timeout
17. portal: `web.enableDelay(false)` · ยอมรับว่า `handleClient()` อาจบล็อกได้ไม่เกินราว 5 s เมื่อโทรศัพท์ค้างกลางคำขอ (ข้อจำกัดของ WebServer)
