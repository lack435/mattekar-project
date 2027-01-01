"""Import the outdoor marble chess court from the paired art-lab recipe.

Run via runpy.run_path in editor Python. Defaults to promoted source art.
Pass init_globals={'COURT_SOURCE': path_to_exports} for fresh Blender exports.
"""

from pathlib import Path
import sys

import unreal as u

tools = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())) / "Tools"
if str(tools) not in sys.path:
    sys.path.insert(0, str(tools))

import authored_roof_weather as weather  # noqa: E402
import collision_lod  # noqa: E402
import material_weather_intent  # noqa: E402
from material_graph_edit import require_no_play_session, surface_node  # noqa: E402

require_no_play_session("Import marble chess court")
promoted = tools.parent / "SourceArt/Mattekar/Rendition/WorldArt/ChessCourt"
here = Path(globals().get("COURT_SOURCE", promoted)).resolve()
for filename in (
    "T_CourtCalcite.png",
    "T_CourtSerpentine.png",
    *(f"SM_ChessCourt_LOD{i}.fbx" for i in range(4)),
):
    if not (here / filename).is_file():
        raise FileNotFoundError(here / filename)
root = "/Game/Mattekar/Rendition/WorldArt/ChessCourt"
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
screens = [1.0, 0.53, 0.27, 0.128]
e = u.MaterialEditingLibrary
assets = u.EditorAssetLibrary
factory = u.AssetToolsHelpers.get_asset_tools()
if not assets.does_directory_exist(root):
    if not assets.make_directory(root):
        raise RuntimeError(f"Cannot create {root}")


def save(asset):
    if not assets.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Could not save {asset.get_path_name()}")


def load_file(filename, name=None):
    t = u.AssetImportTask()
    t.filename = str(here / filename)
    t.destination_path = root
    t.automated = True
    t.replace_existing = True
    t.save = False
    if name:
        t.destination_name = name
        opts = u.FbxImportUI()
        opts.import_mesh = True
        opts.import_textures = False
        opts.import_materials = False
        opts.import_as_skeletal = False
        data = opts.static_mesh_import_data
        data.combine_meshes = True
        data.auto_generate_collision = False
        data.vertex_color_import_option = u.VertexColorImportOption.REPLACE
        data.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
        data.import_uniform_scale = 1.0
        t.options = opts
    factory.import_asset_tasks([t])
    obj = u.load_asset(root + "/" + (name or Path(filename).stem))
    if not obj:
        raise RuntimeError(str(t.imported_object_paths))
    if not name:
        obj.set_editor_property(
            "compression_settings", u.TextureCompressionSettings.TC_BC7
        )
        obj.set_editor_property("srgb", True)
        obj.set_editor_property(
            "power_of_two_mode", u.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO
        )
        obj.set_editor_property(
            "mip_gen_settings", u.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE
        )
        save(obj)
    return obj


field = u.load_asset(
    "/Game/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead/Fitted/Finishes/T_CleftFieldstone"
)
if not field:
    raise RuntimeError("Missing T_CleftFieldstone")
plates = {
    "Cloud": load_file("T_CourtCalcite.png"),
    "Verde": load_file("T_CourtSerpentine.png"),
}

