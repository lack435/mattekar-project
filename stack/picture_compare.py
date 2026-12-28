"""Compare two pictures, or two sets paired by name, for rendering A/B checks.

Per pair and channel: the largest difference, the share of pixels above 0 and above the
threshold (2 of 255 by default), and the mean difference, all in 8-bit code values (16-bit
pictures are scaled by 255/65535). "any" is the worst channel of each pixel, the number most
scratch scripts printed. With an "again" picture (a repeat of the first setup) the same numbers
for before vs again sit beside the result as the noise floor. Also where the largest difference
is and the box of pixels above the threshold. Optional files: an amplified difference picture
and a side by side (before | after | difference).

No pass/fail: the caller reads the numbers. Refuses, with the reason, pictures of different
sizes or layouts, unreadable files and unpaired names; never resizes.

Needs numpy and Pillow (tools/harness/requirements.txt, installed by tools/bootstrap.py).

    py stack/picture_compare.py BEFORE AFTER [--again AGAIN] [--crop x,y,w,h] [--mask x,y,w,h]...
        [--out DIR] [--threshold 2] [--amplify 8] [--json]

BEFORE/AFTER/AGAIN are each a picture, a folder (paired by file name) or a pattern with one '*'
(paired by the text the '*' matches, e.g. shots/spot_old_*.png against shots/spot_new_*.png).
"""

from __future__ import annotations

import argparse
import glob
import json
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

IMAGE_SUFFIXES = (".png", ".jpg", ".jpeg", ".bmp", ".tga", ".tif", ".tiff", ".ppm")
MASK_FILL = (40, 40, 90)


class PictureCompareError(ValueError):
    """The inputs cannot be compared as given; the message says why."""


def _box(value, name: str) -> tuple[int, int, int, int]:
    """Accept 'x,y,w,h' or a 4-sequence; return (left, top, right, bottom)."""
    parts = value.split(",") if isinstance(value, str) else list(value)
    try:
        x, y, w, h = (int(part) for part in parts)
    except (TypeError, ValueError):
        raise PictureCompareError(f"{name} must be x,y,width,height, got {value!r}") from None
    if w <= 0 or h <= 0 or x < 0 or y < 0:
        raise PictureCompareError(f"{name} {value!r} needs x, y >= 0 and a positive size")
    return x, y, x + w, y + h


def _png_bit_depth(path: Path) -> int | None:
    with open(path, "rb") as handle:
        head = handle.read(26)
    if head[:8] == b"\x89PNG\r\n\x1a\n" and head[12:16] == b"IHDR":
        return head[24]
    return None


def load_picture(path: Path) -> tuple[np.ndarray, list[str], list[str], np.ndarray | None]:
    """Return (H x W x C array, channel names, notes, alpha or None); 16-bit stays uint16."""
    notes = []
    try:
        with Image.open(path) as image:
            image.load()
            file_format = image.format
            mode = image.mode
            if file_format == "JPEG":
                notes.append("JPEG: compression adds noise of its own; read the again numbers beside it")
            if mode in ("I;16", "I;16L", "I;16B", "I;16N"):
                return np.asarray(image, dtype=np.uint16)[:, :, None], ["L"], notes, None
            if mode == "I":
                values = np.asarray(image)
                if values.min() < 0 or values.max() > 65535:
                    raise PictureCompareError(f"{path}: 32-bit integer picture outside 0..65535")
                return values.astype(np.uint16)[:, :, None], ["L"], notes, None
            if mode in ("RGB", "RGBA") and file_format == "PNG" and _png_bit_depth(path) == 16:
                notes.append("16-bit RGB PNG: Pillow reads 8 bits per channel, so the low byte is not compared")
            if mode == "P":
                notes.append("palette picture compared as RGB")
                image = image.convert("RGBA" if "transparency" in image.info else "RGB")
                mode = image.mode
            if mode == "1":
                image = image.convert("L")
                mode = "L"
            if mode not in ("L", "LA", "RGB", "RGBA"):
                if mode in ("CMYK", "YCbCr"):
                    image = image.convert("RGB")
                    mode = "RGB"
                else:
                    raise PictureCompareError(f"{path}: picture mode {mode} is not supported")
            values = np.asarray(image)
    except FileNotFoundError:
        raise PictureCompareError(f"{path}: no such file") from None
    except (OSError, SyntaxError) as error:
        raise PictureCompareError(f"{path}: unreadable picture ({error})") from None
    alpha = None
    if mode in ("LA", "RGBA"):
        alpha = values[:, :, -1]
        values = values[:, :, :-1]
    if values.ndim == 2:
        values = values[:, :, None]
    return values, (["L"] if mode in ("L", "LA") else ["R", "G", "B"]), notes, alpha


