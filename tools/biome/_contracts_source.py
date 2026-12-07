"""ADR 0030 P0-B biome contracts_v1 source-evidence readers.

Adapters that validate the accepted ADR 0031 water (ACWM) dependency the
fixture and manifest bind against.
"""

from __future__ import annotations

import hashlib
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.water import contracts_v1 as water_contracts

from tools.biome._contracts_layout import *  # noqa: F401,F403
from tools.biome._contracts_codec import _fail


def _water_binding() -> dict[str, str]:
    try:
        manifest = water_contracts.validate_fixture(
            ROOT / WATER_MANIFEST_PATH.parent, ROOT
        )
        acwm = (ROOT / WATER_ACWM_PATH).read_bytes()
        parsed = water_contracts.parse_artifact(acwm, "ACWM")
    except (OSError, water_contracts.ContractError) as error:
        raise ContractError(f"cannot validate accepted ACWM dependency: {error}") from error
    if hashlib.sha256(acwm).hexdigest() != ACWM_IDENTITY:
        _fail("accepted ACWM bytes changed")
    if parsed.identities.recipe.hex() != ACWM_RECIPE_IDENTITY:
        _fail("accepted ACWM recipe identity changed")
    if manifest["acceptance"]["composed_p0_status"] != "accepted":
        _fail("ADR 0031 composed P0 is not accepted")
    return {
        "artifact_path": WATER_ACWM_PATH.as_posix(),
        "artifact_sha256": ACWM_IDENTITY,
        "recipe_sha256": ACWM_RECIPE_IDENTITY,
        "owner": "ADR0031",
        "role": "WaterOwnershipMask",
    }
