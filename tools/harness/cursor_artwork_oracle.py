#!/usr/bin/env python3
"""Generate Win32 HCURSOR fingerprints from the runtime ACTX cursor corpus.

This is intentionally independent of the UE cursor subsystem and journal
producer. It recreates the documented FWindowsCursor bitmap/ICONINFO path with
Win32 APIs, extracts the resulting color and mask planes through GetDIBits, and
applies the shared FNV-1a serialization contract.
"""

from __future__ import annotations

import argparse
import ctypes
import importlib.util
import json
import struct
import sys
from pathlib import Path

try:
    from . import cursor_hotspot_contract as _hotspot_contract
except ImportError:  # direct script execution
    import cursor_hotspot_contract as _hotspot_contract  # type: ignore[no-redef]


_MANIFEST_IO_PATH = Path(__file__).resolve().parents[2] / "ue" / "Tools" / "manifest_io.py"
_MANIFEST_IO_SPEC = importlib.util.spec_from_file_location(
    "cursor_artwork_manifest_io", _MANIFEST_IO_PATH)
if _MANIFEST_IO_SPEC is None or _MANIFEST_IO_SPEC.loader is None:
    raise RuntimeError(f"cannot load shared manifest writer: {_MANIFEST_IO_PATH}")
manifest_io = importlib.util.module_from_spec(_MANIFEST_IO_SPEC)
_MANIFEST_IO_SPEC.loader.exec_module(manifest_io)


FNV64_OFFSET = 0xCBF29CE484222325
FNV64_PRIME = 0x100000001B3
BI_RGB = 0
DIB_RGB_COLORS = 0

class BITMAP(ctypes.Structure):
    _fields_ = [
        ("bmType", ctypes.c_long),
        ("bmWidth", ctypes.c_long),
        ("bmHeight", ctypes.c_long),
        ("bmWidthBytes", ctypes.c_long),
        ("bmPlanes", ctypes.c_ushort),
        ("bmBitsPixel", ctypes.c_ushort),
        ("bmBits", ctypes.c_void_p),
    ]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", ctypes.c_uint32),
        ("biWidth", ctypes.c_long),
        ("biHeight", ctypes.c_long),
        ("biPlanes", ctypes.c_ushort),
        ("biBitCount", ctypes.c_ushort),
        ("biCompression", ctypes.c_uint32),
        ("biSizeImage", ctypes.c_uint32),
        ("biXPelsPerMeter", ctypes.c_long),
        ("biYPelsPerMeter", ctypes.c_long),
        ("biClrUsed", ctypes.c_uint32),
        ("biClrImportant", ctypes.c_uint32),
    ]


class RGBQUAD(ctypes.Structure):
    _fields_ = [("rgbBlue", ctypes.c_ubyte), ("rgbGreen", ctypes.c_ubyte),
                ("rgbRed", ctypes.c_ubyte), ("rgbReserved", ctypes.c_ubyte)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", RGBQUAD * 2)]


class ICONINFO(ctypes.Structure):
    _fields_ = [
        ("fIcon", ctypes.c_int),
        ("xHotspot", ctypes.c_uint32),
        ("yHotspot", ctypes.c_uint32),
        ("hbmMask", ctypes.c_void_p),
        ("hbmColor", ctypes.c_void_p),
    ]


def _apis():
    if not hasattr(ctypes, "windll"):
        raise RuntimeError("the Win32 artwork oracle must run on Windows")
    gdi = ctypes.windll.gdi32
    user = ctypes.windll.user32
    gdi.CreateBitmap.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_uint,
                                 ctypes.c_uint, ctypes.c_void_p]
    gdi.CreateBitmap.restype = ctypes.c_void_p
    user.CreateIconIndirect.argtypes = [ctypes.POINTER(ICONINFO)]
    user.CreateIconIndirect.restype = ctypes.c_void_p
    user.GetIconInfo.argtypes = [ctypes.c_void_p, ctypes.POINTER(ICONINFO)]
    user.GetIconInfo.restype = ctypes.c_int
    user.GetDC.argtypes = [ctypes.c_void_p]
    user.GetDC.restype = ctypes.c_void_p
    user.ReleaseDC.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    gdi.GetObjectW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p]
    gdi.GetObjectW.restype = ctypes.c_int
    gdi.GetDIBits.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint,
                              ctypes.c_uint, ctypes.c_void_p,
                              ctypes.POINTER(BITMAPINFO), ctypes.c_uint]
    gdi.GetDIBits.restype = ctypes.c_int
    gdi.DeleteObject.argtypes = [ctypes.c_void_p]
    user.DestroyCursor.argtypes = [ctypes.c_void_p]
    return gdi, user


