import threading
import time

from PIL import Image, ImageDraw
import pystray

from .core import is_active, overall_color

_COLORS = {"red": "#d64545", "yellow": "#e2b93b", "green": "#3aa76d"}


def _icon_image(color):
    image = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
    ImageDraw.Draw(image).ellipse((5, 5, 59, 59), fill=_COLORS[color])
    return image


def _tcp_state(side):
    if side.get("error"):
        return "port in use" if "in use" in side["error"] else "error"
    if side.get("connected") is False:
        return "stopped"
    return "connected" if side.get("client") else "waiting"


def _side_text(name, side, now):
    label = "System" if name == "sys" else "AI"
    if side.get("mode") == "tcp":
        return f"{label}: TCP {side['port']} {_tcp_state(side)}"
    if not side["port"]:
        return f"{label}: off"
    return f"{label}: active" if is_active(side, now) else f"{label}: idle"


def _menu_row(label, side):
    if side.get("mode") == "tcp":
        return f"{label} TCP {side['port']}: {_tcp_state(side)}"
    if not side["port"]:
        return f"{label} —: off"
    if side["last_rx"] is None:
        detail = "no data"
    else:
        detail = f"{side['lines_in']} lines"
    return f"{label} {side['port']}: {detail}"


def run_tray(bridge, open_settings, quit_callback, open_flash=None):
    initial = bridge.status()
    first_color = overall_color(initial, time.monotonic())
    icon = pystray.Icon("CenterMonitor bridge", _icon_image(first_color), "CenterMonitor bridge")
    last_color = [first_color]
    stopping = threading.Event()
    last_rows = [None]

    def board_row(item):
        connected = bridge.status()["board_connected"]
        target = (bridge.config.get("board_host", "centermonitor.local") if bridge.config.get("board_mode") == "wifi"
                  else bridge.config.get('board', 'COM5'))
        return f"Board {target}: {'connected' if connected else 'disconnected'}"

    def sys_row(item):
        return _menu_row("System", bridge.status()["sys"])

    def ai_row(item):
        return _menu_row("AI", bridge.status()["ai"])

    def start_stop(icon, item):
        if bridge.status()["running"]:
            bridge.stop()
        else:
            bridge.start()

    def quit_app(icon, item):
        stopping.set()
        quit_callback()
        icon.stop()

    icon.menu = pystray.Menu(
        pystray.MenuItem(board_row, None, enabled=False),
        pystray.MenuItem(sys_row, None, enabled=False),
        pystray.MenuItem(ai_row, None, enabled=False),
        *([pystray.MenuItem("Flash firmware…", lambda i, item: open_flash())] if open_flash else []),
        pystray.MenuItem("Settings…", lambda i, item: open_settings()),
        pystray.MenuItem(lambda item: "Stop bridge" if bridge.status()["running"] else "Start bridge", start_stop),
        pystray.MenuItem("Quit", quit_app),
    )

    def setup(icon):
        icon.visible = True
        while not stopping.is_set():
            now = time.monotonic()
            status = bridge.status()
            color = overall_color(status, now)
            if color != last_color[0]:
                icon.icon = _icon_image(color)
                last_color[0] = color
            board = (bridge.config.get("board_host", "centermonitor.local") if bridge.config.get("board_mode") == "wifi"
                     else bridge.config.get("board", "COM5"))
            tip = (f"CenterMonitor bridge — Board: {board} "
                   f"{'ok' if status['board_connected'] else 'down'} · "
                   f"{_side_text('sys', status['sys'], now)} · "
                   f"{_side_text('ai', status['ai'], now)}")
            icon.title = tip[:127]
            rows = (board_row(None), sys_row(None), ai_row(None))
            if rows != last_rows[0]:
                last_rows[0] = rows
                try:
                    icon.update_menu()
                except Exception:
                    pass
            stopping.wait(1)

    icon.run(setup=setup)
