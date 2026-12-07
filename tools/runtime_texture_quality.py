"""Independent ACTX v2 decoder and deterministic texture-fidelity scorer."""

from __future__ import annotations

import argparse
import dataclasses
import hashlib
import json
import math
import struct
from pathlib import Path


SAMPLE_CONTRACT = "mattekar.runtime-texture-quality-samples.v1"
REPORT_CONTRACT = "mattekar.runtime-texture-quality-report.v1"
MIN_RGB_ALPHA_WEIGHTED_PSNR_DB = 19.0
MIN_RGB_ALPHA_WEIGHTED_P05_PSNR_DB = 24.0
MIN_RGB_ALPHA_WEIGHTED_MEDIAN_PSNR_DB = 35.0
MIN_RGB_UNWEIGHTED_PSNR_DB = 18.0
MIN_RGB_UNWEIGHTED_P05_PSNR_DB = 24.0
MIN_RGB_UNWEIGHTED_MEDIAN_PSNR_DB = 32.0
MAX_ALPHA_MAE = 4.0
MAX_LARGE_MIP_ALPHA_COVERAGE_DELTA = 0.05
MAX_SMALL_MIP_ALPHA_COVERAGE_TEXEL_DELTA = 6
MIN_COVERAGE_GATE_PIXELS = 64
MAX_SAMPLE_PIXELS = 16_777_216
_LINEAR_SCALE = 16_777_215
# The producer's checked-in IEC 61966-2-1 EOTF table, rounded to unsigned Q24.
# Keeping the independent reference filter on the same integer quantization makes
# BGRA8 a lossless control while ACTX parsing and BC reconstruction remain separate.
_SRGB_TO_LINEAR_Q24 = (
    0, 5092, 10185, 15277, 20369, 25462, 30554, 35646,
    40739, 45831, 50923, 56146, 61682, 67524, 73676, 80144,
    86931, 94043, 101483, 109255, 117364, 125813, 134607, 143749,
    153244, 163095, 173306, 183880, 194821, 206133, 217819, 229883,
    242327, 255157, 268373, 281981, 295983, 310382, 325182, 340386,
    355996, 372016, 388449, 405298, 422565, 440255, 458368, 476910,
    495881, 515286, 535127, 555406, 576126, 597291, 618902, 640963,
    663476, 686443, 709868, 733752, 758099, 782910, 808189, 833938,
    860159, 886854, 914027, 941680, 969814, 998433, 1027538, 1057133,
    1087218, 1117798, 1148873, 1180446, 1212520, 1245097, 1278179, 1311767,
    1345865, 1380475, 1415598, 1451237, 1487394, 1524071, 1561270, 1598994,
    1637244, 1676022, 1715332, 1755173, 1795550, 1836463, 1877914, 1919907,
    1962442, 2005522, 2049148, 2093324, 2138049, 2183328, 2229160, 2275550,
    2322497, 2370005, 2418074, 2466708, 2515908, 2565675, 2616012, 2666920,
    2718402, 2770458, 2823092, 2876304, 2930097, 2984472, 3039431, 3094977,
    3151109, 3207832, 3265145, 3323052, 3381553, 3440650, 3500346, 3560641,
    3621538, 3683038, 3745143, 3807855, 3871175, 3935106, 3999647, 4064802,
    4130573, 4196959, 4263964, 4331589, 4399836, 4468705, 4538200, 4608320,
    4679069, 4750447, 4822457, 4895099, 4968375, 5042288, 5116838, 5192027,
    5267856, 5344328, 5421443, 5499204, 5577611, 5656666, 5736372, 5816728,
    5897738, 5979402, 6061722, 6144699, 6228334, 6312631, 6397588, 6483210,
    6569496, 6656448, 6744068, 6832357, 6921316, 7010948, 7101253, 7192233,
    7283889, 7376223, 7469236, 7562930, 7657306, 7752365, 7848109, 7944540,
    8041658, 8139465, 8237962, 8337152, 8437034, 8537611, 8638884, 8740855,
    8843524, 8946893, 9050963, 9155737, 9261214, 9367397, 9474286, 9581884,
    9690191, 9799209, 9908939, 10019383, 10130541, 10242415, 10355007, 10468318,
    10582348, 10697100, 10812574, 10928772, 11045696, 11163346, 11281723, 11400830,
    11520667, 11641236, 11762537, 11884573, 12007344, 12130851, 12255097, 12380082,
    12505807, 12632273, 12759483, 12887437, 13016136, 13145582, 13275776, 13406718,
    13538412, 13670856, 13804054, 13938005, 14072711, 14208174, 14344395, 14481374,
    14619114, 14757614, 14896877, 15036904, 15177695, 15319252, 15461577, 15604670,
    15748532, 15893165, 16038570, 16184749, 16331701, 16479429, 16627933, 16777215,
)


