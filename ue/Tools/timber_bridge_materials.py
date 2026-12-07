"""Dry timber, cut grain, tread, iron and fibre shading for timber bridges."""

import unreal as u
import authored_roof_weather as weather
from material_graph_edit import batch, quiet

ed = u.MaterialEditingLibrary


def shader(kind, textures, alternate=False, oak_palette=None):
    mat = u.new_object(u.Material)
    with batch(mat) as graph:
        quiet(mat, "used_with_instanced_static_meshes", True)

        def expr(cls):
            return ed.create_material_expression(mat, cls)

        def bind(node, pin, prop):
            assert ed.connect_material_property(node, pin, getattr(u.MaterialProperty, "MP_" + prop))

        def scalar(value, prop):
            n = expr(u.MaterialExpressionConstant)
            quiet(n, "r", value)
            bind(n, "", prop)

        uv = expr(u.MaterialExpressionTextureCoordinate)
        tint = expr(u.MaterialExpressionVertexColor)

        def custom(code, inputs):
            n = expr(u.MaterialExpressionCustom)
            quiet(n, "output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
            pins = []
            for key in inputs:
                pin = u.CustomInput()
                quiet(pin, "input_name", key)
                pins.append(pin)
            n.set_editor_property("inputs", pins)
            quiet(n, "code", code)
            for key, (node, out) in inputs.items():
                assert ed.connect_material_expressions(node, out, n, key), (kind, key, out)
            return n

        def baked_sample(filename, coords):
            texture = textures[filename]
            sample = expr(u.MaterialExpressionTextureSample)
            quiet(sample, "texture", texture)
            quiet(
                sample,
                "sampler_type",
                (
                    u.MaterialSamplerType.SAMPLERTYPE_COLOR
                    if texture.get_editor_property("srgb")
                    else u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
                ),
            )
            assert ed.connect_material_expressions(coords, "", sample, "UVs")
            return sample

        if kind == "oak":
            root = "/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/Textures/T_timber_r12_"

            def sample(name, mode):
                t = expr(u.MaterialExpressionTextureSample)
                tex = u.load_asset(root + name)
                assert tex, name
                quiet(t, "texture", tex)
                quiet(t, "sampler_type", mode)
                return t

            base = sample("albedo", u.MaterialSamplerType.SAMPLERTYPE_COLOR)
            normal = sample("normal", u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            palette = oak_palette or ("float3(.63,.70,.66)" if alternate else "float3(.85,.82,.80)")
            color = custom(
                """
                float g=U.y+.007*sin(U.x*8.+sin(U.y*52.))+.003*sin(U.x*17.+U.y*21.);
                float grain=.5+.5*sin(g*430.+sin(g*131.)*2.);
                float l=dot(T,float3(.30,.56,.14));
                float3 timber=lerp(T,l.xxx,.40)*float3(.91,.76,.59);
                float streak=smoothstep(.18,.76,.5+.5*sin(g*66.+.5*sin(g*152.+U.x*2.1)));
                float wear=C.g*(.12+.88*streak)*(.45+.55*grain)*smoothstep(.015,.15,l);
                return (timber*(.73+.28*grain)+float3(.19,.119,.056)*wear)
                    *lerp(.68,1.28,C.r)*""" + palette + ";",
                {"T": (base, "RGB"), "C": (tint, ""), "U": (uv, "")},
            )
            bind(
                custom("return normalize(float3((N.xy*2.-1.)*.53,1.));", {"N": (normal, "RGB")}), "", "NORMAL"
            )
            bind(custom("return lerp(.78,.55,C.g*C.g);", {"C": (tint, "")}), "", "ROUGHNESS")
        elif kind == "tread":
            sample = baked_sample("aged-treads.png", uv)
            normal = baked_sample("aged-treads-normal.png", uv)
            palette = "float3(.71,.79,.74)" if alternate else "float3(.91,.85,.78)"
            color = custom("return T*C.r*" + palette + ";", {"T": (sample, "RGB"), "C": (tint, "")})
            bind(
                custom("return normalize(float3((N.xy*2.-1.)*.55,1.));", {"N": (normal, "RGB")}), "", "NORMAL"
            )
            bind(
                custom(
                    "return lerp(.84,.62,smoothstep(.035,.21,dot(T,float3(.3,.56,.14))));",
                    {"T": (sample, "RGB")},
                ),
                "",
                "ROUGHNESS",
            )
        elif kind == "cut":
            sample = baked_sample("timber-crosscut.png", uv)
            palette = "float3(.79,.87,.83)" if alternate else "float3(1.,.94,.86)"
            color = custom("return T*C.r*" + palette + ";", {"T": (sample, "RGB"), "C": (tint, "")})
            scalar(0.84, "ROUGHNESS")
        elif kind == "iron":
            color = custom(
                "float n=sin(U.x*331.+sin(U.y*19.))*sin(U.y*263.+U.x); float burnish=smoothstep(.76,.96,C.r); return lerp(float3(.103,.091,.082),float3(.29,.269,.252),burnish)*(.91+.09*n);",
                {"U": (uv, ""), "C": (tint, "")},
            )
            scalar(0.74, "METALLIC")
            bind(custom("return lerp(.53,.29,smoothstep(.7,.96,C.r));", {"C": (tint, "")}), "", "ROUGHNESS")
        else:
            fibre_uv = expr(u.MaterialExpressionTextureCoordinate)
            quiet(fibre_uv, "u_tiling", 0.25)
            texture = baked_sample("hemp-fibres.png", fibre_uv)
            color = custom(
                """
                float lay=.5+.5*cos(18.84956*U.y);
                float fibre=.5+.5*sin(6.283185*(29.*U.y+2.7*U.x+.19*sin(17.*U.x+6.283185*U.y)));
                return C.rgb*(.57+.37*lay+.15*fibre)*1.65*F;
                """,
                {"U": (uv, ""), "C": (tint, ""), "F": (texture, "R")},
            )
            scalar(0.88, "ROUGHNESS")
            scalar(0.23, "SPECULAR")
        bind(color, "", "BASE_COLOR")
        weather.compose_exterior(mat, {"response": weather.IRON if kind == "iron" else weather.OAK})
    assert not graph.errors, graph.errors
    return mat
