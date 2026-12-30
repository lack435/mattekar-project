"""Packed bark, shoots and distant fans shared by the two forms of each tree."""
import hashlib
from pathlib import Path

import unreal

from temperate_broadleaf_material import pins_for
from tree_needle_atlas import import_needle_atlas

FORMS = {
    'temperate-small-twin-broadleaf': 'temperate-small-twin-broadleaf-east',
    'temperate-twin-trunk-broadleaf': 'temperate-twin-trunk-broadleaf-east',
    'temperate-marae-broadleaf': 'temperate-marae-broadleaf-west',
    'temperate-green-birch': 'temperate-green-birch-east',
    'temperate-autumn-birch': 'temperate-autumn-birch-east',
}

# Gradients precede the wrap so the cylindrical seam never selects a
# blurred mip. The 64px border holds the adjacent period on each edge.
ELM = """
float Root=saturate((.637-Color.g/.85)/.173);
float2 P=float2(UV.x,(UV.y-1)*1.282);
bool EndGrain=UV.x>31;
float2 Origin=float2(64,6208)/8192;
float2 Span=1920.0/8192;
"""
LAUREL = """
float2 P=UV;
float2 Origin=float2(64,6208)/8192;
float2 Span=1920.0/8192;
"""
PAPER = """
float2 P=UV;
float2 Origin=float2(2112,4160)/8192;
float2 Span=float2(1920,3968)/8192;
"""


COLLAR_TREES = ('temperate-twin-trunk-broadleaf', 'temperate-marae-broadleaf')


def verify_bark_channels(mesh, tree):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for level in range(mesh.get_num_lods()):
        build = editor.get_lod_build_settings(mesh, level)
        count = editor.get_num_uv_channels(mesh, level)
        expected = 5 if not level and tree in COLLAR_TREES else 3
        if count != expected or build.generate_lightmap_u_vs or not build.use_full_precision_u_vs:
            raise RuntimeError(f'{mesh.get_name()} LOD {level} expected {expected} authored UVs, got {count}, '
                               f'lightmap generation {build.generate_lightmap_u_vs}, full precision {build.use_full_precision_u_vs}')


def collar_texel(elm):
    # Keep gradients continuous through every repeat. Missing UVs on the
    # distant levels may read as zero or as a copy of the last wind UV.
    code = (ELM if elm else LAUREL) + """
PlateNormal=float3(0,0,1);
float2 Dx=ddx(P)*Span, Dy=ddy(P)*Span;
float2 Tx=ddx(ParentUV)*Span, Ty=ddy(ParentUV)*Span;
float2 LeafX=ddx(UV), LeafY=ddy(UV);
[branch] if (UV.x<1.5)
    return Texture2DSampleGrad(Page,PageSampler,UV,LeafX,LeafY);
"""
    if elm:
        code += """
if (EndGrain)
    return Texture2DSampleGrad(Page,PageSampler,float2(.5,.75)+frac(UV)*.25,LeafX*.25,LeafY*.25);
"""
    code += """
float3 Wood=Texture2DSampleGrad(Page,PageSampler,Origin+Span*frac(P),Dx,Dy).rgb;
float3 Parent=Wood;
float Weight=abs(Collar.y+32)<.001 ? saturate(1.7*Collar.x-.7) : 0;
[branch] if (Weight>0)
{
    Parent=Texture2DSampleGrad(Page,PageSampler,Origin+Span*frac(ParentUV),Tx,Ty).rgb;
    float Bias=clamp(dot(Wood-Parent,float3(.2126,.7152,.0722))*1.6,-.17,.17);
    Weight+=Bias*saturate(4*min(Weight,1-Weight));
}
// One relief read, in the frame carrying the bark across this side of the fold.
bool OnParent=Weight>.655;
float2 Plate=OnParent ? ParentUV : P;
float2 ReliefOrigin=Origin+float2(.25,0);
float3 Relief=Texture2DSampleGrad(Page,PageSampler,ReliefOrigin+Span*frac(Plate),
                                 OnParent ? Tx : Dx,OnParent ? Ty : Dy).rgb;
[branch] if (Weight>0)
{
    float H=1.055*pow(saturate(Relief.b),1./2.4)-.055;
    float Blend=saturate((Weight-.46)*3.25+(.78-H)*1.32+.5)*saturate(4*Weight);
    Wood=lerp(Wood,Parent,smoothstep(0,1,Blend));
}
"""
    if elm:
        code += """
Wood*=.88;
[branch] if (Root>0)
{
    float2 FineUV=Span*frac(P*1.68);
    Wood=lerp(Wood,Texture2DSampleGrad(Page,PageSampler,Origin+FineUV,Dx*1.68,Dy*1.68).rgb,Root);
    Relief=lerp(Relief,Texture2DSampleGrad(Page,PageSampler,ReliefOrigin+FineUV,Dx*1.68,Dy*1.68).rgb,Root);
}
"""
    return code + """
float2 XY=(Relief.rg*2-1)*float2(1,-1);
if (OnParent)
{
    // Express the parent's texture axes in the arm's tangent frame.
    float2 Axis=Dx*Ty.y-Dy*Tx.y;
    float Delta=Tx.x*Ty.y-Ty.x*Tx.y;
    if (abs(Delta)>1.e-16 && dot(Axis,Axis)>1.e-32)
    {
        Axis=normalize(Axis)*sign(Delta);
        float Parity=sign((Dx.x*Dy.y-Dy.x*Dx.y)*Delta);
        XY=Axis*XY.x+Parity*float2(-Axis.y,Axis.x)*XY.y;
    }
}
XY*=saturate((.085+4.3*abs(Weight-.655))/.88);
PlateNormal=normalize(float3(XY,sqrt(saturate(1-dot(XY,XY)))));
return float4(Wood,1);
"""


