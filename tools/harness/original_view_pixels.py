"""Compare local Original View captures in encoded RGB code values."""

from __future__ import annotations

import argparse
import json
import math
from pathlib import Path

from PIL import Image, ImageChops


def _read_rgb(path: Path) -> Image.Image:
    with Image.open(path) as frame:
        if frame.format not in ("PNG", "PPM"):
            raise ValueError("captures must be lossless PNG or PPM")
        if frame.mode not in ("RGB", "RGBA"):
            raise ValueError("captures must contain 8-bit RGB or RGBA")
        return frame.convert("RGB")


def _difference(reference: Image.Image, candidate: Image.Image) -> Image.Image:
    if reference.size != candidate.size:
        raise ValueError(f"capture dimensions differ ({reference.size} and {candidate.size})")
    return ImageChops.difference(reference, candidate)


def _worst_channel(difference: Image.Image) -> Image.Image:
    red, green, blue = difference.split()
    return ImageChops.lighter(red, ImageChops.lighter(green, blue))


def compare(reference_path: Path, candidate_path: Path, delta_path: Path | None = None) -> dict:
    """Compare native-size PPM/PNG captures without resampling or gamma conversion."""
    difference = _difference(_read_rgb(reference_path), _read_rgb(candidate_path))
    width, height = difference.size
    pixels = width * height
    worst_channel = _worst_channel(difference)
    by_pixel = worst_channel.histogram()
    by_channel = difference.histogram()
    errors = [sum(by_channel[channel * 256 + delta] for channel in range(3)) for delta in range(256)]
    mean_absolute_channels = {
        name: sum(delta * by_channel[channel * 256 + delta] for delta in range(256)) / pixels
        for channel, name in enumerate("RGB")
    }
    percentile_rank = (95 * pixels + 99) // 100
    cumulative = 0
    for p95, count in enumerate(by_pixel):
        cumulative += count
        if cumulative >= percentile_rank:
            break
    if delta_path is not None:
        if delta_path.resolve() in (reference_path.resolve(), candidate_path.resolve()):
            raise ValueError("the delta must not overwrite either capture")
        difference.save(delta_path, format="PNG")
    return {
        "width": width,
        "height": height,
        "pixels": pixels,
        "changed_pixels": pixels - by_pixel[0],
        "pixels_above_one_code": pixels - by_pixel[0] - by_pixel[1],
        "mean_absolute_rgb": sum(delta * count for delta, count in enumerate(errors)) / (3 * pixels),
        "mean_absolute_channels": mean_absolute_channels,
        "root_mean_square_rgb": math.sqrt(
            sum(delta * delta * count for delta, count in enumerate(errors)) / (3 * pixels)
        ),
        "p95_pixel_max_rgb": p95,
        "max_rgb": worst_channel.getextrema()[1],
    }


def compare_stable(reference_path: Path, repeat_path: Path, candidate_paths: dict[str, Path],
                   regions: dict[str, tuple[int, int, int, int]] | None = None, *,
                   candidate_repeats: dict[str, Path] | None = None, stable_tolerance: int = 0) -> dict:
    """Score candidates on pixels that repeat in the reference and any supplied candidate repeats.

    Keep the unmasked stock-repeat score as context. A crop with no stable
    pixels is unscored rather than counted as a pass.
    """
    reference = _read_rgb(reference_path)
    repeat_difference = _difference(reference, _read_rgb(repeat_path))
    stable_lut = [255 if code <= stable_tolerance else 0 for code in range(256)]
    stable = _worst_channel(repeat_difference).point(stable_lut)
    candidates = {name: _read_rgb(path) for name, path in candidate_paths.items()}
    differences = {name: _difference(reference, candidate) for name, candidate in candidates.items()}
    repeat_differences = {}
    for name, path in (candidate_repeats or {}).items():
        repeat = _difference(candidates[name], _read_rgb(path))
        stable = ImageChops.darker(stable, _worst_channel(repeat).point(stable_lut))
        repeat_differences[name] = repeat
    width, height = reference.size
    boxes = {"frame": (0, 0, width, height), **(regions or {})}
    scores = {}
    for name, box in boxes.items():
        left, top, right, bottom = box
        if not (0 <= left < right <= width and 0 <= top < bottom <= height):
            raise ValueError(f"invalid crop {name!r} for a {width}x{height} capture")
        mask = stable.crop(box)
        pixels = (right - left) * (bottom - top)
        stable_pixels = mask.histogram()[255]
        scores[name] = {
            "bounds": box,
            "pixels": pixels,
            "stable_pixels": stable_pixels,
            "stock_repeat_mae": _rgb_mae(repeat_difference.crop(box), pixels),
            "candidate_mae": {
                source: _rgb_mae(diff.crop(box), stable_pixels, mask) if stable_pixels else None
                for source, diff in differences.items()
            },
        }
        if repeat_differences:
            scores[name]["candidate_repeat_mae"] = {
                source: _rgb_mae(diff.crop(box), pixels) for source, diff in repeat_differences.items()
            }
    return scores


def _rgb_mae(difference: Image.Image, pixels: int, mask: Image.Image | None = None) -> float:
    histogram = difference.histogram(mask=mask)
    return sum((index % 256) * count for index, count in enumerate(histogram)) / (3 * pixels)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Original View retail frame")
    parser.add_argument("candidate", type=Path, help="emulation or second retail frame")
    parser.add_argument("--delta", type=Path, help="write the unscaled absolute RGB delta as a PNG")
    arguments = parser.parse_args()
    try:
        print(json.dumps(compare(arguments.reference, arguments.candidate, arguments.delta), indent=2))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
