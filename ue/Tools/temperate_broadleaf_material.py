"""Broadleaf-only crown palette and directional branch response."""
import hashlib
import json
from pathlib import Path

import unreal

ROTATION_CODE = """
// The local gust, including storm pullback, determines the exposed side.
// At zero force the loads vanish, so direction changes cross through neutral.
float3 Rest=normalize(End-Pivot);
float2 WindDir=Force.xy/max(length(Force.xy),0.0001);
float Facing=dot(Rest.xy,WindDir);
float Windward=pow(saturate(-Facing),2.0);
float Leeward=pow(saturate(Facing),2.0);
float Drive=dot(Force.xy,WindDir);
float Seed=dot(Rest.xy,float2(7.13,11.79));
// The flanks bend with the wind; axial branches receive little lateral torque.
float2 Lateral=Force.xy-Rest.xy*dot(Force.xy,Rest.xy);
Lateral*=lerp(1.0,0.12,Leeward);
// Exposed axial boughs lift/dip. Sheltered boughs retain only a small shake.
// Keep the lift envelope positive: an independent sign change would pitch
// windward tips against the current gust, including a reversed storm pullback.
float Lift=Drive*Windward*(0.65+0.30*sin(Time*2.1+Seed));
float Shake=Drive*Leeward*0.07*sin(Time*6.2+Seed);
float3 Load=float3(Lateral+float2(-WindDir.y,WindDir.x)*Shake,
                  0.5*(Lift+Drive*Leeward*0.04*sin(Time*3.7+Seed)));
float3 Torque=cross(Rest,Load);
float Amount=length(Torque);
float3 Axis=Torque/max(Amount,0.0001);
float Angle=0.5*min(Amount/350.0,0.22)*saturate(Mask);
float3 R=Position-Pivot;
float S=sin(Angle), C=cos(Angle);
return R*(C-1)+cross(Axis,R)*S+Axis*dot(Axis,R)*(1-C);
"""
PALETTE_CODE = """
float Leaf=step(Color.r+0.001,Color.g);
float3 Clump=float3(Color.r/0.35,(Color.g-0.50)/0.35,Color.b*2);
float Height=lerp(.80,1.0,smoothstep(160.0,630.0,Local.z));
// Small leaves lose their internal shade as the mips merge. Restore
// the cooler canopy mass on the way out of the close inspection range.
float3 Shade=lerp(1.0,float3(.49,.57,.56),smoothstep(220.0,620.0,Depth));
return Atlas.rgb*lerp(Color.rrr,Clump*Height*Shade,Leaf);
"""


def pins_for(*names):
    pins = []
    for name in names:
        pin = unreal.CustomInput()
        pin.set_editor_property('input_name', name)
        pins.append(pin)
    return pins


