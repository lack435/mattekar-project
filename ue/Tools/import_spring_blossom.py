"""Import the fitted orchard blossom in editor Python with PIE stopped."""
from pathlib import Path
import hashlib
import json
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_spring_flowers import BASE, SOURCE, EDIT, LIB, PROP, save
import seasonal_vegetation_material as vegetation
from biome_motion_material import world_art_pins


def material_graph():
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    name = "M_AppleBlossom"
    destination = BASE + "/Spring"
    material = unreal.load_asset(destination + "/" + name)
    if not material:
        material = tools.create_asset(name, destination, unreal.Material, unreal.MaterialFactoryNew())
    EDIT.delete_all_material_expressions(material)
    material.set_editor_property("two_sided", True)
    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    EDIT.set_material_usage(material, unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)

    def node(cls, x, y):
        return EDIT.create_material_expression(material, cls, x, y)

    def scalar(value, x, y):
        n = node(unreal.MaterialExpressionConstant, x, y)
        n.set_editor_property('r', value)
        return n

    tint = node(unreal.MaterialExpressionVertexColor, -500, 0)
    atlas = node(unreal.MaterialExpressionTextureSample, -500, -200)
    atlas.set_editor_property('texture', unreal.load_asset(BASE + '/T_SpringFlowers'))
    types = unreal.CustomMaterialOutputType

    def bind(prop, source, pin=''):
        if not EDIT.connect_material_property(source, pin, prop):
            raise RuntimeError(str(prop))

    def custom(label, code, sources, x, y, kind=types.CMOT_FLOAT3):
        return vegetation.custom_node(material, label, code, sources, kind, x, y)

    colour = custom('Pink-white clusters', 'return Surface.rgb*Tint.rgb;',
                    [('Surface', atlas, 'RGB'), ('Tint', tint, '')], 0, 0)
    bind(PROP.MP_BASE_COLOR, colour)
    bind(PROP.MP_SUBSURFACE_COLOR, custom('Blush', 'return Petal*.6*float3(.22,.14,.16);',
                                          [('Petal', colour, '')], 0, 200))
    bind(PROP.MP_ROUGHNESS, scalar(.88, 0, 300))
    bind(PROP.MP_SPECULAR, scalar(.07, 0, 400))
    bind(PROP.MP_AMBIENT_OCCLUSION, custom('Crown shelter', 'return saturate(Tint.r*1.25);',
                                           [('Tint', tint, '')], 0, 500, types.CMOT_FLOAT1))
    # Sample the same wind function, at the same world pivot, with the orchard's pins.
    motion = node(unreal.MaterialExpressionMaterialFunctionCall, -100, 300)
    motion.set_material_function(unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion'))
    settings = dict(Archetype=.25, CalmBreeze=0., Rooted=1., RootHeightCm=1., MaximumOffsetCm=60.)
    settings.update(world_art_pins('M_YaraqAppleTree'))
    for index, (pin, value) in enumerate(settings.items()):
        assert EDIT.connect_material_expressions(scalar(value, -500, 300+index*70), '', motion, pin)
    uv1 = node(unreal.MaterialExpressionTextureCoordinate, -1000, 800)
    uv1.set_editor_property('coordinate_index', 1)
    uv2 = node(unreal.MaterialExpressionTextureCoordinate, -1000, 900)
    uv2.set_editor_property('coordinate_index', 2)
    pivot = custom('Branch pivot in centimetres', 'return float3(XY.xy,ZA.x)*100.;',
                   [('XY', uv1, ''), ('ZA', uv2, '')], -700, 800)
    end = custom('Branch rest direction endpoint',
                 'float a=ZA.y*6.2831853;return Pivot+float3(cos(a),sin(a),0)*100.;',
                 [('Pivot', pivot, ''), ('ZA', uv2, '')], -500, 900)
    pivot_world = vegetation.instance_position(material, pivot, True, -250, 800)
    end_world = vegetation.instance_position(material, end, True, -250, 950)
    assert EDIT.connect_material_expressions(pivot_world, '', motion, 'WindSamplePosition')
    world = node(unreal.MaterialExpressionWorldPosition, -250, 1100)
    rotate = custom('Bough rotation about fixed trunk attachment', """
float3 Rest=normalize(End-Pivot);
// Drag turns the bough around its attachment. A small vertical load gives
// branches parallel to the prevailing wind some lift/release as well.
float3 Load=Force+float3(0,0,-length(Force.xy)*0.30);
float3 Torque=cross(Rest,Load);
float Amount=length(Torque);
float3 Axis=Torque/max(Amount,0.0001);
float Angle=min(Amount/350.0,0.22)*saturate(Mask);
float3 R=Position-Pivot;
float S=sin(Angle), C=cos(Angle);
return R*(C-1)+cross(Axis,R)*S+Axis*dot(Axis,R)*(1-C);
""",
                    [('End', end_world, ''), ('Pivot', pivot_world, ''), ('Force', motion, 'WorldPositionOffset'),
                     ('Mask', tint, 'A'), ('Position', world, '')], 200, 700)
    bind(PROP.MP_WORLD_POSITION_OFFSET, rotate)
    # Each per-landblock blossom instance supplies its own site bloom window in
    # PerInstanceCustomData[0]. One gate per spray, constant across a fan even when its bough moves.
    spring = node(unreal.MaterialExpressionCollectionParameter, -500, 1300)
    spring.set_editor_property('collection', unreal.load_asset(vegetation.WORLD_MPC))
    spring.set_editor_property('parameter_name', 'SeasonSpring')
    window = node(unreal.MaterialExpressionPerInstanceCustomData, -500, 1450)
    window.set_editor_property('data_index', 0)
    window.set_editor_property('const_default_value', 1.0)
    timing = node(unreal.MaterialExpressionTextureCoordinate, -500, 1650)
    timing.set_editor_property("coordinate_index", 3)
    mask = custom('Opening sprays', """
float Gate = Timing.x;
return Alpha * smoothstep(Gate*.94,Gate*.94+.06,Spring*Bloom);
""", [('Spring', spring, ''), ('Bloom', window, ''), ('Alpha', atlas, 'A'),
      ('Timing', timing, '')], 0, 1300, types.CMOT_FLOAT1)
    bind(PROP.MP_OPACITY_MASK, mask)
    assert unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True)
    EDIT.recompile_material(material)
    save(material)
    return material


