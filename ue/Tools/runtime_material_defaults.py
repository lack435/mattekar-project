"""Compile-time defaults for shared masters must not depend on imported AcAssets."""
import unreal

ROOT = "/Game/Mattekar/RuntimeContent"
COVERAGE = f"{ROOT}/T_AcCoverageDefault.T_AcCoverageDefault"
ARRAY = f"{ROOT}/T_AcTerrainArrayDefault.T_AcTerrainArrayDefault"
WHITE = "/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"
DEFAULTS = {
    "M_AcTerrainSplat": {"ControlIdx": COVERAGE, "ControlWt": COVERAGE, "TerrainArray": ARRAY},
    "M_AcOverride": {"BaseColor": WHITE},
    "M_AcPaletteLUT": {"IndexTex": COVERAGE},
    "M_AcPaletteLutDissolve": {"IndexTex": COVERAGE},
}


def pin_runtime_texture_defaults(material):
    """Pin only the known shared-master defaults; leave graphs and MID overrides alone.

    All taps of a repeated parameter must agree. Validate before changing any tap,
    and fail loudly if an authored fallback or an expected parameter is absent.
    """
    name = material.get_name()
    if name not in DEFAULTS or material.get_path_name() != f"{ROOT}/{name}.{name}":
        return False
    defaults = DEFAULTS[name]
    textures = {}
    for parameter, path in defaults.items():
        texture = unreal.load_asset(path)
        expected_type = unreal.Texture2DArray if parameter == "TerrainArray" else unreal.Texture2D
        if not isinstance(texture, expected_type):
            raise RuntimeError(f"{name}: missing or wrong-type authored default {path}")
        textures[parameter] = texture
    prefix = material.get_path_name() + ":"
    taps = []
    for expression in unreal.ObjectIterator(unreal.MaterialExpressionTextureSampleParameter):
        if expression.get_path_name().startswith(prefix):
            parameter = str(expression.get_editor_property("parameter_name"))
            if parameter in textures:
                taps.append((expression, parameter))
    missing = set(defaults) - {parameter for _, parameter in taps}
    if missing:
        raise RuntimeError(f"{name}: expected texture parameters absent: {sorted(missing)}")
    changed = False
    for expression, parameter in taps:
        texture = textures[parameter]
        if expression.get_editor_property("texture") != texture:
            expression.set_editor_property("texture", texture)
            changed = True
    return changed
