"""ADR 0024 C1d-A: a read-only Win32 cursor fingerprint probe.

Samples the ACTUAL installed OS cursor -- its artwork fingerprint, hotspot, and showing state --
with no dependency on the certification journal, so the enabled-vs-disabled A/B can compare the
same externally observable Win32 cursor with observation off and on (ADR sec.6). The extraction
mirrors, byte for byte, the C producer's FingerprintCursor in AcCursorCertJournal.cpp
(GetCursorInfo -> GetIconInfo -> GetDIBits top-down with the pinned stride) and hashes the result
through cursor_cert.cursor_fingerprint, so a fingerprint read here equals the one the enabled
journal records for the same resolved cursor.

Read-only and Windows-only: it opens no mapping, injects nothing, and deletes the OWNED bitmap
copies GetIconInfo hands back on every path. ADR sec.7 anticipated moving the safe fingerprint
logic behind a shared harness helper; this is that helper for the OS-cursor side.
"""

from __future__ import annotations

import ctypes
from ctypes import wintypes

from tools.harness import cursor_cert as cc

_CURSOR_SHOWING = 0x00000001
_DIB_RGB_COLORS = 0
_BI_RGB = 0

_PROTOTYPED = False


def _ensure_prototypes():
    """Declare argtypes/restypes once. On 64-bit Python an undeclared HANDLE argument is passed
    as a 32-bit int and TRUNCATED, so every handle-carrying call must be prototyped."""
    global _PROTOTYPED
    if _PROTOTYPED:
        return
    user32 = ctypes.windll.user32
    gdi32 = ctypes.windll.gdi32
    user32.GetCursorInfo.argtypes = [ctypes.POINTER(_CURSORINFO)]
    user32.GetCursorInfo.restype = wintypes.BOOL
    user32.GetCursor.argtypes = []
    user32.GetCursor.restype = wintypes.HANDLE
    user32.GetIconInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(_ICONINFO)]
    user32.GetIconInfo.restype = wintypes.BOOL
    user32.GetDC.argtypes = [wintypes.HWND]
    user32.GetDC.restype = wintypes.HDC
    user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
    user32.ReleaseDC.restype = ctypes.c_int
    gdi32.GetObjectW.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p]
    gdi32.GetObjectW.restype = ctypes.c_int
    gdi32.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, wintypes.UINT,
                                wintypes.UINT, ctypes.c_void_p,
                                ctypes.POINTER(_BITMAPINFO), wintypes.UINT]
    gdi32.GetDIBits.restype = ctypes.c_int
    gdi32.DeleteObject.argtypes = [wintypes.HANDLE]
    gdi32.DeleteObject.restype = wintypes.BOOL
    _PROTOTYPED = True


class _CURSORINFO(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("flags", wintypes.DWORD),
                ("hCursor", wintypes.HANDLE), ("ptScreenPos", wintypes.POINT)]


class _ICONINFO(ctypes.Structure):
    _fields_ = [("fIcon", wintypes.BOOL), ("xHotspot", wintypes.DWORD),
                ("yHotspot", wintypes.DWORD), ("hbmMask", wintypes.HBITMAP),
                ("hbmColor", wintypes.HBITMAP)]


class _BITMAP(ctypes.Structure):
    _fields_ = [("bmType", wintypes.LONG), ("bmWidth", wintypes.LONG),
                ("bmHeight", wintypes.LONG), ("bmWidthBytes", wintypes.LONG),
                ("bmPlanes", wintypes.WORD), ("bmBitsPixel", wintypes.WORD),
                ("bmBits", ctypes.c_void_p)]


class _BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG),
                ("biHeight", wintypes.LONG), ("biPlanes", wintypes.WORD),
                ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
                ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", wintypes.LONG),
                ("biYPelsPerMeter", wintypes.LONG), ("biClrUsed", wintypes.DWORD),
                ("biClrImportant", wintypes.DWORD)]


class _BITMAPINFO(ctypes.Structure):
    # A header plus room for the two RGBQUADs a 1bpp DIB needs for its color table.
    _fields_ = [("bmiHeader", _BITMAPINFOHEADER), ("bmiColors", wintypes.DWORD * 2)]


