#!/usr/bin/env python3
"""Run the ADR 0022 P0 shared-memory capture benchmark.

The injected JavaScript owns D3D9 readback and publishes a bounded three-slot
seqlock ring. This process is the independent consumer: it copies coherent
frames, measures producer-to-consumer age and gaps, and reports lapping. It is
development-only and does not change the shipping bridge protocol.
"""

from __future__ import annotations

import argparse
import ctypes
import json
import math
import mmap
import multiprocessing
import os
import queue
import statistics
import struct
import sys
import threading
import time
import zlib

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    frida = None

HERE = os.path.dirname(os.path.abspath(__file__))
TARGET = "acclient.exe"
MAGIC = 0x3050564F
HEADER_BYTES = 128
SLOT_HEADER_BYTES = 16
CONSUMER_READY_OFFSET = 76
FILE_MAP_ALL_ACCESS = 0x000F001F
PAGE_READWRITE = 0x04
ENTRY_TARGET_MS = 100.0


class SecurityAttributes(ctypes.Structure):
    _fields_ = [
        ("nLength", ctypes.c_uint32),
        ("lpSecurityDescriptor", ctypes.c_void_p),
        ("bInheritHandle", ctypes.c_int32),
    ]


class NamedMapping:
    def __init__(self, name: str, size: int, timeout: float = 15.0,
                 create: bool = False):
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        advapi32 = ctypes.WinDLL("advapi32", use_last_error=True)
        kernel32.OpenFileMappingW.argtypes = [ctypes.c_uint32, ctypes.c_int,
                                               ctypes.c_wchar_p]
        kernel32.OpenFileMappingW.restype = ctypes.c_void_p
        kernel32.CreateFileMappingW.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                                 ctypes.c_uint32, ctypes.c_uint32,
                                                 ctypes.c_uint32, ctypes.c_wchar_p]
        kernel32.CreateFileMappingW.restype = ctypes.c_void_p
        kernel32.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_uint32,
                                            ctypes.c_uint32, ctypes.c_uint32,
                                            ctypes.c_size_t]
        kernel32.MapViewOfFile.restype = ctypes.c_void_p
        kernel32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
        kernel32.UnmapViewOfFile.restype = ctypes.c_int
        kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
        kernel32.CloseHandle.restype = ctypes.c_int
        self.kernel32 = kernel32
        self.size = size
        self.handle = None
        self.address = None
        if create:
            descriptor = ctypes.create_string_buffer(20)
            advapi32.InitializeSecurityDescriptor.argtypes = [ctypes.c_void_p,
                                                               ctypes.c_uint32]
            advapi32.InitializeSecurityDescriptor.restype = ctypes.c_int
            advapi32.SetSecurityDescriptorDacl.argtypes = [ctypes.c_void_p,
                                                            ctypes.c_int,
                                                            ctypes.c_void_p,
                                                            ctypes.c_int]
            advapi32.SetSecurityDescriptorDacl.restype = ctypes.c_int
            if not advapi32.InitializeSecurityDescriptor(descriptor, 1):
                raise ctypes.WinError(ctypes.get_last_error())
            if not advapi32.SetSecurityDescriptorDacl(descriptor, 1, None, 0):
                raise ctypes.WinError(ctypes.get_last_error())
            attributes = SecurityAttributes(
                ctypes.sizeof(SecurityAttributes), ctypes.addressof(descriptor), 0)
            self.handle = kernel32.CreateFileMappingW(
                ctypes.c_void_p(-1), ctypes.byref(attributes), PAGE_READWRITE,
                0, size, name)
            if not self.handle:
                raise ctypes.WinError(ctypes.get_last_error())
        else:
            deadline = time.monotonic() + timeout
            while self.handle is None:
                handle = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, 0, name)
                if handle:
                    self.handle = handle
                    break
                if time.monotonic() >= deadline:
                    error = ctypes.get_last_error()
                    raise OSError(error, f"OpenFileMappingW failed for {name}")
                time.sleep(0.05)
        address = kernel32.MapViewOfFile(
            self.handle, FILE_MAP_ALL_ACCESS, 0, 0, size)
        if not address:
            error = ctypes.get_last_error()
            kernel32.CloseHandle(self.handle)
            self.handle = None
            raise OSError(error, f"MapViewOfFile failed for {name}")
        self.address = int(address)

    def u32(self, offset: int) -> int:
        return ctypes.c_uint32.from_address(self.address + offset).value

    def f64(self, offset: int) -> float:
        return ctypes.c_double.from_address(self.address + offset).value

    def read(self, offset: int, size: int) -> bytes:
        return ctypes.string_at(self.address + offset, size)

    def write_u32(self, offset: int, value: int) -> None:
        ctypes.c_uint32.from_address(self.address + offset).value = value

    def close(self) -> None:
        if self.address is not None:
            self.kernel32.UnmapViewOfFile(ctypes.c_void_p(self.address))
            self.address = None
        if self.handle is not None:
            self.kernel32.CloseHandle(self.handle)
            self.handle = None

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, traceback):
        self.close()
        return False