class QualityError(RuntimeError):
    """The sample bundle or ACTX payload is invalid."""


@dataclasses.dataclass(frozen=True)
class Mip:
    width: int
    height: int
    bgra8: bytes


@dataclasses.dataclass(frozen=True)
class ActxTexture:
    pixel_format: str
    srgb: bool
    mips: tuple[Mip, ...]


def _rgb565(value: int) -> tuple[int, int, int]:
    red = (value >> 11) & 31
    green = (value >> 5) & 63
    blue = value & 31
    return (
        (red << 3) | (red >> 2),
        (green << 2) | (green >> 4),
        (blue << 3) | (blue >> 2),
    )


def _color_palette(block: bytes, force_four_color: bool) -> tuple[tuple[int, int, int], ...]:
    color0, color1 = struct.unpack_from("<HH", block)
    first = _rgb565(color0)
    second = _rgb565(color1)
    if force_four_color or color0 > color1:
        return (
            first,
            second,
            tuple((2 * a + b) // 3 for a, b in zip(first, second)),
            tuple((a + 2 * b) // 3 for a, b in zip(first, second)),
        )
    return (
        first,
        second,
        tuple((a + b) // 2 for a, b in zip(first, second)),
        (0, 0, 0),
    )


def _decode_color_block(block: bytes, force_four_color: bool) -> list[tuple[int, int, int, int]]:
    if len(block) != 8:
        raise QualityError("BC color block has an invalid extent")
    palette = _color_palette(block, force_four_color)
    color0, color1 = struct.unpack_from("<HH", block)
    selectors = struct.unpack_from("<I", block, 4)[0]
    transparent_index = None if force_four_color or color0 > color1 else 3
    pixels: list[tuple[int, int, int, int]] = []
    for pixel in range(16):
        selector = (selectors >> (pixel * 2)) & 3
        red, green, blue = palette[selector]
        alpha = 0 if selector == transparent_index else 255
        pixels.append((blue, green, red, alpha))
    return pixels


def _decode_alpha_block(block: bytes) -> list[int]:
    if len(block) != 8:
        raise QualityError("BC3 alpha block has an invalid extent")
    alpha0, alpha1 = block[:2]
    if alpha0 > alpha1:
        palette = [alpha0, alpha1] + [
            ((8 - index) * alpha0 + (index - 1) * alpha1) // 7
            for index in range(2, 8)
        ]
    else:
        palette = [alpha0, alpha1] + [
            ((6 - index) * alpha0 + (index - 1) * alpha1) // 5
            for index in range(2, 6)
        ] + [0, 255]
    selectors = int.from_bytes(block[2:8], "little")
    return [palette[(selectors >> (pixel * 3)) & 7] for pixel in range(16)]


def _decode_level(width: int, height: int, pixel_format: int, payload: bytes) -> bytes:
    if pixel_format == 1:
        if len(payload) != width * height * 4:
            raise QualityError("BGRA8 mip has an invalid extent")
        return payload
    block_bytes = 8 if pixel_format == 2 else 16
    blocks_x = (width + 3) // 4
    blocks_y = (height + 3) // 4
    if len(payload) != blocks_x * blocks_y * block_bytes:
        raise QualityError("BC mip has an invalid extent")
    output = bytearray(width * height * 4)
    cursor = 0
    for block_y in range(blocks_y):
        for block_x in range(blocks_x):
            block = payload[cursor:cursor + block_bytes]
            cursor += block_bytes
            if pixel_format == 2:
                colors = _decode_color_block(block, force_four_color=False)
            else:
                colors = _decode_color_block(block[8:16], force_four_color=True)
                alphas = _decode_alpha_block(block[:8])
                colors = [color[:3] + (alpha,) for color, alpha in zip(colors, alphas)]
            for y in range(4):
                target_y = block_y * 4 + y
                if target_y >= height:
                    continue
                for x in range(4):
                    target_x = block_x * 4 + x
                    if target_x >= width:
                        continue
                    pixel = colors[y * 4 + x]
                    offset = (target_y * width + target_x) * 4
                    output[offset:offset + 4] = bytes(pixel)
    return bytes(output)


def decode_actx(payload: bytes) -> ActxTexture:
    if len(payload) < 64 or payload[:4] != b"ACTX":
        raise QualityError("ACTX v2 header is invalid")
    major, minor = struct.unpack_from("<HH", payload, 4)
    (header_bytes, pixel_format, width, height, flags, mip_count, entry_bytes,
     table_offset, data_offset, data_bytes) = struct.unpack_from("<IIIIIIIIII", payload, 8)
    if (major, minor, header_bytes, entry_bytes, table_offset) != (2, 0, 64, 16, 64):
        raise QualityError("ACTX structure is unsupported")
    if pixel_format not in (1, 2, 3) or flags & ~1:
        raise QualityError("ACTX format or flags are unsupported")
    if not (1 <= width <= 16_384 and 1 <= height <= 16_384):
        raise QualityError("ACTX dimensions are outside supported bounds")
    dimensions: list[tuple[int, int]] = []
    mip_width, mip_height = width, height
    while True:
        dimensions.append((mip_width, mip_height))
        if (mip_width, mip_height) == (1, 1):
            break
        mip_width = max(1, mip_width // 2)
        mip_height = max(1, mip_height // 2)
    if mip_count != len(dimensions) or data_offset != 64 + mip_count * 16:
        raise QualityError("ACTX mip layout is non-canonical")
    if data_offset + data_bytes != len(payload) or any(payload[48:64]):
        raise QualityError("ACTX extent or reserved bytes are invalid")
    mips: list[Mip] = []
    cursor = data_offset
    format_names = {1: "Bgra8", 2: "Bc1", 3: "Bc3"}
    for index, (mip_width, mip_height) in enumerate(dimensions):
        fields = struct.unpack_from("<IIII", payload, 64 + index * 16)
        _, _, offset, count = fields
        block_bytes = 8 if pixel_format == 2 else 16
        expected = (mip_width * mip_height * 4 if pixel_format == 1 else
                    ((mip_width + 3) // 4) * ((mip_height + 3) // 4) * block_bytes)
        if fields != (mip_width, mip_height, cursor, expected):
            raise QualityError("ACTX mip table is non-canonical")
        encoded = payload[offset:offset + count]
        mips.append(Mip(mip_width, mip_height,
                        _decode_level(mip_width, mip_height, pixel_format, encoded)))
        cursor += count
    if cursor != len(payload):
        raise QualityError("ACTX data extent is non-canonical")
    return ActxTexture(format_names[pixel_format], bool(flags & 1), tuple(mips))


def _linear(value: int, srgb: bool) -> int:
    return _SRGB_TO_LINEAR_Q24[value] if srgb else value * _LINEAR_SCALE // 255


def _encode_linear(value: int, srgb: bool) -> int:
    value = min(_LINEAR_SCALE, max(0, value))
    if not srgb:
        return (value * 255 + _LINEAR_SCALE // 2) // _LINEAR_SCALE
    low = 0
    high = 255
    while low < high:
        middle = (low + high) // 2
        if _SRGB_TO_LINEAR_Q24[middle] < value:
            low = middle + 1
        else:
            high = middle
    if (low > 0 and
            value - _SRGB_TO_LINEAR_Q24[low - 1] <= _SRGB_TO_LINEAR_Q24[low] - value):
        low -= 1
    return low


def _downsample(source: Mip, srgb: bool) -> Mip:
    width = max(1, source.width // 2)
    height = max(1, source.height // 2)
    output = bytearray(width * height * 4)
    for y in range(height):
        first_y = y * source.height // height
        last_y = (y + 1) * source.height // height
        for x in range(width):
            first_x = x * source.width // width
            last_x = (x + 1) * source.width // width
            alpha_sum = 0
            color_sums = [0, 0, 0]
            samples = 0
            for source_y in range(first_y, last_y):
                for source_x in range(first_x, last_x):
                    offset = (source_y * source.width + source_x) * 4
                    alpha = source.bgra8[offset + 3]
                    alpha_sum += alpha
                    for channel in range(3):
                        value = source.bgra8[offset + channel]
                        color_sums[channel] += _linear(value, srgb) * alpha
                    samples += 1
            target = (y * width + x) * 4
            if alpha_sum:
                for channel in range(3):
                    linear = (color_sums[channel] + alpha_sum // 2) // alpha_sum
                    output[target + channel] = _encode_linear(linear, srgb)
            output[target + 3] = (alpha_sum + samples // 2) // samples
    return Mip(width, height, bytes(output))


def build_reference_mips(width: int, height: int, bgra8: bytes, srgb: bool) -> tuple[Mip, ...]:
    if (width <= 0 or height <= 0 or width * height > MAX_SAMPLE_PIXELS or
            len(bgra8) != width * height * 4):
        raise QualityError("reference source extent is invalid")
    base = bytearray(bgra8)
    _bleed_transparent_rgb(width, height, base)
    levels = [Mip(width, height, bytes(base))]
    while levels[-1].width > 1 or levels[-1].height > 1:
        level = _downsample(levels[-1], srgb)
        pixels = bytearray(level.bgra8)
        _bleed_transparent_rgb(level.width, level.height, pixels)
        levels.append(Mip(level.width, level.height, bytes(pixels)))
    return tuple(levels)


def _bleed_transparent_rgb(width: int, height: int, bgra8: bytearray) -> None:
    nearest = [-1] * (width * height)
    queue: list[int] = []
    for pixel in range(width * height):
        if bgra8[pixel * 4 + 3] != 0:
            nearest[pixel] = pixel
            queue.append(pixel)
    cursor = 0
    while cursor < len(queue):
        pixel = queue[cursor]
        cursor += 1
        x = pixel % width
        y = pixel // width
        for neighbor in (
                pixel - width if y else -1,
                pixel - 1 if x else -1,
                pixel + 1 if x + 1 < width else -1,
                pixel + width if y + 1 < height else -1):
            if neighbor < 0 or nearest[neighbor] >= 0:
                continue
            nearest[neighbor] = nearest[pixel]
            queue.append(neighbor)
    for pixel, source in enumerate(nearest):
        if bgra8[pixel * 4 + 3] or source < 0:
            continue
        bgra8[pixel * 4:pixel * 4 + 3] = bgra8[source * 4:source * 4 + 3]


def _psnr(error: float, count: float) -> float | None:
    if count == 0.0:
        return None
    mse = error / count
    return 99.0 if mse == 0.0 else 20.0 * math.log10(255.0 / math.sqrt(mse))


def _measure(reference: tuple[Mip, ...], decoded: tuple[Mip, ...]) -> dict[str, object]:
    if [(m.width, m.height) for m in reference] != [(m.width, m.height) for m in decoded]:
        raise QualityError("decoded and reference mip dimensions differ")
    weighted_rgb_error = 0.0
    weighted_rgb_count = 0.0
    unweighted_rgb_error = 0
    unweighted_rgb_count = 0
    alpha_error = 0
    pixel_count = 0
    large_coverage_delta = 0.0
    large_coverage_worst_mip: int | None = None
    small_coverage_delta = 0.0
    small_coverage_worst_mip: int | None = None
    small_coverage_texel_delta = 0
    coverage_by_mip: list[dict[str, object]] = []
    for mip_index, (expected, actual) in enumerate(zip(reference, decoded)):
        expected_covered = 0
        actual_covered = 0
        for offset in range(0, len(expected.bgra8), 4):
            alpha = expected.bgra8[offset + 3]
            weight = alpha / 255.0
            for channel in range(3):
                error = expected.bgra8[offset + channel] - actual.bgra8[offset + channel]
                weighted_rgb_error += weight * error * error
                weighted_rgb_count += weight
                unweighted_rgb_error += error * error
                unweighted_rgb_count += 1
            alpha_error += abs(alpha - actual.bgra8[offset + 3])
            expected_covered += alpha >= 128
            actual_covered += actual.bgra8[offset + 3] >= 128
            pixel_count += 1
        mip_pixels = expected.width * expected.height
        candidate_texel_delta = abs(expected_covered - actual_covered)
        candidate_delta = candidate_texel_delta / mip_pixels
        large_gate = mip_pixels >= MIN_COVERAGE_GATE_PIXELS
        coverage_by_mip.append({
            "mip": mip_index,
            "pixels": mip_pixels,
            "reference_covered": expected_covered,
            "decoded_covered": actual_covered,
            "texel_delta": candidate_texel_delta,
            "delta": round(candidate_delta, 6),
            "gate": "fraction" if large_gate else "absolute-texels",
        })
        if large_gate and candidate_delta > large_coverage_delta:
            large_coverage_delta = candidate_delta
            large_coverage_worst_mip = mip_index
        if not large_gate and candidate_delta > small_coverage_delta:
            small_coverage_delta = candidate_delta
            small_coverage_worst_mip = mip_index
        if not large_gate:
            small_coverage_texel_delta = max(
                small_coverage_texel_delta, candidate_texel_delta)
    weighted_psnr = _psnr(weighted_rgb_error, weighted_rgb_count)
    unweighted_psnr = _psnr(unweighted_rgb_error, unweighted_rgb_count)
    return {
        "pixel_count": pixel_count,
        "rgb_alpha_weighted_psnr_db": None if weighted_psnr is None else round(weighted_psnr, 6),
        "rgb_unweighted_psnr_db": None if unweighted_psnr is None else round(unweighted_psnr, 6),
        "alpha_mae": round(alpha_error / pixel_count, 6),
        "large_mip_alpha_coverage_delta": round(large_coverage_delta, 6),
        "large_mip_alpha_coverage_worst_mip": large_coverage_worst_mip,
        "small_mip_alpha_coverage_delta": round(small_coverage_delta, 6),
        "small_mip_alpha_coverage_worst_mip": small_coverage_worst_mip,
        "small_mip_alpha_coverage_texel_delta": small_coverage_texel_delta,
        "alpha_coverage_by_mip": coverage_by_mip,
    }


def _safe_child(directory: Path, name: object) -> Path:
    if not isinstance(name, str) or not name or Path(name).name != name:
        raise QualityError("sample filename is invalid")
    return directory / name


def score_bundle(manifest_path: Path, expected_scanned_count: int | None = None) -> dict[str, object]:
    try:
        document = json.loads(manifest_path.read_text(encoding="ascii"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise QualityError(f"cannot read sample manifest: {exc}") from exc
    if document.get("schema") != 1 or document.get("contract") != SAMPLE_CONTRACT:
        raise QualityError("sample manifest contract is unsupported")
    samples = document.get("samples")
    if not isinstance(samples, list) or not samples or document.get("sample_count") != len(samples):
        raise QualityError("sample manifest inventory is invalid")
    if (document.get("failure_count") != 0 or document.get("failures") != [] or
            not isinstance(document.get("scanned_count"), int) or
            document["scanned_count"] < len(samples)):
        raise QualityError("sample manifest scan did not complete cleanly")
    if expected_scanned_count is not None and document["scanned_count"] != expected_scanned_count:
        raise QualityError("sample manifest scanned count does not match the required corpus")
    directory_name = document.get("sample_directory")
    directory = _safe_child(manifest_path.parent, directory_name)
    rows: list[dict[str, object]] = []
    seen_ids: set[str] = set()
    seen_strata: set[str] = set()
    for sample in samples:
        if not isinstance(sample, dict):
            raise QualityError("sample row is invalid")
        source_id = sample.get("source_id")
        stratum = sample.get("stratum")
        if (not isinstance(source_id, str) or len(source_id) != 10 or
                not source_id.startswith("0x06") or
                any(character not in "0123456789ABCDEF" for character in source_id[2:]) or
                not isinstance(stratum, str) or source_id in seen_ids):
            raise QualityError("sample identities are invalid or duplicated")
        seen_ids.add(source_id)
        seen_strata.add(stratum)
        source_path = _safe_child(directory, sample.get("source_file"))
        actx_path = _safe_child(directory, sample.get("actx_file"))
        try:
            source = source_path.read_bytes()
            payload = actx_path.read_bytes()
        except OSError as exc:
            raise QualityError(f"cannot read sample files: {exc}") from exc
        if hashlib.sha256(source).hexdigest() != sample.get("source_sha256"):
            raise QualityError(f"{source_id} source hash mismatch")
        if hashlib.sha256(payload).hexdigest() != sample.get("actx_sha256"):
            raise QualityError(f"{source_id} ACTX hash mismatch")
        width = sample.get("width")
        height = sample.get("height")
        srgb = sample.get("srgb")
        if not isinstance(width, int) or not isinstance(height, int) or not isinstance(srgb, bool):
            raise QualityError(f"{source_id} sample metadata is invalid")
        decoded = decode_actx(payload)
        if ((decoded.mips[0].width, decoded.mips[0].height) != (width, height) or
                decoded.srgb != srgb or decoded.pixel_format != sample.get("pixel_format")):
            raise QualityError(f"{source_id} ACTX metadata disagrees with the manifest")
        metrics = _measure(build_reference_mips(width, height, source, srgb), decoded.mips)
        if decoded.pixel_format == "Bgra8" and (
                metrics["rgb_unweighted_psnr_db"] != 99.0 or
                metrics["alpha_mae"] != 0.0 or
                metrics["large_mip_alpha_coverage_delta"] != 0.0 or
                metrics["small_mip_alpha_coverage_texel_delta"] != 0 or
                metrics["rgb_alpha_weighted_psnr_db"] not in (None, 99.0)):
            raise QualityError(f"{source_id} lossless BGRA8 control is not byte-identical")
        rows.append({
            "source_id": source_id,
            "stratum": stratum,
            "source_format": sample.get("source_format"),
            "pixel_format": decoded.pixel_format,
            "source_sha256": sample.get("source_sha256"),
            "actx_sha256": sample.get("actx_sha256"),
            **metrics,
        })
    if document.get("stratum_count") != len(seen_strata):
        raise QualityError("sample manifest stratum inventory is invalid")
    weighted_psnr = sorted(float(value) for row in rows
                           if (value := row["rgb_alpha_weighted_psnr_db"]) is not None)
    unweighted_psnr = sorted(float(row["rgb_unweighted_psnr_db"]) for row in rows)
    if not weighted_psnr:
        raise QualityError("sample bundle has no visible RGB samples")
    def percentile(values: list[float], fraction: float) -> float:
        return values[math.floor((len(values) - 1) * fraction)]
    weighted_minimum = weighted_psnr[0]
    weighted_p05 = percentile(weighted_psnr, 0.05)
    weighted_median = percentile(weighted_psnr, 0.50)
    unweighted_minimum = unweighted_psnr[0]
    unweighted_p05 = percentile(unweighted_psnr, 0.05)
    unweighted_median = percentile(unweighted_psnr, 0.50)
    maximum_alpha_mae = max(float(row["alpha_mae"]) for row in rows)
    maximum_large_coverage_delta = max(
        float(row["large_mip_alpha_coverage_delta"]) for row in rows)
    maximum_small_coverage_delta = max(
        float(row["small_mip_alpha_coverage_delta"]) for row in rows)
    maximum_small_coverage_texel_delta = max(
        int(row["small_mip_alpha_coverage_texel_delta"]) for row in rows)
    passed = (weighted_minimum >= MIN_RGB_ALPHA_WEIGHTED_PSNR_DB and
              weighted_p05 >= MIN_RGB_ALPHA_WEIGHTED_P05_PSNR_DB and
              weighted_median >= MIN_RGB_ALPHA_WEIGHTED_MEDIAN_PSNR_DB and
              unweighted_minimum >= MIN_RGB_UNWEIGHTED_PSNR_DB and
              unweighted_p05 >= MIN_RGB_UNWEIGHTED_P05_PSNR_DB and
              unweighted_median >= MIN_RGB_UNWEIGHTED_MEDIAN_PSNR_DB and
              maximum_alpha_mae <= MAX_ALPHA_MAE and
              maximum_large_coverage_delta <= MAX_LARGE_MIP_ALPHA_COVERAGE_DELTA and
              maximum_small_coverage_texel_delta <= MAX_SMALL_MIP_ALPHA_COVERAGE_TEXEL_DELTA)
    return {
        "schema": 1,
        "contract": REPORT_CONTRACT,
        "source_manifest_sha256": hashlib.sha256(manifest_path.read_bytes()).hexdigest(),
        "sample_count": len(rows),
        "scanned_count": document["scanned_count"],
        "stratum_count": len(seen_strata),
        "visible_rgb_sample_count": len(weighted_psnr),
        "thresholds": {
            "minimum_rgb_alpha_weighted_psnr_db": MIN_RGB_ALPHA_WEIGHTED_PSNR_DB,
            "minimum_rgb_alpha_weighted_p05_psnr_db": MIN_RGB_ALPHA_WEIGHTED_P05_PSNR_DB,
            "minimum_rgb_alpha_weighted_median_psnr_db": MIN_RGB_ALPHA_WEIGHTED_MEDIAN_PSNR_DB,
            "minimum_rgb_unweighted_psnr_db": MIN_RGB_UNWEIGHTED_PSNR_DB,
            "minimum_rgb_unweighted_p05_psnr_db": MIN_RGB_UNWEIGHTED_P05_PSNR_DB,
            "minimum_rgb_unweighted_median_psnr_db": MIN_RGB_UNWEIGHTED_MEDIAN_PSNR_DB,
            "maximum_alpha_mae": MAX_ALPHA_MAE,
            "minimum_coverage_gate_pixels": MIN_COVERAGE_GATE_PIXELS,
            "maximum_large_mip_alpha_coverage_delta": MAX_LARGE_MIP_ALPHA_COVERAGE_DELTA,
            "maximum_small_mip_alpha_coverage_texel_delta":
                MAX_SMALL_MIP_ALPHA_COVERAGE_TEXEL_DELTA,
        },
        "summary": {
            "minimum_rgb_alpha_weighted_psnr_db": weighted_minimum,
            "rgb_alpha_weighted_p05_psnr_db": weighted_p05,
            "rgb_alpha_weighted_median_psnr_db": weighted_median,
            "minimum_rgb_unweighted_psnr_db": unweighted_minimum,
            "rgb_unweighted_p05_psnr_db": unweighted_p05,
            "rgb_unweighted_median_psnr_db": unweighted_median,
            "maximum_alpha_mae": maximum_alpha_mae,
            "maximum_large_mip_alpha_coverage_delta": maximum_large_coverage_delta,
            "maximum_small_mip_alpha_coverage_delta_informational": maximum_small_coverage_delta,
            "maximum_small_mip_alpha_coverage_texel_delta":
                maximum_small_coverage_texel_delta,
            "passed": passed,
        },
        "samples": rows,
    }


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--expected-scanned-count", type=int)
    parser.add_argument("--enforce", action="store_true")
    args = parser.parse_args()
    try:
        report = score_bundle(args.manifest, args.expected_scanned_count)
    except QualityError as exc:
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
