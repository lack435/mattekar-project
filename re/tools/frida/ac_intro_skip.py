"""Skip acclient's intro movies at the launch boundary (ADR 0006). NO frida.

Mattekar hides the client and enters the world through the bridge mailbox, so the
retail intro movies are dead time between CreateProcess and the character list. Decal
offers the same skip as an option ("SplashDisable" in its clientpatches.xml); here it
is unconditional, the way every spawn already forces -rodat on.

The patch is one byte in gmIntroUI's constructor. What it is, and why an empty intro
playlist is a supported state, is documented once -- in bridge/src/intro_skip_policy.h,
the C++ half of this used by achost.exe and acinject.exe. The constants below are a
hand-mirror of that header and are checked against it by
tools/harness/test_intro_skip.py.

The same module keeps the client's D3D9 device windowed (force_windowed, #1937): a
fresh AC install saves FullScreen=True, and a fullscreen-exclusive client cannot run
hidden. That patch is one byte in Device::LoadDisplayPreferences, documented in
bridge/src/windowed_policy.h (mirrored below and checked by the same test module);
the player's UserPreferences.ini is never touched.

A launch that hides the client also keeps its window from ever showing before the bridge
can hide it (start_hidden, #1939): two bytes documented in
bridge/src/hidden_client_policy.h and mirrored below. Only for a hidden launch -- a visible developer launch still shows the window.

TIMING: the constructor (and the device creation) runs during the client's own startup,
so the writes have to land before the client executes anything. Callers create the
process SUSPENDED, call skip_intro_movies() and force_windowed(), then resume_process().

Everything here FAILS OPEN: a failure returns a reason and leaves the client untouched.
An intro movie is a nuisance; a launch that did not happen is not.
"""

import ctypes
import struct
import sys
from ctypes import wintypes

# ---- mirror of bridge/src/intro_skip_policy.h ----
# Index BRANCH_INDEX is a WILDCARD: it is the condition byte we classify (and write),
# so the signature matches a stock client and one Decal already patched alike.
SIGNATURE = bytes((
    0x68, 0x47, 0x00, 0x00, 0x10,        # push 0x10000047  (the intro playlist DID)
    0x8B, 0xC8,                          # mov  ecx, eax
    0xFF, 0x92, 0xD0, 0x00, 0x00, 0x00,  # call dword ptr [edx+0xD0]
    0x84, 0xC0,                          # test al, al
    0x0F, 0x00,                          # j<cc> rel32 -- [16] is the condition
    0xCB, 0x00, 0x00, 0x00,              # ... past the enqueue loop
))
BRANCH_INDEX = 16
STOCK_BYTE = 0x84   # JE  -- movies play
PATCH_BYTE = 0x85   # JNE -- movies skipped
SCAN_BYTES = 0xF0000
IMAGE_BASE = 0x400000   # acclient.exe has no ASLR; re/offsets RVAs are relative to it

# ---- mirror of bridge/src/windowed_policy.h (#1937) ----
# Device::LoadDisplayPreferences ends by clearing presentation.FullScreen unless the
# client allows fullscreen; displacement 0 makes the clear unconditional, so the device
# is always windowed and UserPreferences.ini is never touched. Index
# WINDOWED_PATCH_INDEX is the wildcard displacement byte.
WINDOWED_SIGNATURE = bytes((
    0x8A, 0x0D, 0x02, 0x8B, 0x81, 0x00,  # mov  cl, byte ptr [0x818B02]
    0x84, 0xC9,                          # test cl, cl
    0x75, 0x00,                          # jne  rel8 -- [9] is the displacement
    0xC6, 0x40, 0x0C, 0x00,              # mov  byte ptr [eax+0x0C], 0
    0xB0, 0x01,                          # mov  al, 1
    0xC3,                                # ret
))
WINDOWED_PATCH_INDEX = 9
WINDOWED_STOCK_BYTE = 0x04   # jne over the clear -- fullscreen allowed
WINDOWED_PATCH_BYTE = 0x00   # jne +0 -- the clear always runs
WINDOWED_SCAN_BYTES = 0x40000

