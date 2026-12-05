"""Original SYS/AI mock generators, sharing one serial port (115200 baud)."""
import argparse
import json
import math
import time

import serial

# SystemMonitor-ESP generators, copied without changes.
CPU_NAME = "AMD Ryzen 5 5500 6-Core Processo"
GPU_NAME = "NVIDIA GeForce RTX 3060"

# บรรทัดตัวอย่างในสัญญา ใช้กับ scenario fixed (แก้ t กับ ram_used_gb ตาม §9)
FIXED_LIVE = {
    "v": 2,
    "k": "live",
    "t": "",
    "uptime_s": 3725,
    "cpu": 37,
    "cpu_temp": 68,
    "cpu_clock_ghz": 4,
    "cpu_name": CPU_NAME,
    "gpu": 64,
    "gpu_temp": 71,
    "gpu_power_w": 152.4,
    "gpu_name": GPU_NAME,
    "vram_used_gb": 7.46,
    "vram_total_gb": 12,
    "ram_used_gb": 16.31,
    "ram_total_gb": 32,
    "fans": [{"label": "GPU 1", "rpm": 1650}, {"label": "GPU 2", "rpm": 1720}],
    "net_down": 12.35,
    "net_up": 1.5,
    "disk_read": 3,
    "disk_write": 0.5,
}

# ฟิลด์ที่สัญญาบอกว่าเป็น null ได้ (ใช้กับ scenario nulls)
NULLABLE_LIVE = (
    "uptime_s",
    "cpu_temp",
    "cpu_clock_ghz",
    "cpu_name",
    "gpu",
    "gpu_temp",
    "gpu_power_w",
    "gpu_name",
    "vram_used_gb",
    "vram_total_gb",
    "disk_read",
    "disk_write",
)

GPU_LIVE = ("gpu", "gpu_temp", "gpu_power_w", "gpu_name", "vram_used_gb", "vram_total_gb")


def num(x, decimals=2):
    """ปัดแล้วตัดจุดทศนิยมทิ้งถ้าลงตัว (สัญญาส่ง 4 ไม่ใช่ 4.00)"""
    r = round(x, decimals)
    return int(r) if r == int(r) else r


def wave(base, amp, t, period):
    return base + amp * math.sin(2.0 * math.pi * t / period)


def stamp(now):
    return time.strftime("%Y-%m-%dT%H:%M:%S", time.localtime(now))


def curves(scenario):
    """ช่วงค่า (base, amp, period) ของ cpu และอุณหภูมิตาม scenario"""
    if scenario == "hot":
        return (85.0, 15.0, 19.0), (87.5, 7.5, 26.0)
    if scenario == "idle":
        return (4.5, 3.5, 23.0), (42.5, 2.5, 37.0)
    return (30.0, 15.0, 17.0), (62.5, 7.5, 29.0)  # normal / fanless


FIXED_MOOD_OVERRIDES = {
    "chill": {"cpu": 5, "gpu": 3, "cpu_temp": 45, "gpu_temp": 40},
    "grinding": {"cpu": 85, "gpu": 40, "cpu_temp": 65, "gpu_temp": 60},
    "cooking": {"cpu": 50, "gpu": 50, "cpu_temp": 80, "gpu_temp": 70},
    "meltdown": {"cpu": 90, "gpu": 95, "cpu_temp": 92, "gpu_temp": 85},
}


def live_line(scenario, t, now):
    if scenario == "fixed" or scenario in FIXED_MOOD_OVERRIDES:
        line = dict(FIXED_LIVE)
        if scenario in FIXED_MOOD_OVERRIDES:
            line.update(FIXED_MOOD_OVERRIDES[scenario])
        line["t"] = stamp(now)
        return line

    (cpu_base, cpu_amp, cpu_period), (temp_base, temp_amp, temp_period) = curves(
        scenario
    )
    line = {
        "v": 2,
        "k": "live",
        "t": stamp(now),
        "uptime_s": 3725 + int(t),
        "cpu": int(round(wave(cpu_base, cpu_amp, t, cpu_period))),
        "cpu_temp": int(round(wave(temp_base, temp_amp, t, temp_period))),
        "cpu_clock_ghz": num(3.6 + 0.6 * math.sin(t / 7.0)),
        "cpu_name": CPU_NAME,
        "gpu": int(round(wave(35.0, 25.0, t, 21.0))),
        "gpu_temp": int(round(wave(60.0, 8.0, t, 31.0))),
        "gpu_power_w": num(100.0 + 60.0 * math.sin(t / 5.0), 1),
        "gpu_name": GPU_NAME,
        "vram_used_gb": num(5.0 + 2.0 * math.sin(t / 9.0)),
        "vram_total_gb": 12,
        "ram_used_gb": num(12.0 + 4.0 * math.sin(t / 11.0)),
        "ram_total_gb": 32,
        "fans": [
            {"label": "GPU 1", "rpm": int(1600 + 200 * math.sin(t / 6.0))},
            {"label": "GPU 2", "rpm": int(1700 + 250 * math.sin(t / 8.0))},
        ],
        "net_down": num(max(0.0, wave(6.0, 6.0, t, 13.0))),
        "net_up": num(max(0.0, wave(1.2, 1.2, t, 11.0))),
        "disk_read": num(max(0.0, wave(2.0, 2.0, t, 10.0))),
        "disk_write": num(max(0.0, wave(1.0, 1.0, t, 7.0))),
    }

    if scenario == "nulls":
        for key in NULLABLE_LIVE:
            line[key] = None
        line["fans"] = []
    elif scenario == "fanless":
        line["fans"] = []
        for key in GPU_LIVE:
            line[key] = None
    return line