def texel(page, relief):
    elm = page == 'T_TwinElm.png'
    if elm:
        code = ELM
    elif page == 'T_Marae.png':
        code = LAUREL
    else:
        code = PAPER
    if relief:
        code += 'Origin.x+=.25;\n'
    code += """
float2 Dx=ddx(P)*Span, Dy=ddy(P)*Span;
float2 LeafX=ddx(UV), LeafY=ddy(UV);
"""
    if relief:
        code += '[branch] if (UV.x<1.5) return float3(0,0,1);\n'
    else:
        code += '[branch] if (UV.x<1.5) return Texture2DSampleGrad(Page,PageSampler,UV,LeafX,LeafY);\n'
    if elm:
        if relief:
            code += 'if (EndGrain) return float3(0,0,1);\n'
        else:
            code += """
if (EndGrain)
    return Texture2DSampleGrad(Page,PageSampler,float2(.5,.75)+frac(UV)*.25,LeafX*.25,LeafY*.25);
"""
    code += 'float3 Wood=Texture2DSampleGrad(Page,PageSampler,Origin+Span*frac(P),Dx,Dy).rgb;\n'
    if elm:
        if not relief:
            code += 'Wood*=.88;\n'
        code += """
[branch] if (Root>0)
{
    float3 Fine=Texture2DSampleGrad(Page,PageSampler,Origin+Span*frac(P*1.68),Dx*1.68,Dy*1.68).rgb;
    Wood=lerp(Wood,Fine,Root);
}
"""
    if relief:
        return code + """
float2 XY=(Wood.rg*2-1)*float2(1,-1);
return normalize(float3(XY,sqrt(saturate(1-dot(XY,XY)))));
"""
    return code + 'return float4(Wood,1);'


def add_grain(material, page, source, root, uv, pigment, normal, normal_pin, custom):
    """Use the shared detail function in the tangent frame of the painted relief."""
    from bark_micro_detail import ensure_bark_micro_detail_mf, import_micro_detail_texture

    tools = unreal.AssetToolsHelpers.get_asset_tools()
    mel = unreal.MaterialEditingLibrary
    make = mel.create_material_expression
    grain = make(material, unreal.MaterialExpressionMaterialFunctionCall, -150, -1550)
    assert grain.set_material_function(unreal.load_asset(ensure_bark_micro_detail_mf(tools)))
    texture = import_micro_detail_texture(tools, root, source / (Path(page).stem + 'Grain.png'))
    sample = make(material, unreal.MaterialExpressionTextureObject, -670, -1660)
    sample.set_editor_property('texture', texture)
    sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)

    def pin(name, node, output=''):
        assert mel.connect_material_expressions(node, output, grain, name), name

    pin('DetailTex', sample)
    pin('BaseColor', pigment)
    pin('WorldNormal', normal, normal_pin)
    # The function perturbs in an orthonormal basis. Keep all three vectors
    # local to the tangent frame so UE transforms the result only once.
    for index, name in enumerate(('TangentWS', 'BitangentWS')):
        axis = make(material, unreal.MaterialExpressionConstant3Vector, -900, -1950 - index * 180)
        axis.set_editor_property('constant', unreal.LinearColor(1 - index, index, 0, 0))
        pin(name, axis)
    elm = page == 'T_TwinElm.png'
    # Integer repeats around the bole keep the wrap seam closed.
    detail = 'return float2(UV.x*8,(UV.y-1)*1.282*8);' if elm else 'return UV*float2(8,16);'
    pin('DetailUV', custom('Bark fibre coordinates', detail, dict(UV=uv), -930, -1500,
                           unreal.CustomMaterialOutputType.CMOT_FLOAT2))
    pin('WoodMask', custom('Wood excluding torn ends', 'return UV.x>1.5 && UV.x<31 ? 1 : 0;',
                           dict(UV=uv), -930, -1700, unreal.CustomMaterialOutputType.CMOT_FLOAT1))
    for index, (name, value) in enumerate((('AlbedoStrength', .245 if elm else .145),
                                           ('NormalStrength', .38 if elm else .235))):
        node = make(material, unreal.MaterialExpressionConstant, -460, -1930 - index * 140)
        node.set_editor_property('r', value)
        pin(name, node)
    assert mel.connect_material_property(grain, 'OutBaseColor', unreal.MaterialProperty.MP_BASE_COLOR)
    assert mel.connect_material_property(grain, 'OutWorldNormal', unreal.MaterialProperty.MP_NORMAL)


