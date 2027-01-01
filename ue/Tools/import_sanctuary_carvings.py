"""Import closed carvings and open passages from the Sanctuary art-lab build.

The trial is opt-in. The two closed poses use the Prop receiver (mask 5)
on both individual and instanced placements. Open heads retain the building
receiver. The linings belong to their interior cells. Exterior snow follows
each pose's up direction, with no roof sheet."""

import json
import sys
import unreal as u
from pathlib import Path

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap  # noqa: E402 - loaded from the checkout above
import authored_roof_weather as weather  # noqa: E402

root = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/"

mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
site = root + "Site/Holtburg/"
p = base / "out/sanctuary/group1/head"
outroot = site + "Heads/"
assets = u.EditorAssetLibrary


def finish(ts, name, tint=None):

    mat = u.new_object(u.Material)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    def node(name):
        return mel.create_material_expression(
            mat, getattr(u, "MaterialExpression" + name)
        )

    def connect(src, out, dest, arg):
        assert mel.connect_material_expressions(src, out, dest, arg), arg

    def tex(name, kind):
        t = node("TextureSample")
        t.set_editor_property("texture", ts[name])
        t.set_editor_property(
            "sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind)
        )
        return t

    vertex = None if tint else node("VertexColor")

    def custom(code, inputs):
        c = node("Custom")
        params = []
        for key in inputs:
            item = u.CustomInput()
            item.set_editor_property("input_name", key)
            params.append(item)
        c.set_editor_property("inputs", params)
        c.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
        c.set_editor_property("code", code)
        for k, (n, s) in inputs.items():
            connect(n, s, c, k)
        return c

    place = node("TransformPosition")
    place.set_editor_property(
        "transform_source_type",
        u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    place.set_editor_property(
        "transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE
    )
    connect(node("WorldPosition"), "", place, "")
    coords = node("TextureCoordinate")

    def axis(x, y, z):
        a = node("Constant3Vector")
        a.set_editor_property("constant", u.LinearColor(x, y, z, 1))
        b = node("Transform")
        b.set_editor_property(
            "transform_source_type",
            u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT,
        )
        b.set_editor_property(
            "transform_type", u.MaterialVectorCoordTransform.TRANSFORM_INSTANCE
        )
        connect(a, "", b, "")
        return (b, "")

    location = dict(Pos=(place, ""), Coord=(coords, ""), AxisZ=axis(0, 0, 1))
    # Runtime rooms smooth across wall and ceiling corners. Use face
    # derivatives for projection there, preserving the sculpt's smooth
    # normal on the outside. Shift opposite returns independently.
    direction = "AxisZ.xyz"
    offset = ""
    mouth = ""
    if tint:
        direction = "plane"
        offset = """
float3 plane=normalize(cross(ddx(Pos),ddy(Pos)));
v+=float3(.41,.23,.117)*step(.62,plane.x)+float3(.127,.39,.076)*step(.62,plane.y);
"""
    elif name == "M_Doorway":
        mouth = """
float rim=(1.-smoothstep(304.,328.,Pos.z))*smoothstep(188.,242.,Pos.y)
          *(1.-smoothstep(98.,155.,abs(Pos.x)));
chin=max(chin,rim);
under=max(under,rim);
"""
    common = """
float chin=(1.-smoothstep(.041,.104,abs(Coord.y-.748)))*(1.-smoothstep(.118,.22,abs(frac(Coord.x)-.5)));
float3 v=Pos/226.;
%s
float3 w=pow(abs(normalize(%s)),4.);
w/=max(.001,w.x+w.y+w.z);
float2 ux=float2(v.y,.39+.28*abs(frac(v.z*1.78+.12)*2.-1));
float2 uy=float2(v.x,.39+.28*abs(frac(v.z*1.78-.38)*2.-1));
float2 uz=float2(v.x+.21,.39+.28*abs(frac(v.y*1.78+.42)*2.-1));
float a=abs(frac(Coord.x)-.5);
float ear=(1.-smoothstep(.039,.077,abs(a-.271)))*(1.-smoothstep(.085,.14,abs(Coord.y-.512)));
float top=1.-smoothstep(.149,.213,Coord.y);
float lower=smoothstep(.686,.812,Coord.y);
float eyelid=(1.-smoothstep(.031,.076,abs(Coord.y-.493)))*(1.-smoothstep(.09,.132,a));
float jaw=(1.-smoothstep(.028,.082,abs(Coord.y-.769)))*(1.-smoothstep(.14,.201,a));
float neck=smoothstep(.67,.75,Coord.y)*(1.-smoothstep(.17,.269,a));
float under=smoothstep(.767,.793,Coord.y)*(1.-smoothstep(.827,.856,Coord.y))*(1.-smoothstep(.147,.203,a));
float nose=(1.-smoothstep(.011,.023,abs(Coord.y-.635)))*(1.-smoothstep(.021,.043,a));
under=max(under,nose*smoothstep(.075,.54,w.z));
under=max(under,max(eyelid,max(neck,jaw)));
%s
float cover=max(chin,max(under,max(ear,max(top,lower))));
float3 tx=Texture2DSampleGrad(Tile,TileSampler,ux,ddx(v.yz),ddy(v.yz)).rgb;
float3 ty=Texture2DSampleGrad(Tile,TileSampler,uy,ddx(v.xz),ddy(v.xz)).rgb;
float3 tz=Texture2DSampleGrad(Tile,TileSampler,uz,ddx(v.xy),ddy(v.xy)).rgb;
float3 detail=tx*w.x+ty*w.y+tz*w.z;
""" % (offset, direction, mouth)

    def shared_asset(name, kind):
        n = node("TextureObject")
        obj = u.load_asset(site + "T_" + name)
        assert obj, name
        n.set_editor_property("texture", obj)
        n.set_editor_property(
            "sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind)
        )
        return n

    if tint:
        # The passage uses the same triplanar projection as the jaw, with
        # extra tooth and damp at the threshold. No exterior weather.
        cuts = node("TextureObject")
        cuts.set_editor_property("texture", ts["Carving"])
        cuts.set_editor_property(
            "sampler_type", u.MaterialSamplerType.SAMPLERTYPE_COLOR
        )
        pigment = custom(
            common
            + """
// Sample mineral patches away from the hair beds. Turn the chart with the
// face, rather than reflecting a crack vertically through a return.
// Cross-fade at chart edges. Keep derivatives in unfolded space.
struct Quarry
{
    float3 ReadStone(Texture2D rock, SamplerState smp, float2 plane)
    {
        float2 p=plane*float2(.59,.985);
        float2 a=frac(p);
        float2 b=frac(p+.5);
        float2 corner=abs(a-.5);
        float mask=smoothstep(.32,.49,max(corner.x,corner.y));
        float2 knot=float2(.41,.145);
        a.x+=.12*(1.-smoothstep(.044,.126,length(a-knot)));
        b.x-=.12*(1.-smoothstep(.044,.126,length(1.-b-knot)));
        float2 extent=float2(.304,.364);
        float2 center=float2(.496,.243);
        float2 dx=ddx(p)*extent,dy=ddy(p)*extent;
        float3 first=Texture2DSampleGrad(rock,smp,center+extent*(a-.5),dx,dy).rgb;
        float3 second=Texture2DSampleGrad(rock,smp,center+extent*(.5-b),-dx,-dy).rgb;
        return lerp(first,second,mask);
    }
};
Quarry quarry;
float3 q=v+.028*sin(4.*v.zxy+2.*v)+.012*sin(13.*v.yzx+8.*v);
// Both mouths open toward local +Y. Broaden only the return stains
// along the passage. Leave the grain, end, floor and ceiling at scale.
float run=max(0.,Pos.y+60.)/226.;
float2 along=float2(.58*run,0.);
float2 side=mul(float2x2(.60,-.80,.80,.60),q.yz-along)+float2(.12,.61);
float2 end=mul(float2x2(.80,.60,-.60,.80),q.xz)+float2(.735,.17);
float2 bed=mul(float2x2(-.28,.96,-.96,-.28),q.xy)+float2(.13,.83);
float3 stone=w.x*quarry.ReadStone(Cuts,CutsSampler,side)
           + w.y*quarry.ReadStone(Cuts,CutsSampler,end)
           + w.z*quarry.ReadStone(Cuts,CutsSampler,bed);
float3 shift=v*float3(.79,.89,.78)+float3(.76,.18,1.17);
float2 fieldMin=float2(.344,.061),fieldSpan=float2(.304,.364);
// Keep the mineral patches independent of the flaking and the narrow fissures.
float2 ax=mul(float2x2(.80,-.60,.60,.80),shift.yz-.89*along);
float2 ay=mul(float2x2(.60,.80,-.80,.60),shift.xz);
float2 az=mul(float2x2(-.80,.60,-.60,-.80),shift.xy);
float2 mx=fieldMin+fieldSpan*abs(frac(ax*.58)*2.-1.);
float2 my=fieldMin+fieldSpan*abs(frac(ay*.58)*2.-1.);
float2 mz=fieldMin+fieldSpan*abs(frac(az*.58)*2.-1.);
float3 deposit=w.x*Texture2DSampleLevel(Cuts,CutsSampler,mx,4.1).rgb
           + w.y*Texture2DSampleLevel(Cuts,CutsSampler,my,4.1).rgb
           + w.z*Texture2DSampleLevel(Cuts,CutsSampler,mz,4.1).rgb;
float grain=dot(detail,float3(.24,.69,.07))/.179;
float vein=1.-smoothstep(.117,.254,stone.g);
float iron=smoothstep(.15,.245,stone.r-stone.b);
float mineral=1.-smoothstep(.215,.358,deposit.g-.19*(deposit.r-deposit.b)+.16*(stone.g-.33));
float grit=clamp(.91+.63*(grain-1.)+1.45*(stone.g-.34),.39,1.38);
float damp=1.-smoothstep(-9.,105.,Pos.z+18.*grain);
float contrast=1.-.32*w.x*smoothstep(84.,248.,Pos.y);
float3 fleck=lerp(float3(1.,1.,1.),float3(.29,.253,.20),mineral*contrast);
return float3(%s)*grit*fleck*(1.-.21*damp)*(1.-.82*contrast*max(vein,iron));"""
            % tint,
            dict(
                **location, Tile=(shared_asset("Fossil", "COLOR"), ""), Cuts=(cuts, "")
            ),
        )
    else:
        # Reuse the neutral middle of the ledge pair. Blend in the coarser
        # chart where the angular UV converges and on near-radial surfaces.
        broad = node("TextureObject")
        broad.set_editor_property("texture", ts["Carving"])
        broad.set_editor_property(
            "sampler_type", u.MaterialSamplerType.SAMPLERTYPE_COLOR
        )
        pigment = custom(
            common
            + """
    float3 mineral=clamp(dot(detail,float3(.24,.69,.07))/.179,.31,1.95);
    float3 exposed=float3(.545,.505,.412);
    float3 wide=Texture2DSampleLevel(Body,BodySampler,Coord.xy,4.1-1.45*chin).rgb;
    float3 natural=lerp(lerp(Pigment,wide,under),exposed,top);
    float3 weathered=lerp(natural,float3(.411,.384,.298),ear*.44);
    float3 tinted=weathered*lerp(1.,mineral,.88+.28*chin);
    return lerp(Pigment,tinted,cover);""",
            dict(
                **location,
                Tile=(shared_asset("Fossil", "COLOR"), ""),
                Body=(broad, ""),
                Pigment=(tex("Carving", "COLOR"), "RGB"),
            ),
        )
    gain = "1.85" if tint else "(1.76+1.05*chin)"
    result = "face" if tint else "normalize(lerp(Grain,face,cover))"
    normal_inputs = {} if tint else {"Grain": (tex("CarvingN", "NORMAL"), "RGB")}
    tooth = custom(
        common
        + """
float2 ax=(tx.xy-.5)*float2(1.,sign(frac(v.z*1.78+.12)-.5));
float2 ay=(ty.xy-.5)*float2(1.,sign(frac(v.z*1.78-.38)-.5));
float2 az=(tz.xy-.5)*float2(1.,sign(frac(v.y*1.78+.42)-.5));
float3 slope=w.x*float3(0,ax)+w.y*float3(ay.x,0,ay.y)+w.z*float3(az,0);
float2 b=float2(dot(slope,AxisX.xyz),dot(slope,AxisY.xyz))*%s;
float3 face=normalize(float3(b,1.));
return %s;"""
        % (gain, result),
        dict(
            **location,
            AxisX=axis(1, 0, 0),
            AxisY=axis(0, 1, 0),
            Tile=(shared_asset("FossilN", "LINEAR_COLOR"), ""),
            **normal_inputs,
        ),
    )
    shade = pigment
    if not tint:
        shade = node("Multiply")
        connect(pigment, "", shade, "A")
        connect(vertex, "", shade, "B")
    rough = node("Constant")
    rough.set_editor_property("r", 0.934 if tint else 0.894)
    for n, key, pin in (
        (shade, "", "BASE_COLOR"),
        (rough, "", "ROUGHNESS"),
        (tooth, "", "NORMAL"),
    ):
        assert mel.connect_material_property(
            n, key, getattr(u.MaterialProperty, "MP_" + pin)
        )
    if tint:
        import material_weather_intent

        material_weather_intent.exempt(mat, "interior")
    else:
        weather.compose_exterior(mat, dict(response=weather.STONE, allow_snow=True))
    out = lib.promote_holtburg_material(mat, outroot + name)
    assert out
    assets.save_loaded_asset(out)
    return out


def import_heads():
    previous = ap.ROOT
    try:
        ap.ROOT = outroot
        normal = ap.import_texture(
            p / "T_PaleN.png",
            "T_CarvingN",
            True,
            u.TextureCompressionSettings.TC_NORMALMAP,
        )
        normal.set_editor_property("flip_green_channel", True)
        pigment = ap.import_texture(
            p / "T_Cut98.png", "T_Carving", False, u.TextureCompressionSettings.TC_BC7
        )
        pigment.set_editor_property(
            "compression_settings", u.TextureCompressionSettings.TC_BC7
        )
        for texture in (normal, pigment):
            texture.set_editor_property("max_texture_size", 4096)
            assets.save_loaded_asset(texture)
    finally:
        ap.ROOT = previous
    mat = finish(dict(Carving=pigment, CarvingN=normal), "M_Carving")
    assert mat
    import_levels(mat, ["Standing", "Leaning"], "92", [1.0, 0.38, 0.20, 0.10])


def import_levels(mat, names, version, levels):
    for name in names:
        for i in range(len(levels)):
            v, t = json.loads(
                (p / (name + version + "_" + str(i) + ".json")).read_text()
            )
            path = (
                outroot + "SM_" + name if not i else site + "Temp/SM_" + name + str(i)
            )
            # The master is polygonised from the interior of the SDF.
            obj = lib.create_prop_mesh(
                [u.Vector(*x[:3]) for x in v],
                t,
                [u.LinearColor(*x[8:11], 1) for x in v],
                [u.Vector2D(*x[6:8]) for x in v],
                [u.Vector(x[3], x[4], x[5]) for x in v],
                mat,
                path,
                vertex_color_encoding=u.AcPreviewVertexColorEncoding.AUTHORED,
            )
            assert obj
            if not i:
                m = obj
            else:
                assert editor.set_lod_from_static_mesh(m, i, obj, 0, True) == i
        assert editor.set_lod_screen_sizes(m, levels)
        for lod in range(len(levels)):
            settings = editor.get_lod_build_settings(m, lod)
            settings.recompute_normals = False
            settings.use_full_precision_u_vs = True
            settings.generate_lightmap_u_vs = False
            if lod == 0 and name in ("Chamber", "Refuge"):
                # The coarse field closes the passage behind the lip, occluding
                # the room ceiling and the stair return. Keep triangle shadows.
                settings.distance_field_resolution_scale = 0.0
            editor.set_lod_build_settings(m, lod, settings)
        assert assets.save_loaded_asset(m, only_if_is_dirty=False)
        print("STONE", name)


def import_doorways():
    stone = {key: u.load_asset(outroot + "T_" + key) for key in ("Carving", "CarvingN")}
    assert all(stone.values())
    mat = finish(stone, "M_Doorway")
    finish(stone, "M_Chamber", ".128,.118,.095")
    finish(stone, "M_Recess", ".144,.131,.109")
    finish(stone, "M_Refuge", ".076,.070,.057")
    import_levels(mat, ["Chamber", "Refuge"], "121", [1.0, 0.38, 0.20, 0.10])


if __name__ == "__main__":
    import_heads()
    import_doorways()
