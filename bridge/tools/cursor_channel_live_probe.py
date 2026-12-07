#!/usr/bin/env python3
"""Bounded live proof for ADR 0023's v59 committed cursor channel."""

import ctypes
from ctypes import wintypes
import argparse
import json
import mmap
import struct
import sys
import time

import shmem_read as layout


FILE_MAP_ALL_ACCESS = 0x000F001F
WAIT_OBJECT_0 = 0
WAIT_ABANDONED = 0x80
LEGACY_EVENTS_OFFSET = 32
LEGACY_RESULTS_OFFSET = 32 + layout.LEGACY_INPUT_CAPACITY * layout.LEGACY_INPUT_EVENT_SIZE
WM_MOUSEMOVE = 0x0200
AC_LEGACY_INPUT_WINDOW = 1
AC_LEGACY_INPUT_EVENT_SYNTHETIC = 1 << 3
AC_LEGACY_INPUT_RESULT_NOT_CONSUMED = 2
AC_LEGACY_INPUT_RESULT_FLAG_CLIENT_REACHED = 1 << 0
AC_CURSOR_FLAG_VALID = 1 << 2
AC_CURSOR_FLAG_POST_DISPATCH = 1 << 3


def sequence_after_or_equal(value, reference):
    return ((value - reference) & 0xFFFFFFFF) < 0x80000000


def point_lparam(x, y):
    return (x & 0xFFFF) | ((y & 0xFFFF) << 16)


def read_cursor(mapping):
    values = struct.unpack_from("<6I2i5Ii2I", mapping, layout.CURSOR_STATE_OFF)
    if values[0] & 1:
        return None
    again = struct.unpack_from("<6I2i5Ii2I", mapping, layout.CURSOR_STATE_OFF)
    if values[0] != again[0]:
        return None
    return {
        "seq": again[0],
        "bridge_epoch": again[1],
        "commit_sequence": again[2],
        "client_tick_ms": again[3],
        "input_fence": again[4],
        "source_did": again[5],
        "hotspot": [again[6], again[7]],
        "role": again[8],
        "mode": again[9],
        "flags": again[10],
        "classification": again[11],
        "application_generation": again[12],
        "busy_counter": again[13],
        "reserved": [again[14], again[15]],
    }


def open_mapping(kernel32):
    for name in layout.NAMES:
        handle = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, name)
        if not handle:
            continue
        try:
            mapping = mmap.mmap(-1, layout.TOTAL, tagname=name, access=mmap.ACCESS_WRITE)
            return mapping, name.split("\\", 1)[0]
        finally:
            kernel32.CloseHandle(handle)
    sys.exit(f"writable shared memory {layout.NAMES} not found")


def percentile(values, percent):
    if not values:
        return None
    ordered = sorted(values)
    index = round((len(ordered) - 1) * percent / 100.0)
    return round(ordered[index], 3)


