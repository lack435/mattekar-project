"""Save the reusable mountain kit and terrain variants from the authored study sources."""
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from author_desert_coast import asset, save
from material_graph_edit import batch, quiet, require_no_play_session
from obsidian_plains_material import DESCRIPTION
from terrain_splat_season import apply_settled_snow

ROOT = "/Game/Mattekar/Rendition/WorldArt/BarrenMountains"
SHARED = ROOT + "/Shared"
KIT = ROOT + "/Kit"
EDIT = u.MaterialEditingLibrary


def mountain_shadow_offset(master):
    # Keep the visible position and the inherited terrain offset. Only steep
    # shadow casters need clearance against their own virtual shadow texels.
    prop = u.MaterialProperty.MP_WORLD_POSITION_OFFSET
    inherited = EDIT.get_material_property_input_node(master, prop)
    label = "Mountain steep-face shadow clearance"
    if isinstance(inherited, u.MaterialExpressionCustom) and inherited.get_editor_property("description") == label:
        offset = inherited
    else:
        output = EDIT.get_material_property_input_node_output_name(master, prop)
        offset = EDIT.create_material_expression(master, u.MaterialExpressionCustom)
        quiet(offset, "description", label)
        pin = u.CustomInput()
        pin.set_editor_property("input_name", "TerrainOffset")
        quiet(offset, "inputs", [pin])
        if not EDIT.connect_material_expressions(inherited, output, offset, "TerrainOffset"):
            raise RuntimeError("Could not preserve terrain position offset")
        if not EDIT.connect_material_property(offset, "", prop):
            raise RuntimeError("Could not connect mountain shadow clearance")
    quiet(offset, "output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
    quiet(offset, "code", """
        float3 n = normalize(Parameters.TangentToWorld[2]);
        float steep = 1.0 - smoothstep(0.65, 0.95, abs(n.z));
        return TerrainOffset - IsShadowDepthShader() * (12.0 * steep) * n;
    """)


def wire_tundra_overlap(master):
    """Add Tundra contact and slate-paint inputs so overlap pages blend both regions."""
    from preview_tundra_contact_ground import add_contact_mask, connect

    nodes = EDIT.get_material_expressions(master)
    parameters = {str(n.get_editor_property("parameter_name")): n for n in nodes
                  if isinstance(n, (u.MaterialExpressionTextureSampleParameter2D,
                                    u.MaterialExpressionScalarParameter))}
    if "TundraContactMask" not in parameters:
        add_contact_mask(master, nodes, regional=True)
    if "TundraContactDetailUvScale" not in parameters:
        uv = EDIT.get_inputs_for_material_expression(master, parameters["TundraBedrockBaseColor"])[0]
        scale = EDIT.create_material_expression(master, u.MaterialExpressionScalarParameter)
        quiet(scale, "parameter_name", "TundraContactDetailUvScale")
        larger = EDIT.create_material_expression(master, u.MaterialExpressionMax)
        connect(parameters["TundraBedrockDetailUvScale"], "", larger, "A")
        connect(scale, "", larger, "B")
        connect(larger, "", uv, "B")
    nodes = EDIT.get_material_expressions(master)
    gate = next(n for n in nodes if isinstance(n, u.MaterialExpressionCustom)
                and n.get_editor_property("description") == "Rebase-stable tundra eligibility ellipse")
    if not any(str(pin.get_editor_property("input_name")) == "Paint"
               for pin in gate.get_editor_property("inputs")):
        xy = EDIT.get_inputs_for_material_expression(master, gate)[0]
        rect = EDIT.create_material_expression(master, u.MaterialExpressionVectorParameter)
        quiet(rect, "parameter_name", "SlatePaintRect")
        uv = EDIT.create_material_expression(master, u.MaterialExpressionCustom)
        quiet(uv, "output_type", u.CustomMaterialOutputType.CMOT_FLOAT2)
        pins = []
        for name in ("XY", "Rect", "ScaleY", "Paint"):
            pin = u.CustomInput()
            pin.set_editor_property("input_name", name)
            pins.append(pin)
        quiet(uv, "inputs", pins[:3])
        quiet(uv, "code", "return (XY - Rect.xy) * float2(Rect.z, ScaleY);")
        connect(xy, "", uv, "XY")
        connect(rect, "RGB", uv, "Rect")
        connect(rect, "A", uv, "ScaleY")
        sample = EDIT.create_material_expression(master, u.MaterialExpressionTextureSampleParameter2D)
        quiet(sample, "parameter_name", "SlatePaintMask")
        quiet(sample, "texture", u.load_asset("/Engine/EngineResources/Black"))
        quiet(sample, "sampler_source", u.SamplerSourceMode.SSM_CLAMP_WORLD_GROUP_SETTINGS)
        connect(uv, "", sample, "UVs")
        quiet(gate, "inputs", list(gate.get_editor_property("inputs")) + pins[3:])
        quiet(gate, "code", "return Paint;")
        connect(sample, "R", gate, "Paint")
    for identity in [n for n in nodes if isinstance(n, u.MaterialExpressionCustom)
                     and n.get_editor_property("description") == "Bounded tundra rock and ice-shelf identity"]:
        native_code = identity.get_editor_property("code")
        quiet(identity, "code",
              "float G = round(TerrainIndex);\n"
              "if (G == 1.0 || G == 3.0 || G == 9.0) return 1.0;\n" + native_code)
        quiet(identity, "description", "Slate paint rock, grass and ice-shelf identity")
    turf = next(n for n in nodes if isinstance(n, u.MaterialExpressionCustom)
                and n.get_editor_property("description") == "Holtburg town turf, wear and paving bed")
    turf_pins = [str(pin.get_editor_property("input_name")) for pin in turf.get_editor_property("inputs")]
    strength = EDIT.get_inputs_for_material_expression(master, turf)[turf_pins.index("TurfStrength")]
    if isinstance(strength, u.MaterialExpressionScalarParameter):
        remaining = EDIT.create_material_expression(master, u.MaterialExpressionOneMinus)
        connect(gate, "", remaining, "")
        fade = EDIT.create_material_expression(master, u.MaterialExpressionMultiply)
        connect(strength, "", fade, "A")
        connect(remaining, "", fade, "B")
        connect(fade, "", turf, "TurfStrength")


def terrain(folder):
    task = u.AssetImportTask()
    for key, value in dict(filename=str(folder/"RidgeTurf.png"), destination_path=SHARED,
                           destination_name="T_RidgeTurf", automated=True, save=False,
                           replace_existing=True, factory=u.TextureFactory()).items():
        task.set_editor_property(key, value)
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    turf = u.load_asset(SHARED+"/T_RidgeTurf")
    turf.set_editor_property("srgb", False)
    turf.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_DEFAULT)
    save(turf)
    save_terrain_materials(turf)