# ---- mirror of AC_DAT_READONLY_* in bridge/src/multi_client_policy.h (#4238) ----
# DiskDev::Open_File asks for read/write access unless its flags say read-only, which
# -rodat on does not set for portal, cell or local, and opens with FILE_SHARE_READ: a
# client holding them read/write keeps every other client from opening them. Displacement
# 0 makes every DAT open read-only, so a dev client shares them with a running game.
# Index DAT_READONLY_PATCH_INDEX is the wildcard displacement byte.
DAT_READONLY_SIGNATURE = bytes((
    0xF6, 0xC3, 0x04,                    # test bl, 4
    0xB8, 0x00, 0x00, 0x00, 0xC0,        # mov  eax, GENERIC_READ | GENERIC_WRITE
    0x74, 0x05,                          # je   +5 -- [9] is the displacement
    0xB8, 0x00, 0x00, 0x00, 0x80,        # mov  eax, GENERIC_READ
    0x33, 0xC9,                          # xor  ecx, ecx
))
DAT_READONLY_PATCH_INDEX = 9
DAT_READONLY_STOCK_BYTE = 0x05   # je over the read-only access
DAT_READONLY_PATCH_BYTE = 0x00   # je +0 -- always read-only
DAT_READONLY_SCAN_BYTES = 0x280000

# ---- mirror of AC_DAT_SHARE_* in bridge/src/multi_client_policy.h (#4238) ----
# The read-only access shares only reading, so it still fails while another client holds
# the file read/write (a plain retail client, or Decal's Dual Log). FILE_SHARE_WRITE joins
# FILE_SHARE_READ, as Dual Log makes it. Index DAT_SHARE_PATCH_INDEX is the wildcard byte.
DAT_SHARE_SIGNATURE = bytes((
    0xB8, 0x00, 0x00, 0x00, 0x80,        # mov  eax, GENERIC_READ
    0x33, 0xC9,                          # xor  ecx, ecx
    0x85, 0xC0,                          # test eax, eax
    0x79, 0x05,                          # jns  +5
    0xB9, 0x01, 0x00, 0x00, 0x00,        # mov  ecx, FILE_SHARE_READ -- [12] is the low byte
))
DAT_SHARE_PATCH_INDEX = 12
DAT_SHARE_STOCK_BYTE = 0x01   # FILE_SHARE_READ
DAT_SHARE_PATCH_BYTE = 0x03   # FILE_SHARE_READ | FILE_SHARE_WRITE
DAT_SHARE_SCAN_BYTES = 0x280000

# ---- mirror of bridge/src/hidden_client_policy.h (#1939) ----
# Two bytes keep a hidden launch's window from ever showing before the bridge can hide
# it. Device::Init's fifth argument is a "show" flag (WS_VISIBLE at creation, then
# ShowWindow / SetForegroundWindow / SetWindowPos); its one caller pushes a constant 1,
# and 0 creates the window hidden. Device::ChangePresentation rewrites the window style
# with WS_VISIBLE (0x12CA0000); top byte 0x02 drops just that bit. Each PATCH_INDEX is
# the wildcard byte.
HIDDEN_START_SIGNATURE = bytes((
    0x68, 0xB4, 0x83, 0x81, 0x00,  # push 0x8183B4
    0x6A, 0x01,                    # push 1 -- [6] is the show argument
    0x85, 0xC9,                    # test ecx, ecx
    0x0F, 0x95, 0xC1,              # setne cl
    0x68, 0x58, 0x02, 0x00, 0x00,  # push 600
    0x68, 0x20, 0x03, 0x00, 0x00,  # push 800
    0x50,                          # push eax
    0x51,                          # push ecx
    0xE8, 0x6C, 0xA0, 0x02, 0x00,  # call Device::Init
))
HIDDEN_START_PATCH_INDEX = 6
HIDDEN_START_STOCK_BYTE = 0x01   # show the window
HIDDEN_START_PATCH_BYTE = 0x00   # create it hidden, never show it
HIDDEN_STYLE_SIGNATURE = bytes((
    0x8A, 0x44, 0x24, 0x68,              # mov  al, byte ptr [esp+0x68]
    0x8B, 0x0D, 0xA4, 0x81, 0x83, 0x00,  # mov  ecx, dword ptr [0x8381A4]
    0xF6, 0xD8,                          # neg  al
    0x1B, 0xC0,                          # sbb  eax, eax
    0x25, 0x00, 0x00, 0x36, 0x7F,        # and  eax, 0x7F360000
    0x05, 0x00, 0x00, 0xCA, 0x12,        # add  eax, 0x12CA0000 -- [23] is the top byte
    0x50,                                # push eax
    0x6A, 0xF0,                          # push -16 (GWL_STYLE)
    0x51,                                # push ecx
    0xFF, 0x15, 0xB0, 0x73, 0x83, 0x00,  # call [0x8373B0] (SetWindowLongA)
))
HIDDEN_STYLE_PATCH_INDEX = 23
HIDDEN_STYLE_STOCK_BYTE = 0x12   # WS_VISIBLE | WS_CLIPCHILDREN
HIDDEN_STYLE_PATCH_BYTE = 0x02   # WS_CLIPCHILDREN only
HIDDEN_CLIENT_SCAN_BYTES = 0x40000

