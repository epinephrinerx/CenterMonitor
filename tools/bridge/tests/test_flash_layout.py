"""R-CM-004 layout regression, docs/specs/PHASE3.md line 49."""

import gc
import sys
from types import SimpleNamespace

import pytest


def _children(parent):
    for child in parent.winfo_children():
        yield child
        yield from _children(child)


def _visible(widget):
    assert widget.winfo_viewable(), (
        widget, widget.winfo_geometry(), widget.winfo_toplevel().geometry()
    )
    x, y = widget.winfo_rootx(), widget.winfo_rooty()
    parent = widget.master
    top = widget.winfo_toplevel()
    while parent is not None:
        dx = x - parent.winfo_rootx()
        dy = y - parent.winfo_rooty()
        assert 0 <= dx <= parent.winfo_width() - widget.winfo_width(), widget
        assert 0 <= dy <= parent.winfo_height() - widget.winfo_height(), widget
        if parent is top:
            break                     # the hidden UiThread root is above the window
        parent = parent.master


@pytest.mark.skipif(sys.platform != "win32", reason="Windows Tk layout")
@pytest.mark.parametrize("dpi", [96, 120, 144])
@pytest.mark.parametrize("port", [None, "COM4"])
def test_flash_layout(monkeypatch, tmp_path, dpi, port):
    import tkinter as tk

    from serial.tools import list_ports
    from tools.bridge.flash_ui import FlashWindow

    monkeypatch.setattr(list_ports, "comports", lambda *args, **kwargs: [])
    # No timers: polling and the auto-start after(150) must not run during inspection.
    monkeypatch.setattr(tk.Misc, "after", lambda *args, **kwargs: "after#test")

    # Windows can transiently fail to read init.tcl or tk.tcl on startup.
    for attempt in range(3):
        try:
            host = tk.Tk()
            break
        except tk.TclError as exc:
            if attempt == 2 or "couldn't read file" not in str(exc):
                raise

    def inspect(root):
        root.update()
        assert root.winfo_ismapped(), root.geometry()
        widgets = list(_children(root))
        buttons = {str(w.cget("text")): w for w in widgets
                   if w.winfo_class() in ("Button", "TButton")}
        status = next(w for w in widgets if w.winfo_class() in ("Label", "TLabel")
                      and str(w.cget("text")).startswith("Ready"))
        log = next(w for w in widgets if isinstance(w, tk.Text))
        line = int(root.tk.call("font", "metrics", log.cget("font"), "-linespace"))
        inset = sum(log.winfo_pixels(log.cget(k))
                    for k in ("borderwidth", "highlightthickness", "pady"))
        opening = root.winfo_width(), root.winfo_height()
        sizes = [opening, root.minsize()]
        if dpi == 96:
            sizes.append((560, 430))
        for message in ("Ready", "Flashing", "Error " + "port unavailable " * 25):
            root.setvar(status.cget("textvariable"), message)
            for width, height in sizes:
                root.geometry(f"{width}x{height}")
                root.update()
                assert (root.winfo_width(), root.winfo_height()) == (width, height)
                for name in ("Flash", "Close"):
                    button = buttons[name]
                    _visible(button)
                    assert button.winfo_width() >= button.winfo_reqwidth()
                    assert button.winfo_height() >= button.winfo_reqheight()
                _visible(status)
                assert status.winfo_height() >= status.winfo_reqheight()
                _visible(log)
                assert log.winfo_height() >= line + 2 * inset, (
                    root.geometry(), root.minsize(), root.winfo_reqheight(), log.winfo_geometry()
                )
                if height == opening[1]:
                    initial_log_height = log.winfo_height()
                elif height < opening[1]:
                    assert log.winfo_height() < initial_log_height

    try:
        host.withdraw()
        host.tk.call("tk", "scaling", dpi / 72)
        ui = SimpleNamespace(call=lambda fn: (fn(host), True)[1])
        assert FlashWindow(None, {"board": "COM5"}, tmp_path, ui=ui).show(port, None) is True
        tops = [w for w in host.winfo_children() if isinstance(w, tk.Toplevel)]
        assert len(tops) == 1
        tops[0].attributes("-alpha", 0)
        inspect(tops[0])
    finally:
        host.destroy()
        host = ui = tops = None
        gc.collect()                  # free the interpreter on the thread that made it
