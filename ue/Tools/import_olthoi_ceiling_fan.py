"""Save the two fitted mounts of the smoky Olthoi ceiling stalactite."""
import hashlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_flowstone import ASSET_ROOT, SOURCE, finish, require, require_no_play_session, save_part


def build():
    require_no_play_session("Saving the fitted Olthoi ceiling fan")
    record = json.loads((SOURCE / "ceiling_fan.json").read_bytes())
    if record["schema"] != "mattekar.olthoi-ceiling-fan.v1" or record["spdx_license"] != "MIT":
        raise ValueError("Invalid Olthoi ceiling fan payload")
    for filename in ("ceiling_fan.mesh.json", "fan_calcite.hlsl"):
        if hashlib.sha256((SOURCE / filename).read_bytes()).hexdigest() != record["files"][filename]:
            raise ValueError("Ceiling fan payload mismatch: " + filename)
    base = (SOURCE / "calcite.hlsl").read_text(encoding="ascii").encode("ascii")
    if hashlib.sha256(base).hexdigest() != record["calcite_base_sha256"]:
        raise ValueError("Ceiling fan mineral base differs from the authored source")
    geometry = json.loads((SOURCE / "ceiling_fan.mesh.json").read_bytes())
    names = {f"fan_{mount}_{role}" for mount in ("arm", "junction") for role in ("calcite", "resin")}
    if set(geometry) != names or any("colors" not in geometry[name] for name in names if name.endswith("calcite")):
        raise ValueError("Incomplete ceiling fan assembly or mineral masks")
    materials = {"resin": require(ASSET_ROOT + "M_resin"), "calcite": finish("fan_calcite")}
    for name, part in geometry.items():
        save_part(name, part, materials[name.rsplit("_", 1)[1]])


if __name__ == "__main__":
    build()
