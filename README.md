# CenterMonitor-ESP

Combined CYD firmware for SystemMonitor feed v2 and AIMonitor protocol v1. Boot opens the home menu; touch System or AI to view that monitor, or Center for the phase 1 placeholder. USB serial runs at 115200 baud.

Build: `pio run -e cyd2usb -j 12` · Native tests: `pio test -e native -j 12`.

Send synthetic data with `python tools/send_mock.py --port COM5 --source both`. The board uses GPL-3.0-or-later; see [LICENSE](LICENSE).
