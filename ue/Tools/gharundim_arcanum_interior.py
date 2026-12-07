"""Local room finish corrections; shared accepted materials stay unchanged."""
from pathlib import Path
import uuid


def build():
    import unreal
    from material_weather_intent import exempt
    from material_graph_edit import batch, quiet
    editing=unreal.MaterialEditingLibrary
    root='/Game/_LocalArtAuditions/ArcanumInterior_'+uuid.uuid4().hex[:8]
    sources={
        'rough_plaster':'/Game/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior/M_rough_plaster',
        'ceiling':'/Game/Mattekar/Rendition/Holtburg/Arcanum/M_ceiling'}
    result={}
    for role,path in sources.items():
        source=unreal.load_asset(path)
        if not source:raise RuntimeError('Missing accepted room finish: '+path)
        material=unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset('M_'+role,root,source)
        exempt(material,'interior')
        with batch(material) as compiled:
            nodes=[n for n in editing.get_material_expressions(material)
                   if isinstance(n,unreal.MaterialExpressionCustom)]
            if role=='rough_plaster':
                node=next(n for n in nodes if 'float plane=round' in n.get_editor_property('code'))
                # Walls at -115/765 cm land exactly on the old half-step seed
                # boundary. Floating-point interpolation then selects two unrelated
                # plaster patches. Keep the same sampling with stable plane bins.
                code=node.get_editor_property('code').replace(
                    'round(dot(upperP,wallNormal)*10)',
                    'floor(dot(upperP,wallNormal)*10+.25)')
            else:
                node=next(n for n in nodes if 'ArcanumBoards' in n.get_editor_property('code'))
                tail=node.get_editor_property('code').split('MkOutNormal=',1)[1]
                code=((Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Arcanum25E3')/'ceiling.hlsl').read_text(encoding='ascii')+'\nMkOutNormal='+tail
            quiet(node,'code',code)
        errors=list(compiled.errors)+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
        if errors:raise RuntimeError(role+': '+str(errors))
        result[role]=material
    return result
