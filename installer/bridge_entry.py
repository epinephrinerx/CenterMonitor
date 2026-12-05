"""PyInstaller entry point for the bridge executable."""
from tools.bridge.__main__ import main

if __name__ == "__main__":
    raise SystemExit(main())
