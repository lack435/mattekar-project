#!/usr/bin/env python3
"""Live verification of the background-FPS un-throttle patch.

Attaches to a running, BACKGROUNDED acclient.exe and:
  1. confirms the client considers itself inactive (Device::m_bIsActiveApp == 0),
  2. measures the throttled EndScene rate (baseline),
  3. applies the exact 1-byte patch the bridge uses (gate 0x4392c1: 75 -> eb),
  4. measures the EndScene rate again (should jump to full rate) while the client
     is STILL inactive (proves the patch defeats the throttle independent of focus),
  5. reverts the patch (eb -> 75) so the client is left exactly as found.
"""
import os, sys, time, ctypes
from ctypes import wintypes
import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves verify_throttle.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))
WINDOW = 2.5  # seconds per measurement window
WINDOW_CLASS = "Turbine Device Class"
WM_ACTIVATEAPP = 0x001C

user32 = ctypes.WinDLL("user32", use_last_error=True)
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]


def find_game_window():
    found = []

    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            buf = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, buf, 256)
            if buf.value == WINDOW_CLASS:
                found.append(hwnd)
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found[0] if found else None


def set_active_app(hwnd, active):
    """Drive Device::WndProc's WM_ACTIVATEAPP -> Activate/Deactivate (sets the
    m_bIsActiveApp gate). Window message only: no focus steal, runs on the
    client's own message pump (same inert channel ac_login uses)."""
    user32.PostMessageW(hwnd, WM_ACTIVATEAPP, 1 if active else 0, 0)


def rate(api, secs):
    api.snap()                    # reset counter
    t0 = time.time()
    time.sleep(secs)
    n = api.snap()
    return n / (time.time() - t0)


def main():
    session = ac_frida_target.attach()
    # read_script resolves the script's `// #include _endscene.js`. Loading the raw file
    # would leave the marker an inert comment, resolveEndScene undefined, and the frame
    # counter never installed -- every window would read 0.0/s and this tool would
    # confidently report a maximally throttled client.
    script = session.create_script(_load.read_script("verify_throttle", HERE))
    msgs = []
    pump = {}

    def on_message(m, _d):
        msgs.append(m)
        if m.get("type") == "send" and (m.get("payload") or {}).get("type") == "pump":
            pump.update(m["payload"])

    script.on("message", on_message)
    script.load()
    api = script.exports_sync

    # The script send()s its pump event from top-level code during load(), but delivery
    # lands on frida's reactor thread -- load() returning does NOT mean on_message has
    # run. Reading `pump` straight away would intermittently see {} on a perfectly
    # healthy client and abort below. Wait for it rather than race it. (This script has
    # no pumpState() export to ask synchronously, unlike cast.js et al.)
    deadline = time.time() + 5.0
    while not pump and time.time() < deadline:
        time.sleep(0.02)

    # The EndScene counter IS the measurement here, so a failed resolve is fatal to this
    # tool: without it every rate is a fabricated 0.0/s. Abort rather than publish it.
    if not pump.get("ok"):
        print(f"EndScene hook not installed: {pump.get('error', 'no pump event received')}")
        print("Every frame-rate window would read 0.0/s -- aborting instead of "
              "reporting a bogus verdict.")
        script.unload()
        session.detach()
        return 4

    print(f"EndScene resolved at {pump.get('endScene')} (d3d9 rva {pump.get('rva')})")
    base = int(api.base(), 16)
    print(f"acclient.exe base = 0x{base:08x}")
    g0 = api.gate()
    print(f"gate byte @ 0x{base + 0x392c1:08x} = 0x{g0:02x} (expect 0x75 = jne)")
    if g0 != 0x75:
        print("UNEXPECTED gate byte -- already patched or wrong build; aborting.")
        return 2

    a0 = api.active()
    print(f"m_bIsActiveApp @ 0x{base + 0x438197:08x} = {a0} "
          f"({'BACKGROUND/inactive' if a0 == 0 else 'FOREGROUND/active'})")
    hwnd = None
    if a0 != 0:
        hwnd = find_game_window()
        if not hwnd:
            print("Client is active and the game window was not found; aborting.")
            return 3
        print("  -> posting WM_ACTIVATEAPP(FALSE) to background the client...")
        set_active_app(hwnd, False)
        for _ in range(20):
            time.sleep(0.1)
            if api.active() == 0:
                break
        a0 = api.active()
        print(f"  m_bIsActiveApp now = {a0} "
              f"({'BACKGROUND/inactive' if a0 == 0 else 'still active'})")
        if a0 != 0:
            print("Could not background the client; aborting.")
            return 3

    print("\n[baseline] measuring throttled EndScene rate (inactive, unpatched)...")
    r_base = rate(api, WINDOW)
    print(f"  baseline EndScene = {r_base:6.1f} /s   (active={api.active()})")

    print("\n[patch] applying gate 75 -> eb ...")
    gp = api.patch()
    print(f"  gate byte now = 0x{gp:02x} ({'jmp (patched)' if gp == 0xeb else '??'})")

    print("[patched] measuring EndScene rate (still inactive)...")
    r_patched = rate(api, WINDOW)
    print(f"  patched  EndScene = {r_patched:6.1f} /s   (active={api.active()})")

    print("\n[revert] restoring gate eb -> 75 ...")
    gr = api.unpatch()
    print(f"  gate byte now = 0x{gr:02x} ({'jne (restored)' if gr == 0x75 else '??'})")

    print("\n[verify-revert] measuring EndScene rate (should be throttled again)...")
    r_after = rate(api, WINDOW)
    print(f"  reverted EndScene = {r_after:6.1f} /s   (active={api.active()})")

    for m in msgs:
        if m.get("type") == "send":
            print("script:", m["payload"])

    speedup = r_patched / r_base if r_base else float("inf")
    print("\n==== RESULT ====")
    print(f"  baseline (throttled): {r_base:6.1f} /s")
    print(f"  patched  (unthrottle):{r_patched:6.1f} /s   ({speedup:.1f}x)")
    print(f"  reverted (throttled): {r_after:6.1f} /s")
    ok = r_patched > 3 * max(r_base, 1) and r_after < r_patched / 2
    print("  VERDICT:", "PASS -- patch defeats the background throttle" if ok
          else "INCONCLUSIVE -- inspect numbers above")

    if hwnd is not None:
        print("\n[restore] posting WM_ACTIVATEAPP(TRUE) to reactivate the client...")
        set_active_app(hwnd, True)
        time.sleep(0.3)
        print(f"  m_bIsActiveApp now = {api.active()}")

    script.unload()
    session.detach()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
