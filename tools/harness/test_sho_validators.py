"""Behavior tests for Sho saved-asset shader budget and winter sky-fill policy (#9854)."""
from pathlib import Path
import sys
import types
import unittest

REPO = Path(__file__).resolve().parents[2]
UE_TOOLS = REPO / "ue" / "Tools"
if str(UE_TOOLS) not in sys.path:
    sys.path.insert(0, str(UE_TOOLS))

import sho_validator_policy as policy


class _FakePropertyHolder:
    def __init__(self, **props):
        self._props = props

    def get_editor_property(self, name):
        return self._props[name]


class _FakeCustomInput(_FakePropertyHolder):
    pass


class _FakeCustom(_FakePropertyHolder):
    pass


class _FakeConstant(_FakePropertyHolder):
    pass


class _FakeComponentMask(_FakePropertyHolder):
    pass


class _FakeScalarParameter(_FakePropertyHolder):
    pass


class _FakeMaterialProperty:
    MP_EMISSIVE_COLOR = "MP_EMISSIVE_COLOR"


class _FakeMEL:
    def __init__(self, emissive_node, input_map):
        self._emissive_node = emissive_node
        self._input_map = input_map

    def get_material_property_input_node(self, _asset, prop):
        if prop == _FakeMaterialProperty.MP_EMISSIVE_COLOR:
            return self._emissive_node
        return None

    def get_inputs_for_material_expression(self, _asset, node):
        return list(self._input_map.get(id(node), ()))


def _fake_unreal():
    return types.SimpleNamespace(
        MaterialProperty=_FakeMaterialProperty,
        MaterialExpressionCustom=_FakeCustom,
        MaterialExpressionConstant=_FakeConstant,
        MaterialExpressionComponentMask=_FakeComponentMask,
        MaterialExpressionScalarParameter=_FakeScalarParameter,
    )


SKY_FILL_HLSL = "return Value + (Alpha * Fill * Occlusion.x * Snow);"
SNOW_COLOR_HLSL = "return Alpha <= 0.0 ? Base : lerp(Base, Snow, Alpha);"
SKY_FILL_PARAM = "WinterCapSkyFill"
SKY_FILL_SLOT = 22
CAP_MARKER = "Winter resting snow cap"
ROOF_PATH = "/Game/Mattekar/Rendition/WorldArt/Sho/Inn/Distant/M_InnExterior"
LEDGE_PATH = "/Game/Mattekar/Rendition/Holtburg/Tavern/M_Balcony"
INTERIOR_PATH = "/Game/Mattekar/Rendition/WorldArt/Sho/SmithInterior/M_flagstone"
CAPS = {
    ROOF_PATH: "shingle_and_walls",
    LEDGE_PATH: "ledge",
}


def _build_winter_sky_fill_graph(
    *,
    code=SKY_FILL_HLSL,
    description=policy.SKY_FILL_DESCRIPTION,
    pin_names=policy.SKY_FILL_INPUT_NAMES,
    value_node=None,
    snow_desc=policy.SNOW_COLOR_DESCRIPTION,
    snow_code=SNOW_COLOR_HLSL,
    snow_pin_names=policy.SNOW_COLOR_INPUT_NAMES,
    snow_drop_last_input=False,
    snow_alpha_matches=True,
    alpha_channels=(True, False, False, False),
    alpha_source_desc=CAP_MARKER,
    fill_param=SKY_FILL_PARAM,
    fill_default=0.0,
    fill_use_cpd=True,
    fill_slot=SKY_FILL_SLOT,
    drop_last_input=False,
):
    if value_node is None:
        value_node = _FakeConstant(r=0.0)
    cover_node = _FakeCustom(description=alpha_source_desc)
    alpha_node = _FakeComponentMask(
        r=alpha_channels[0],
        g=alpha_channels[1],
        b=alpha_channels[2],
        a=alpha_channels[3],
    )
    snow_node = _FakeCustom(
        description=snow_desc,
        code=snow_code,
        inputs=[_FakeCustomInput(input_name=name) for name in snow_pin_names],
    )
    snow_inputs = [
        _FakeConstant(r=0.2),
        alpha_node if snow_alpha_matches else _FakeConstant(r=1.0),
        _FakeComponentMask(r=False, g=True, b=False, a=False),
        _FakeConstant(r=0.97),
        _FakeConstant(r=5.0),
        _FakeCustom(description="Geometry"),
    ]
    if snow_drop_last_input:
        snow_inputs = snow_inputs[:-1]
    fill_node = _FakeScalarParameter(
        parameter_name=fill_param,
        default_value=fill_default,
        use_custom_primitive_data=fill_use_cpd,
        primitive_data_index=fill_slot,
    )
    occlusion_node = _FakeConstant(r=1.0)
    lit = _FakeCustom(
        description=description,
        code=code,
        inputs=[_FakeCustomInput(input_name=name) for name in pin_names],
    )
    connected = [value_node, snow_node, alpha_node, fill_node, occlusion_node]
    if drop_last_input:
        connected = connected[:-1]
    mel = _FakeMEL(lit, {id(lit): connected, id(alpha_node): [cover_node], id(snow_node): snow_inputs})
    return mel