field_shader = """
float2 q=Chart;
float3 weights=float3(.23,.64,.13);
float3 detail=Texture2DSample(Stone,StoneSampler,q).rgb;
float value=dot(detail,weights);
// Remap the dark cleft stone to grey-brown kerbstone in linear space.
float mottling=value/(value+.064);
float3 Colour=lerp(float3(.048,.039,.031),float3(.276,.233,.19),mottling)
              *(.56+.51*Grade.r);
Colour+=clamp(detail-value.xxx,-.025,.025)*.55;
float Roughness=.77+.08*smoothstep(.018,.08,value);
float Specular=.21;
float2 stepUV=float2(.002,0);
float u1=dot(Texture2DSample(Stone,StoneSampler,q+stepUV).rgb,weights);
float u0=dot(Texture2DSample(Stone,StoneSampler,q-stepUV).rgb,weights);
float v1=dot(Texture2DSample(Stone,StoneSampler,q+stepUV.yx).rgb,weights);
float v0=dot(Texture2DSample(Stone,StoneSampler,q-stepUV.yx).rgb,weights);
float3 Normal=normalize(float3(clamp(float2(u0-u1,v0-v1)*4.,-.42,.42)*Grade.r,1.));
"""
marble_shader = """
float3 plate=Texture2DSample(Marble,MarbleSampler,Chart).rgb;
float2 local=Grade.gb;
float2 edge=min(local,1.-local);
float d=min(edge.x,edge.y);
float3 grain=Texture2DSample(Stone,StoneSampler,Chart*4.3).rgb;
float grit=dot(grain,float3(.23,.64,.13));
float dust=(1.-smoothstep(.002,.037,d-grit*.067))*(.56+.20*grain.g);
float track=smoothstep(.025,.34,d);
float3 Colour=plate*Grade.r;
#if IS_DARK
Colour=Colour*float3(1.07,1.12,1.3)+float3(.003,.005,.005);
#else
Colour*=float3(.78,.79,.78);
#endif
float3 vein=Texture2DSample(Stone,StoneSampler,Chart*1.7).rgb;
// Four chips in the traffic line have short, dissimilar fissures.
float2 p=lerp(local,1.-local,step(.27,Marking));
p=lerp(p,p.yx,step(.15,Marking)*(1.-step(.4,Marking)));
// Unequal spans and irregular offsets avoid a regular sawtooth.
float span=p.x+Marking*3.7;
float3 knots=span*float3(6.7,21.2,68.2);
float3 k=floor(knots);
float3 key=float3(13.52,71.31,31.75);
float3 a=frac(sin(k*key)*1611.37);
float3 b=frac(sin((k+1.)*key)*1611.37);
float bend=dot(lerp(a,b,frac(knots))-.5,float3(.088,.021,.0065));
float signedGap=p.y-.108-Marking*.73-(.25+Marking*.71)*p.x
    +bend-.044*vein.r-.009*grain.r;
float width=max(fwidth(signedGap),.0001);
float hair=(1.-smoothstep(.0005,.00135+width*.57,abs(signedGap)))
    *saturate(.0024/width)*step(Marking,.5)*(1.-smoothstep(.27,.62,p.x));
float2 slant=float2(.94*Chart.x+.342*Chart.y,.94*Chart.y-.342*Chart.x)*float2(51.,154.);
float2 id=floor(slant);
float3 h=frac(id.xyx*float3(.113,.115,.123));
h+=dot(h,h.yzx+27.62);
float3 seed=frac((h.xxy+h.yxx)*h.zyx);
float2 seg=frac(slant)-.5;
float cut=abs(seg.y+.25-seed.r*.5+seg.x*(seed.g-.5)*.87+.027*grain.b);
float scratch=(1.-smoothstep(.003,.026+fwidth(cut)*.55,cut))*(1.-smoothstep(.12,.43,abs(seg.x)));
scratch*=step(.75,seed.b)*saturate(.06/max(.001,fwidth(slant.y)))*(.26+.74*track);
float traffic=smoothstep(.013,.23,d+grit*.12)*(.75+.25*smoothstep(.01,.18,vein.g));
float3 clay=float3(.153,.113,.078)*clamp(.74+grit*3.5,.69,1.38);
Colour=lerp(Colour*(1.-.82*hair),clay,dust);
Colour=lerp(Colour,float3(.41,.36,.30),.33*scratch);
float Roughness=clamp(.56+.23*traffic+.25*dust+.14*hair+grit*.2+.09*scratch,.5,.93);
float Specular=.245-.084*traffic;
float3 Normal=normalize(float3((grain.rg-grain.gb)*.91+hair*sign(signedGap)*float2(-.24,.44)+scratch*.091,1.));
"""