def _rounded(value: float) -> float:
    """Four decimals, but a small nonzero value keeps three digits and never becomes 0."""
    return round(value, 4) if value == 0 or value >= 0.001 else float(f"{value:.3g}")


def _shown(value: float) -> str:
    return "<0.0001" if 0 < value < 0.0001 else f"{value:.4f}"


def _stats(difference: np.ndarray, counted: np.ndarray | None, pixels: int, scale: float,
           threshold: float) -> dict:
    if counted is not None:
        difference = difference[counted]
    scaled_max = float(difference.max()) * scale if difference.size else 0.0
    return {
        "max": round(scaled_max, 3) if scale != 1.0 else int(scaled_max),
        "above_0_pct": _rounded(100.0 * np.count_nonzero(difference) / pixels),
        f"above_{threshold:g}_pct": _rounded(
            100.0 * np.count_nonzero(difference * scale > threshold) / pixels),
        "mean": _rounded(float(difference.mean()) * scale) if difference.size else 0.0,
    }


def _channel_stats(difference: np.ndarray, channels: list[str], counted, pixels, scale, threshold):
    result = {name: _stats(difference[:, :, index], counted, pixels, scale, threshold)
              for index, name in enumerate(channels)}
    if len(channels) > 1:
        result["any"] = _stats(difference.max(axis=2), counted, pixels, scale, threshold)
    return result


def _summary(stats: dict, threshold: float) -> str:
    key = f"above_{threshold:g}_pct"
    return " | ".join(f"{name} max {value['max']} >0 {_shown(value['above_0_pct'])}% "
                      f">{threshold:g} {_shown(value[key])}% mean {_shown(value['mean'])}"
                      for name, value in stats.items())


def _display(values: np.ndarray) -> np.ndarray:
    """8-bit RGB for the side by side."""
    if values.dtype == np.uint16:
        values = (values >> 8).astype(np.uint8)
    if values.shape[2] == 1:
        values = np.repeat(values, 3, axis=2)
    return values


