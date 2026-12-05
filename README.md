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

## Windows installer

Install Python 3.11+, PlatformIO, bridge dependencies (`pip install -r tools/bridge/requirements.txt`), and Inno Setup 6. Run `pwsh -File installer/build.ps1` using PowerShell 7 from the repository. It stops on errors and creates `installer/Output/CenterMonitor-Setup-<version>.exe`; the signed com0com archive is checked against the embedded SHA256 on every build.

Run the installer as administrator, choose the physical board port, and select the optional firmware flash task. Close SystemMonitor/AIMonitor serial apps using that port first. The finish page reports the actual virtual ports to configure in each monitor; collisions can move them beyond COM20/COM22. If Windows blocks the com0com driver, setup continues and reports that manual driver installation is required.

Right-click the tray icon for **Flash firmware…** or **Settings…** (including **Start with Windows**). Flash accepts the bundled firmware folder or a single application `.bin`; it does not erase NVS. A standalone `CenterMonitorBridge.exe --flash --port COM5` starts flashing and waits for you to close the result window. Uninstall removes only recorded virtual pairs whose names still match, removes startup registration and shared defaults, and preserves `%APPDATA%\CenterMonitor`. It removes com0com only if this installer installed it and no pairs remain.
