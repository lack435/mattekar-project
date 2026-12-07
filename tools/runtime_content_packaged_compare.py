"""Compare cooked/runtime packaged cache captures and normal/tangent samples."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
from collections import defaultdict
from pathlib import Path

from runtime_texture_visual_compare import VisualCompareError, decode_png


CONTRACT = "mattekar.runtime-content-packaged-comparison.v1"
RESULT_CONTRACT = "mattekar.runtime-content-packaged-stress-result.v1"
GATE_CONTRACT = "mattekar.runtime-content-packaged-stress-gate.v1"
CROP = (320, 80, 640, 560)


class PackagedCompareError(RuntimeError):
    """The run outputs cannot support the requested comparison."""


def _load_json(path: Path) -> dict:
    try:
        value = json.loads(path.read_text(encoding="ascii"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise PackagedCompareError(f"cannot read {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise PackagedCompareError(f"{path} must contain a JSON object")
    return value


def _image_metrics(cooked_path: Path, runtime_path: Path, gate: dict) -> dict:
    cw, ch, cooked = decode_png(cooked_path)
    rw, rh, runtime = decode_png(runtime_path)
    if (cw, ch) != (rw, rh) or (cw, ch) != (1280, 720):
        raise PackagedCompareError(
            f"capture extent mismatch: cooked={cw}x{ch} runtime={rw}x{rh}")
    x0, y0, width, height = CROP
    absolute = squared = maximum = 0
    channel_sums = [[0, 0, 0], [0, 0, 0]]
    channel_squares = [[0, 0, 0], [0, 0, 0]]
    clipped = [0, 0]
    for y in range(y0, y0 + height):
        for x in range(x0, x0 + width):
            offset = (y * cw + x) * 3
            left = cooked[offset:offset + 3]
            right = runtime[offset:offset + 3]
            for image_index, values in enumerate((left, right)):
                clipped[image_index] += min(values) <= 2 or max(values) >= 253
                for channel, value in enumerate(values):
                    channel_sums[image_index][channel] += value
                    channel_squares[image_index][channel] += value * value
            for channel in range(3):
                error = abs(left[channel] - right[channel])
                absolute += error
                squared += error * error
                maximum = max(maximum, error)
    pixels = width * height
    values = pixels * 3
    variance = []
    clipped_fraction = []
    for image_index in range(2):
        variance.append(sum(
            channel_squares[image_index][channel] / pixels -
            (channel_sums[image_index][channel] / pixels) ** 2
            for channel in range(3)) / 3.0)
        clipped_fraction.append(clipped[image_index] / pixels)
    mae = absolute / values
    rms = math.sqrt(squared / values)
    nondegenerate = all(
        item >= gate["minimum_crop_channel_variance"] for item in variance)
    unclipped = all(
        item <= gate["maximum_crop_clipped_pixel_fraction"]
        for item in clipped_fraction)
    passed = (nondegenerate and unclipped and
              mae <= gate["maximum_rgb_mae"] and
              rms <= gate["maximum_rgb_rms"] and
              maximum <= gate["maximum_channel_error"])
    return {
        "cooked_sha256": hashlib.sha256(cooked_path.read_bytes()).hexdigest(),
        "runtime_sha256": hashlib.sha256(runtime_path.read_bytes()).hexdigest(),
        "crop": list(CROP),
        "rgb_mae": round(mae, 6),
        "rgb_rms": round(rms, 6),
        "maximum_channel_error": maximum,
        "mean_channel_variance": [round(value, 6) for value in variance],
        "clipped_pixel_fraction": [round(value, 6) for value in clipped_fraction],
        "nondegenerate": nondegenerate,
        "passed": passed,
    }


def _backface_passes(metrics: dict, front_metrics: dict, gate: dict) -> bool:
    return (not metrics["nondegenerate"] and
            front_metrics["nondegenerate"] and
            max(metrics["mean_channel_variance"]) <=
            min(front_metrics["mean_channel_variance"]) *
            gate["maximum_backface_to_front_variance_ratio"] and
            metrics["rgb_mae"] <= gate["maximum_rgb_mae"] and
            metrics["rgb_rms"] <= gate["maximum_rgb_rms"] and
            metrics["maximum_channel_error"] <= gate["maximum_channel_error"])


def _shadow_metrics(shadow_path: Path, no_shadow_path: Path, gate: dict) -> dict:
    sw, sh, shadow = decode_png(shadow_path)
    nw, nh, no_shadow = decode_png(no_shadow_path)
    if (sw, sh) != (nw, nh) or (sw, sh) != (1280, 720):
        raise PackagedCompareError("shadow probe capture extent mismatch")
    x0, y0, width, height = 0, 0, sw, sh
    changed = 0
    delta = gate["shadow_change_channel_delta"]
    for y in range(y0, y0 + height):
        for x in range(x0, x0 + width):
            offset = (y * sw + x) * 3
            if max(abs(shadow[offset + channel] - no_shadow[offset + channel])
                   for channel in range(3)) >= delta:
                changed += 1
    fraction = changed / (width * height)
    return {
        "changed_pixel_fraction": round(fraction, 6),
        "change_channel_delta": delta,
        "passed": fraction >= gate["minimum_shadow_changed_pixel_fraction"],
    }


def _vector(value: object, name: str) -> tuple[float, float, float]:
    if (not isinstance(value, list) or len(value) != 3 or
            any(not isinstance(item, (int, float)) or not math.isfinite(item)
                for item in value)):
        raise PackagedCompareError(f"mesh sample {name} is invalid")
    return tuple(float(item) for item in value)


def _dot(left: tuple[float, float, float], right: tuple[float, float, float]) -> float:
    return sum(a * b for a, b in zip(left, right))


def _cross(left: tuple[float, float, float], right: tuple[float, float, float]) -> tuple[float, float, float]:
    return (left[1] * right[2] - left[2] * right[1],
            left[2] * right[0] - left[0] * right[2],
            left[0] * right[1] - left[1] * right[0])


def _angle(left: tuple[float, float, float], right: tuple[float, float, float]) -> float:
    left_length = math.sqrt(_dot(left, left))
    right_length = math.sqrt(_dot(right, right))
    if left_length <= 1e-8 or right_length <= 1e-8:
        raise PackagedCompareError("mesh sample contains a zero vector")
    cosine = max(-1.0, min(1.0, _dot(left, right) / (left_length * right_length)))
    return math.degrees(math.acos(cosine))


def _sample_key(sample: dict) -> tuple[float, ...]:
    position = _vector(sample.get("position"), "position")
    normal = _vector(sample.get("normal"), "normal")
    uv = sample.get("uv")
    if (not isinstance(uv, list) or len(uv) != 2 or
            any(not isinstance(item, (int, float)) or not math.isfinite(item) for item in uv)):
        raise PackagedCompareError("mesh sample uv is invalid")
    return (tuple(round(item, 3) for item in position) +
            tuple(round(float(item), 4) for item in uv) +
            tuple(round(item, 4) for item in normal))


def _unique_bases(samples: list[dict]) -> list[dict]:
    unique: dict[tuple[float, ...], dict] = {}
    for sample in samples:
        signature = tuple(round(item, 4) for name in ("normal", "tangent", "tangent_y")
                          for item in _vector(sample.get(name), name))
        unique.setdefault(signature, sample)
    return list(unique.values())


def _mesh_metrics(cooked_samples: object, runtime_samples: object, gate: dict) -> dict:
    if not isinstance(cooked_samples, list) or not isinstance(runtime_samples, list):
        raise PackagedCompareError("mesh_samples must be arrays")
    cooked_groups: dict[tuple[float, ...], list[dict]] = defaultdict(list)
    runtime_groups: dict[tuple[float, ...], list[dict]] = defaultdict(list)
    for sample in cooked_samples:
        if not isinstance(sample, dict):
            raise PackagedCompareError("cooked mesh sample must be an object")
        cooked_groups[_sample_key(sample)].append(sample)
    for sample in runtime_samples:
        if not isinstance(sample, dict):
            raise PackagedCompareError("runtime mesh sample must be an object")
        runtime_groups[_sample_key(sample)].append(sample)
    if not cooked_groups.keys() <= runtime_groups.keys():
        raise PackagedCompareError("runtime mesh is missing cooked position/UV/normal bases")
    normal_angles: list[float] = []
    tangent_angles: list[float] = []
    handedness_matches = 0
    pairs = 0
    def compare_direction(source: list[dict], target: list[dict]) -> None:
        nonlocal handedness_matches, pairs
        for left in source:
            left_normal = _vector(left.get("normal"), "normal")
            left_tangent = _vector(left.get("tangent"), "tangent")
            best = min(target, key=lambda right:
                _angle(left_normal, _vector(right.get("normal"), "normal")) +
                _angle(left_tangent, _vector(right.get("tangent"), "tangent")))
            right_normal = _vector(best.get("normal"), "normal")
            right_tangent = _vector(best.get("tangent"), "tangent")
            left_y = _vector(left.get("tangent_y"), "tangent_y")
            right_y = _vector(best.get("tangent_y"), "tangent_y")
            normal_angles.append(_angle(left_normal, right_normal))
            tangent_angles.append(_angle(left_tangent, right_tangent))
            left_sign = math.copysign(1.0, _dot(_cross(left_normal, left_tangent), left_y))
            right_sign = math.copysign(1.0, _dot(_cross(right_normal, right_tangent), right_y))
            handedness_matches += left_sign == right_sign
            pairs += 1

    for key in sorted(cooked_groups):
        cooked_bases = _unique_bases(cooked_groups[key])
        runtime_bases = _unique_bases(runtime_groups[key])
        compare_direction(cooked_bases, runtime_bases)
    if not pairs:
        raise PackagedCompareError("mesh sample comparison is empty")
    normal_angles.sort()
    tangent_angles.sort()
    p95_index = max(0, math.ceil(pairs * 0.95) - 1)
    handedness = handedness_matches / pairs
    passed = (normal_angles[-1] <= gate["maximum_normal_angle_degrees"] and
              normal_angles[p95_index] <= gate["maximum_p95_normal_angle_degrees"] and
              tangent_angles[-1] <= gate["maximum_tangent_angle_degrees"] and
              handedness >= gate["minimum_tangent_handedness_match"])
    return {
        "matched_cooked_bases": len(cooked_groups),
        "matched_bases": pairs,
        "maximum_normal_angle_degrees": round(normal_angles[-1], 6),
        "p95_normal_angle_degrees": round(normal_angles[p95_index], 6),
        "maximum_tangent_angle_degrees": round(tangent_angles[-1], 6),
        "tangent_handedness_match": round(handedness, 6),
        "passed": passed,
    }


def compare(cooked_metrics_path: Path, runtime_metrics_path: Path,
            gate_path: Path) -> dict:
    cooked = _load_json(cooked_metrics_path)
    runtime = _load_json(runtime_metrics_path)
    gate = _load_json(gate_path)
    if gate.get("schema") != 1 or gate.get("contract") != GATE_CONTRACT:
        raise PackagedCompareError("stress gate contract mismatch")
    for name, metrics, mode in (("cooked", cooked, "cooked"),
                                ("runtime", runtime, "runtime")):
        if (metrics.get("schema") != 1 or metrics.get("contract") != RESULT_CONTRACT or
                metrics.get("mode") != mode or not metrics.get("passed")):
            raise PackagedCompareError(f"{name} packaged harness did not pass")
        if metrics.get("is_editor") or metrics.get("is_commandlet") or metrics.get("has_editor_data"):
            raise PackagedCompareError(f"{name} run was not a valid packaged game")
    cooked_values = cooked.get("screenshots", [])
    runtime_values = runtime.get("screenshots", [])
    if not isinstance(cooked_values, list) or not isinstance(runtime_values, list):
        raise PackagedCompareError("cooked/runtime screenshots must be arrays")
    cooked_names = [Path(value).name.removeprefix("cooked_") for value in cooked_values]
    runtime_names = [Path(value).name.removeprefix("runtime_") for value in runtime_values]
    cooked_paths = {name: Path(value) for name, value in zip(cooked_names, cooked_values)}
    runtime_paths = {name: Path(value) for name, value in zip(runtime_names, runtime_values)}
    required_paths = {
        "additive_color.png", "masked_color.png", "opaque_color.png",
        "opaque_no_shadow.png", "palette_override_color.png",
        "single_sided_color.png", "single_sided_backface.png", "solid_color_color.png",
        "translucent_color.png", "normal_tangent_color.png",
        "normal_tangent_world_normal.png",
    }
    if (len(cooked_names) != len(set(cooked_names)) or
            len(runtime_names) != len(set(runtime_names)) or
            set(cooked_names) != required_paths or set(runtime_names) != required_paths):
        raise PackagedCompareError("cooked/runtime screenshot sets are incomplete")
    image_results = {
        name: _image_metrics(cooked_paths[name], runtime_paths[name], gate)
        for name in sorted(cooked_paths)
    }
    backface = image_results.get("single_sided_backface.png")
    backface["passed"] = _backface_passes(
        backface, image_results["single_sided_color.png"], gate)
    solid = image_results.get("solid_color_color.png")
    if solid is not None:
        solid["passed"] = (solid["nondegenerate"] and
                           solid["rgb_mae"] <= gate["maximum_rgb_mae"] and
                           solid["rgb_rms"] <= gate["maximum_rgb_rms"] and
                           solid["maximum_channel_error"] <= gate["maximum_channel_error"])
    for name in ("normal_tangent_color.png", "normal_tangent_world_normal.png"):
        if name in image_results:
            image_results[name]["passed"] = image_results[name]["nondegenerate"]
    mesh_result = _mesh_metrics(
        cooked.get("mesh_samples"), runtime.get("mesh_samples"), gate)
    shadow_result = {
        "cooked": _shadow_metrics(
            cooked_paths["opaque_color.png"], cooked_paths["opaque_no_shadow.png"], gate),
        "runtime": _shadow_metrics(
            runtime_paths["opaque_color.png"], runtime_paths["opaque_no_shadow.png"], gate),
    }
    renderer_path_passed = all(
        metrics.get("lumen_dgi_method") == 1 and
        metrics.get("lumen_reflection_method") == 1 and
        metrics.get("lumen_hardware_rt") == 1 and
        isinstance(metrics.get("shadow_quality"), int) and metrics["shadow_quality"] > 0 and
        metrics.get("raster_shadow_forced") is True
        for metrics in (cooked, runtime))
    runtime_stress = runtime.get("stress")
    gpu_memory_available = (isinstance(runtime_stress, dict) and
                            runtime_stress.get("gpu_memory_available") is True)
    passed = (all(result["passed"] for result in image_results.values()) and
              mesh_result["passed"] and
              all(result["passed"] for result in shadow_result.values()) and
              renderer_path_passed and gpu_memory_available)
    return {
        "schema": 1,
        "contract": CONTRACT,
        "passed": passed,
        "thresholds": gate,
        "images": image_results,
        "normal_tangent": mesh_result,
        "shadow_probe": shadow_result,
        "lumen": {
            "cooked_dgi_method": cooked.get("lumen_dgi_method"),
            "cooked_reflection_method": cooked.get("lumen_reflection_method"),
            "cooked_hardware_rt": cooked.get("lumen_hardware_rt"),
            "runtime_dgi_method": runtime.get("lumen_dgi_method"),
            "runtime_reflection_method": runtime.get("lumen_reflection_method"),
            "runtime_hardware_rt": runtime.get("lumen_hardware_rt"),
            "renderer_path_passed": renderer_path_passed,
            "gpu_memory_available": gpu_memory_available,
        },
    }


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cooked_metrics", type=Path)
    parser.add_argument("runtime_metrics", type=Path)
    parser.add_argument("--gate", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--enforce", action="store_true")
    args = parser.parse_args()
    try:
        report = compare(args.cooked_metrics, args.runtime_metrics, args.gate)
    except (PackagedCompareError, VisualCompareError) as exc:
        parser.error(str(exc))
    rendered = json.dumps(report, indent=2, sort_keys=True, ensure_ascii=True,
                          allow_nan=False) + "\n"
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(rendered, encoding="ascii")
    else:
        print(rendered, end="")
    return 0 if not args.enforce or report["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(_main())
