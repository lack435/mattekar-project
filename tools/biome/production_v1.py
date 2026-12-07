"""ADR 0030 source-bound biome classification and placement producer.

Thin facade: the concerns live in the production_*_v1 sibling modules and are
re-exported here so `from tools.biome import production_v1` keeps its full
surface. Only the CLI entry point (_main) is defined in this file.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

import sys
from pathlib import Path as _Path
if str(_Path(__file__).resolve().parents[2]) not in sys.path:
    sys.path.insert(0, str(_Path(__file__).resolve().parents[2]))

from tools.biome.production_common_v1 import *  # noqa: F401,F403
from tools.biome.production_common_v1 import _canonical, _cell_vertices, _fail, _load_object, _load_signed_object, _pretty, _read_limited, _sha, _terrain_type  # noqa: F401
from tools.biome.production_source_v1 import *  # noqa: F401,F403
from tools.biome.production_source_v1 import _DEFAULT_EXPECTED_SOURCE_STREAM  # noqa: F401
from tools.biome.production_artifacts_v1 import *  # noqa: F401,F403
from tools.biome.production_classify_v1 import *  # noqa: F401,F403
from tools.biome.production_classify_v1 import _components, _global_dry_shoreline_cells, _global_mask_cells, _validate_proof_centers  # noqa: F401
from tools.biome.production_geometry_v1 import *  # noqa: F401,F403
from tools.biome.production_geometry_v1 import _bilinear_position_height, _cell_height, _circle_intersects_cell, _desert_surface_footprint_maximum_gap_numerator, _desert_surface_footprint_supported, _desert_surface_orientation, _footprint_maximum_gap_numerator, _mul_q16_round, _point_within_capsule, _position_height, _surface_orientation, _surface_support_sample_offsets, _terrain_gradient, _terrain_split, _wrapped_position_height  # noqa: F401
from tools.biome.production_temperate_v1 import *  # noqa: F401,F403
from tools.biome.production_temperate_v1 import _bank_neighbours_present, _coverage_road_masked, _coverage_water_bank_masked, _fract, _temperate_apply_contrast, _temperate_bank_disc, _temperate_control_sample, _temperate_control_sample_uncached, _temperate_coverage_hash01, _temperate_coverage_masked, _temperate_coverage_noise, _temperate_noise2d, _temperate_terrain_type_coverage, _temperate_value_hash, _temperate_water_bank_plane, _temperate_water_within_bank  # noqa: F401
from tools.biome.production_dressing_v1 import *  # noqa: F401,F403
from tools.biome.production_dressing_v1 import _validate_previous  # noqa: F401
from tools.biome.production_output_v1 import *  # noqa: F401,F403


def _main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("water", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--previous-report", type=Path)
    parser.add_argument("--scenery-footprints", type=Path)
    parser.add_argument("--terrain-control", type=Path)
    args = parser.parse_args()
    report = write_output(
        args.source, args.water, args.output,
        previous_report=args.previous_report,
        scenery_footprints=args.scenery_footprints,
        terrain_control_path=args.terrain_control,
    )
    production = {
        key: value for key, value in report["production"].items()
        if key != "identity_records"
    }
    print(json.dumps({
        "production": production,
        "report_identity_sha256": report["report_identity_sha256"],
    }, ensure_ascii=True, sort_keys=True, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
