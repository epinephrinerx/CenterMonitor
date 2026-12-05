import argparse
import time

from . import config
from .core import Bridge, overall_color


def _parser():
    parser = argparse.ArgumentParser(description="CenterMonitor serial bridge")
    parser.add_argument("--board")
    parser.add_argument("--sys")
    parser.add_argument("--ai")
    parser.add_argument("--no-tray", action="store_true", help="run in console mode")
    return parser


def _describe(status):
    return (f"Bridge {'running' if status['running'] else 'stopped'} · "
            f"Board {'connected' if status['board_connected'] else 'disconnected'} · "
            f"System {status['sys']['lines_in']} lines · AI {status['ai']['lines_in']} lines")


def _validate(parser, cfg):
    if not cfg.get("board", "").strip():
        parser.error("board port cannot be blank")
    used = [v.strip().casefold() for v in (cfg["board"], cfg.get("sys", ""), cfg.get("ai", "")) if v.strip()]
    if len(used) != len(set(used)):
        parser.error("board, sys and ai ports must all be different")


def main(argv=None):
    parser = _parser()
    args = parser.parse_args(argv)
    file_cfg = config.load()
    cfg = dict(file_cfg)  # CLI overrides apply to this run only; never saved implicitly
    for key in ("board", "sys", "ai"):
        value = getattr(args, key)
        if value is not None:
            cfg[key] = value
    if cfg != file_cfg:
        _validate(parser, cfg)
    bridge = Bridge(cfg)
    bridge.start()
    if args.no_tray:
        try:
            while True:
                print(_describe(bridge.status()), flush=True)
                time.sleep(10)
        except KeyboardInterrupt:
            bridge.stop()
        return

    from .settings_ui import SettingsWindow
    from .tray import run_tray

    def save_settings(values):
        updated = dict(config.load())
        updated.update(values)
        bridge.reconfigure(updated)
        config.save(updated)

    settings = SettingsWindow(config.load, save_settings)
    try:
        run_tray(bridge, settings.show, bridge.stop)
    finally:
        bridge.stop()


if __name__ == "__main__":
    main()