def surface(material, color, record, source, root, asset):
    page = record['file']
    path = source/page
    assert hashlib.sha256(path.read_bytes()).hexdigest() == record['sha256']
    texture = import_needle_atlas(unreal.AssetToolsHelpers.get_asset_tools(), root, path)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('srgb', True)
    assert unreal.EditorAssetLibrary.save_loaded_asset(texture)
    mel = unreal.MaterialEditingLibrary
    make = mel.create_material_expression
    uv = make(material, unreal.MaterialExpressionTextureCoordinate, -1800, -800)
    atlas = make(material, unreal.MaterialExpressionTextureObject, -1800, -1200)
    atlas.set_editor_property('texture', texture)
    prop = unreal.MaterialProperty
    kind = unreal.CustomMaterialOutputType

    def custom(title, code, bindings, x, y, output=kind.CMOT_FLOAT3):
        node = make(material, unreal.MaterialExpressionCustom, x, y)
        node.set_editor_property('description', title)
        node.set_editor_property('output_type', output)
        node.set_editor_property('inputs', pins_for(*bindings))
        node.set_editor_property('code', code)
        for key, value in bindings.items():
            assert mel.connect_material_expressions(value, '', node, key)
        return node

    inputs = dict(UV=uv, Color=color, Page=atlas)
    if asset in COLLAR_TREES:
        for channel, key in ((3, 'ParentUV'), (4, 'Collar')):
            inputs[key] = make(material, unreal.MaterialExpressionTextureCoordinate, -1800, -1200 - 180 * channel)
            inputs[key].set_editor_property('coordinate_index', channel)
        sampled = custom('Wrapped fork bark', collar_texel(page == 'T_TwinElm.png'), inputs,
                         -1220, -710, kind.CMOT_FLOAT4)
        relief = unreal.CustomOutput()
        relief.set_editor_property('output_name', 'PlateNormal')
        relief.set_editor_property('output_type', kind.CMOT_FLOAT3)
        sampled.set_editor_property('additional_outputs', [relief])
        normal, normal_pin = sampled, 'PlateNormal'
    else:
        sampled = custom('Painted shoots and bark', texel(page, False), inputs, -1220, -710, kind.CMOT_FLOAT4)
        normal = custom('Raised plates', texel(page, True), inputs, -1220, -1300)
        normal_pin = ''
    cutout = custom('Keep wood opaque', 'return UV.x>1.5 ? 1 : saturate(Paint.a*1.18);',
                    dict(UV=uv, Paint=sampled), -720, -1070, kind.CMOT_FLOAT1)
    code = """
float3 Wood=float3(Color.r,Color.g/.85,Color.b);
float3 Shoots=float3(Color.r/.31,(Color.g-.5)/.35,Color.b*2);
float3 Leaf=Paint.rgb*Shoots;
"""
    if page == 'T_Marae.png':
        code += 'Wood=float3(.49,.53,.62);\n'
    if page == 'T_TwinElm.png':
        code += """
float Luma=dot(Leaf,float3(.2126,.7152,.0722));
Leaf=lerp(Leaf,Luma.xxx,.07)*float3(.40,.37,.38);
"""
    elif page == 'T_Marae.png':
        code += """
float Luma=dot(Leaf,float3(.2126,.7152,.0722));
Leaf=lerp(Leaf,Luma.xxx,.14)*float3(.54,.46,.51);
"""
    elif asset == 'temperate-autumn-birch':
        # Turn the russet tips towards orange while retaining their value
        # range and the luminance used by the other seasons.
        code += """
Leaf*=float3(.44,.31,.52);
float Luma=dot(Leaf,float3(.2126,.7152,.0722));
float Warmth=.105*max(0,min(Leaf.r-Leaf.g,Leaf.r-Leaf.b));
Leaf.g+=Warmth;
Leaf*=Luma/max(Luma+.7152*Warmth,.00001);
Leaf=lerp(Leaf,Luma.xxx,.16)*.82;
"""
    code += 'return UV.x>1.5 ? Paint.rgb*Wood : Leaf;'
    pigment = custom('Clump colour', code, dict(Color=color, UV=uv, Paint=sampled), -750, -600)
    # Keep the transmission ratio used by the shipped twin and copper
    # birch masters. Spring derives its backlight from this same ratio.
    transmission = '.55' if asset == 'temperate-green-birch' else '.38'
    tx = custom('Leaf transmission', f'return Color.rgb*step(UV.x,1.5)*{transmission};',
                dict(Color=pigment, UV=uv), -430, -700)
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    material.set_editor_property('opacity_mask_clip_value', .333)
    assert mel.connect_material_property(cutout, '', prop.MP_OPACITY_MASK)
    assert mel.connect_material_property(tx, '', prop.MP_SUBSURFACE_COLOR)
    if page in ('T_TwinElm.png', 'T_PaperBirch.png'):
        add_grain(material, page, source, root, uv, pigment, normal, normal_pin, custom)
    else:
        assert mel.connect_material_property(pigment, '', prop.MP_BASE_COLOR)
        assert mel.connect_material_property(normal, normal_pin, prop.MP_NORMAL)
