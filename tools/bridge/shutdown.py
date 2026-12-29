"""Deadline for quitting the whole program (PHASE13 §3, §11.4)."""
import threading

QUIT_DEADLINE_S = 4.0

# Set by Quit before it looks for a running flash; a flash checks it after taking its mutex.
# Each side raises its own flag first, so at least one of them sees the other (PHASE13 §11.15).
quitting = threading.Event()


def arm_quit_watchdog(on_timeout, deadline=QUIT_DEADLINE_S, timer_factory=threading.Timer):
    """เริ่มจับเวลาบน timer daemon คืนฟังก์ชัน cancel() · ครบเวลาเรียก on_timeout() ครั้งเดียว
    · cancel ก่อนครบ → ไม่เรียก · cancel ซ้ำได้"""
    timer = timer_factory(deadline, on_timeout)
    timer.daemon = True
    timer.start()
    return timer.cancel