def watch_cursor(seconds, interval_ms, summary_only):
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    class CursorInfo(ctypes.Structure):
        _fields_ = (
            ("cbSize", wintypes.DWORD),
            ("flags", wintypes.DWORD),
            ("hCursor", wintypes.HANDLE),
            ("ptScreenPos", wintypes.POINT),
        )
    user32.GetCursorInfo.argtypes = (ctypes.POINTER(CursorInfo),)
    user32.GetCursorInfo.restype = wintypes.BOOL
    kernel32.OpenFileMappingW.restype = wintypes.HANDLE
    kernel32.OpenFileMappingW.argtypes = (
        wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    mapping, _scope = open_mapping(kernel32)
    print("cursor watch starts in 3 seconds", flush=True)
    time.sleep(3.0)
    started = time.monotonic()
    deadline = started + seconds
    transitions = []
    platform_handle_counts = {}
    platform_transition_count = 0
    last_platform_handle = None
    last_seq = None
    sample_count = 0
    while time.monotonic() < deadline:
        cursor = read_cursor(mapping)
        cursor_info = CursorInfo()
        cursor_info.cbSize = ctypes.sizeof(CursorInfo)
        if user32.GetCursorInfo(ctypes.byref(cursor_info)):
            platform_handle = int(cursor_info.hCursor or 0)
            platform_handle_key = f"0x{platform_handle:016X}"
            platform_handle_counts[platform_handle_key] = (
                platform_handle_counts.get(platform_handle_key, 0) + 1
            )
            if (last_platform_handle is not None and
                    platform_handle != last_platform_handle):
                platform_transition_count += 1
            last_platform_handle = platform_handle
        sample_count += 1
        if cursor is not None and cursor["seq"] != last_seq:
            cursor["elapsed_ms"] = round((time.monotonic() - started) * 1000.0, 3)
            transitions.append(cursor)
            last_seq = cursor["seq"]
        time.sleep(interval_ms / 1000.0)
    mapping.close()
    action_exit_arrow_ms = []
    role_counts = {}
    source_did_counts = {}
    visual_state_counts = {}
    zero_fence_count = 0
    pending_action_exit_ms = None
    previous_role = None
    for cursor in transitions:
        role = cursor["role"]
        role_counts[str(role)] = role_counts.get(str(role), 0) + 1
        source_did = f"0x{cursor['source_did']:08X}"
        source_did_counts[source_did] = source_did_counts.get(source_did, 0) + 1
        visual_state = (
            f"{source_did}/hot={cursor['hotspot'][0]},{cursor['hotspot'][1]}"
            f"/class={cursor['classification']}/flags=0x{cursor['flags']:X}"
        )
        visual_state_counts[visual_state] = visual_state_counts.get(visual_state, 0) + 1
        if cursor["input_fence"] == 0:
            zero_fence_count += 1
        if previous_role == 2 and role == 1:
            pending_action_exit_ms = cursor["elapsed_ms"]
        elif role == 2 and pending_action_exit_ms is not None:
            action_exit_arrow_ms.append(
                cursor["elapsed_ms"] - pending_action_exit_ms)
            pending_action_exit_ms = None
        elif role != 1:
            pending_action_exit_ms = None
        previous_role = role
    result = {
        "seconds": seconds,
        "interval_ms": interval_ms,
        "sample_count": sample_count,
        "transition_count": len(transitions),
        "role_counts": role_counts,
        "source_did_counts": source_did_counts,
        "visual_state_counts": visual_state_counts,
        "platform_handle_counts": platform_handle_counts,
        "platform_transition_count": platform_transition_count,
        "zero_fence_count": zero_fence_count,
        "action_exit_arrow_ms": {
            "count": len(action_exit_arrow_ms),
            "p50": percentile(action_exit_arrow_ms, 50),
            "p90": percentile(action_exit_arrow_ms, 90),
            "p95": percentile(action_exit_arrow_ms, 95),
            "p99": percentile(action_exit_arrow_ms, 99),
            "max": round(max(action_exit_arrow_ms), 3)
                if action_exit_arrow_ms else None,
        },
    }
    if not summary_only:
        result["transitions"] = transitions
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0


def main():
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenFileMappingW.restype = wintypes.HANDLE
    kernel32.OpenFileMappingW.argtypes = (
        wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    kernel32.CreateMutexW.restype = wintypes.HANDLE
    kernel32.CreateMutexW.argtypes = (
        wintypes.LPVOID, wintypes.BOOL, wintypes.LPCWSTR)
    kernel32.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
    kernel32.ReleaseMutex.argtypes = (wintypes.HANDLE,)
    kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
    mapping, scope = open_mapping(kernel32)
    channel = layout.LEGACY_INPUT_OFF
    mutex = kernel32.CreateMutexW(None, False, scope + "\\AC1Bridge.InputMutex")
    if not mutex:
        mapping.close()
        sys.exit("bridge input mutex is unavailable")
    wait = kernel32.WaitForSingleObject(mutex, 100)
    if wait not in (WAIT_OBJECT_0, WAIT_ABANDONED):
        kernel32.CloseHandle(mutex)
        mapping.close()
        sys.exit("bridge input mutex is busy")

    points = [(376, 284), (391, 299), (407, 315)]
    try:
        control_seq, control_flags, request_seq = struct.unpack_from(
            "<3I", mapping, layout.LEGACY_VIEW_OFF)
        write_seq, read_seq, result_write, result_read = struct.unpack_from(
            "<4I", mapping, channel)
        status_flags, failure = struct.unpack_from("<2I", mapping, channel + 16)
        if control_seq & 1 or control_flags != 0 or request_seq != 0:
            sys.exit("Original View input ownership is active or unstable")
        if write_seq != read_seq or (status_flags & 1) == 0 or failure != 0:
            sys.exit("legacy input queue is not ready and empty")
        if ((result_write - result_read) & 0xFFFFFFFF) > 60:
            sys.exit("legacy result ring lacks space for the bounded proof")
        extension_magic, extension_schema, extension_size, bridge_epoch = (
            struct.unpack_from("<4I", mapping, layout.INVENTORY_EXTENSION_OFF)
        )
        if (extension_magic != layout.INVENTORY_EXTENSION_MAGIC or
                extension_schema != layout.INVENTORY_EXTENSION_SCHEMA or
                extension_size != layout.INVENTORY_EXTENSION_SIZE or
                bridge_epoch == 0):
            sys.exit("current bridge epoch is unavailable")
        mode_generation = None
        for age in range(layout.LEGACY_INPUT_CAPACITY):
            publication = (result_write - age) & 0xFFFFFFFF
            if publication == 0:
                break
            slot = ((publication - 1) & 0xFFFFFFFF) % layout.LEGACY_INPUT_CAPACITY
            offset = channel + LEGACY_RESULTS_OFFSET + slot * layout.LEGACY_INPUT_RESULT_SIZE
            event_sequence, record_epoch, record_generation, status = struct.unpack_from(
                "<4I", mapping, offset)
            if (event_sequence != 0 and status != 5 and
                    record_epoch == bridge_epoch and record_generation != 0):
                mode_generation = record_generation
                break
        if mode_generation is None:
            mode_generation = 1
        sequence = write_seq
        for x, y in points:
            sequence = (sequence + 1) & 0xFFFFFFFF
            slot = ((sequence - 1) & 0xFFFFFFFF) % layout.LEGACY_INPUT_CAPACITY
            offset = channel + LEGACY_EVENTS_OFFSET + slot * layout.LEGACY_INPUT_EVENT_SIZE
            mapping[offset:offset + layout.LEGACY_INPUT_EVENT_SIZE] = bytes(
                layout.LEGACY_INPUT_EVENT_SIZE)
            struct.pack_into("<8I2i2I", mapping, offset,
                             sequence, bridge_epoch, mode_generation,
                             AC_LEGACY_INPUT_WINDOW, WM_MOUSEMOVE, 0,
                             point_lparam(x, y), AC_LEGACY_INPUT_EVENT_SYNTHETIC,
                             x, y, 0, int(time.time() * 1000) & 0xFFFFFFFF)
        struct.pack_into("<I", mapping, channel, sequence)
        mapping.flush()
    finally:
        kernel32.ReleaseMutex(mutex)

    deadline = time.monotonic() + 5.0
    while time.monotonic() < deadline:
        current_read, current_result_write = struct.unpack_from(
            "<2I", mapping, channel + 4)
        cursor = read_cursor(mapping)
        if (current_read == sequence and current_result_write >= result_write + len(points) and
                cursor is not None and cursor["bridge_epoch"] == bridge_epoch and
                sequence_after_or_equal(cursor["input_fence"], sequence)):
            break
        time.sleep(0.02)
    else:
        mapping.close()
        sys.exit("cursor channel did not reach the final input fence")

    first = cursor
    time.sleep(0.75)
    settled = read_cursor(mapping)
    current_result_write = struct.unpack_from("<I", mapping, channel + 8)[0]
    results = []
    for publication in range(result_write + 1, current_result_write + 1):
        slot = ((publication - 1) & 0xFFFFFFFF) % layout.LEGACY_INPUT_CAPACITY
        offset = channel + LEGACY_RESULTS_OFFSET + slot * layout.LEGACY_INPUT_RESULT_SIZE
        record = struct.unpack_from("<8I", mapping, offset)
        results.append({
            "publication": publication,
            "event_sequence": record[0],
            "bridge_epoch": record[1],
            "mode_generation": record[2],
            "status": record[3],
            "flags": record[4],
            "cursor_did": record[6],
        })
    control_still_inactive = True
    result_acknowledged = False
    wait = kernel32.WaitForSingleObject(mutex, 100)
    if wait in (WAIT_OBJECT_0, WAIT_ABANDONED):
        try:
            control_seq, control_flags, request_seq = struct.unpack_from(
                "<3I", mapping, layout.LEGACY_VIEW_OFF)
            control_still_inactive = (
                (control_seq & 1) == 0 and
                control_flags == 0 and
                request_seq == 0
            )
            if control_still_inactive:
                struct.pack_into("<I", mapping, channel + 12, current_result_write)
                mapping.flush()
                result_acknowledged = True
        finally:
            kernel32.ReleaseMutex(mutex)
    kernel32.CloseHandle(mutex)
    mapping.close()
    if not control_still_inactive:
        sys.exit("Original View input ownership changed before result acknowledgement")
    if not result_acknowledged:
        sys.exit("legacy result ring acknowledgement mutex was unavailable")
    ok = (
        first is not None and settled is not None and
        first["bridge_epoch"] == bridge_epoch and
        first["input_fence"] == sequence and
        (first["flags"] & (AC_CURSOR_FLAG_VALID | AC_CURSOR_FLAG_POST_DISPATCH)) ==
        (AC_CURSOR_FLAG_VALID | AC_CURSOR_FLAG_POST_DISPATCH) and
        first["reserved"] == [0, 0] and
        settled["commit_sequence"] == first["commit_sequence"] and
        settled["application_generation"] == first["application_generation"] and
        [entry["event_sequence"] for entry in results] ==
        list(range(write_seq + 1, sequence + 1)) and
        all(entry["bridge_epoch"] == bridge_epoch and
            entry["mode_generation"] == mode_generation and
            entry["status"] == AC_LEGACY_INPUT_RESULT_NOT_CONSUMED and
            (entry["flags"] & AC_LEGACY_INPUT_RESULT_FLAG_CLIENT_REACHED) != 0
            for entry in results))
    print(json.dumps({
        "ok": ok,
        "batch": {"first_sequence": write_seq + 1, "final_sequence": sequence,
                  "points": points},
        "cursor": first,
        "settled": settled,
        "results": results,
    }, indent=2, sort_keys=True))
    return 0 if ok else 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--watch", type=float, metavar="SECONDS")
    parser.add_argument("--interval-ms", type=float, default=2.0)
    parser.add_argument("--summary-only", action="store_true")
    args = parser.parse_args()
    if args.watch is not None:
        sys.exit(watch_cursor(args.watch, args.interval_ms, args.summary_only))
    sys.exit(main())