def point(v):
    return unreal.Vector(v[0]*100, -v[1]*100, v[2]*100)


def main():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before building the orchard crown")
    levels = []
    shoots = []
    parents = json.loads((SOURCE / "apple.provenance.json").read_bytes())["payloads"]
    host = unreal.load_asset("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/yaraq-apple-tree/StaticMeshes/yaraq-apple-tree")
    screens = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem).get_lod_screen_sizes(host)
    name = "apple-blossom.json"
    payload = (SOURCE / name).read_bytes()
    if hashlib.sha256(payload).hexdigest() != parents[name]:
        raise ValueError(name)
    crown = json.loads(payload)
    for site in crown["shoots"]:
        shoot = unreal.AcBlossomShoot()
        shoot.set_editor_property("centre", point(site["centre"]))
        shoot.set_editor_property("pivot", point(site["pivot"]))
        shoot.set_editor_property("phase", (-site["pivot"][3]) % 1.)
        shoot.set_editor_property("weight", site["weight"])
        shoot.set_editor_property("opening", site["opening"])
        shoots.append(shoot)
    for index, data in enumerate(crown["levels"]):
        level = unreal.AcPreviewMeshLod()
        fans = [crown["shoots"][key] for key in data["fan_shoots"]]
        pivots = [fan["pivot"] for fan in fans for _ in range(9)]
        level.set_editor_property("opening", [fan["opening"] for fan in fans for _ in range(9)])
        colors = data["colors"]
        level.set_editor_property("vertices", [point(p) for p in data['vertices']])
        level.set_editor_property("normals", [unreal.Vector(x, -y, z) for x, y, z in data['normals']])
        level.set_editor_property("triangles", [i for triangle in data["triangles"] for i in triangle])
        level.set_editor_property("colors", [unreal.LinearColor(*c) for c in colors])
        level.set_editor_property("u_vs", [unreal.Vector2D(*uv) for uv in data['uvs']])
        level.set_editor_property("pivot_phase", [unreal.Vector4(x, -y, z, -p) for x, y, z, p in pivots])
        level.set_editor_property("screen_size", screens[index])
        levels.append(level)
    material = material_graph()
    mesh = LIB.build_apple_blossom(levels, shoots, material)
    if not mesh or mesh.get_num_lods() != 4:
        raise RuntimeError("Crown build failed")
    for extent in ("negative_bounds_extension", "positive_bounds_extension"):
        mesh.set_editor_property(extent, unreal.Vector(140, 140, 140))
    # Match LOD switch distances to the host apple tree: SM_AppleBlossom has a smaller
    # bounding sphere than yaraq-apple-tree, so scale its LOD1-3 screen sizes by R_blossom / R_host.
    host_radius = float(host.get_bounds().sphere_radius)
    blossom_radius = float(mesh.get_bounds().sphere_radius)
    ratio = blossom_radius / host_radius if host_radius > 1.0 else 1.0
    matched_screens = [1.0] + [round(float(s) * ratio, 5) for s in screens[1:]]
    for index, level in enumerate(levels):
        level.set_editor_property("screen_size", matched_screens[index])
    mesh = LIB.build_apple_blossom(levels, shoots, material)
    if not mesh or mesh.get_num_lods() != 4:
        raise RuntimeError("Crown rebuild with host-matched screen sizes failed")
    for extent in ("negative_bounds_extension", "positive_bounds_extension"):
        mesh.set_editor_property(extent, unreal.Vector(140, 140, 140))
    save(mesh)
    issues = LIB.verify_material_shader_maps(material)
    if issues:
        raise RuntimeError(str(issues))
    tris = [int(mesh.get_num_triangles(i)) for i in range(mesh.get_num_lods())]
    unreal.log(f"BLOSSOM PASS {len(shoots)} shoots tris={tris} host_r={host_radius:.1f} blossom_r={blossom_radius:.1f} screens={matched_screens}")


if __name__ == "__main__":
    main()