def shader(key):
    name = "M_Court" + key
    path = root + "/" + name
    m = (
        u.load_asset(path)
        if assets.does_asset_exist(path)
        else factory.create_asset(name, root, u.Material, u.MaterialFactoryNew())
    )
    e.delete_all_material_expressions(m)

    def node(cls):
        return e.create_material_expression(m, cls, -700, 0)

    def obj(texture):
        t = node(u.MaterialExpressionTextureObject)
        t.set_editor_property("texture", texture)
        return t

    tint = node(u.MaterialExpressionVertexColor)
    uv = node(u.MaterialExpressionTextureCoordinate)
    args = dict(Stone=obj(field), Chart=uv, Grade=tint)
    if key in plates:
        args.update(Marble=obj(plates[key]), Marking=(tint, "A"))
        code = marble_shader.replace("#if IS_DARK", "#if " + str(int(key == "Verde")))
    else:
        code = field_shader
        if key == "Kerb":
            code += "Colour=lerp(Colour,float3(.13,.093,.059)*(.82+value*2.9),saturate(.13+Grade.g*.78+value*1.55));"
        if key == "Split":
            code += "Colour*=float3(1.17,1.14,1.08);"
        if key == "Bed":
            code += """
// Use the packed joint grade only on the recessed kerb bed. The street
// grit and the shaded mortar under the playing squares retain their tints.
Colour=lerp(float3(.038,.029,.018),float3(.17,.112,.059),smoothstep(.09,.55,Grade.g))*(.63+3.1*value);
float2 cell = Chart*233.;
float3 h = frac(floor(cell).xyx*float3(.1031,.11369,.13787));
h += dot(h,h.yzx+19.19);
float3 chip = frac((h.xxy+h.yxx)*h.zyx);
float2 offset = frac(cell)-.5-(chip.xy-.5)*.27;
float sampleWeight = 1.-smoothstep(.22,.79,max(fwidth(cell.x),fwidth(cell.y)));
float packing = smoothstep(.26,.42,Grade.r);
float speck = (1.-smoothstep(.11,.41,length(offset)))*sampleWeight;
float grit = clamp(.38+3.3*value+.85*mottling,.41,1.6)+speck*(chip.z*1.45-.34);
Colour=lerp(Colour,float3(.034,.030,.025)*grit,packing);
Normal=normalize(Normal+packing*float3(speck*offset*1.24,0.));
Roughness=lerp(Roughness,.91,packing);
"""
    outputs = [
        ("Colour", 3, "BASE_COLOR"),
        ("Roughness", 1, "ROUGHNESS"),
        ("Specular", 1, "SPECULAR"),
        ("Normal", 3, "NORMAL"),
    ]
    result = surface_node(m, code, args, [(name, width) for name, width, _ in outputs])
    for name, width, prop in outputs:
        if not e.connect_material_property(
            result[name], "", getattr(u.MaterialProperty, "MP_" + prop)
        ):
            raise RuntimeError(f"Cannot connect {prop} for {path}")
    # This is an outdoor catalog mesh, with no parent building or weather wrapper.
    weather.compose(m, weather.STONE, walls=True, allow_snow=True)
    e.recompile_material(m)
    material_weather_intent.require(m, path)
    errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(m)
    if errors:
        raise RuntimeError(f"{path}: {errors}")
    save(m)
    return m


def import_level(level):
    name = "SM_ChessCourt" if level == 0 else f"SM_ChessCourt_Temp{level}"
    if level and assets.does_asset_exist(f"{root}/{name}"):
        raise RuntimeError(f"Temporary asset already exists: {name}")
    part = load_file(f"SM_ChessCourt_LOD{level}.fbx", name)
    names = [
        str(slot.material_slot_name)
        for slot in part.get_editor_property("static_materials")
    ]
    if len(names) != len(materials) or set(names) != materials.keys():
        raise ValueError(f"{name}: unexpected slots {names}")
    for i, key in enumerate(names):
        part.set_material(i, materials[key])
    return part, names


def install():
    mesh, base = import_level(0)
    for level in range(1, len(screens)):
        part, names = import_level(level)
        try:
            sections = [
                editor.get_lod_material_slot(part, 0, i)
                for i in range(part.get_num_sections(0))
            ]
            if sorted(sections) != list(range(len(base))):
                raise ValueError(f"Unmapped court sections {sections}")
            if editor.set_lod_from_static_mesh(mesh, level, part, 0, True) != level:
                raise RuntimeError(f"Cannot set court level {level}")
            for i, slot in enumerate(sections):
                editor.set_lod_material_slot(mesh, base.index(names[slot]), level, i)
        finally:
            assets.delete_loaded_asset(part)
    if len(mesh.get_editor_property("static_materials")) != len(base):
        raise ValueError("Court level added material slots")
    if not editor.set_lod_screen_sizes(mesh, screens):
        raise RuntimeError("Cannot set court screen sizes")
    # A half-float UV collapses the sub-millimetre corners of the worn lips.
    for level in range(len(screens)):
        settings = editor.get_lod_build_settings(mesh, level)
        settings.use_full_precision_u_vs = True
        editor.set_lod_build_settings(mesh, level, settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property("allow_cpu_access", True)
    collision_lod.apply(mesh)
    bounds = mesh.get_bounds()
    if not (
        432 < bounds.box_extent.x < 460
        and abs(bounds.origin.z + bounds.box_extent.z - 34.472) < 1
    ):
        raise ValueError(f"Unexpected court bounds {bounds}")
    counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    if len(counts) != len(screens) or not all(
        a > b > 0 for a, b in zip(counts, counts[1:])
    ):
        raise ValueError(f"Unexpected court level sizes {counts}")
    save(mesh)
    print("Chess court", counts, base, bounds)


materials = {key: shader(key) for key in ("Verde", "Cloud", "Kerb", "Bed", "Split")}
install()
