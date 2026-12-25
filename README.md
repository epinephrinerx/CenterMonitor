# CenterMonitor-ESP

Combined CYD firmware for SystemMonitor feed v2 and AIMonitor protocol v1. Boot opens the home menu; touch System or AI to view that monitor, or Center for the phase 1 placeholder. USB serial runs at 115200 baud.

Build: `pio run -e cyd2usb -j 12` · Native tests: `pio test -e native -j 12`.

Send synthetic data with `python tools/send_mock.py --port COM5 --source both`. The board uses GPL-3.0-or-later; see [LICENSE](LICENSE).

## PC bridge (local TCP)

The board has one USB serial port (or WiFi TCP), but SystemMonitor and AIMonitor both want it. `tools/bridge` shares it: each monitor connects to its own local TCP port and the bridge forwards their lines to the board, then routes the board's replies back to the right app. The protocol for the apps is in [docs/HOST_TCP_PROTOCOL.md](docs/HOST_TCP_PROTOCOL.md).

```
SystemMonitor -> TCP 127.0.0.1:7781 -+
                                     +-> bridge -> COM5 (CYD board)
AIMonitor     -> TCP 127.0.0.1:7782 -+
```

1. Point SystemMonitor at `127.0.0.1:7781` and AIMonitor at `127.0.0.1:7782` (plain TCP, loopback only). No virtual COM driver is needed.
2. By default the board port is **Auto** (the bridge finds the USB board automatically), or you can pick a fixed COM port or WiFi. Ports, the board and **Apps connect via** (`TCP` or the legacy `COM (com0com)` mode) can be changed in the Settings window (right-click the tray icon) and are saved to `%APPDATA%\CenterMonitor\bridge.json`.
3. Install dependencies and run from the repo root (Python 3.11+):

```
pip install -r tools/bridge/requirements.txt
python -m tools.bridge              # tray icon (use pythonw -m tools.bridge for no console)
python -m tools.bridge --no-tray    # console status every 10 s, Ctrl+C to quit
```

`--board`, `--sys` and `--ai` override the saved ports for that run only (`--board auto` enables auto-detection); `--sys` and `--ai` apply to the serial host mode only. Tests: `python -m pytest tools/bridge/tests -q`. A real board is not covered by the tests.

## Windows installer

Install Python 3.11+, PlatformIO, bridge dependencies (`pip install -r tools/bridge/requirements.txt`), and Inno Setup 6. Run `pwsh -File installer/build.ps1` using PowerShell 7 from the repository. It stops on errors and creates `installer/Output/CenterMonitor-Setup-<version>.exe`.

Run the installer as administrator, leave the board port on **Auto (detect)** (or choose a specific COM port), and select the optional firmware flash task. Close SystemMonitor/AIMonitor serial apps using that port first. The finish page reports the TCP endpoints for each monitor. Upgrading from 0.1.0 removes the old com0com pairs and, if the old installer installed it, com0com itself (best effort; failures are shown on the finish page).

Right-click the tray icon for **Flash firmware…** or **Settings…** (including **Start with Windows**). Flash accepts the bundled firmware folder or a single application `.bin`; it does not erase NVS. A standalone `CenterMonitorBridge.exe --flash --port COM5` starts flashing and waits for you to close the result window. Uninstall removes startup registration and shared defaults, cleans any leftover com0com from 0.1.0, and preserves `%APPDATA%\CenterMonitor`.

## Updates

The installed bridge checks GitHub for a newer release shortly after it starts and then every 24 hours. Use the tray menu's **Check for updates…** to check now, or **Update to X.Y.Z** when one is found. The installer is downloaded and its SHA-256 is verified against the release's `SHA256SUMS.txt` before it is started; the bridge then closes so setup can replace it. Turn automatic checks off with **Check for updates automatically** in Settings. The check contacts only `api.github.com`, `github.com` and GitHub's release file CDN (`*.githubusercontent.com`). A bridge run from source can check but does not install.

## Fonts

UI fonts are anti-aliased VLW headers generated from [Inter 4.1](https://github.com/rsms/inter/releases/tag/v4.1) (`assets/fonts/OFL.txt`, SIL Open Font License 1.1). Regenerate `src/fonts/*.h` from `tools/fonts/fonts.json` with:

```
uv run --no-project --python 3.12 --with-requirements tools/fonts/requirements.txt python tools/fonts/make_vlw.py --manifest tools/fonts/fonts.json --out src/fonts
```