# ---- mirror of AC_RUNNING_CHECK_* / AC_UNIQUE_PORT_* in bridge/src/multi_client_policy.h ----
# Two more things stop a second client (#4238, #4718): Client::IsAlreadyRunning shows "There is
# a client already running" when the "Empyrean Client" semaphore exists (its JNE becomes a JMP),
# and two clients must not bind one UDP port (Client_Connect's read of the ComputeUniquePort
# preference becomes a constant 1). Each signature's patch range is a wildcard.
RUNNING_CHECK_SIGNATURE = bytes((
    0xFF, 0x15, 0x44, 0x31, 0x79, 0x00,  # call [CreateSemaphoreA]
    0x89, 0x86, 0x30, 0x01, 0x00, 0x00,  # mov  [esi+0x130], eax
    0xFF, 0x15, 0xB4, 0x30, 0x79, 0x00,  # call [GetLastError]
    0x3D, 0xB7, 0x00, 0x00, 0x00,        # cmp  eax, 0xB7
    0x75, 0x3A,                          # jne  +0x3A -- [23] is the opcode
))
RUNNING_CHECK_PATCH_INDEX = 23
RUNNING_CHECK_STOCK = bytes((0x75,))     # jne: show the dialog on a second client
RUNNING_CHECK_PATCHED = bytes((0xEB,))   # jmp: never "already running"

UNIQUE_PORT_SIGNATURE = bytes((
    0xFF, 0x15, 0xFC, 0x31, 0x79, 0x00,        # call [InterlockedIncrement]
    0x0F, 0xB6, 0x96, 0x10, 0x01, 0x00, 0x00,  # movzx edx, byte ptr [esi+0x110] -- patched
    0x8B, 0x86, 0x0C, 0x01, 0x00, 0x00,        # mov   eax, [esi+0x10C]
    0x50,                                      # push  eax
))
UNIQUE_PORT_PATCH_INDEX = 6
UNIQUE_PORT_STOCK = bytes((0x0F, 0xB6, 0x96, 0x10, 0x01, 0x00, 0x00))
UNIQUE_PORT_PATCHED = bytes((0xBA, 0x01, 0x00, 0x00, 0x00, 0x90, 0x90))  # mov edx, 1; nop; nop
MULTI_CLIENT_SCAN_BYTES = 0x280000       # AC_MULTI_CLIENT_SCAN_BYTES: covers every site