class FileMapping:
    def __init__(self, path: str, size: int, timeout: float = 5.0,
                 prepare: bool = False):
        if prepare:
            os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
            with open(path, "w+b") as prepared:
                prepared.truncate(size)
        deadline = time.monotonic() + timeout
        while True:
            try:
                self.file = open(path, "r+b")
                if os.fstat(self.file.fileno()).st_size >= size:
                    break
                self.file.close()
            except OSError:
                pass
            if time.monotonic() >= deadline:
                raise OSError(f"temporary mapping file did not appear: {path}")
            time.sleep(0.05)
        self.view = mmap.mmap(self.file.fileno(), size, access=mmap.ACCESS_WRITE)

    def u32(self, offset: int) -> int:
        return struct.unpack_from("<I", self.view, offset)[0]

    def f64(self, offset: int) -> float:
        return struct.unpack_from("<d", self.view, offset)[0]

    def read(self, offset: int, size: int) -> bytes:
        return self.view[offset:offset + size]

    def write_u32(self, offset: int, value: int) -> None:
        struct.pack_into("<I", self.view, offset, value)

    def close(self) -> None:
        self.view.close()
        self.file.close()

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, traceback):
        self.close()
        return False


def quantile(values: list[float], fraction: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    index = min(len(ordered) - 1, max(0, int(len(ordered) * fraction + 0.999999) - 1))
    return ordered[index]


def metric(values: list[float]) -> dict[str, float]:
    if not values:
        return {"p50": 0.0, "p95": 0.0, "p99": 0.0, "max": 0.0}
    return {
        "p50": quantile(values, 0.50),
        "p95": quantile(values, 0.95),
        "p99": quantile(values, 0.99),
        "max": max(values),
    }


def evaluate_entry_measurement(entry_trigger: str, producer_result: dict | None,
                               consumer_result: dict | None) -> dict | None:
    """Build the reserved-G entry verdict; ordinary capture has no G metric."""
    if entry_trigger != "reserved-g":
        return None
    producer_entry = ((producer_result or {}).get("entry") or {})
    consumer = consumer_result or {}
    producer_ms = float(
        producer_entry.get("gToFirstCompleteFrameUs") or 0.0) / 1000.0
    first_age_value = consumer.get("firstFrameAgeMs")
    first_age_ms = (float(first_age_value)
                    if first_age_value is not None else float("nan"))
    g_to_consumer_ms = producer_ms + first_age_ms
    valid = (bool(producer_entry.get("accepted")) and
             bool(consumer.get("ok")) and
             consumer.get("firstSequence") == 1 and
             math.isfinite(producer_ms) and producer_ms > 0.0 and
             math.isfinite(first_age_ms) and first_age_ms >= 0.0 and
             math.isfinite(g_to_consumer_ms) and
             g_to_consumer_ms <= ENTRY_TARGET_MS)
    return {
        "trigger": entry_trigger,
        "targetMs": ENTRY_TARGET_MS,
        "firstCompleteFrameMs": producer_ms,
        "firstConsumerAgeMs": (first_age_ms
                               if math.isfinite(first_age_ms) else None),
        "gToFirstConsumerFrameMs": (g_to_consumer_ms
                                    if math.isfinite(g_to_consumer_ms) else None),
        "withinTarget": valid,
    }


def write_bgra_bmp(path: str, width: int, height: int, pixels: bytes) -> None:
    expected = width * height * 4
    if len(pixels) != expected:
        raise ValueError(f"BMP payload is {len(pixels)} bytes, expected {expected}")
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    pixel_offset = 14 + 40
    file_size = pixel_offset + expected
    file_header = struct.pack("<2sIHHI", b"BM", file_size, 0, 0, pixel_offset)
    dib_header = struct.pack(
        "<IiiHHIIiiII", 40, width, -height, 1, 32, 0, expected,
        2835, 2835, 0, 0)
    with open(path, "wb") as output:
        output.write(file_header)
        output.write(dib_header)
        output.write(pixels)


class RingConsumer:
    def __init__(self, descriptor: dict):
        self.descriptor = descriptor
        self.done = threading.Event()
        self.stop = threading.Event()
        self.error: str | None = None
        self.result: dict | None = None
        self.thread = threading.Thread(target=self._run, name="original-view-ring", daemon=True)

    def start(self) -> None:
        self.thread.start()

    def _run(self) -> None:
        d = self.descriptor
        ages_ms: list[float] = []
        gaps_ms: list[float] = []
        copy_ms: list[float] = []
        accepted = 0
        lapped = 0
        torn = 0
        last_sequence = 0
        first_sequence = 0
        last_accept_time: float | None = None
        first_crc32: int | None = None
        last_crc32: int | None = None
        last_payload: bytes | None = None
        expected_frames = int(d.get("targetFrames", 180))
        try:
            mapping = (FileMapping(d["file"], int(d["bytes"]),
                                   prepare=bool(d.get("prepareFile"))) if d.get("file")
                       else NamedMapping(d["name"], int(d["bytes"]),
                                         create=bool(d.get("createName"))))
            with mapping as view:
                init_deadline = time.monotonic() + float(d.get("initTimeout", 20.0))
                while view.u32(0) != MAGIC:
                    if time.monotonic() >= init_deadline:
                        raise RuntimeError("mapping magic mismatch")
                    time.sleep(0.01)
                if view.u32(8) != HEADER_BYTES:
                    raise RuntimeError("mapping header size mismatch")
                slot_count = view.u32(12)
                slot_bytes = view.u32(32)
                qpc_frequency = view.f64(40)
                slot_stride = int(d["slotStride"])
                view.write_u32(CONSUMER_READY_OFFSET, 1)
                while not self.stop.is_set():
                    published = view.u32(56)
                    if published == 0 or published == last_sequence:
                        time.sleep(0.0005)
                        continue
                    active = view.u32(60)
                    if active >= slot_count:
                        torn += 1
                        continue
                    slot_offset = HEADER_BYTES + active * slot_stride
                    seq_before = view.u32(slot_offset)
                    if seq_before & 1:
                        torn += 1
                        continue
                    frame_sequence = view.u32(slot_offset + 4)
                    producer_qpc = view.f64(slot_offset + 8)
                    copy_start = time.perf_counter()
                    payload = view.read(slot_offset + SLOT_HEADER_BYTES, slot_bytes)
                    copy_end = time.perf_counter()
                    seq_after = view.u32(slot_offset)
                    published_after = view.u32(56)
                    if (seq_before != seq_after or seq_after & 1 or
                            frame_sequence != published or published_after != published):
                        torn += 1
                        continue
                    if last_sequence and frame_sequence > last_sequence + 1:
                        lapped += frame_sequence - last_sequence - 1
                    if first_sequence == 0:
                        first_sequence = frame_sequence
                    last_sequence = frame_sequence
                    accepted += 1
                    now = time.perf_counter()
                    raw_age_ms = (now - producer_qpc / qpc_frequency) * 1000.0
                    if raw_age_ms < 0.0:
                        raise RuntimeError(
                            "consumer clock preceded the producer frame timestamp")
                    ages_ms.append(raw_age_ms)
                    copy_ms.append((copy_end - copy_start) * 1000.0)
                    if last_accept_time is not None:
                        gaps_ms.append((now - last_accept_time) * 1000.0)
                    last_accept_time = now
                    if first_crc32 is None:
                        first_crc32 = zlib.crc32(payload)
                    last_crc32 = zlib.crc32(payload)
                    last_payload = payload
                    if frame_sequence >= expected_frames:
                        break
                frame_output = d.get("frameOutput")
                if frame_output and last_payload is not None:
                    write_bgra_bmp(frame_output, view.u32(16), view.u32(20),
                                   last_payload)
                self.result = {
                    "ok": (accepted == expected_frames and first_sequence == 1 and
                           last_sequence == expected_frames and lapped == 0 and
                           torn == 0 and self.error is None),
                    "acceptedFrames": accepted,
                    "targetFrames": expected_frames,
                    "firstSequence": first_sequence,
                    "lastSequence": last_sequence,
                    "lappedFrames": lapped,
                    "tornRetries": torn,
                    "consumerAgeMs": metric(ages_ms),
                    "firstFrameAgeMs": ages_ms[0] if ages_ms else 0.0,
                    "consumerGapMs": metric(gaps_ms),
                    "consumerCopyMs": metric(copy_ms),
                    "freshFramesPerSecond": (1000.0 / statistics.mean(gaps_ms)) if gaps_ms else 0.0,
                    "firstCrc32": f"0x{first_crc32:08x}" if first_crc32 is not None else None,
                    "lastCrc32": f"0x{last_crc32:08x}" if last_crc32 is not None else None,
                    "frameOutput": frame_output,
                }
        except Exception as exc:
            self.error = str(exc)
            self.result = {"ok": False, "error": self.error}
        finally:
            self.done.set()


def consume_in_process(descriptor: dict, result_queue) -> None:
    consumer = RingConsumer(descriptor)
    consumer._run()
    result_queue.put(consumer.result)


def bounded_frida(timeout: float, label: str, operation):
    """Run one Frida cleanup operation with a cancellable hard bound."""
    cancel = frida.Cancellable()
    watchdog = threading.Timer(timeout, cancel.cancel)
    watchdog.start()
    try:
        with cancel:
            return operation()
    except frida.OperationCancelledError as exc:
        raise RuntimeError(f"{label} timed out after {timeout:g}s") from exc
    finally:
        watchdog.cancel()


def configure_probe_source(source: str, window_mode: str, present_mode: str,
                           window_soak_seconds: float,
                           entry_trigger: str) -> str:
    """Apply validated runner options to the otherwise safe-default JS probe."""
    replacements = {
        "const PROBE_WINDOW_MODE = 'hidden'; // @probe-window-mode":
            f"const PROBE_WINDOW_MODE = '{window_mode}'; // @probe-window-mode",
        "const PROBE_PRESENT_MODE = 'none'; // @probe-present-mode":
            f"const PROBE_PRESENT_MODE = '{present_mode}'; // @probe-present-mode",
        "const PROBE_WINDOW_SOAK_MS = 0; // @probe-window-soak-ms":
            (f"const PROBE_WINDOW_SOAK_MS = "
             f"{int(round(window_soak_seconds * 1000.0))}; // @probe-window-soak-ms"),
        "const PROBE_ENTRY_TRIGGER = 'consumer-ready'; // @probe-entry-trigger":
            (f"const PROBE_ENTRY_TRIGGER = "
             f"'{entry_trigger}'; // @probe-entry-trigger"),
    }
    for marker, replacement in replacements.items():
        if source.count(marker) != 1:
            raise RuntimeError(f"capture probe configuration marker mismatch: {marker}")
        source = source.replace(marker, replacement)
    return source


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--timeout", type=float, default=20.0)
    parser.add_argument("--window-mode", choices=("hidden", "visible", "offscreen"),
                        default="hidden",
                        help="bounded client-window state during capture")
    parser.add_argument("--present-mode", choices=("none", "normal"),
                        default="none",
                        help="leave swapchain Present untouched or measure it")
    parser.add_argument("--window-soak-seconds", type=float, default=0.0,
                        help="keep the requested window state before capture (0-120)")
    parser.add_argument("--entry-trigger",
                        choices=("consumer-ready", "reserved-g"),
                        default="consumer-ready",
                        help="start at consumer readiness or a prewarmed reserved G")
    parser.add_argument("--output", help="optional JSON result path")
    parser.add_argument("--consumer-name", help="consume an already-starting probe mapping")
    parser.add_argument("--consumer-file", help="consume an already-starting file mapping")
    parser.add_argument("--prepare-file", action="store_true",
                        help="create and size the consumer-owned backing file first")
    parser.add_argument("--create-name", action="store_true",
                        help="create the consumer-owned named mapping first")
    parser.add_argument("--consumer-bytes", type=int)
    parser.add_argument("--slot-stride", type=int)
    parser.add_argument("--slot-bytes", type=int)
    parser.add_argument("--frame-output", help="optional BMP path for the final consumed frame")
    args = parser.parse_args()
    if not 0.0 <= args.window_soak_seconds <= 120.0:
        parser.error("--window-soak-seconds must be between 0 and 120")

    if args.consumer_name or args.consumer_file:
        if not args.consumer_bytes or not args.slot_stride or not args.slot_bytes:
            parser.error("consumer mode requires --consumer-bytes, --slot-stride, and --slot-bytes")
        consumer = RingConsumer({
            "name": args.consumer_name,
            "file": args.consumer_file,
            "prepareFile": args.prepare_file,
            "createName": args.create_name,
            "bytes": args.consumer_bytes,
            "slotStride": args.slot_stride,
            "slotBytes": args.slot_bytes,
            "targetFrames": 180,
            "frameOutput": (os.path.abspath(args.frame_output)
                            if args.frame_output else None),
        })
        consumer.start()
        if not consumer.done.wait(args.timeout):
            consumer.stop.set()
            raise RuntimeError("consumer timed out")
        rendered = json.dumps(consumer.result, indent=2)
        print(rendered)
        return 0 if consumer.result and consumer.result.get("ok") else 1

    if frida is None:
        sys.exit("frida not installed; run setup.bat --with-re")

    try:
        import _load
    except ImportError as exc:
        sys.exit(f"could not import the repository Frida loader: {exc}")

    source = configure_probe_source(
        _load.read_script("original_view_capture_probe", HERE),
        args.window_mode, args.present_mode, args.window_soak_seconds,
        args.entry_trigger)
    # This checkout's client, by pid (#4718): get_process(TARGET) picks the first by name.
    session, target_pid = ac_frida_target.attach_with_pid()
    script = session.create_script(source)
    producer_result: dict | None = None
    mapping_descriptor: dict | None = None
    producer_done = threading.Event()
    events: list[dict] = []

    mapping_path = os.path.join(
        os.environ["USERPROFILE"], "AppData", "LocalLow", "Mattekar",
        f"OriginalViewProbe.{target_pid}.1.bin")
    mapping_bytes = HEADER_BYTES + 3 * (SLOT_HEADER_BYTES + 1024 * 768 * 4)
    slot_bytes = 1024 * 768 * 4
    slot_stride = SLOT_HEADER_BYTES + slot_bytes
    os.makedirs(os.path.dirname(mapping_path), exist_ok=True)
    with open(mapping_path, "w+b") as prepared:
        prepared.truncate(mapping_bytes)
    process_descriptor = {
        "file": mapping_path,
        "bytes": mapping_bytes,
        "slotStride": slot_stride,
        "slotBytes": slot_bytes,
        "targetFrames": 180,
        "initTimeout": max(20.0, args.timeout),
        "frameOutput": (os.path.abspath(args.frame_output)
                        if args.frame_output else None),
    }
    process_context = multiprocessing.get_context("spawn")
    result_queue = process_context.Queue()
    consumer_process = process_context.Process(
        target=consume_in_process, args=(process_descriptor, result_queue),
        name="original-view-ring")
    consumer_started = False
    consumer_result: dict | None = None

    def on_message(message, _data):
        nonlocal producer_result, mapping_descriptor
        if message.get("type") != "send":
            events.append({"type": "script_error", "raw": message})
            producer_done.set()
            return
        payload = message.get("payload", {})
        events.append(payload)
        if payload.get("type") == "original_view_mapping_ready":
            mapping_descriptor = dict(payload)
        elif payload.get("type") == "original_view_capture_result":
            producer_result = payload
            producer_done.set()
        elif payload.get("type") == "original_view_capture_error":
            producer_done.set()

    try:
        # Setup is inside the cleanup transaction. A Frida top-level load error
        # can happen after the consumer and mapping exist (and after the JS has
        # armed the bridge lease), so it must take the same close/unload/kill/
        # remove path as an ordinary producer failure.
        consumer_process.start()
        consumer_started = True
        script.on("message", on_message)
        script.load()
        if not producer_done.wait(args.timeout):
            raise RuntimeError("producer timed out")
        producer_entry = ((producer_result or {}).get("entry") or {})
        producer_failure = (producer_entry.get("failure") or
                            (producer_result or {}).get("captureFailure"))
        if (producer_failure and consumer_started and consumer_process.is_alive()):
            consumer_process.join(timeout=0.25)
            if consumer_process.is_alive():
                consumer_process.terminate()
                consumer_process.join(timeout=2.0)
                consumer_result = {
                    "ok": False,
                    "error": "consumer stopped after producer failure",
                }
        else:
            consumer_process.join(timeout=10.0)
        if consumer_result is None:
            if consumer_started and consumer_process.is_alive():
                consumer_process.terminate()
                consumer_process.join(timeout=2.0)
                consumer_result = {"ok": False, "error": "consumer process timed out"}
            else:
                try:
                    consumer_result = result_queue.get(timeout=1.0)
                except queue.Empty:
                    consumer_result = {"ok": False,
                                       "error": "consumer returned no result"}
        entry_measurement = evaluate_entry_measurement(
            args.entry_trigger, producer_result, consumer_result)
        entry_ok = (entry_measurement is None or
                    bool(entry_measurement.get("withinTarget")))
        combined = {
            "ok": bool(producer_result and producer_result.get("ok") and
                       consumer_result and consumer_result.get("ok") and
                       entry_ok),
            "producer": producer_result,
            "consumer": consumer_result,
            "mapping": mapping_descriptor,
            "events": events,
            "entryMeasurement": entry_measurement,
            "configuration": {
                "windowMode": args.window_mode,
                "presentMode": args.present_mode,
                "windowSoakSeconds": args.window_soak_seconds,
                "entryTrigger": args.entry_trigger,
            },
        }
        rendered = json.dumps(combined, indent=2)
        print(rendered)
        if args.output:
            output = os.path.abspath(args.output)
            os.makedirs(os.path.dirname(output), exist_ok=True)
            with open(output, "w", encoding="ascii", newline="\n") as handle:
                handle.write(rendered + "\n")
        return 0 if combined["ok"] else 1
    finally:
        primary_error = sys.exc_info()[1]
        cleanup_errors = []
        try:
            bounded_frida(10.0, "close capture mapping and bridge lease",
                          script.exports_sync.closemapping)
        except Exception as exc:
            cleanup_errors.append(f"closemapping: {exc}")
        try:
            bounded_frida(10.0, "unload capture probe", script.unload)
        except Exception as exc:
            cleanup_errors.append(f"script unload: {exc}")
        try:
            bounded_frida(10.0, "detach capture session", session.detach)
        except Exception as exc:
            cleanup_errors.append(f"session detach: {exc}")
        try:
            if consumer_started and consumer_process.is_alive():
                consumer_process.terminate()
                consumer_process.join(timeout=2.0)
                if consumer_process.is_alive():
                    cleanup_errors.append("consumer process did not terminate")
        except Exception as exc:
            cleanup_errors.append(f"consumer cleanup: {exc}")
        try:
            os.remove(mapping_path)
        except FileNotFoundError:
            pass
        except Exception as exc:
            cleanup_errors.append(f"mapping removal: {exc}")
        if cleanup_errors:
            detail = "; ".join(cleanup_errors)
            if primary_error is not None:
                primary_error.add_note(f"capture cleanup also failed: {detail}")
            else:
                raise RuntimeError(f"capture cleanup failed: {detail}")


if __name__ == "__main__":
    raise SystemExit(main())
