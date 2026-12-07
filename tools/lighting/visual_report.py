#!/usr/bin/env python3
"""Build a display-referred report for paired acclient and Mattekar captures.

The capture images are private runtime artifacts under ue/Saved. This portable
tool commits no retail pixels: it validates that every canonical scene has both
images, computes identical image-health metrics for each renderer, and writes a
JSON plus Markdown report that can accompany lighting PR review.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import zlib
from pathlib import Path


REPO = Path(__file__).resolve().parents[2]
DEFAULT_SCENES = REPO / "tests" / "lighting" / "visual" / "scenes.json"
DEFAULT_AC_DIR = REPO / "ue" / "Saved" / "LightingBaseline" / "acclient"
DEFAULT_UE_DIR = REPO / "ue" / "Saved" / "Screenshots" / "WindowsEditor"
DEFAULT_METADATA_DIR = REPO / "ue" / "Saved" / "LightingBaseline" / "metadata"
DEFAULT_OUT = REPO / "ue" / "Saved" / "LightingBaseline" / "report"


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def _percentile(histogram: list[int], fraction: float) -> int:
    total = sum(histogram)
    if total == 0:
        return 0
    target = max(1, int(total * fraction + 0.999999))
    running = 0
    for value, count in enumerate(histogram):
        running += count
        if running >= target:
            return value
    return 255


def _paeth(left: int, up: int, upper_left: int) -> int:
    estimate = left + up - upper_left
    left_distance = abs(estimate - left)
    up_distance = abs(estimate - up)
    upper_left_distance = abs(estimate - upper_left)
    if left_distance <= up_distance and left_distance <= upper_left_distance:
        return left
    if up_distance <= upper_left_distance:
        return up
    return upper_left


def _read_png(path: Path) -> tuple[int, int, int, list[bytes]]:
    """Read the strict PNG subset emitted by acclient capture and Unreal.

    Both producers write non-interlaced 8-bit truecolor: RGB (color type 2) or
    RGBA (type 6). Supporting every scanline filter keeps this independent of
    encoder choices while rejecting palette/grayscale/HDR inputs instead of
    silently measuring a misdecoded image.
    """
    data = path.read_bytes()
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError(f"{path} is not a PNG")
    offset = 8
    header = None
    compressed = bytearray()
    saw_end = False
    while offset + 12 <= len(data):
        length = struct.unpack(">I", data[offset:offset + 4])[0]
        end = offset + 12 + length
        if end > len(data):
            raise ValueError(f"{path} has a truncated PNG chunk")
        kind = data[offset + 4:offset + 8]
        payload = data[offset + 8:offset + 8 + length]
        expected_crc = struct.unpack(">I", data[offset + 8 + length:end])[0]
        actual_crc = zlib.crc32(kind + payload) & 0xFFFFFFFF
        if expected_crc != actual_crc:
            raise ValueError(f"{path} has a corrupt {kind.decode('ascii', 'replace')} chunk")
        if kind == b"IHDR":
            if header is not None or length != 13:
                raise ValueError(f"{path} has an invalid IHDR")
            header = struct.unpack(">IIBBBBB", payload)
        elif kind == b"IDAT":
            compressed.extend(payload)
        elif kind == b"IEND":
            saw_end = True
            break
        offset = end
    if header is None or not saw_end or not compressed:
        raise ValueError(f"{path} is missing required PNG chunks")

    width, height, depth, color_type, compression, png_filter, interlace = header
    if width <= 0 or height <= 0:
        raise ValueError(f"{path} has invalid dimensions {width}x{height}")
    if depth != 8 or color_type not in (2, 6):
        raise ValueError(f"{path} must be 8-bit RGB or RGBA, got depth={depth} "
                         f"color_type={color_type}")
    if compression != 0 or png_filter != 0 or interlace != 0:
        raise ValueError(f"{path} uses unsupported PNG compression/filter/interlace")

    channels = 3 if color_type == 2 else 4
    stride = width * channels
    raw = zlib.decompress(compressed)
    expected_size = (stride + 1) * height
    if len(raw) != expected_size:
        raise ValueError(f"{path} decoded to {len(raw)} bytes, expected {expected_size}")
    rows = []
    previous = bytes(stride)
    source = 0
    for _ in range(height):
        filter_type = raw[source]
        source += 1
        encoded = raw[source:source + stride]
        source += stride
        if filter_type > 4:
            raise ValueError(f"{path} uses invalid PNG row filter {filter_type}")
        row = bytearray(stride)
        for index, value in enumerate(encoded):
            left = row[index - channels] if index >= channels else 0
            up = previous[index]
            upper_left = previous[index - channels] if index >= channels else 0
            if filter_type == 0:
                predictor = 0
            elif filter_type == 1:
                predictor = left
            elif filter_type == 2:
                predictor = up
            elif filter_type == 3:
                predictor = (left + up) // 2
            else:
                predictor = _paeth(left, up, upper_left)
            row[index] = (value + predictor) & 0xFF
        previous = bytes(row)
        rows.append(previous)
    return width, height, channels, rows


def image_metrics(path: Path, crop_norm=None) -> dict:
    """Return common display-referred metrics without assuming pixel alignment."""
    source_width, source_height, channels, rows = _read_png(path)
    crop_box = None
    left_px, top_px, right_px, bottom_px = 0, 0, source_width, source_height
    if crop_norm is not None:
        if (not isinstance(crop_norm, list) or len(crop_norm) != 4 or
                not all(isinstance(value, (int, float)) for value in crop_norm)):
            raise ValueError("analysis_crop_norm must be [left, top, right, bottom]")
        left, top, right, bottom = crop_norm
        if not (0.0 <= left < right <= 1.0 and 0.0 <= top < bottom <= 1.0):
            raise ValueError("analysis_crop_norm coordinates must be ordered within [0,1]")
        crop_box = [round(left * source_width), round(top * source_height),
                    round(right * source_width), round(bottom * source_height)]
        left_px, top_px, right_px, bottom_px = crop_box
    width = right_px - left_px
    height = bottom_px - top_px
    if width <= 0 or height <= 0:
        raise ValueError("analysis crop contains no pixels")
    histogram = [0] * 256
    total_luma = 0
    clipped_channels = 0
    for y in range(top_px, bottom_px):
        row = rows[y]
        for x in range(left_px, right_px):
            pixel = x * channels
            red, green, blue = row[pixel:pixel + 3]
            # Integer Rec.709 weights on gamma-encoded display values. These are
            # display/readability metrics, not scene-linear photometry.
            luma = (54 * red + 183 * green + 19 * blue + 128) >> 8
            histogram[luma] += 1
            total_luma += luma
            clipped_channels += (int(red == 255) + int(green == 255) +
                                 int(blue == 255))
    pixels = width * height
    at_or_below = lambda value: sum(histogram[:value + 1]) / pixels
    at_or_above = lambda value: sum(histogram[value:]) / pixels
    return {
        "path": str(path.resolve()),
        "sha256": _sha256(path),
        "source_width": source_width,
        "source_height": source_height,
        "analysis_crop_pixels": crop_box,
        "width": width,
        "height": height,
        "mean_luma_8bit": round(total_luma / pixels, 3),
        "luma_percentiles_8bit": {
            "p01": _percentile(histogram, 0.01),
            "p05": _percentile(histogram, 0.05),
            "p50": _percentile(histogram, 0.50),
            "p95": _percentile(histogram, 0.95),
            "p99": _percentile(histogram, 0.99)
        },
        "near_black_fraction": round(at_or_below(5), 6),
        "deep_shadow_fraction": round(at_or_below(25), 6),
        "bright_fraction": round(at_or_above(230), 6),
        "near_white_fraction": round(at_or_above(250), 6),
        "clipped_channel_fraction": round(clipped_channels / (pixels * 3), 6)
    }


def _load_metadata(metadata_dir: Path, capture_name: str) -> tuple[dict | None, str | None]:
    path = metadata_dir / f"{capture_name}.json"
    if not path.exists():
        return None, f"missing metadata: {path}"
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as e:
        return None, f"invalid metadata {path}: {e}"
    required = {"scene_id", "captured_at_utc", "player", "lighting", "mattekar"}
    missing = sorted(required - set(data))
    if missing:
        return None, f"metadata {path} missing keys: {', '.join(missing)}"
    return data, None


def build_report(scenes_path: Path, ac_dir: Path, mattekar_dir: Path,
                 metadata_dir: Path) -> tuple[bool, dict]:
    config = json.loads(scenes_path.read_text(encoding="utf-8"))
    crop_norm = config.get("render_fixed", {}).get("analysis_crop_norm")
    results = []
    all_ok = True
    for scene in config["scenes"]:
        name = scene["capture_name"]
        ac_path = ac_dir / f"{name}.png"
        ue_path = mattekar_dir / f"{name}.png"
        errors = []
        if not ac_path.exists():
            errors.append(f"missing acclient capture: {ac_path}")
        if not ue_path.exists():
            errors.append(f"missing Mattekar capture: {ue_path}")
        metadata, metadata_error = _load_metadata(metadata_dir, name)
        if metadata_error:
            errors.append(metadata_error)
        if metadata is not None and metadata.get("scene_id") != scene["id"]:
            errors.append(f"metadata scene_id {metadata.get('scene_id')!r} != {scene['id']!r}")
        if metadata is not None and "time_control" in scene:
            if metadata.get("time_control") != scene["time_control"]:
                errors.append(
                    f"metadata time_control {metadata.get('time_control')!r} != "
                    f"{scene['time_control']!r}")
        row = {"scene": scene, "status": "OK" if not errors else "INCOMPLETE",
               "errors": errors, "metadata": metadata}
        if not errors:
            row["acclient"] = image_metrics(ac_path, crop_norm)
            row["mattekar"] = image_metrics(ue_path, crop_norm)
            row["comparison"] = {
                "mean_luma_delta": round(row["mattekar"]["mean_luma_8bit"] -
                                          row["acclient"]["mean_luma_8bit"], 3),
                "deep_shadow_fraction_delta": round(
                    row["mattekar"]["deep_shadow_fraction"] -
                    row["acclient"]["deep_shadow_fraction"], 6),
                "clipped_channel_fraction_delta": round(
                    row["mattekar"]["clipped_channel_fraction"] -
                    row["acclient"]["clipped_channel_fraction"], 6)
            }
        else:
            all_ok = False
        results.append(row)
    return all_ok, {"schema_version": 1, "scene_config": str(scenes_path.resolve()),
                    "render_fixed": config["render_fixed"], "scenes": results}


def markdown_report(report: dict) -> str:
    lines = ["# Mattekar lighting baseline", "",
             "Display-referred metrics are diagnostics, not pixel-match gates. Visual review",
             "against each scene's stated intent remains authoritative.", "",
             "| Scene | Status | AC mean | Mattekar mean | Shadow delta | Clip delta |",
             "| --- | --- | ---: | ---: | ---: | ---: |"]
    for row in report["scenes"]:
        if row["status"] != "OK":
            lines.append(f"| {row['scene']['id']} | INCOMPLETE | - | - | - | - |")
            continue
        compare = row["comparison"]
        lines.append(
            f"| {row['scene']['id']} | OK | {row['acclient']['mean_luma_8bit']:.3f} | "
            f"{row['mattekar']['mean_luma_8bit']:.3f} | "
            f"{compare['deep_shadow_fraction_delta']:+.6f} | "
            f"{compare['clipped_channel_fraction_delta']:+.6f} |")
    lines.extend([""])
    for row in report["scenes"]:
        lines.extend([f"## {row['scene']['id']}", "", row["scene"]["intent"], ""])
        if row["errors"]:
            lines.extend([f"- {error}" for error in row["errors"]])
            lines.append("")
    return "\n".join(lines)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scenes", type=Path, default=DEFAULT_SCENES)
    parser.add_argument("--ac-dir", type=Path, default=DEFAULT_AC_DIR)
    parser.add_argument("--mattekar-dir", type=Path, default=DEFAULT_UE_DIR)
    parser.add_argument("--metadata-dir", type=Path, default=DEFAULT_METADATA_DIR)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = parser.parse_args(argv)
    ok, report = build_report(args.scenes, args.ac_dir, args.mattekar_dir,
                              args.metadata_dir)
    args.out.mkdir(parents=True, exist_ok=True)
    json_path = args.out / "lighting-baseline.json"
    markdown_path = args.out / "lighting-baseline.md"
    json_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    markdown_path.write_text(markdown_report(report), encoding="utf-8")
    print(f"lighting baseline report: {markdown_path}")
    for row in report["scenes"]:
        print(f"  {row['scene']['id']}: {row['status']}")
        for error in row["errors"]:
            print(f"    {error}")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