# Mirror AC_COOKIE_CONFIRMATION_* in bridge/src/multi_client_policy.h.
COOKIE_CONFIRMATION_SIGNATURE = bytes((
    0x56, 0x8B, 0xB5, 0x24, 0x01, 0x01, 0x00, 0x33, 0xC9, 0x3B, 0xF1, 0x74, 0x5F,
    0x8B, 0x46, 0x48, 0x83, 0xE8, 0x04,
    0x74, 0x1A, 0x48, 0x75, 0x54, 0x8B, 0x46, 0x70, 0x0B, 0x46, 0x74,
    0x8A, 0xC3, 0x74, 0x06, 0x89, 0x4E, 0x70, 0x89, 0x4E, 0x74,
    0x5E, 0x5F, 0x5D, 0x5B, 0xC2, 0x04, 0x00,
    0xF7, 0x85, 0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x75, 0x31,
    0x8B, 0x17, 0x33, 0xC0, 0x66, 0x8B, 0x85, 0x30, 0x01, 0x00, 0x00,
))
COOKIE_CONFIRMATION_PATCH_INDEX = 19
COOKIE_CONFIRMATION_STOCK = bytes((
    0x74, 0x1A, 0x48, 0x75, 0x54, 0x8B, 0x46, 0x70, 0x0B, 0x46, 0x74,
    0x8A, 0xC3, 0x74, 0x06, 0x89, 0x4E, 0x70, 0x89, 0x4E, 0x74,
    0x5E, 0x5F, 0x5D, 0x5B, 0xC2, 0x04, 0x00,
    0xF7, 0x85, 0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x75, 0x31,
))
COOKIE_CONFIRMATION_PATCHED = bytes((
    0x74, 0x13,
    0x48, 0x75, 0x54, 0x8B, 0x46, 0x70, 0x0B, 0x46, 0x74,
    0x74, 0x4C, 0x89, 0x4E, 0x70, 0x89, 0x4E, 0x74, 0xEB, 0x44,
    0xF6, 0x85, 0x2A, 0x01, 0x00, 0x00, 0x04, 0x75, 0x3B,
    0x83, 0xBD, 0x24, 0x01, 0x00, 0x00, 0x00, 0x74, 0x32,
    0x90,
))

NOT_FOUND = "not_found"
AMBIGUOUS = "ambiguous"
UNPATCHED = "unpatched"
ALREADY = "already"
UNKNOWN_BRANCH = "unknown_branch"


def _find(image, signature, index, stock, patch):
    """(state, offset) of the wildcard byte at `index` of `signature` in `image`.
    Matching is exhaustive rather than first-hit: a second match means the signature no
    longer names one place, and patching the first one would be a guess."""
    prefix = signature[:index]
    suffix = signature[index + 1:]
    found = None
    start = 0
    while True:
        i = image.find(prefix, start)
        if i < 0:
            break
        end = i + len(signature)
        if end <= len(image) and image[i + index + 1:end] == suffix:
            if found is not None:
                return AMBIGUOUS, 0
            found = i
        start = i + 1
    if found is None:
        return NOT_FOUND, 0
    off = found + index
    byte = image[off]
    if byte == stock:
        return UNPATCHED, off
    if byte == patch:
        return ALREADY, off
    return UNKNOWN_BRANCH, off


def _find_range(image, signature, index, stock, patch):
    """_find for a multi-byte patch range: (state, offset) of signature[index:index+len(stock)],
    which is the wildcard, classified as stock, patched or neither."""
    size = len(stock)
    prefix = signature[:index]
    suffix = signature[index + size:]
    found = None
    start = 0
    while True:
        i = image.find(prefix, start)
        if i < 0:
            break
        end = i + len(signature)
        if end <= len(image) and image[i + index + size:end] == suffix:
            if found is not None:
                return AMBIGUOUS, 0
            found = i
        start = i + 1
    if found is None:
        return NOT_FOUND, 0
    off = found + index
    current = image[off:off + size]
    if current == stock:
        return UNPATCHED, off
    if current == patch:
        return ALREADY, off
    return UNKNOWN_BRANCH, off


def find_running_check_site(image):
    """(state, patch_offset) for Client::IsAlreadyRunning's branch in `image`."""
    return _find_range(image, RUNNING_CHECK_SIGNATURE, RUNNING_CHECK_PATCH_INDEX,
                       RUNNING_CHECK_STOCK, RUNNING_CHECK_PATCHED)


def find_unique_port_site(image):
    """(state, patch_offset) for Client_Connect's ComputeUniquePort read in `image`."""
    return _find_range(image, UNIQUE_PORT_SIGNATURE, UNIQUE_PORT_PATCH_INDEX,
                       UNIQUE_PORT_STOCK, UNIQUE_PORT_PATCHED)


def find_cookie_confirmation_site(image):
    return _find_range(image, COOKIE_CONFIRMATION_SIGNATURE, COOKIE_CONFIRMATION_PATCH_INDEX,
                       COOKIE_CONFIRMATION_STOCK, COOKIE_CONFIRMATION_PATCHED)


