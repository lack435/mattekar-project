import importlib.util
from pathlib import Path


MODULE_PATH = (Path(__file__).parents[2] / "ue" / "Tools" /
               "surface_shader_variants.py")
SPEC = importlib.util.spec_from_file_location("surface_shader_variants", MODULE_PATH)
VARIANTS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(VARIANTS)


def test_surface_shader_manifest_has_only_the_curated_family_tier_product():
    document = VARIANTS.build_manifest()
    assert VARIANTS.validate_manifest(document)
    rows = document["variants"]
    assert len(rows) == len(VARIANTS.FAMILIES) * len(VARIANTS.TIERS)
    assert len({(row["family"], row["tier"]) for row in rows}) == len(rows)


def test_surface_shader_tiers_are_monotonic_and_never_expand_per_surface_did():
    rows = VARIANTS.build_manifest_rows()
    assert {row["tier_index"] for row in rows} == {0, 1, 2, 3}
    assert all("surface_0x" not in row["path"].lower() for row in rows)
    assert all(row["class"] == "MaterialInstanceConstant" for row in rows)


def test_surface_shader_manifest_validation_is_strict():
    document = VARIANTS.build_manifest()
    document["variants"].pop()
    assert not VARIANTS.validate_manifest(document)
    document = VARIANTS.build_manifest()
    document["variants"][0]["class"] = "Material"
    assert not VARIANTS.validate_manifest(document)


def test_authored_tier_variants_live_beside_their_master_in_tier_order():
    paths = [VARIANTS.authored_variant_path(
        "/Game/Mattekar/Rendition/WorldArt/WeddingPavilion/M_Canvas", tier)
        for tier in VARIANTS.TIERS]
    assert paths == [
        f"/Game/Mattekar/Rendition/WorldArt/WeddingPavilion/SurfaceTiers/"
        f"MI_Canvas_Surface{tier}.MI_Canvas_Surface{tier}"
        for tier in ("Off", "Low", "High", "Ultra")]
    # An object path and a package path name the same master.
    assert VARIANTS.authored_variant_path("/Game/A/M_Roof.M_Roof", "low") == \
        VARIANTS.authored_variant_path("/Game/A/M_Roof", "low")


MASTERS = (
    "/Game/Mattekar/RuntimeContent/M_AcHoltburgBuilding",
    "/Game/Mattekar/Rendition/Holtburg/Tavern/M_Roof",
    "/Game/Mattekar/Rendition/Holtburg/Town/Remaster/M_Roof",
)


def test_authored_manifest_is_valid_and_never_repeats_a_curated_family():
    document = VARIANTS.build_authored_manifest(MASTERS)
    assert VARIANTS.validate_authored_manifest(document)
    variants = [path for row in document["materials"] for path in row["variants"]]
    # Same-named masters in different folders (the two M_Roof) must not share a MIC.
    assert len(variants) == len(set(variants)) == 4 * len(MASTERS)
    curated = VARIANTS.build_authored_manifest(
        ["/Game/Mattekar/RuntimeContent/M_AcOverride"])
    assert not VARIANTS.validate_authored_manifest(curated)
    document["materials"].append(dict(document["materials"][0]))
    assert not VARIANTS.validate_authored_manifest(document)
    short = VARIANTS.build_authored_manifest(MASTERS)
    short["materials"][0]["variants"].pop()
    assert not VARIANTS.validate_authored_manifest(short)


if __name__ == "__main__":
    test_surface_shader_manifest_has_only_the_curated_family_tier_product()
    test_surface_shader_tiers_are_monotonic_and_never_expand_per_surface_did()
    test_surface_shader_manifest_validation_is_strict()
    test_authored_tier_variants_live_beside_their_master_in_tier_order()
    test_authored_manifest_is_valid_and_never_repeats_a_curated_family()