def _read_bitmap(gdi, dc, bitmap, bit_count: int) -> tuple[int, int, bytes]:
    meta = BITMAP()
    if not gdi.GetObjectW(bitmap, ctypes.sizeof(meta), ctypes.byref(meta)):
        raise RuntimeError("GetObjectW failed for cursor bitmap")
    width, height = int(meta.bmWidth), int(meta.bmHeight)
    stride = ((width * bit_count + 31) // 32) * 4
    bits = ctypes.create_string_buffer(stride * height)
    info = BITMAPINFO()
    info.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    info.bmiHeader.biWidth = width
    info.bmiHeader.biHeight = -height
    info.bmiHeader.biPlanes = 1
    info.bmiHeader.biBitCount = bit_count
    info.bmiHeader.biCompression = BI_RGB
    lines = gdi.GetDIBits(dc, bitmap, 0, height, bits, ctypes.byref(info), DIB_RGB_COLORS)
    if lines != height:
        raise RuntimeError(f"GetDIBits returned {lines}/{height} rows")
    return width, height, bits.raw


def _fnv64(parts) -> int:
    value = FNV64_OFFSET
    for part in parts:
        for byte in part:
            value = ((value ^ byte) * FNV64_PRIME) & 0xFFFFFFFFFFFFFFFF
    return value


def _fingerprint_rgba(rgba: bytes, width: int, height: int,
                      hotspot: tuple[int, int], *, swap_rb: bool = True,
                      flip_rows: bool = False) -> int:
    gdi, user = _apis()
    if flip_rows:
        stride = width * 4
        rgba = b"".join(rgba[offset:offset + stride]
                        for offset in range((height - 1) * stride, -1, -stride))
    pixels = (bytes(channel for index in range(0, len(rgba), 4)
                    for channel in (rgba[index + 2], rgba[index + 1],
                                    rgba[index], rgba[index + 3]))
              if swap_rb else rgba)
    color_buffer = ctypes.create_string_buffer(pixels)
    color = gdi.CreateBitmap(width, height, 1, 32, color_buffer)
    dummy_stride = ((width * 8 + 15) // 16) * 2
    dummy_buffer = ctypes.create_string_buffer(b"\xff" * (dummy_stride * height))
    dummy_mask = gdi.CreateBitmap(width, height, 1, 8, dummy_buffer)
    if not color or not dummy_mask:
        raise RuntimeError("CreateBitmap failed")
    cursor = None
    extracted = ICONINFO()
    try:
        info = ICONINFO(0, hotspot[0], hotspot[1], color, color)
        cursor = user.CreateIconIndirect(ctypes.byref(info))
        if not cursor or not user.GetIconInfo(cursor, ctypes.byref(extracted)):
            raise RuntimeError("CreateIconIndirect/GetIconInfo failed")
        dc = user.GetDC(None)
        if not dc:
            raise RuntimeError("GetDC failed")
        try:
            mask_w, mask_h, mask = _read_bitmap(gdi, dc, extracted.hbmMask, 1)
            color_w, color_h, color_bits = _read_bitmap(
                gdi, dc, extracted.hbmColor, 32)
        finally:
            user.ReleaseDC(None, dc)
        return _fnv64((
            struct.pack("<IIIIII", color_w, color_h, 32, mask_w, mask_h, len(mask)),
            mask, struct.pack("<I", len(color_bits)), color_bits,
        ))
    finally:
        if extracted.hbmMask:
            gdi.DeleteObject(extracted.hbmMask)
        if extracted.hbmColor:
            gdi.DeleteObject(extracted.hbmColor)
        if cursor:
            user.DestroyCursor(cursor)
        gdi.DeleteObject(color)
        gdi.DeleteObject(dummy_mask)


def fingerprint_actx(payload: bytes, hotspot: tuple[int, int]) -> int:
    """Fingerprint mip0 of an ACTX record already checked by the corpus validator.

    ACTX stores BGRA8. Mattekar's pre-swap and FWindowsCursor's swap cancel,
    leaving these bytes unchanged at CreateBitmap, including transparent RGB.
    """
    width, height, offset, size = struct.unpack_from("<IIII", payload, 64)
    return _fingerprint_rgba(payload[offset:offset + size], width, height,
                             hotspot, swap_rb=False)


def generate(cursor_root: Path) -> dict:
    # The content tools are also directly executable scripts with sibling imports.
    tools_dir = str(Path(__file__).resolve().parents[1])
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    import runtime_content_cursors as runtime

    manifest_path = cursor_root / "runtime-cursors.json"
    archive_path = cursor_root / "runtime-cursors.accontent"
    runtime.validate_runtime_cursors(archive_path, manifest_path)
    records, _ordered, source_identity = runtime._read_records(archive_path)
    source = json.loads(manifest_path.read_text(encoding="ascii"))
    product_catalog = json.loads(_hotspot_contract.CATALOG_PATH.read_text(encoding="ascii"))
    _hotspot_contract.validate_variant_geometry(source["variants"], product_catalog)
    variants = []
    for entry in source["variants"]:
        record = records[entry["record"]]
        hotspot = tuple(entry["hotspot"])
        variants.append({
            "mapping": entry["mapping"],
            "platform_dpi": entry["platform_dpi"],
            "accessibility_scale_percent": entry["accessibility_scale_percent"],
            "width": entry["width"],
            "height": entry["height"],
            "hotspot": list(hotspot),
            "source_actx_sha256": record.payload_hash.hex(),
            "win32_fingerprint": f"0x{fingerprint_actx(record.payload, hotspot):016X}",
        })
    variants.sort(key=lambda item: (
        item["mapping"], item["platform_dpi"], item["accessibility_scale_percent"]))
    return {
        "schema": "mattekar.cursor-win32-fingerprints.v1",
        "algorithm": "GetIconInfo/GetDIBits-top-down+ac-fnv1a64-v1",
        "provenance": ("Generated from runtime ACTX BGRA8 mip0 through the "
                       "FWindowsCursor bitmap path; artwork not redistributed."),
        "source_identity": source_identity.hex(),
        "bindings_digest": source["bindings_digest"],
        "variant_count": len(variants),
        "variants": variants,
    }


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cursor-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(argv)
    result = generate(args.cursor_root)
    manifest_io.write_json_atomic(
        args.output, result, indent=2, encoding="ascii", newline="\n",
        trailing_newline=True)
    print(f"wrote {result['variant_count']} Win32 cursor fingerprints -> {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