def find_site(image):
    """(state, branch_offset) for the intro-movie branch in `image` (the first
    SCAN_BYTES of the mapped client, or less)."""
    return _find(image, SIGNATURE, BRANCH_INDEX, STOCK_BYTE, PATCH_BYTE)


def find_windowed_site(image):
    """(state, patch_offset) for the display-preference gate in `image` (the first
    WINDOWED_SCAN_BYTES of the mapped client, or less)."""
    return _find(image, WINDOWED_SIGNATURE, WINDOWED_PATCH_INDEX, WINDOWED_STOCK_BYTE,
                 WINDOWED_PATCH_BYTE)


def find_dat_readonly_site(image):
    """(state, patch_offset) for DiskDev::Open_File's read-only test in `image`."""
    return _find(image, DAT_READONLY_SIGNATURE, DAT_READONLY_PATCH_INDEX,
                 DAT_READONLY_STOCK_BYTE, DAT_READONLY_PATCH_BYTE)


def find_dat_share_site(image):
    """(state, patch_offset) for DiskDev::Open_File's read-only share mode in `image`."""
    return _find(image, DAT_SHARE_SIGNATURE, DAT_SHARE_PATCH_INDEX,
                 DAT_SHARE_STOCK_BYTE, DAT_SHARE_PATCH_BYTE)


def find_hidden_start_site(image):
    """(state, patch_offset) for Device::Init's show argument in `image` (the first
    HIDDEN_CLIENT_SCAN_BYTES of the mapped client, or less)."""
    return _find(image, HIDDEN_START_SIGNATURE, HIDDEN_START_PATCH_INDEX,
                 HIDDEN_START_STOCK_BYTE, HIDDEN_START_PATCH_BYTE)


def find_hidden_style_site(image):
    """(state, patch_offset) for ChangePresentation's window style in `image`."""
    return _find(image, HIDDEN_STYLE_SIGNATURE, HIDDEN_STYLE_PATCH_INDEX,
                 HIDDEN_STYLE_STOCK_BYTE, HIDDEN_STYLE_PATCH_BYTE)


# ---- Win32 (bound lazily: find_site above is pure, and its offline tests run on the
# Linux CI runner, where there is no kernel32 to load at import time) ----
PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_VM_OPERATION = 0x0008
PROCESS_VM_READ = 0x0010
PROCESS_VM_WRITE = 0x0020
THREAD_SUSPEND_RESUME = 0x0002
TH32CS_SNAPTHREAD = 0x00000004
PAGE_EXECUTE_READWRITE = 0x40
INVALID_HANDLE = ctypes.c_void_p(-1).value

_k32 = None


def _kernel32():
    global _k32
    if _k32 is None:
        k = ctypes.WinDLL("kernel32", use_last_error=True)
        k.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        k.OpenProcess.restype = wintypes.HANDLE
        k.OpenThread.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        k.OpenThread.restype = wintypes.HANDLE
        k.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                        ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
        k.ReadProcessMemory.restype = wintypes.BOOL
        k.WriteProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                         ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
        k.WriteProcessMemory.restype = wintypes.BOOL
        k.VirtualProtectEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t,
                                       wintypes.DWORD, ctypes.POINTER(wintypes.DWORD)]
        k.VirtualProtectEx.restype = wintypes.BOOL
        k.FlushInstructionCache.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t]
        k.FlushInstructionCache.restype = wintypes.BOOL
        k.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
        k.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
        # Spell these out: without argtypes ctypes would pass the snapshot HANDLE as a
        # C int and truncate anything above 2^31 on 64-bit Python.
        k.Thread32First.argtypes = [wintypes.HANDLE, ctypes.POINTER(_THREADENTRY32)]
        k.Thread32First.restype = wintypes.BOOL
        k.Thread32Next.argtypes = [wintypes.HANDLE, ctypes.POINTER(_THREADENTRY32)]
        k.Thread32Next.restype = wintypes.BOOL
        k.ResumeThread.argtypes = [wintypes.HANDLE]
        k.ResumeThread.restype = wintypes.DWORD
        k.CloseHandle.argtypes = [wintypes.HANDLE]
        _k32 = k
    return _k32


