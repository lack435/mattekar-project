"""Small DAT-free output fixtures for the cookless Restored texture catalog."""

from pathlib import Path

from tools.characters import restored_part_catalog as parts
from tools.effects import restored_particles_catalog as particles
from tools.effects.particle_identity import PARTICLES
from tools.interface_art import restored_icons_catalog as icons
from tools.environment import restored_sky_catalog as sky
from ue.Tools.manifest_io import write_json_atomic


def write_restored_manifests(root: Path) -> int:
    root.mkdir(parents=True, exist_ok=True)

    def row(did, usage, recipe, revision):
        return {
            "path": f"/Game/AcAssets/RuntimeRestored/{usage}/{did:08X}.{did:08X}",
            "source_sha256": "aa" * 32,
            "authoring_sha256": "bb" * 32,
            "recipe_id": recipe,
            "recipe_revision": revision,
        }

    particle_rows = {}
    for gfx, texture in PARTICLES:
        particle_rows[f"0x{gfx:08X}"] = dict(
            row(gfx, "Particles", particles.RECIPE_ID, 1),
            texture_did=f"0x{texture:08X}", additive=True)
    write_json_atomic(root / particles.MANIFEST_NAME, {
        "schema": particles.MANIFEST_SCHEMA, "particles": particle_rows})
    for usage, (name, schema) in icons.USAGES.items():
        write_json_atomic(root / name, {
            "schema": schema,
            "icons": {"0x06001CF9": row(0x06001CF9, usage.title(), icons.RECIPE_ID, 2)},
        })
    sky_rows = {
        f"0x{gfx:08X}": dict(row(gfx, "Sky", sky.RECIPE_ID, sky.RECIPE_REVISION),
                             texture_did=f"0x{texture:08X}")
        for gfx, texture in sky.STARS.items()}
    write_json_atomic(root / sky.MANIFEST_NAME, {"schema": sky.MANIFEST_SCHEMA, "sky": sky_rows})
    write_json_atomic(root / parts.MANIFEST_NAME, {
        "schema": parts.MANIFEST_SCHEMA, "recipe_id": parts.RECIPE_ID,
        "recipe_revision": parts.RECIPE_REVISION,
        "setups": {"0x02000001": row(0x02000001, "CharacterParts", parts.RECIPE_ID,
                                     parts.RECIPE_REVISION)}})
    return len(PARTICLES) + len(icons.USAGES) + 1 + 1