def compare_pair(before: Path, after: Path, again: Path | None = None, *, crop=None, masks=(),
                 threshold: float = 2.0, out_dir: Path | None = None, amplify: float = 8.0,
                 name: str | None = None) -> dict:
    """Compare one pair (and its noise reference); see the module docstring."""
    pictures = {"before": Path(before), "after": Path(after)}
    if again is not None:
        pictures["again"] = Path(again)
    loaded = {role: load_picture(path) for role, path in pictures.items()}
    base, channels, _, _ = loaded["before"]
    for role, (values, names, _, _) in loaded.items():
        if values.shape[:2] != base.shape[:2]:
            raise PictureCompareError(
                f"{pictures[role]} is {values.shape[1]}x{values.shape[0]} but {pictures['before']} is "
                f"{base.shape[1]}x{base.shape[0]}; pictures of different sizes are not compared")
        if names != channels or values.dtype != base.dtype:
            raise PictureCompareError(
                f"{pictures[role]} ({''.join(names)}, {values.dtype}) and {pictures['before']} "
                f"({''.join(channels)}, {base.dtype}) differ in layout; convert one first")
    notes = []
    for _, _, picture_notes, _ in loaded.values():
        notes.extend(note for note in picture_notes if note not in notes)
    alphas = [entry[3] for entry in loaded.values()]
    if any(alpha is not None for alpha in alphas):
        same = (all(alpha is not None for alpha in alphas[:2])
                and np.array_equal(alphas[0], alphas[1]))
        notes.append("alpha ignored" + ("" if same else " (it differs between before and after)"))

    height, width = base.shape[:2]
    left, top, right, bottom = (0, 0, width, height) if crop is None else _box(crop, "crop")
    if right > width or bottom > height:
        raise PictureCompareError(f"crop {crop!r} reaches outside the {width}x{height} picture")
    counted = None
    mask_boxes = [_box(mask, "mask") for mask in masks]
    if mask_boxes:
        counted = np.ones((bottom - top, right - left), dtype=bool)
        for mask_left, mask_top, mask_right, mask_bottom in mask_boxes:
            counted[max(mask_top - top, 0):max(mask_bottom - top, 0),
                    max(mask_left - left, 0):max(mask_right - left, 0)] = False
    pixels = int(counted.sum()) if counted is not None else (right - left) * (bottom - top)
    if not pixels:
        raise PictureCompareError("the masks cover the whole compared area")

    scale = 255.0 / 65535.0 if base.dtype == np.uint16 else 1.0
    work = np.int32 if base.dtype == np.uint16 else np.int16
    view = {role: entry[0][top:bottom, left:right] for role, entry in loaded.items()}
    difference = np.abs(view["after"].astype(work) - view["before"].astype(work))
    if counted is not None:
        difference[~counted] = 0
    worst = difference.max(axis=2)
    peak = np.unravel_index(int(np.argmax(worst)), worst.shape)
    above_y, above_x = np.nonzero(worst * scale > threshold)
    result = {
        "name": name or pictures["before"].stem,
        "before": str(pictures["before"]),
        "after": str(pictures["after"]),
        "size": [width, height],
        "compared": {"box": [left, top, right, bottom], "pixels": pixels},
        "diff": _channel_stats(difference, channels, counted, pixels, scale, threshold),
        "largest_at": [int(peak[1]) + left, int(peak[0]) + top] if worst.any() else None,
        f"box_above_{threshold:g}": ([int(above_x.min()) + left, int(above_y.min()) + top,
                                      int(above_x.max()) + left + 1, int(above_y.max()) + top + 1]
                                     if above_x.size else None),
    }
    if mask_boxes:
        result["masks"] = [list(box) for box in mask_boxes]
    if "again" in view:
        noise = np.abs(view["again"].astype(work) - view["before"].astype(work))
        result["again"] = str(pictures["again"])
        result["noise"] = _channel_stats(noise, channels, counted, pixels, scale, threshold)
    result["summary"] = "diff: " + _summary(result["diff"], threshold)
    if "noise" in result:
        result["summary"] += "  ||  noise: " + _summary(result["noise"], threshold)
    if notes:
        result["notes"] = notes
    if out_dir is not None:
        result["files"] = _write_pictures(Path(out_dir), result["name"], view, difference, counted,
                                          scale, amplify)
    return result


def _file_stem(name: str) -> str:
    return re.sub(r"[^A-Za-z0-9._-]+", "_", name)


def _write_pictures(out_dir: Path, name: str, view: dict, difference: np.ndarray, counted,
                    scale: float, amplify: float) -> dict:
    out_dir.mkdir(parents=True, exist_ok=True)
    safe = _file_stem(name)
    amplified = _display(np.clip(difference * (scale * amplify), 0, 255).astype(np.uint8))
    if counted is not None:
        amplified[~counted] = MASK_FILL
    side = np.concatenate([_display(view["before"]), _display(view["after"]), amplified], axis=1)
    files = {"diff": out_dir / f"{safe}_diff_x{amplify:g}.png", "side_by_side": out_dir / f"{safe}_side.png"}
    Image.fromarray(amplified).save(files["diff"], compress_level=1)
    Image.fromarray(side).save(files["side_by_side"], compress_level=1)
    return {key: str(path) for key, path in files.items()}