class _THREADENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                ("th32ThreadID", wintypes.DWORD), ("th32OwnerProcessID", wintypes.DWORD),
                ("tpBasePri", wintypes.LONG), ("tpDeltaPri", wintypes.LONG),
                ("dwFlags", wintypes.DWORD)]


def _read(k, handle, addr, size):
    buf = (ctypes.c_char * size)()
    got = ctypes.c_size_t(0)
    ok = k.ReadProcessMemory(handle, ctypes.c_void_p(addr), buf, size, ctypes.byref(got))
    return bytes(buf) if ok and got.value == size else None


def _image_size(k, handle):
    """SizeOfImage when a 32-bit acclient-shaped PE really is mapped at IMAGE_BASE,
    else None. The headers are re-validated rather than trusted, so a rebased or
    substituted image is skipped instead of written into blind."""
    dos = _read(k, handle, IMAGE_BASE, 64)
    if not dos or dos[:2] != b"MZ":
        return None
    lfanew = struct.unpack_from("<I", dos, 0x3C)[0]
    if lfanew == 0 or lfanew > 0x1000:
        return None
    nt = _read(k, handle, IMAGE_BASE + lfanew, 120)
    if not nt or nt[:4] != bytes((0x50, 0x45, 0, 0)):     # "PE\0\0"
        return None
    machine = struct.unpack_from("<H", nt, 4)[0]
    magic = struct.unpack_from("<H", nt, 24)[0]
    image_base = struct.unpack_from("<I", nt, 24 + 28)[0]
    size_of_image = struct.unpack_from("<I", nt, 24 + 56)[0]
    if machine != 0x014C or magic != 0x010B or image_base != IMAGE_BASE:
        return None
    return size_of_image


class UnsafeCodePatch(RuntimeError):
    """A failed startup patch could not be verified or restored."""


def _patch(pid, scan_bytes, find, patch_byte, what, messages):
    """Find and write one byte (or, given bytes, that range) in client `pid` (created SUSPENDED). `what` names the
    site in failure reasons; `messages` maps ALREADY / NOT_FOUND / AMBIGUOUS /
    UNKNOWN_BRANCH / "done" / "readback" to the one-line reason. Returns a reason,
    and restores the original bytes on a failed write. Raises UnsafeCodePatch
    when it cannot establish that the suspended client is safe to resume."""
    k = _kernel32()
    handle = k.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ |
                           PROCESS_VM_WRITE | PROCESS_VM_OPERATION, False, pid)
    if not handle:
        return "OpenProcess failed (err %d) -- left alone" % ctypes.get_last_error()
    try:
        size_of_image = _image_size(k, handle)
        if not size_of_image:
            return "acclient image header did not validate at its fixed base -- left alone"
        image = _read(k, handle, IMAGE_BASE, min(scan_bytes, size_of_image))
        if image is None:
            return "could not read the client image -- left alone"
        state, off = find(image)
        if state != UNPATCHED:
            return messages[state]

        target = IMAGE_BASE + off
        data = bytes((patch_byte,)) if isinstance(patch_byte, int) else bytes(patch_byte)
        size = len(data)
        old = wintypes.DWORD(0)
        if not k.VirtualProtectEx(handle, ctypes.c_void_p(target), size,
                                  PAGE_EXECUTE_READWRITE, ctypes.byref(old)):
            return "VirtualProtectEx on the %s failed -- left alone" % what
        try:
            patched = (ctypes.c_char * size).from_buffer_copy(data)
            wrote = ctypes.c_size_t(0)
            ok = k.WriteProcessMemory(handle, ctypes.c_void_p(target), patched, size,
                                      ctypes.byref(wrote)) and wrote.value == size
            verify = _read(k, handle, target, size)
            if ok and verify == data:
                return messages["done"]
            original = image[off:off + size]
            if verify != original:
                stock = (ctypes.c_char * size).from_buffer_copy(original)
                k.WriteProcessMemory(handle, ctypes.c_void_p(target), stock, size, ctypes.byref(wrote))
                if _read(k, handle, target, size) != original:
                    raise UnsafeCodePatch(f"could not restore the {what} startup patch")
            return messages["readback"]
        finally:
            back = wintypes.DWORD(0)
            k.VirtualProtectEx(handle, ctypes.c_void_p(target), size, old, ctypes.byref(back))
            k.FlushInstructionCache(handle, ctypes.c_void_p(target), size)
    finally:
        k.CloseHandle(handle)


