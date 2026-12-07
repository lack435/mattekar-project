"""Build the approved loft phase alignment and pier render cutouts outside PIE."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate
from holtburg_tavern_surface_bindings import LOFT, rows
from import_holtburg_tavern_materials import ROOT, save
from preview_holtburg_replacement_pier import cutout


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing material bindings')
    source = validate()
    textures = {family: {channel: unreal.load_asset(ROOT+'/T_'+prefix+'_'+channel)
                        for channel in ('base', 'normal', 'orm')}
                for family, prefix in (('floor', 'Board_floor'), ('wall', 'Board_wall'), ('stone', 'Stone'))}
    if not all(t for maps in textures.values() for t in maps.values()):
        raise RuntimeError('Import base materials first')
    code = (source/'study/tavern_surface_v12.hlsl').read_text(encoding='ascii')
    marker = 'if(trim) q=UV.yx;'
    if marker not in code:
        raise RuntimeError('Expected tavern atlas shader')
    for i, (x, y, _) in enumerate(LOFT):
        snippet = ('if(!wall && !trim && !ceiling && G.z>.9) '
                   f'q=float2((Local.y+({y}))/24,(Local.x+({x}))/280);\n')
        aligned = code.replace(marker, snippet+marker)
        aligned = aligned.replace('(Local.x+35)/125', f'(Local.x+({x})+35)/125')
        aligned = aligned.replace('smoothstep(-270,-120,Local.y)', f'smoothstep(-270,-120,Local.y+({y}))')
        shader = Path(unreal.Paths.project_saved_dir())/f'tavern-runtime-loft-{i}.hlsl'
        shader.write_text(aligned, encoding='ascii')
        save('Loft_'+str(i), textures, shader, 0, dry='interior')
    original = unreal.load_asset(ROOT+'/M_Surface_1')
    if not original:
        raise RuntimeError('Missing stone surface material')
    for row in rows():
        name = 'StoneCutout_'+str(row['index'])
        if name not in row['slots'].values():
            continue
        candidate = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(original, ROOT+'/M_'+name)
        if not candidate:
            raise RuntimeError('Cutout material creation failed')
        cutout(candidate, row['center'], [(low, high, 0) for low, high in row['regions']])
        if not unreal.EditorAssetLibrary.save_loaded_asset(candidate):
            raise RuntimeError('Cutout material save failed')
        print('TAVERN_CUTOUT_SAVED', name)


if __name__ == '__main__':
    build()