def save_terrain_materials(turf=None):
    if turf is None:
        turf = u.load_asset(SHARED + "/T_RidgeTurf")
    native = u.load_asset("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat")
    master = asset(SHARED, "M_BarrenMountains", source=native)
    def node(mat):
        return next(n for n in EDIT.get_material_expressions(mat) if isinstance(n,u.MaterialExpressionCustom)
                    and n.get_editor_property("description")==DESCRIPTION)
    layer = node(master)
    source = "/Game/Mattekar/Rendition/WorldArt/NorthernDirelands/Textures/"
    maps = {"RidgeBeds":u.load_asset(source+"T_BedFace"), "RidgeBreccia":u.load_asset(source+"T_BenchBrecciaTile"),
            "RidgeTalus":u.load_asset(source+"T_WashGravel"), "RidgeContext":turf, "RidgeBank":turf, "RidgeTurf":turf}
    with batch(master) as build:
        mountain_shadow_offset(master)
        wire_tundra_overlap(master)
        for expr in EDIT.get_material_expressions(master):
            if isinstance(expr,u.MaterialExpressionStaticSwitchParameter) and str(expr.get_editor_property("parameter_name")) in (
                    "VolcanicLayerEnabled","TundraCompositionEnabled"):
                quiet(expr,"default_value",False)
        for name, tex in maps.items():
            if not tex:
                raise RuntimeError("Missing texture for "+name)
            param=next((item for item in EDIT.get_material_expressions(master)
                        if isinstance(item,u.MaterialExpressionTextureObjectParameter)
                        and str(item.get_editor_property("parameter_name"))==name),None)
            if not param:
                param=EDIT.create_material_expression(master,u.MaterialExpressionTextureObjectParameter)
            quiet(param,"parameter_name",name)
            quiet(param,"texture",tex)
            quiet(param,"sampler_type",u.MaterialSamplerType.SAMPLERTYPE_COLOR if tex.get_editor_property("srgb")
                  else u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            pins=list(layer.get_editor_property("inputs"))
            if not any(str(pin.get_editor_property("input_name"))==name for pin in pins):
                pin=u.CustomInput()
                pin.set_editor_property("input_name",name)
                quiet(layer,"inputs",[*pins,pin])
            if not EDIT.connect_material_expressions(param,"",layer,name):
                raise RuntimeError("Failed mountain terrain binding "+name)
        quiet(layer,"code",Path(__file__).with_name("barren_mountains.hlsl").read_text()+"\n"+node(native).get_editor_property("code"))
    if build.errors:
        raise RuntimeError(str(build.errors))
    apply_settled_snow(master)
    save(master)
    black = u.load_asset("/Engine/EngineResources/Black")
    for quality in ("Off","Low","High","Ultra"):
        for family in ("Common","Tundra","NoVolcanic","Volcanic"):
            suffix=family+"_"+quality
            parent_suffix=quality if family=="Volcanic" else ("Common_"+quality if family=="Tundra" else suffix)
            parent=u.load_asset("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_"+parent_suffix)
            variant=asset(SHARED,"MI_BarrenMountains_"+suffix,source=parent)
            EDIT.set_material_instance_parent(variant,master)
            if family in ("Tundra","NoVolcanic"):
                EDIT.set_material_instance_static_switch_parameter_value(variant,"VolcanicLayerEnabled",False)
                EDIT.set_material_instance_static_switch_parameter_value(variant,"TundraCompositionEnabled",True)
                EDIT.set_material_instance_static_switch_parameter_value(variant,"ObsidianLayerEnabled",family=="NoVolcanic")
                EDIT.set_material_instance_texture_parameter_value(variant,"TundraContactMask",black)
                EDIT.set_material_instance_texture_parameter_value(variant,"SlatePaintMask",black)
                EDIT.set_material_instance_vector_parameter_value(variant,"TundraAtlasBounds",u.LinearColor(0,0,1,1))
            elif family == "Volcanic":
                EDIT.set_material_instance_static_switch_parameter_value(variant,"VolcanicLayerEnabled",True)
                EDIT.set_material_instance_static_switch_parameter_value(variant,"TundraCompositionEnabled",False)
            EDIT.update_material_instance(variant)
            if errors:=u.AcHoltburgPreviewLibrary.verify_material_shader_maps(variant):
                raise RuntimeError(str(errors))
            save(variant)


def save_mesh(sources, name, material, screens):
    editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    mesh=asset(KIT,"SM_Mountain"+name,u.StaticMesh)
    mesh.set_editor_property("static_materials",sources[0].get_editor_property("static_materials"))
    for i,source in enumerate(sources):
        if editor.set_lod_from_static_mesh(mesh,i,source,0,True)!=i:
            raise RuntimeError("Could not copy mountain mesh "+name)
        settings=editor.get_lod_build_settings(mesh,i)
        settings.recompute_normals=False
        settings.recompute_tangents=False
        settings.remove_degenerates=False
        editor.set_lod_build_settings(mesh,i,settings)
        reduction=editor.get_lod_reduction_settings(mesh,i)
        reduction.base_lod_model=i
        reduction.percent_triangles=reduction.percent_vertices=1.
        editor.set_lod_reduction_settings(mesh,i,reduction)
    mesh.set_material(0,material)
    if not editor.set_lod_screen_sizes(mesh,screens):
        raise RuntimeError("Could not set mountain LOD screen sizes for "+name)
    expected=[source.get_num_triangles(0) for source in sources]
    counts=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    if counts!=expected:
        raise RuntimeError(f"{name} rendered triangles {counts}, expected {expected}")
    save(mesh)


def author(folder):
    require_no_play_session("Authoring barren mountain scenery")
    sys.path[:0]=[str(folder),str(folder/"clutter_01")]
    import ridge_kit
    terrain(folder)
    slate=asset(SHARED,"M_MountainSlate",source=ridge_kit.material())
    save(slate)
    for stem,count in (("Bed",4),("Chip",3)):
        for index in range(count):
            save_mesh([ridge_kit.shale(index,stem=="Chip",slate)],stem+str(index),slate,[1.])
    foliage(folder)
    print("Barren mountain kit saved")


def foliage(folder):
    require_no_play_session("Authoring mountain foliage")
    sys.path.insert(0,str(folder))
    import heath_cushions
    for name,tint in (("HeathSilver",(1.,1.,1.)),("HeathOlive",(1.04,.98,.91)),
                      ("PocketWillow",(1.33,1.56,1.23)),("TrailingWillow",(1.14,1.23,.88)),
                      ("PocketThicket",(1.22,1.04,.80)),("FloweringCotton",(1.10,.94,.75))):
        parent_name="PocketWillow" if name.startswith("Heath") else name
        original=u.load_asset("/Game/Mattekar/Rendition/WorldArt/Tundra/Kit/SM_Tundra"+parent_name)
        mat=asset(SHARED,"MI_Mountain"+name,u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew())
        EDIT.set_material_instance_parent(mat,original.get_material(0))
        EDIT.set_material_instance_vector_parameter_value(mat,"BiomeColorTint",u.LinearColor(*tint,1.))
        EDIT.update_material_instance(mat)
        save(mat)
        if name.startswith("Heath"):
            levels=heath_cushions.crown_levels(422 if name=="HeathSilver" else 851)
            screens=[level.screen_size for level in levels]
            sources=[]
            for level in levels:
                level.screen_size=1.
                sources.append(u.AcHoltburgPreviewLibrary.create_preview_mesh_lods([level],mat))
            save_mesh(sources,name,mat,screens)


if __name__=="__main__":
    author(Path(sys.argv[1]).resolve())
