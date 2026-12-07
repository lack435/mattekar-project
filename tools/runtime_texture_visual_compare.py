"""Measure a fixed packaged reference/ACTX pair from a UE viewport PNG."""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import zlib
from pathlib import Path


CONTRACT = "mattekar.runtime-texture-packaged-visual.v1"
MAX_RGB_MAE = 10.0
MAX_RGB_RMS = 15.0
MAX_CHANNEL_ERROR = 64
MIN_CROP_CHANNEL_VARIANCE = 100.0
MAX_CROP_CLIPPED_PIXEL_FRACTION = 0.25


class VisualCompareError(RuntimeError):
    """The screenshot or comparison geometry is invalid."""


def _paeth(left: int, above: int, upper_left: int) -> int:
    estimate = left + above - upper_left
    left_distance = abs(estimate - left)
    above_distance = abs(estimate - above)
    upper_left_distance = abs(estimate - upper_left)
    if left_distance <= above_distance and left_distance <= upper_left_distance:
        return left
    return above if above_distance <= upper_left_distance else upper_left


def decode_png(path: Path) -> tuple[int, int, bytes]:
    try:
        payload = path.read_bytes()
    except OSError as exc:
        raise VisualCompareError(f"cannot read screenshot: {exc}") from exc
    if payload[:8] != b"\x89PNG\r\n\x1a\n":
        raise VisualCompareError("screenshot is not a PNG")
    cursor = 8
    width = height = channels = 0
    compressed = bytearray()
    saw_end = False
    while cursor < len(payload):
        if cursor + 12 > len(payload):
            raise VisualCompareError("PNG chunk is truncated")
        count = struct.unpack_from(">I", payload, cursor)[0]
        kind = payload[cursor + 4:cursor + 8]
        end = cursor + 12 + count
        if end > len(payload):
            raise VisualCompareError("PNG chunk extent is invalid")
        data = payload[cursor + 8:cursor + 8 + count]
        expected_crc = struct.unpack_from(">I", payload, cursor + 8 + count)[0]
        if zlib.crc32(kind + data) & 0xFFFFFFFF != expected_crc:
            raise VisualCompareError("PNG chunk CRC mismatch")
        if kind == b"IHDR":
            if count != 13 or width or height:
                raise VisualCompareError("PNG IHDR is invalid")
            width, height, depth, color_type, compression, filtering, interlace = \
                struct.unpack(">IIBBBBB", data)
            if (not width or not height or depth != 8 or color_type not in (2, 6) or
                    compression or filtering or interlace):
                raise VisualCompareError("PNG layout is unsupported")
            channels = 3 if color_type == 2 else 4
        elif kind == b"IDAT":
            compressed.extend(data)
        elif kind == b"IEND":
            saw_end = True
            cursor = end
            break
        cursor = end
    if not saw_end or cursor != len(payload) or not compressed:
        raise VisualCompareError("PNG chunk sequence is incomplete")
    try:
        filtered = zlib.decompress(compressed)
    except zlib.error as exc:
        raise VisualCompareError(f"PNG image data is invalid: {exc}") from exc
    stride = width * channels
    if len(filtered) != height * (stride + 1):
        raise VisualCompareError("PNG decoded extent is invalid")
    output = bytearray(height * stride)
    source = 0
    for row in range(height):
        filter_type = filtered[source]
        source += 1
        if filter_type > 4:
            raise VisualCompareError("PNG row filter is unsupported")
        target = row * stride
        for column in range(stride):
            raw = filtered[source]
            source += 1
            left = output[target + column - channels] if column >= channels else 0
            above = output[target + column - stride] if row else 0
            upper_left = (output[target + column - stride - channels]
                          if row and column >= channels else 0)
            predictor = (0 if filter_type == 0 else left if filter_type == 1 else
                         above if filter_type == 2 else (left + above) // 2
                         if filter_type == 3 else _paeth(left, above, upper_left))
            output[target + column] = (raw + predictor) & 0xFF
    if channels == 3:
        return width, height, bytes(output)
    rgb = bytearray(width * height * 3)
    for pixel in range(width * height):
        rgb[pixel * 3:pixel * 3 + 3] = output[pixel * 4:pixel * 4 + 3]
    return width, height, bytes(rgb)


