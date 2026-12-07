"""Shared material recipe for native terrain type 6 and exposed caldera substrate."""
from pathlib import Path

import unreal as u

from material_graph_edit import quiet, surface_node, surface_tail


ART = Path(__file__).resolve().parents[1] / "SourceArt/Mattekar/Rendition/WorldArt/ObsidianPlains"
PACKAGE = "/Game/Mattekar/Rendition/WorldArt/ObsidianPlains"
EDIT = u.MaterialEditingLibrary
CALDERA = "Shared exposed caldera obsidian"
FINISH = (("Color", 3), ("Normal", 3), ("Finish", 3), ("Reflectance", 1))


def source(name):
    return (ART / (name + ".hlsl")).read_text(encoding="ascii")


def ground_code(caldera=False):
    identity = ("float Roughness=Packed.r, Reflectance=OldSpec, Coverage=1., NormalCoverage=1.;\n"
                "float mask=Weight>.001 ? 1. : 0.;" if caldera else source("terrain_identity"))
    slope = "normalize(SubstrateNormal)" if caldera else "normalize(cross(dxCm,dyCm)+float3(0,0,1e-12))"
    # The tiny neutral default keeps the native ground when a developer has no local tier.
    fallback = ("MkOutNormal=IncomingNormal; MkOutFinish=Packed; MkOutReflectance=OldSpec;" if caldera else
                "MkOutNormal=IncomingNormal; MkOutRoughness=IncomingRoughness; MkOutCoverage=IncomingCoverage;"
                "MkOutNormalCoverage=IncomingNormalCoverage; MkOutReflectance=0;")
    ready = ("uint atlasWidth, atlasHeight; FragmentMap.GetDimensions(atlasWidth,atlasHeight);"
             "if(atlasWidth!=1024){" + fallback + "return IncomingColor;}")
    common = "\n".join((ready, source("obsidian_field"), identity, source("pixel_footprint"),
                        "float3 geometric=" + slope + ";", source("fractured_glass"),
                        "float2 fieldP=WSDemote(WSSubtract(LWCWorldCm,WSPromote(float3(900000,-850000,0)))).xy*.01;",
                        "float depositWeight=mask*(1.-cliff);"))
    deposits = source("glass_deposits")
    if caldera:
        return "\n".join((common, "float2 p=fieldP; const float ventWeight=0.;", deposits, source("caldera_finish")))
    return "\n".join((common, source("vent_layout"), deposits, source("vent_layout_blend"), source("regional_exposures")))


def pins(material, node):
    return dict(zip(map(str, EDIT.get_material_expression_input_names(node)),
                    EDIT.get_inputs_for_material_expression(material, node)))


def connect(source_node, target, name):
    if not EDIT.connect_material_expressions(source_node, "", target, name):
        raise RuntimeError("Could not bind " + target.get_name() + "." + name)


def bind_fragments(material, node):
    binding = pins(material, node).get("FragmentMap")
    if isinstance(binding, u.MaterialExpressionTextureObjectParameter):
        return binding
    if binding:
        EDIT.delete_material_expression(material, binding)
    binding = EDIT.create_material_expression(material, u.MaterialExpressionTextureObjectParameter)
    quiet(binding, "parameter_name", "ObsidianFragments")
    quiet(binding, "texture", u.load_asset("/Game/Mattekar/RuntimeContent/T_AcCoverageDefault"))
    quiet(binding, "sampler_type", u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    inputs = list(node.get_editor_property("inputs"))
    if all(str(pin.get_editor_property("input_name")) != "FragmentMap" for pin in inputs):
        entry = u.CustomInput()
        entry.set_editor_property("input_name", "FragmentMap")
        quiet(node, "inputs", inputs + [entry])
    connect(binding, node, "FragmentMap")
    return binding


def compose_caldera(material, dry, texture):
    nodes = list(EDIT.get_material_expressions(material))
    custom = {n.get_editor_property("description"): n for n in nodes if isinstance(n, u.MaterialExpressionCustom)}
    code = ground_code(caldera=True)
    if CALDERA in custom:
        quiet(custom[CALDERA], "code", code + "\n" + surface_tail(FINISH))
        connect(texture, custom[CALDERA], "FragmentMap")
        return
    if "Conserved volcanic colour blend" not in custom:
        return
    blends = [custom["Conserved volcanic " + label + " blend"] for label in ("colour", "normal", "roughness and occlusion")]
    color, normal, packed = [pins(material, node)["Surface0"] for node in blends]
    weight = pins(material, blends[0])["Weight0"]
    high = next(n for n in nodes if isinstance(n, u.MaterialExpressionScalarParameter)
                and str(n.get_editor_property("parameter_name")) == "VolcanicObsidianGlassSpecular")
    spec = next(n for n in nodes if isinstance(n, u.MaterialExpressionLinearInterpolate) and pins(material, n).get("B") == high)
    scaled = next(n for n in nodes if isinstance(n, u.MaterialExpressionMultiply)
                  and pins(material, n).get("A") == spec and pins(material, n).get("B") == weight)
    bindings = dict(IncomingColor=color, IncomingNormal=normal, Packed=packed, OldSpec=spec,
                    WorldCm=pins(material, dry)["WorldCm"], SubstrateNormal=custom["Wall shelf substrate texture projection"],
                    Weight=weight, Transition=pins(material, custom["Conserved volcanic substrate and snow weights"])["Transition"],
                    FragmentMap=texture)
    result = surface_node(material, code, bindings, FINISH)
    quiet(result["Color"], "description", CALDERA)
    for name, target in zip(("Color", "Normal", "Finish"), blends):
        connect(result[name], target, "Surface0")
    connect(result["Reflectance"], scaled, "A")