def _read_bitmap_bits(gdi32, dc, bmp, bit_count):
    """Mirror ReadBitmapBits in AcCursorCertJournal.cpp: GetObject for the dimensions, then
    GetDIBits into a top-down buffer with the pinned 32-bit-aligned stride. Returns
    (bits, width, height) or None."""
    if not bmp:
        return None
    bm = _BITMAP()
    if gdi32.GetObjectW(bmp, ctypes.sizeof(bm), ctypes.byref(bm)) == 0:
        return None
    if bm.bmWidth <= 0 or bm.bmHeight <= 0:
        return None
    width, height = int(bm.bmWidth), int(bm.bmHeight)
    info = _BITMAPINFO()
    info.bmiHeader.biSize = ctypes.sizeof(_BITMAPINFOHEADER)
    info.bmiHeader.biWidth = width
    info.bmiHeader.biHeight = -height       # negative == top-down, deterministic
    info.bmiHeader.biPlanes = 1
    info.bmiHeader.biBitCount = bit_count
    info.bmiHeader.biCompression = _BI_RGB
    stride = (((width * bit_count) + 31) // 32) * 4
    buf = (ctypes.c_ubyte * (stride * height))()
    lines = gdi32.GetDIBits(dc, bmp, 0, height, buf, ctypes.byref(info), _DIB_RGB_COLORS)
    if lines != height:
        return None
    return bytes(buf), width, height


def sample_installed_cursor():
    """Sample the current OS cursor. Returns a dict:
        {ok, showing, showing_valid, hotspot_x, hotspot_y, fingerprint}
    `ok` is False (and fingerprint None) if the OS cursor is hidden (no hCursor) or GDI
    extraction failed. `showing_valid` states whether the showing bit came from a successful
    GetCursorInfo; `showing` is only meaningful when it is True. Never raises for a GDI failure;
    it reports ok=False so the caller treats it as unpopulated evidence, not a crash."""
    _ensure_prototypes()
    user32 = ctypes.windll.user32
    gdi32 = ctypes.windll.gdi32
    result = {"ok": False, "showing": False, "showing_valid": False,
              "hotspot_x": 0, "hotspot_y": 0, "fingerprint": None,
              "mask_w": 0, "mask_h": 0, "color_w": 0, "color_h": 0,
              # Split plane hashes (diagnostic): the visible cursor is the COLOR plane; a 32bpp
              # alpha cursor's mask is often synthesized/instance-dependent. If color_fp matches
              # across two renders but mask_fp differs, the cursors are visually identical and
              # the full-fingerprint difference is benign mask noise.
              "color_fp": None, "mask_fp": None,
              "visible_color_fp": None, "alpha_fp": None, "opaque_px": 0}

    ci = _CURSORINFO()
    ci.cbSize = ctypes.sizeof(ci)
    if user32.GetCursorInfo(ctypes.byref(ci)):
        result["showing_valid"] = True
        result["showing"] = bool(ci.flags & _CURSOR_SHOWING)
    cursor = ci.hCursor if result["showing_valid"] else user32.GetCursor()
    if not cursor:
        return result  # no cursor handle -> hidden; nothing to fingerprint

    icon = _ICONINFO()
    if not user32.GetIconInfo(cursor, ctypes.byref(icon)):
        return result
    result["hotspot_x"] = int(icon.xHotspot)
    result["hotspot_y"] = int(icon.yHotspot)
    dc = user32.GetDC(None)  # the desktop DC, exactly as the C producer uses
    try:
        if dc:
            mask = _read_bitmap_bits(gdi32, dc, icon.hbmMask, 1)
            has_color = bool(icon.hbmColor)
            color = _read_bitmap_bits(gdi32, dc, icon.hbmColor, 32) if has_color else None
            if mask is not None and (not has_color or color is not None):
                mask_bits, mask_w, mask_h = mask
                result["mask_w"], result["mask_h"] = mask_w, mask_h
                result["mask_fp"] = cc.cursor_fingerprint(
                    0, 0, 0, mask_w, mask_h, mask_bits, b"")
                if color is not None:
                    color_bits, color_w, color_h = color
                    result["color_w"], result["color_h"] = color_w, color_h
                    result["color_fp"] = cc.cursor_fingerprint(
                        color_w, color_h, 32, 0, 0, b"", color_bits)
                    # Split the color plane into VISIBLE (opaque) RGB vs the alpha channel. A
                    # transparent (alpha==0) pixel's RGB is undefined and visually irrelevant, so
                    # if two renders share the same alpha + same opaque-RGB they are visually
                    # identical even when the raw color bytes differ in transparent RGB.
                    vis = bytearray()
                    alpha = bytearray()
                    for i in range(0, len(color_bits) - 3, 4):
                        a = color_bits[i + 3]
                        alpha.append(a)
                        if a != 0:
                            vis += color_bits[i:i + 3]
                    result["visible_color_fp"] = cc.cursor_fingerprint(
                        0, 0, 0, 0, 0, b"", bytes(vis))
                    result["alpha_fp"] = cc.cursor_fingerprint(0, 0, 0, 0, 0, b"", bytes(alpha))
                    result["opaque_px"] = len(vis) // 3
                    result["fingerprint"] = cc.cursor_fingerprint(
                        color_w, color_h, 32, mask_w, mask_h, mask_bits, color_bits)
                else:
                    result["fingerprint"] = cc.cursor_fingerprint(
                        0, 0, 0, mask_w, mask_h, mask_bits, b"")
                result["ok"] = True
    finally:
        if dc:
            user32.ReleaseDC(None, dc)
        if icon.hbmMask:
            gdi32.DeleteObject(icon.hbmMask)
        if icon.hbmColor:
            gdi32.DeleteObject(icon.hbmColor)
    return result