def compare(path: Path, left: tuple[int, int, int, int],
            right: tuple[int, int, int, int]) -> dict[str, object]:
    width, height, rgb = decode_png(path)
    if left == right:
        raise VisualCompareError("comparison crops must be distinct")
    if left[2:] != right[2:] or left[2] <= 0 or left[3] <= 0:
        raise VisualCompareError("comparison crops must have equal positive dimensions")
    for crop in (left, right):
        if crop[0] < 0 or crop[1] < 0 or crop[0] + crop[2] > width or crop[1] + crop[3] > height:
            raise VisualCompareError("comparison crop is outside the screenshot")
    absolute_error = 0
    squared_error = 0
    maximum_error = 0
    count = left[2] * left[3] * 3
    crop_stats: list[dict[str, float]] = []
    for crop in (left, right):
        channel_sums = [0, 0, 0]
        channel_squared_sums = [0, 0, 0]
        clipped = 0
        pixels = crop[2] * crop[3]
        for y in range(crop[3]):
            for x in range(crop[2]):
                offset = ((crop[1] + y) * width + crop[0] + x) * 3
                values = rgb[offset:offset + 3]
                clipped += min(values) <= 2 or max(values) >= 253
                for channel, value in enumerate(values):
                    channel_sums[channel] += value
                    channel_squared_sums[channel] += value * value
        variance = sum(
            channel_squared_sums[channel] / pixels -
            (channel_sums[channel] / pixels) ** 2
            for channel in range(3)
        ) / 3.0
        crop_stats.append({
            "mean_channel_variance": round(variance, 6),
            "clipped_pixel_fraction": round(clipped / pixels, 6),
        })
    for y in range(left[3]):
        for x in range(left[2]):
            left_offset = ((left[1] + y) * width + left[0] + x) * 3
            right_offset = ((right[1] + y) * width + right[0] + x) * 3
            for channel in range(3):
                error = abs(rgb[left_offset + channel] - rgb[right_offset + channel])
                absolute_error += error
                squared_error += error * error
                maximum_error = max(maximum_error, error)
    mae = absolute_error / count
    rms = (squared_error / count) ** 0.5
    crops_valid = all(
        stats["mean_channel_variance"] >= MIN_CROP_CHANNEL_VARIANCE and
        stats["clipped_pixel_fraction"] <= MAX_CROP_CLIPPED_PIXEL_FRACTION
        for stats in crop_stats
    )
    passed = (crops_valid and mae <= MAX_RGB_MAE and rms <= MAX_RGB_RMS and
              maximum_error <= MAX_CHANNEL_ERROR)
    return {
        "schema": 1,
        "contract": CONTRACT,
        "screenshot_sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        "width": width,
        "height": height,
        "left_crop": list(left),
        "right_crop": list(right),
        "crop_statistics": {"left": crop_stats[0], "right": crop_stats[1]},
        "thresholds": {
            "maximum_rgb_mae": MAX_RGB_MAE,
            "maximum_rgb_rms": MAX_RGB_RMS,
            "maximum_channel_error": MAX_CHANNEL_ERROR,
            "minimum_crop_channel_variance": MIN_CROP_CHANNEL_VARIANCE,
            "maximum_crop_clipped_pixel_fraction": MAX_CROP_CLIPPED_PIXEL_FRACTION,
        },
        "summary": {
            "rgb_mae": round(mae, 6),
            "rgb_rms": round(rms, 6),
            "maximum_channel_error": maximum_error,
            "crops_valid": crops_valid,
            "passed": passed,
        },
    }


def _crop(value: str) -> tuple[int, int, int, int]:
    try:
        result = tuple(int(part) for part in value.split(","))
    except ValueError as exc:
        raise argparse.ArgumentTypeError("crop must be x,y,width,height") from exc
    if len(result) != 4:
        raise argparse.ArgumentTypeError("crop must be x,y,width,height")
    return result


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("screenshot", type=Path)
    parser.add_argument("--left", type=_crop, required=True)
    parser.add_argument("--right", type=_crop, required=True)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--enforce", action="store_true")
    args = parser.parse_args()
    try:
        report = compare(args.screenshot, args.left, args.right)
    except VisualCompareError as exc:
        parser.error(str(exc))
    rendered = json.dumps(report, indent=2, sort_keys=True, ensure_ascii=True,
                          allow_nan=False) + "\n"
    if args.output:
        args.output.write_text(rendered, encoding="ascii")
    else:
        print(rendered, end="")
    return 0 if not args.enforce or report["summary"]["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(_main())
