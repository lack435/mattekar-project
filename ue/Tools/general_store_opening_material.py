"""Shared source mapping for the store opening and its authored surround."""
from pathlib import Path
import unreal

from preview_holtburg_tavern_patch import material

TAVERN = '/Game/Mattekar/Rendition/Holtburg/Tavern'


def build(source):
    source = Path(source)
    maps = {family: {channel: unreal.load_asset(TAVERN + '/T_' + asset + '_' + channel)
                     for channel in ('base', 'normal', 'orm')}
            for family, asset in (('wall', 'Board_wall'), ('floor', 'Board_floor'), ('stone', 'Stone'))}
    if not all(texture for family in maps.values() for texture in family.values()):
        raise RuntimeError('Missing saved tavern oak/stone maps')
    opening = (source / 'opening.hlsl').read_text(encoding='ascii')
    assign = 'Colour=ShopColour; Normal=ShopNormal; Roughness=ShopRoughness; AO=ShopAO; Metallic=0;'
    code = opening + '\nfloat3 Colour,Normal; float Roughness,AO,Metallic;\n' + assign
    reveal = material({'wall': maps['wall']}, None, 0, model_space=True, shader_code=code)
    # Preserve the other four openings in this shared surround mesh.
    tavern = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Tavern'
    code = (tavern / 'study/tavern_surface.hlsl').read_text(encoding='ascii') + '\n' + opening
    code += '\nif(Model.x>-1118 && Model.x<-662 && Model.y>738 && Model.y<836 && Model.z>69 && Model.z<260) {' + assign + '}\n'
    surround = material(maps, None, 6, model_space=True, shader_code=code)
    for name, mat in (('opening', reveal), ('surround', surround)):
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:
            raise RuntimeError(name + ': ' + '; '.join(errors))
    return {'Opening': reveal, 'Surround': surround}