def skip_intro_movies(pid):
    """Patch the intro-movie branch in client `pid` (created SUSPENDED). Returns a
    one-line reason, always. Idempotent, and safe on a client Decal already patched."""
    return _patch(pid, SCAN_BYTES, find_site, PATCH_BYTE, "intro-movie branch", {
        ALREADY: "already skipped (Decal's SplashDisable patch is in place)",
        NOT_FOUND: "intro-movie site not found in this client build -- left alone",
        AMBIGUOUS: "intro-movie signature matched more than once -- left alone",
        UNKNOWN_BRANCH: "intro-movie branch is neither JE nor JNE -- left alone",
        "readback": "intro-movie patch did not read back -- movies may still play",
        "done": "skipped (intro-movie branch patched)",
    })


def force_windowed(pid):
    """Patch the display-preference gate in client `pid` (created SUSPENDED) so its
    D3D9 device is always windowed (#1937). Returns a one-line reason, always."""
    return _patch(pid, WINDOWED_SCAN_BYTES, find_windowed_site, WINDOWED_PATCH_BYTE,
                  "display-preference branch", {
        ALREADY: "already windowed (display-preference gate already patched)",
        NOT_FOUND: "display-preference site not found in this client build -- left alone",
        AMBIGUOUS: "display-preference signature matched more than once -- left alone",
        UNKNOWN_BRANCH: "display-preference branch has an unexpected displacement -- left alone",
        "readback": "display-preference patch did not read back -- the client may go fullscreen",
        "done": "windowed (display-preference gate patched; UserPreferences.ini untouched)",
    })


def share_dats(pid):
    """Patch DiskDev::Open_File in client `pid` (created SUSPENDED) so every DAT opens
    read-only and shared for reading and writing, as MattekarHost's clients do (#4238): a
    dev client then never locks a running game out of the DATs, nor is locked out by a
    client holding them read/write. Two independent bytes. Returns a one-line reason."""
    access = _patch(pid, DAT_READONLY_SCAN_BYTES, find_dat_readonly_site, DAT_READONLY_PATCH_BYTE,
                    "DAT open", {
        ALREADY: "already read-only",
        NOT_FOUND: "DAT open not found in this client build -- left alone",
        AMBIGUOUS: "DAT open matched more than once -- left alone",
        UNKNOWN_BRANCH: "DAT open has an unexpected displacement -- left alone",
        "readback": "read-only DAT patch did not read back -- the DATs may stay locked",
        "done": "read-only",
    })
    # Sharing writes is only safe for a read-only client: one that kept read/write access
    # (the access site unrecognized, or its write failed) is left exactly as retail has it.
    if access not in ("read-only", "already read-only"):
        return f"{access}, share mode left as is (the access is not read-only)"
    share = _patch(pid, DAT_SHARE_SCAN_BYTES, find_dat_share_site, DAT_SHARE_PATCH_BYTE,
                   "DAT share mode", {
        ALREADY: "already shared for reading and writing",
        NOT_FOUND: "DAT share mode not found in this client build -- left alone",
        AMBIGUOUS: "DAT share mode matched more than once -- left alone",
        UNKNOWN_BRANCH: "DAT share mode has an unexpected value -- left alone",
        "readback": "DAT share-mode patch did not read back",
        "done": "shared for reading and writing",
    })
    return f"{access}, {share}"


