"""Import the three fitted harvest decorations with PIE stopped."""
import hashlib
import json
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import set_reduced_lods
from material_graph_edit import require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / "SourceArt/Mattekar/Rendition/AutumnHosts"
FIXTURES = "/Game/Mattekar/Rendition/Holtburg/Fixtures/"


def build():
    require_no_play_session("Importing Autumn host fittings")
    payload = json.loads((SOURCE / "payload.json").read_text(encoding="ascii"))
    if payload["spdx_license"] != "MIT":
        raise ValueError("Invalid Autumn fittings license")
    # The solid Winter fitting finish is exterior vertex colour with no season or light driver.
    finish = u.load_asset(FIXTURES + "Winter/M_WinterFittings")
    if not finish:
        raise RuntimeError("Missing exterior fittings material")
    for name in ("HarvestSheaf", "RicePanicles", "DateBraid"):
        filename = name + ".mesh.json"
        data = (SOURCE / filename).read_bytes()
        if hashlib.sha256(data).hexdigest() != payload["files"][filename]:
            raise ValueError(f"Stale harvest payload for {name}")
        geo = json.loads(data)
        path = FIXTURES + "Autumn/SM_" + name
        if u.EditorAssetLibrary.does_asset_exist(path):
            u.load_asset(path)
        mesh = u.AcHoltburgPreviewLibrary.create_grass_mesh(
            [u.Vector(*point) for point in geo["vertices"]], geo["triangles"],
            [u.LinearColor(*color) for color in geo["colors"]],
            [u.Vector2D(*uv) for uv in geo["uvs"]], finish, path,
            vertex_color_encoding=u.AcPreviewVertexColorEncoding.AUTHORED)
        if not mesh or mesh.get_material(0) != finish:
            raise RuntimeError(f"Invalid harvest mesh or finish for {name}")
        counts = set_reduced_lods(mesh, ((1, 1), (.5, .13), (.2, .045)), preserve_surfaces=True)
        if not u.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError(f"Cannot save {name}")
        print("HARVEST_SAVED", name, "triangles", counts)


if __name__ == "__main__":
    build()