def minute_line(scenario, now, elapsed):
    (cpu_base, cpu_amp, cpu_period), (temp_base, temp_amp, temp_period) = curves(
        scenario
    )
    t = elapsed

    def each(fn):
        return [fn(t - 59.0 + i) for i in range(60)]

    cpu = [int(round(v)) for v in each(lambda x: wave(cpu_base, cpu_amp, x, cpu_period))]
    ram = [int(round(v)) for v in each(lambda x: wave(62.0, 6.0, x, 41.0))]
    gpu = [int(round(v)) for v in each(lambda x: wave(35.0, 25.0, x, 21.0))]
    net_down = [num(max(0.0, v)) for v in each(lambda x: wave(6.0, 6.0, x, 13.0))]
    net_up = [num(max(0.0, v)) for v in each(lambda x: wave(1.2, 1.2, x, 11.0))]

    if scenario == "nulls":
        cpu_temp = [None] * 60
        gpu = [None] * 60
    else:
        cpu_temp = [
            int(round(v))
            for v in each(lambda x: wave(temp_base, temp_amp, x, temp_period))
        ]
        if scenario == "fanless":
            gpu = [None] * 60

    disks = [
        {
            "n": 0,
            "free_gb": 380.42,
            "read": [num(max(0.0, v)) for v in each(lambda x: wave(1.5, 1.5, x, 9.0))],
            "write": [num(max(0.0, v)) for v in each(lambda x: wave(0.8, 0.8, x, 6.0))],
        },
        {
            "n": 1,
            "free_gb": 149.56,
            "read": [num(max(0.0, v)) for v in each(lambda x: wave(0.4, 0.4, x, 8.0))],
            "write": [num(max(0.0, v)) for v in each(lambda x: wave(0.3, 0.3, x, 5.0))],
        },
    ]

    return {
        "v": 2,
        "k": "minute",
        "t": stamp(now),
        "interval_s": 1,
        "points": 60,
        "cpu": cpu,
        "cpu_temp": cpu_temp,
        "ram": ram,
        "ram_used_gb": num(12.0 + 4.0 * math.sin(t / 11.0)),
        "ram_total_gb": 32,
        "gpu": gpu,
        "net_down": net_down,
        "net_up": net_up,
        "disks": disks,
    }


# AIMonitor-ESP generator, copied without changes.
_UNSET = object()


def build_frame(tick: int, style=_UNSET, edge: bool = False) -> dict:
    now = int(time.time())
    tz = -time.timezone // 60 if time.localtime().tm_isdst == 0 else -time.altzone // 60

    def wave(base: float, amp: float, period: int) -> float:
        return round(max(0.0, base + amp * math.sin(tick * 2 * math.pi / period)), 1)

    frame = {
        "v": 1,
        "now": now,
        "tz": tz,
        "p": [
            {
                "id": "claude", "name": "Claude", "stale": False, "err": "",
                "w": [
                    # ชื่อตาม ClaudeQuotaParser: Session, Weekly (All models), Weekly <model> only
                    {"t": "Session", "pct": wave(60, 35, 20), "sev": 0, "reset": now + 2 * 3600 + 14 * 60, "lock": ""},
                    {"t": "Weekly", "pct": 38.0, "sev": 0, "reset": now + 3 * 86400 + 5 * 3600, "lock": ""},
                    {"t": "Weekly Fable", "pct": 81.0, "sev": 0, "reset": now + 3 * 86400 + 5 * 3600, "lock": ""},
                ],
            },
            {
                "id": "openai", "name": "OpenAI / Codex", "stale": True if edge else (tick % 12 >= 9), "err": "",
                "w": [
                    # ชื่อตาม CodexQuotaMapper: Session (primary), Weekly (secondary 7 วัน)
                    {"t": "Session", "pct": 12.0, "sev": 0, "reset": now + 4 * 3600 + 2 * 60, "lock": ""},
                    {"t": "Weekly", "pct": None, "sev": 0, "reset": 0, "lock": ""},
                ],
            },
            {
                "id": "agy", "name": "Gemini / AGY", "stale": False, "err": "agy.exe not found" if edge else "",
                "w": [] if edge else [
                    # ชื่อตาม AgyUsageMapper: "<กลุ่ม> · Session/Weekly" ส่งมาเป็น "<กลุ่ม> Session/Weekly"
                    {"t": "Gemini Session", "pct": 95.0, "sev": 3, "reset": now + 25 * 60, "lock": ""},
                    {"t": "Claude / GPT Session", "pct": 47.0, "sev": 0, "reset": now + 3 * 3600, "lock": ""},
                    {"t": "Gemini Weekly", "pct": 100.0, "sev": 3, "reset": now + 2 * 86400, "lock": "limit reached"},
                ],
            },
        ],
    }
    if style is not _UNSET:
        frame["style"] = style
    return frame