def allow_second_client(pid):
    """Patch client `pid` (created SUSPENDED) so it starts beside another client on this machine,
    as MattekarHost's and acinject's clients do (#4238, #4718): no "client already running"
    dialog, and its own UDP port. Harmless for a lone client. Returns a one-line reason."""
    running = _patch(pid, MULTI_CLIENT_SCAN_BYTES, find_running_check_site, RUNNING_CHECK_PATCHED,
                     "already-running check", {
        ALREADY: "already-running check already off",
        NOT_FOUND: "already-running check not found in this client build -- left alone",
        AMBIGUOUS: "already-running check matched more than once -- left alone",
        UNKNOWN_BRANCH: "already-running check has an unexpected branch -- left alone",
        "readback": "already-running patch did not read back",
        "done": "already-running check off",
    })
    port = _patch(pid, MULTI_CLIENT_SCAN_BYTES, find_unique_port_site, UNIQUE_PORT_PATCHED,
                  "unique-port read", {
        ALREADY: "unique port already forced",
        NOT_FOUND: "unique-port read not found in this client build -- left alone",
        AMBIGUOUS: "unique-port read matched more than once -- left alone",
        UNKNOWN_BRANCH: "unique-port read has unexpected bytes -- left alone",
        "readback": "unique-port patch did not read back",
        "done": "unique port forced",
    })
    return f"{running}, {port}"


def keep_cookie_retries(pid):
    """Keep the login cookie until an accepted sequenced packet confirms it."""
    return _patch(pid, MULTI_CLIENT_SCAN_BYTES, find_cookie_confirmation_site,
                  COOKIE_CONFIRMATION_PATCHED, "cookie confirmation", {
        ALREADY: "sequenced confirmation already required",
        NOT_FOUND: "cookie confirmation not found in this client build -- left alone",
        AMBIGUOUS: "cookie confirmation matched more than once -- left alone",
        UNKNOWN_BRANCH: "cookie confirmation has unexpected bytes -- left alone",
        "readback": "cookie confirmation write failed -- restored stock bytes",
        "done": "sequenced confirmation required",
    })


def start_hidden(pid):
    """Patch client `pid` (created SUSPENDED) so its window is never shown before the
    bridge can hide it (#1939): Device::Init creates it hidden, and ChangePresentation's
    style rewrite leaves it hidden. Only for a launch that hides the client. Returns
    (start reason, style reason), always; each site fails open on its own."""
    start = _patch(pid, HIDDEN_CLIENT_SCAN_BYTES, find_hidden_start_site,
                   HIDDEN_START_PATCH_BYTE, "startup show argument", {
        ALREADY: "already hidden (startup show argument already patched)",
        NOT_FOUND: "startup show site not found in this client build -- left alone",
        AMBIGUOUS: "startup show signature matched more than once -- left alone",
        UNKNOWN_BRANCH: "startup show argument has an unexpected value -- left alone",
        "readback": "startup show patch did not read back -- the window may show until "
                    "the bridge hides it",
        "done": "hidden (startup show argument patched; the window is created hidden)",
    })
    style = _patch(pid, HIDDEN_CLIENT_SCAN_BYTES, find_hidden_style_site,
                   HIDDEN_STYLE_PATCH_BYTE, "presentation style", {
        ALREADY: "already hidden (presentation style already patched)",
        NOT_FOUND: "presentation style site not found in this client build -- left alone",
        AMBIGUOUS: "presentation style signature matched more than once -- left alone",
        UNKNOWN_BRANCH: "presentation style has an unexpected value -- left alone",
        "readback": "presentation style patch did not read back -- the window may show "
                    "until the bridge hides it",
        "done": "hidden (presentation style patched; style rewrites keep it hidden)",
    })
    return start, style


def resume_process(pid):
    """Resume every thread of `pid` (a CREATE_SUSPENDED process has exactly one).
    True once at least one thread was resumed; False means the client is still frozen
    and the caller must not leave it that way."""
    k = _kernel32()
    snap = k.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
    if not snap or snap == INVALID_HANDLE:
        return False
    resumed = False
    try:
        entry = _THREADENTRY32()
        entry.dwSize = ctypes.sizeof(_THREADENTRY32)
        more = k.Thread32First(snap, ctypes.byref(entry))
        while more:
            if entry.th32OwnerProcessID == pid:
                thread = k.OpenThread(THREAD_SUSPEND_RESUME, False, entry.th32ThreadID)
                if thread:
                    if k.ResumeThread(thread) != 0xFFFFFFFF:
                        resumed = True
                    k.CloseHandle(thread)
            more = k.Thread32Next(snap, ctypes.byref(entry))
    finally:
        k.CloseHandle(snap)
    return resumed


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: py ac_intro_skip.py <pid>")
    print(skip_intro_movies(int(sys.argv[1])))
    print(force_windowed(int(sys.argv[1])))
