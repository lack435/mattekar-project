"""Offline tests for the intro-movie skip (ADR 0006 launch path).

Two things are worth testing without a client: that the Python half of the patch
(re/tools/frida/ac_intro_skip.py, used by ac_login's plain launch) still agrees
byte-for-byte with the C++ half (bridge/src/intro_skip_policy.h, used by achost and
acinject), and that its scan classifies an image the same way. A silent desync between
the two would flip the wrong byte in a running client, which is exactly the failure
nothing else here would catch.

The Win32 calls are not exercised -- these run on the Linux CI runner, and
ac_intro_skip binds kernel32 lazily so importing it there works.
"""
from __future__ import annotations

import os
import re
import sys
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "re" / "tools" / "frida"))

import ac_intro_skip as intro  # noqa: E402


def _cpp_constants(header: str, prefix: str, index_name: str, scan_name: str = "") -> dict:
    """The signature bytes and patch constants parsed out of a C++ policy header."""
    text = (REPO / "bridge" / "src" / header).read_text(encoding="ascii")
    body = re.search(prefix + r"_SIGNATURE\[\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
    body = re.sub(r"//[^\n]*", "", body)          # drop the per-line disassembly comments
    signature = bytes(int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", body))

    def const(name: str) -> int:
        match = re.search(
            r"const\s+(?:unsigned char|size_t)\s+" + name + r"\s*=\s*(0x[0-9A-Fa-f]+|\d+)\s*;",
            text)
        return int(match.group(1), 0)

    return {
        "signature": signature,
        "index": const(prefix + "_" + index_name),
        "stock": const(prefix + "_STOCK_BYTE"),
        "patch": const(prefix + "_PATCH_BYTE"),
        "scan": const(scan_name or prefix + "_SCAN_BYTES"),
    }


def _image(size: int, at: int, branch: int) -> bytes:
    """A synthetic client image with the site planted at `at`. Filler is 0x90 (nop) so
    nothing else can match by accident."""
    buf = bytearray(b"\x90" * size)
    buf[at:at + len(intro.SIGNATURE)] = intro.SIGNATURE
    buf[at + intro.BRANCH_INDEX] = branch
    return bytes(buf)


class IntroSkipMirrorTests(unittest.TestCase):
    def test_python_constants_match_the_cpp_header(self) -> None:
        cpp = _cpp_constants("intro_skip_policy.h", "AC_INTRO_SKIP", "BRANCH_INDEX")
        self.assertEqual(intro.SIGNATURE, cpp["signature"])
        self.assertEqual(intro.BRANCH_INDEX, cpp["index"])
        self.assertEqual(intro.STOCK_BYTE, cpp["stock"])
        self.assertEqual(intro.PATCH_BYTE, cpp["patch"])
        self.assertEqual(intro.SCAN_BYTES, cpp["scan"])

    def test_python_windowed_constants_match_the_cpp_header(self) -> None:
        cpp = _cpp_constants("windowed_policy.h", "AC_WINDOWED", "PATCH_INDEX")
        self.assertEqual(intro.WINDOWED_SIGNATURE, cpp["signature"])
        self.assertEqual(intro.WINDOWED_PATCH_INDEX, cpp["index"])
        self.assertEqual(intro.WINDOWED_STOCK_BYTE, cpp["stock"])
        self.assertEqual(intro.WINDOWED_PATCH_BYTE, cpp["patch"])
        self.assertEqual(intro.WINDOWED_SCAN_BYTES, cpp["scan"])

    def test_python_dat_readonly_constants_match_the_cpp_header(self) -> None:
        cpp = _cpp_constants("multi_client_policy.h", "AC_DAT_READONLY", "PATCH_INDEX")
        self.assertEqual(intro.DAT_READONLY_SIGNATURE, cpp["signature"])
        self.assertEqual(intro.DAT_READONLY_PATCH_INDEX, cpp["index"])
        self.assertEqual(intro.DAT_READONLY_STOCK_BYTE, cpp["stock"])
        self.assertEqual(intro.DAT_READONLY_PATCH_BYTE, cpp["patch"])
        self.assertEqual(intro.DAT_READONLY_SCAN_BYTES, cpp["scan"])

    def test_python_dat_share_constants_match_the_cpp_header(self) -> None:
        cpp = _cpp_constants("multi_client_policy.h", "AC_DAT_SHARE", "PATCH_INDEX")
        self.assertEqual(intro.DAT_SHARE_SIGNATURE, cpp["signature"])
        self.assertEqual(intro.DAT_SHARE_PATCH_INDEX, cpp["index"])
        self.assertEqual(intro.DAT_SHARE_STOCK_BYTE, cpp["stock"])
        self.assertEqual(intro.DAT_SHARE_PATCH_BYTE, cpp["patch"])
        self.assertEqual(intro.DAT_SHARE_SCAN_BYTES, cpp["scan"])

    def test_python_hidden_client_constants_match_the_cpp_header(self) -> None:
        for prefix in ("HIDDEN_START", "HIDDEN_STYLE"):
            with self.subTest(prefix):
                cpp = _cpp_constants("hidden_client_policy.h", "AC_" + prefix, "PATCH_INDEX",
                                     "AC_HIDDEN_CLIENT_SCAN_BYTES")
                self.assertEqual(getattr(intro, prefix + "_SIGNATURE"), cpp["signature"])
                self.assertEqual(getattr(intro, prefix + "_PATCH_INDEX"), cpp["index"])
                self.assertEqual(getattr(intro, prefix + "_STOCK_BYTE"), cpp["stock"])
                self.assertEqual(getattr(intro, prefix + "_PATCH_BYTE"), cpp["patch"])
                self.assertEqual(intro.HIDDEN_CLIENT_SCAN_BYTES, cpp["scan"])


class IntroSkipScanTests(unittest.TestCase):
    def test_stock_client_reports_the_branch_byte(self) -> None:
        state, off = intro.find_site(_image(4096, 1000, intro.STOCK_BYTE))
        self.assertEqual(state, intro.UNPATCHED)
        self.assertEqual(off, 1000 + intro.BRANCH_INDEX)

    def test_already_patched_client_is_left_alone(self) -> None:
        state, off = intro.find_site(_image(4096, 1000, intro.PATCH_BYTE))
        self.assertEqual(state, intro.ALREADY)
        self.assertEqual(off, 1000 + intro.BRANCH_INDEX)

    def test_unrecognized_condition_byte_is_refused(self) -> None:
        state, _ = intro.find_site(_image(4096, 1000, 0x86))
        self.assertEqual(state, intro.UNKNOWN_BRANCH)

    def test_two_matches_are_refused_rather_than_taking_the_first(self) -> None:
        buf = bytearray(_image(4096, 1000, intro.STOCK_BYTE))
        buf[2000:2000 + len(intro.SIGNATURE)] = intro.SIGNATURE
        buf[2000 + intro.BRANCH_INDEX] = intro.PATCH_BYTE
        state, _ = intro.find_site(bytes(buf))
        self.assertEqual(state, intro.AMBIGUOUS)

    def test_absent_site_is_not_found(self) -> None:
        state, _ = intro.find_site(b"\x90" * 4096)
        self.assertEqual(state, intro.NOT_FOUND)

    def test_one_wrong_byte_outside_the_wildcard_disqualifies_the_match(self) -> None:
        for i in range(len(intro.SIGNATURE)):
            if i == intro.BRANCH_INDEX:
                continue
            buf = bytearray(_image(4096, 1000, intro.STOCK_BYTE))
            buf[1000 + i] ^= 0xFF
            state, _ = intro.find_site(bytes(buf))
            self.assertEqual(state, intro.NOT_FOUND, f"byte {i} should be part of the signature")

    def test_a_signature_running_past_the_window_never_matches(self) -> None:
        full = _image(4096, 1000, intro.STOCK_BYTE)
        for size in range(1000, 1000 + len(intro.SIGNATURE)):
            state, _ = intro.find_site(full[:size])
            self.assertEqual(state, intro.NOT_FOUND)
        state, _ = intro.find_site(full[:1000 + len(intro.SIGNATURE)])
        self.assertEqual(state, intro.UNPATCHED)


class WindowedScanTests(unittest.TestCase):
    """The display-preference gate shares the intro skip's scan; these pin its own
    classification (stock / already / unknown) and that its wildcard is the right byte."""

    @staticmethod
    def _image(displacement: int) -> bytes:
        buf = bytearray(b"\x90" * 4096)
        buf[1000:1000 + len(intro.WINDOWED_SIGNATURE)] = intro.WINDOWED_SIGNATURE
        buf[1000 + intro.WINDOWED_PATCH_INDEX] = displacement
        return bytes(buf)

    def test_stock_client_reports_the_displacement_byte(self) -> None:
        state, off = intro.find_windowed_site(self._image(intro.WINDOWED_STOCK_BYTE))
        self.assertEqual(state, intro.UNPATCHED)
        self.assertEqual(off, 1000 + intro.WINDOWED_PATCH_INDEX)

    def test_already_patched_client_is_left_alone(self) -> None:
        state, _ = intro.find_windowed_site(self._image(intro.WINDOWED_PATCH_BYTE))
        self.assertEqual(state, intro.ALREADY)

    def test_unrecognized_displacement_is_refused(self) -> None:
        state, _ = intro.find_windowed_site(self._image(0x06))
        self.assertEqual(state, intro.UNKNOWN_BRANCH)

    def test_the_intro_site_is_not_mistaken_for_it(self) -> None:
        state, _ = intro.find_windowed_site(_image(4096, 1000, intro.STOCK_BYTE))
        self.assertEqual(state, intro.NOT_FOUND)


class DatReadOnlyScanTests(unittest.TestCase):
    """The read-only DAT open (#4238): stock / already / unknown, at its displacement byte."""

    @staticmethod
    def _image(displacement: int) -> bytes:
        buf = bytearray(b"\x90" * 4096)
        buf[1000:1000 + len(intro.DAT_READONLY_SIGNATURE)] = intro.DAT_READONLY_SIGNATURE
        buf[1000 + intro.DAT_READONLY_PATCH_INDEX] = displacement
        return bytes(buf)

    def test_stock_client_reports_the_displacement_byte(self) -> None:
        state, off = intro.find_dat_readonly_site(self._image(intro.DAT_READONLY_STOCK_BYTE))
        self.assertEqual(state, intro.UNPATCHED)
        self.assertEqual(off, 1000 + intro.DAT_READONLY_PATCH_INDEX)

    def test_already_patched_client_is_left_alone(self) -> None:
        state, _ = intro.find_dat_readonly_site(self._image(intro.DAT_READONLY_PATCH_BYTE))
        self.assertEqual(state, intro.ALREADY)

    def test_unrecognized_displacement_is_refused(self) -> None:
        state, _ = intro.find_dat_readonly_site(self._image(0x07))
        self.assertEqual(state, intro.UNKNOWN_BRANCH)

    def test_the_share_mode_is_found_whether_or_not_the_access_is_patched(self) -> None:
        # The two DAT bytes are independent: the share-mode signature starts after the
        # access displacement, so patching either first never hides the other.
        for access in (intro.DAT_READONLY_STOCK_BYTE, intro.DAT_READONLY_PATCH_BYTE):
            with self.subTest(access=access):
                buf = bytearray(b"\x90" * 4096)
                site = bytes.fromhex("F6C304B8000000C074") + bytes((access,)) + \
                    bytes.fromhex("B80000008033C985C07905B901000000")
                buf[1000:1000 + len(site)] = site
                state, off = intro.find_dat_share_site(bytes(buf))
                self.assertEqual(state, intro.UNPATCHED)
                self.assertEqual(buf[off], intro.DAT_SHARE_STOCK_BYTE)
                buf[off] = intro.DAT_SHARE_PATCH_BYTE
                self.assertEqual(intro.find_dat_share_site(bytes(buf))[0], intro.ALREADY)
                self.assertEqual(intro.find_dat_readonly_site(bytes(buf))[0],
                                 intro.UNPATCHED if access == intro.DAT_READONLY_STOCK_BYTE
                                 else intro.ALREADY)


class IntroSkipClientTests(unittest.TestCase):
    """The one match the whole design rests on: the signature names exactly one site in
    the shipped client. Skipped where there is no client install (the Linux runner)."""

    def test_the_signature_matches_exactly_one_site_in_acclient(self) -> None:
        exe = Path(os.environ.get("AC_EXE", r"C:\Turbine\Asheron's Call\acclient.exe"))
        if not exe.is_file():
            self.skipTest(f"no client install at {exe}")
        # The on-disk file is not the mapped image, but everything inside the scan
        # window is the PE headers plus .text, whose VirtualAddress equals its
        # PointerToRawData (0x1000) -- so file offsets and RVAs coincide there.
        with exe.open("rb") as handle:
            image = handle.read(intro.SCAN_BYTES)
        state, off = intro.find_site(image)
        self.assertEqual(state, intro.UNPATCHED)
        self.assertEqual(off, 0xEE820)   # gmIntroUI::gmIntroUI, the JE's condition byte

    def test_the_windowed_signature_matches_exactly_one_site_in_acclient(self) -> None:
        exe = Path(os.environ.get("AC_EXE", r"C:\Turbine\Asheron's Call\acclient.exe"))
        if not exe.is_file():
            self.skipTest(f"no client install at {exe}")
        with exe.open("rb") as handle:
            image = handle.read(intro.WINDOWED_SCAN_BYTES)
        state, off = intro.find_windowed_site(image)
        self.assertEqual(state, intro.UNPATCHED)
        self.assertEqual(off, 0x393ED)   # Device::LoadDisplayPreferences, the JNE's displacement

    def test_the_hidden_client_signatures_match_exactly_one_site_each_in_acclient(self) -> None:
        exe = Path(os.environ.get("AC_EXE", r"C:\Turbine\Asheron's Call\acclient.exe"))
        if not exe.is_file():
            self.skipTest(f"no client install at {exe}")
        with exe.open("rb") as handle:
            image = handle.read(intro.HIDDEN_CLIENT_SCAN_BYTES)
        state, off = intro.find_hidden_start_site(image)
        self.assertEqual(state, intro.UNPATCHED)
        self.assertEqual(off, 0x119DD)   # Device::Init's caller, the show argument
        state, off = intro.find_hidden_style_site(image)
        self.assertEqual(state, intro.UNPATCHED)
        self.assertEqual(off, 0x3A580)   # Device::ChangePresentation, the style's top byte


def _cpp_range_patch(prefix: str) -> dict:
    """A multi-byte AcCodePatchSpec from multi_client_policy.h: signature, stock and patched
    arrays, and the patch index from the spec's initializer."""
    text = (REPO / "bridge" / "src" / "multi_client_policy.h").read_text(encoding="ascii")

    def array(name: str) -> bytes:
        body = re.search(name + r"\[\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
        body = re.sub(r"//[^\n]*", "", body)
        return bytes(int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", body))

    index = re.search(prefix + r"_PATCH\s*=\s*\{\s*" + prefix + r"_SIGNATURE,\s*sizeof\([^)]*\),\s*(\d+)",
                      text).group(1)
    scan = re.search(r"AC_DAT_READONLY_SCAN_BYTES\s*=\s*(0x[0-9A-Fa-f]+)", text).group(1)
    return {"signature": array(prefix + "_SIGNATURE"), "index": int(index),
            "stock": array(prefix + "_STOCK"), "patched": array(prefix + "_PATCHED"),
            "scan": int(scan, 16)}


class SecondClientPatchTests(unittest.TestCase):
    """The plain dev launch's half of #4238's multi-client patches (#4718)."""

    def test_python_constants_match_the_cpp_header(self) -> None:
        for mine in ("RUNNING_CHECK", "UNIQUE_PORT", "COOKIE_CONFIRMATION"):
            prefix = "AC_" + mine
            with self.subTest(prefix):
                cpp = _cpp_range_patch(prefix)
                self.assertEqual(getattr(intro, mine + "_SIGNATURE"), cpp["signature"])
                self.assertEqual(getattr(intro, mine + "_PATCH_INDEX"), cpp["index"])
                self.assertEqual(getattr(intro, mine + "_STOCK"), cpp["stock"])
                self.assertEqual(getattr(intro, mine + "_PATCHED"), cpp["patched"])
                self.assertEqual(intro.MULTI_CLIENT_SCAN_BYTES, cpp["scan"])

    def _image_with(self, signature: bytes, index: int, patch_range: bytes) -> bytes:
        buf = bytearray(b"\x90" * 4096)
        buf[1000:1000 + len(signature)] = signature
        buf[1000 + index:1000 + index + len(patch_range)] = patch_range
        return bytes(buf)

    def test_the_port_read_is_found_stock_patched_or_unknown(self) -> None:
        sig, index = intro.UNIQUE_PORT_SIGNATURE, intro.UNIQUE_PORT_PATCH_INDEX
        stock = self._image_with(sig, index, intro.UNIQUE_PORT_STOCK)
        self.assertEqual(intro.find_unique_port_site(stock), (intro.UNPATCHED, 1000 + index))
        patched = self._image_with(sig, index, intro.UNIQUE_PORT_PATCHED)
        self.assertEqual(intro.find_unique_port_site(patched)[0], intro.ALREADY)
        odd = self._image_with(sig, index, bytes(7))
        self.assertEqual(intro.find_unique_port_site(odd)[0], intro.UNKNOWN_BRANCH)
        self.assertEqual(intro.find_unique_port_site(b"\x90" * 4096)[0], intro.NOT_FOUND)

    def test_a_second_match_is_refused(self) -> None:
        sig = intro.RUNNING_CHECK_SIGNATURE
        buf = bytearray(b"\x90" * 4096)
        buf[100:100 + len(sig)] = sig
        buf[2000:2000 + len(sig)] = sig
        self.assertEqual(intro.find_running_check_site(bytes(buf))[0], intro.AMBIGUOUS)

    def test_cookie_confirmation_partial_write_requires_verified_rollback(self) -> None:
        index = intro.COOKIE_CONFIRMATION_PATCH_INDEX
        stock = intro.COOKIE_CONFIRMATION_STOCK
        image = self._image_with(intro.COOKIE_CONFIRMATION_SIGNATURE, index, stock)
        target = intro.IMAGE_BASE + 1000 + index

        for rollback_works in (True, False):
            with self.subTest(rollback_works=rollback_works):
                kernel = MagicMock()
                memory = bytearray(stock)

                def read(_kernel, _handle, address, _size):
                    return bytes(memory) if address == target else image

                def first_write(_handle, _address, data, _size, wrote):
                    memory[:3] = bytes(data)[:3]
                    wrote._obj.value = 3
                    return False

                def rollback(_handle, _address, data, size, wrote):
                    if rollback_works:
                        memory[:] = bytes(data)
                        wrote._obj.value = size
                    return rollback_works

                with (patch.object(intro, "_kernel32", return_value=kernel),
                      patch.object(intro, "_read", side_effect=read),
                      patch.object(intro, "_image_size", return_value=len(image))):
                    writes = iter((first_write, rollback))
                    kernel.WriteProcessMemory.side_effect = lambda *args: next(writes)(*args)
                    if rollback_works:
                        self.assertIn("restored stock bytes", intro.keep_cookie_retries(1234))
                        self.assertEqual(bytes(memory), stock)
                    else:
                        with self.assertRaises(intro.UnsafeCodePatch):
                            intro.keep_cookie_retries(1234)


if __name__ == "__main__":
    unittest.main()