class ReplyReader:
    """Keep partial serial reads until a complete reply line arrives."""

    def __init__(self):
        self.pending = bytearray()
        self.ok = 0
        self.errors = 0

    def poll(self, port):
        waiting = port.in_waiting
        if waiting:
            self.pending.extend(port.read(waiting))
        while True:
            end = self.pending.find(b"\n")
            if end < 0:
                break
            line = bytes(self.pending[:end]).rstrip(b"\r")
            del self.pending[:end + 1]
            if line == b"ok":
                self.ok += 1
            elif line.startswith(b"err "):
                self.errors += 1

    def summary(self):
        print(f"replies: ok={self.ok} err={self.errors}", flush=True)

    def drain(self, port, seconds=0.5):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.poll(port)
            time.sleep(0.01)
        self.poll(port)


def send(port, obj, kind, tick):
    data = json.dumps(obj, separators=(",", ":")).encode("utf-8") + b"\n"
    port.write(data)
    print(f"[{tick:>5}] {kind:<6} {len(data):>5} bytes", flush=True)


def main():
    parser = argparse.ArgumentParser(description="Combined SYS/AI mock sender")
    parser.add_argument("--port", default="COM5")
    parser.add_argument("--source", choices=("sys", "ai", "both"), default="both")
    parser.add_argument(
        "--sys-scenario", default="normal",
        choices=("fixed", "normal", "hot", "idle", "nulls", "fanless",
                 "chill", "grinding", "cooking", "meltdown"),
    )
    parser.add_argument("--ai-scenario", choices=("normal", "edge"), default="normal")
    parser.add_argument("--style", choices=("gauge", "bar"), default=_UNSET)
    parser.add_argument("--once", action="store_true")
    parser.add_argument("--no-minute", action="store_true")
    args = parser.parse_args()

    port = serial.Serial()
    port.port = args.port
    port.baudrate = 115200
    port.timeout = 0
    port.dtr = False
    port.rts = False
    port.open()

    replies = ReplyReader()
    started = time.monotonic()
    wall_start = time.time()
    next_live = next_ai = started
    next_minute = started + 60
    next_summary = started + 30
    live_tick = ai_tick = 0
    use_sys = args.source in ("sys", "both")
    use_ai = args.source in ("ai", "both")
    try:
        while True:
            now = time.monotonic()
            wall_now = time.time()
            if use_sys and now >= next_live:
                send(port, live_line(args.sys_scenario, wall_now - wall_start,
                                     wall_now), "live", live_tick)
                live_tick += 1
                next_live += 1
            if use_sys and not args.no_minute and not args.once and now >= next_minute:
                send(port, minute_line(args.sys_scenario, wall_now,
                                       wall_now - wall_start), "minute", live_tick - 1)
                next_minute += 60
            if use_ai and now >= next_ai:
                frame = build_frame(ai_tick, style=args.style,
                                    edge=args.ai_scenario == "edge")
                send(port, frame, "ai", ai_tick)
                ai_tick += 1
                next_ai += 10
            replies.poll(port)
            if now >= next_summary:
                replies.summary()
                next_summary += 30
            if args.once:
                replies.drain(port)
                break
            # Poll replies between sends, retaining incomplete lines.
            time.sleep(0.01)
    except KeyboardInterrupt:
        pass
    finally:
        replies.poll(port)
        replies.summary()
        port.close()


if __name__ == "__main__":
    main()