class ShoValidatorPolicyTests(unittest.TestCase):
    def _check_disallowed(self, path, mel, *, emissive_materials=()):
        return policy.has_disallowed_emissive(
            object(),
            path,
            emissive_materials=emissive_materials,
            caps=CAPS,
            sky_fill_hlsl=SKY_FILL_HLSL,
            snow_color_hlsl=SNOW_COLOR_HLSL,
            sky_fill_param=SKY_FILL_PARAM,
            sky_fill_slot=SKY_FILL_SLOT,
            cap_marker=CAP_MARKER,
            mel=mel,
            unreal_mod=_fake_unreal(),
        )

    def test_pixel_budget_calibrates_sho_roof_only(self):
        self.assertEqual(policy.pixel_budget_for(policy.SHO_ROOF_MATERIAL), 2000)
        self.assertEqual(policy.pixel_budget_for(ROOF_PATH), 1600)
        self.assertEqual(policy.pixel_budget_for(INTERIOR_PATH), 1600)
        self.assertEqual(policy.pixel_budget_for(policy.SHO_ROOF_MATERIAL, 2400), 2400)
        self.assertEqual(policy.pixel_budget_for(ROOF_PATH, 1700), 1700)

    def test_accepts_zero_base_winter_sky_fill_on_capped_roof_material(self):
        mel = _build_winter_sky_fill_graph(code=SKY_FILL_HLSL.replace("\n", "\r\n") + "\r\n")
        self.assertFalse(self._check_disallowed(ROOF_PATH, mel))

    def test_rejects_winter_sky_fill_on_interior_or_uncapped_material(self):
        mel = _build_winter_sky_fill_graph()
        self.assertTrue(self._check_disallowed(INTERIOR_PATH, mel))

    def test_rejects_winter_sky_fill_on_non_roof_cap_profile(self):
        mel = _build_winter_sky_fill_graph()
        self.assertTrue(self._check_disallowed(LEDGE_PATH, mel))

    def test_rejects_nonzero_or_dynamic_underlying_emissive_under_winter_cap(self):
        nonzero = _build_winter_sky_fill_graph(value_node=_FakeConstant(r=0.05))
        self.assertTrue(self._check_disallowed(ROOF_PATH, nonzero))

        interior_ambient = _build_winter_sky_fill_graph(
            value_node=_FakeCustom(description="Custom", code="return InteriorCellAmbient;")
        )
        self.assertTrue(self._check_disallowed(ROOF_PATH, interior_ambient))

    def test_rejects_tampered_winter_sky_fill_graph(self):
        cases = {
            "wrong_hlsl": _build_winter_sky_fill_graph(code="return float3(1, 1, 1);"),
            "wrong_desc": _build_winter_sky_fill_graph(description="Custom"),
            "wrong_pins": _build_winter_sky_fill_graph(pin_names=("Value", "Snow", "Alpha", "Fill")),
            "missing_connection": _build_winter_sky_fill_graph(drop_last_input=True),
            "wrong_snow_node": _build_winter_sky_fill_graph(snow_desc="Other"),
            "modified_snow_code_same_desc": _build_winter_sky_fill_graph(snow_code="return InteriorCellAmbient;"),
            "wrong_snow_pins": _build_winter_sky_fill_graph(snow_pin_names=("Base", "Alpha")),
            "missing_snow_connection": _build_winter_sky_fill_graph(snow_drop_last_input=True),
            "mismatched_snow_alpha": _build_winter_sky_fill_graph(snow_alpha_matches=False),
            "wrong_alpha_channel": _build_winter_sky_fill_graph(alpha_channels=(False, True, False, False)),
            "wrong_alpha_source": _build_winter_sky_fill_graph(alpha_source_desc="Other"),
            "wrong_fill_name": _build_winter_sky_fill_graph(fill_param="OtherParam"),
            "nonzero_fill_default": _build_winter_sky_fill_graph(fill_default=0.25),
            "fill_without_cpd": _build_winter_sky_fill_graph(fill_use_cpd=False),
            "wrong_fill_slot": _build_winter_sky_fill_graph(fill_slot=12),
        }
        for name, mel in cases.items():
            with self.subTest(case=name):
                self.assertTrue(self._check_disallowed(ROOF_PATH, mel))

    def test_unwired_emissive_and_explicit_allowlist(self):
        unwired = _FakeMEL(None, {})
        self.assertFalse(self._check_disallowed(INTERIOR_PATH, unwired))

        glass_path = "/Game/Mattekar/Rendition/WorldArt/Sho/Arcanum/M_glass"
        arbitrary = _FakeMEL(_FakeCustom(description="Custom", code="return float3(1, 0.8, 0.5);"), {})
        self.assertTrue(self._check_disallowed(glass_path, arbitrary))
        self.assertFalse(self._check_disallowed(glass_path, arbitrary, emissive_materials=(glass_path,)))


if __name__ == "__main__":
    unittest.main()