def _expand(spec: str) -> dict[str, Path] | None:
    """A folder or '*' pattern as {pair key: path}; None for a single picture."""
    path = Path(spec)
    if "*" in spec:
        if spec.count("*") != 1:
            raise PictureCompareError(f"{spec!r}: a pattern takes exactly one '*'")
        prefix, suffix = spec.split("*")
        found = {}
        for match in glob.glob(glob.escape(prefix) + "*" + glob.escape(suffix)):
            normal = match.replace("\\", "/")
            key = normal[len(prefix.replace("\\", "/")):len(normal) - len(suffix)]
            found[key] = Path(match)
        if not found:
            raise PictureCompareError(f"{spec!r} matches no picture")
        return found
    if path.is_dir():
        found = {entry.name: entry for entry in sorted(path.iterdir())
                 if entry.is_file() and entry.suffix.lower() in IMAGE_SUFFIXES}
        if not found:
            raise PictureCompareError(f"{spec}: folder holds no picture")
        return found
    return None


def compare(before: str, after: str, again: str | None = None, **options) -> dict:
    """Compare a pair, or two sets paired by name (folders or one-'*' patterns)."""
    specs = {"before": before, "after": after}
    if again:
        specs["again"] = again
    sets = {role: _expand(str(spec)) for role, spec in specs.items()}
    if all(found is None for found in sets.values()):
        pairs = [(None, before, after, again)]
    elif any(found is None for found in sets.values()):
        raise PictureCompareError("give pictures for all inputs, or folders/patterns for all of them")
    else:
        keys = set(sets["before"])
        problems = []
        for role, found in sets.items():
            if role == "before":
                continue
            if missing := sorted(keys - set(found)):
                problems.append(f"{specs[role]} lacks {', '.join(missing)}")
            if extra := sorted(set(found) - keys):
                problems.append(f"{specs['before']} lacks {', '.join(extra)}")
        if problems:
            raise PictureCompareError("unpaired names: " + "; ".join(problems))
        pairs = [(key, sets["before"][key], sets["after"][key], sets.get("again", {}).get(key))
                 for key in sorted(keys)]
        if options.get("out_dir") is not None:
            stems = {}
            for key in sorted(keys):
                # Windows file names ignore case.
                other = stems.setdefault(_file_stem(key).lower(), key)
                if other != key:
                    raise PictureCompareError(
                        f"the output pictures of {other!r} and {key!r} would have the same name; "
                        "rename one, or compare them into different folders")
    results = [compare_pair(Path(b), Path(a), Path(g) if g else None, name=key, **options)
               for key, b, a, g in pairs]
    return {"ok": True, "threshold": options.get("threshold", 2.0), "pairs": results}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("before")
    parser.add_argument("after")
    parser.add_argument("--again", help="a repeat of the before setup: the noise reference")
    parser.add_argument("--crop", help="x,y,width,height: compare only this rectangle")
    parser.add_argument("--mask", action="append", default=[],
                        help="x,y,width,height left out (UI, a clock); repeatable")
    parser.add_argument("--threshold", type=float, default=2.0, help="of 255 (default 2)")
    parser.add_argument("--out", type=Path, help="folder for the difference and side-by-side pictures")
    parser.add_argument("--amplify", type=float, default=8.0, help="difference picture gain (default 8)")
    parser.add_argument("--json", action="store_true", help="print the full JSON instead of one line a pair")
    args = parser.parse_args(argv)
    try:
        report = compare(args.before, args.after, args.again, crop=args.crop, masks=args.mask,
                         threshold=args.threshold, out_dir=args.out, amplify=args.amplify)
    except PictureCompareError as error:
        print(f"picture_compare: {error}", file=sys.stderr)
        return 1
    if args.json:
        print(json.dumps(report, indent=1))
        return 0
    for pair in report["pairs"]:
        print(f"{pair['name']}: {pair['summary']}")
        where = pair[f"box_above_{args.threshold:g}"]
        print(f"  largest at {pair['largest_at']}, above {args.threshold:g} in box {where}"
              + "".join(f"; {note}" for note in pair.get("notes", []))
              + "".join(f"; {key} {path}" for key, path in pair.get("files", {}).items()))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
