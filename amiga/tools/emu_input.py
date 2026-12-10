#!/usr/bin/env python3
"""XTEST to one FS-UAE PID on an isolated Xephyr display (never host :0)."""
import os
import sys
import time
from Xlib import X, XK, display
from Xlib.ext import xtest


def main():
    if os.environ.get("DISPLAY", "").split(".")[0] in ("", ":0", ":1"):
        raise SystemExit("Refusing desktop display; use the isolated emu.sh rig")
    pid, sequence = int(sys.argv[1]), sys.argv[2]
    dpy = display.Display()
    atom = dpy.intern_atom("_NET_WM_PID")
    windows = []
    for window in dpy.screen().root.query_tree().children:
        prop = window.get_full_property(atom, X.AnyPropertyType)
        if prop and int(prop.value[0]) == pid and window.get_attributes().map_state == X.IsViewable:
            geom = window.get_geometry()
            if geom.width < 320 or geom.height < 256:
                continue  # SDL also creates a tiny, hidden helper window.
            windows.append(window)
    if len(windows) != 1:
        raise SystemExit(f"Expected one FS-UAE window for PID {pid}, found {len(windows)}")
    windows[0].set_input_focus(X.RevertToParent, X.CurrentTime)
    dpy.sync()
    time.sleep(0.2)
    aliases = dict(return_="Return", enter="Return", escape="Escape", space="space",
                   tab="Tab", up="Up", down="Down", left="Left", right="Right",
                   rctrl="Control_R", lshift="Shift_L", rshift="Shift_R")
    aliases["return"] = "Return"
    held = set()
    try:
        for token in sequence.split():
            if token.startswith("sleep:"):
                time.sleep(float(token[6:]))
                continue
            name = token.rstrip("+-!")
            symbol = aliases.get(name, name.upper() if name.startswith("f") and name[1:].isdigit() else name)
            code = dpy.keysym_to_keycode(XK.string_to_keysym(symbol))
            if not code:
                raise ValueError(f"unknown key {name}")
            if token.endswith("-"):
                xtest.fake_input(dpy, X.KeyRelease, code)
                held.discard(code)
            else:
                xtest.fake_input(dpy, X.KeyPress, code)
                held.add(code)
                dpy.sync()
                time.sleep(0.25 if token.endswith("!") else 0.1)
                if not token.endswith("+"):
                    xtest.fake_input(dpy, X.KeyRelease, code)
                    held.remove(code)
            dpy.sync()
            time.sleep(0.1)
    finally:
        for code in held:
            xtest.fake_input(dpy, X.KeyRelease, code)
        dpy.sync()


if __name__ == "__main__":
    main()
