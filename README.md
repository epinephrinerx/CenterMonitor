# CenterMonitor-ESP

Combined CYD firmware for SystemMonitor feed v2 and AIMonitor protocol v1. Boot opens the home menu; touch System or AI to view that monitor, or Center for the phase 1 placeholder. USB serial runs at 115200 baud.

Build: `pio run -e cyd2usb -j 12` · Native tests: `pio test -e native -j 12`.

Send synthetic data with `python tools/send_mock.py --port COM5 --source both`. The board uses GPL-3.0-or-later; see [LICENSE](LICENSE).

## PC bridge (com0com)

The board has one USB serial port, but SystemMonitor and AIMonitor both want it. `tools/bridge` shares it: each monitor talks to its own virtual COM port and the bridge forwards their lines to the board, then routes the board's replies back to the right app.

```
SystemMonitor -> COM20 == com0com == COM21 -+
                                            +-> bridge -> COM5 (CYD board)
AIMonitor     -> COM22 == com0com == COM23 -+
```

1. Install [com0com](https://com0com.sourceforge.net/) (signed build) and create two pairs with its Setup tool: `COM20<->COM21` and `COM22<->COM23`.
2. Point SystemMonitor at **COM20** and AIMonitor at **COM22**. The bridge opens the other ends: **COM21** (System) and **COM23** (AI). The board is **COM5**. All values can be changed in the Settings window (right-click the tray icon) and are saved to `%APPDATA%\CenterMonitor\bridge.json`.
3. Install dependencies and run from the repo root (Python 3.11+):

```
pip install -r tools/bridge/requirements.txt
python -m tools.bridge              # tray icon (use pythonw -m tools.bridge for no console)
python -m tools.bridge --no-tray    # console status every 10 s, Ctrl+C to quit
```

`--board`, `--sys` and `--ai` override the saved ports for that run only. Tests: `python -m pytest tools/bridge/tests -q`. Real com0com pairs and a real board are not covered by the tests.