def oak_atlas(material, color):
    """Single shared BC7 lookup. Shoots use atlas UVs and the wood repeats inside its padded tile."""
    from tree_needle_atlas import import_needle_atlas
    root = 'Mattekar/Rendition/WorldArt/TemperateBroadleaf'
    source = Path(unreal.Paths.project_dir()) / 'SourceArt' / root
    record = json.loads((source / 'temperate-wind-broadleaf.provenance.json').read_bytes())['oak_atlas']
    path = source / record['file']
    assert hashlib.sha256(path.read_bytes()).hexdigest() == record['sha256']
    texture = import_needle_atlas(unreal.AssetToolsHelpers.get_asset_tools(), '/Game/' + root, path)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('srgb', True)
    assert unreal.EditorAssetLibrary.save_loaded_asset(texture)
    mel = unreal.MaterialEditingLibrary
    make = mel.create_material_expression
    uv = make(material, unreal.MaterialExpressionTextureCoordinate, -1800, -800)
    coords = make(material, unreal.MaterialExpressionCustom, -1550, -800)
    coords.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    coords.set_editor_property('code',
        'return Color.g>Color.r ? UV.xy : (float2(1056,3104)+960*frac(UV.xy))/4096;')
    coords.set_editor_property('inputs', pins_for('Color', 'UV'))
    assert mel.connect_material_expressions(color, '', coords, 'Color')
    assert mel.connect_material_expressions(uv, '', coords, 'UV')
    sample = make(material, unreal.MaterialExpressionTextureSample, -1300, -800)
    sample.set_editor_property('texture', texture)
    assert mel.connect_material_expressions(coords, '', sample, 'UVs')
    cutout = make(material, unreal.MaterialExpressionCustom, -970, -1250)
    cutout.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    # Keep the open spaces at the shoot tips. Fine leaves otherwise vanish
    # against the sky once a whole tuft samples the smallest atlas mips.
    cutout.set_editor_property('code', 'return Color.g>Color.r ? saturate(Coverage*1.25) : 1.0;')
    cutout.set_editor_property('inputs', pins_for('Color', 'Coverage'))
    assert mel.connect_material_expressions(color, '', cutout, 'Color')
    assert mel.connect_material_expressions(sample, 'A', cutout, 'Coverage')
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    material.set_editor_property('opacity_mask_clip_value', .333)
    assert mel.connect_material_property(cutout, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    return sample


def apply(material):
    mel=unreal.MaterialEditingLibrary
    # The live graph only. The importer clears the saved graph first, and deleted
    # expressions stay outered to this material until GC; unreal.ObjectIterator still
    # returns them, so a re-import would wire into the dead graph (#1593).
    nodes=list(mel.get_material_expressions(material))
    palette=next((n for n in nodes if isinstance(n,unreal.MaterialExpressionCustom)
                  and n.get_editor_property('description')=='Broadleaf crown gradient'),None)
    if palette is None:
        color=next(n for n in nodes if isinstance(n,unreal.MaterialExpressionVertexColor))
        local=next(n for n in nodes if isinstance(n,unreal.MaterialExpressionLocalPosition))
        palette=mel.create_material_expression(material,unreal.MaterialExpressionCustom,-800,-900)
        palette.set_editor_property('description','Broadleaf crown gradient')
        # Replacing the pins on a live palette triggers a compile with its inputs disconnected.
        palette.set_editor_property('inputs',pins_for('Color','Local','Atlas','Depth'))
        depth=mel.create_material_expression(material,unreal.MaterialExpressionPixelDepth,-1050,-820)
        assert mel.connect_material_expressions(depth,'',palette,'Depth')
        assert mel.connect_material_expressions(color,'',palette,'Color')
        assert mel.connect_material_expressions(local,'',palette,'Local')
        assert mel.connect_material_expressions(oak_atlas(material,color),'RGB',palette,'Atlas')
    palette.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    palette.set_editor_property('code',PALETTE_CODE)
    # Every target is required: a shared builder that renames or rewrites one must
    # fail the import, not silently ship a broadleaf without that override.
    customs=[n for n in nodes if isinstance(n,unreal.MaterialExpressionCustom)]
    rotate=next(n for n in customs
                if n.get_editor_property('description')=='Bough rotation about fixed trunk attachment')
    pins=list(rotate.get_editor_property('inputs'))
    for name in ('Wind','Time'):
        if not any(str(pin.get_editor_property('input_name'))==name for pin in pins):
            pin=unreal.CustomInput()
            pin.set_editor_property('input_name',name)
            pins.append(pin)
    rotate.set_editor_property('inputs',pins)
    wind=next((v for v in nodes if isinstance(v,unreal.MaterialExpressionCollectionParameter)
               and str(v.get_editor_property('parameter_name'))=='BiomeWind'),None)
    if wind is None:
        wind=mel.create_material_expression(material,unreal.MaterialExpressionCollectionParameter,-300,1250)
        wind.set_editor_property('collection',unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather'))
        wind.set_editor_property('parameter_name','BiomeWind')
    time=next((v for v in nodes if isinstance(v,unreal.MaterialExpressionTime)),None)
    if time is None:
        time=mel.create_material_expression(material,unreal.MaterialExpressionTime,-300,1350)
    assert mel.connect_material_expressions(wind,'',rotate,'Wind')
    assert mel.connect_material_expressions(time,'',rotate,'Time')
    rotate.set_editor_property('code',ROTATION_CODE)
    bark=next(n for n in customs if 'struct BarkNoise' in n.get_editor_property('code')
              or n.get_editor_property('description')=='Oak bark relief')
    bark.set_editor_property('description','Oak bark relief')
    bark.set_editor_property('code', 'return float4(Color.rgb,Color.g*4.0*step(MaskColor.g,MaskColor.r));')
    assert mel.connect_material_expressions(palette,'',bark,'Color')
    # Leaf transmission tints with the palette; MaskColor keeps classifying on raw
    # vertex colour, as it does for the bark. Found by its code: the winter response
    # (seasonal_vegetation_material, applied last) wraps the subsurface root.
    transmission=next((n for n in customs
                       if n.get_editor_property('code')=='return Color.rgb*step(MaskColor.r,MaskColor.g);'),None)
    assert transmission is not None, 'Shared leaf transmission changed; review broadleaf override'
    assert mel.connect_material_expressions(palette,'',transmission,'Color')
    # Crossfade LOD swaps like the other broadleaf masters so bare winter crowns do not hard-pop (#8512).
    material.set_editor_property('dithered_lod_transition',True)
    mel.recompile_material(material)
