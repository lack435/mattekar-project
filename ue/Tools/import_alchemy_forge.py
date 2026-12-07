"""Rebuild the global alchemy forge using public authored inputs only."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import mesh,promote
from alchemy_forge_materials import material as forge_material
import authored_roof_weather as weather
from material_weather_intent import exempt

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/AlchemyForge'
ROOT='/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'


def finish(role):
    """The saved finish with its weather intent (#2770). Needs no textures, so it rebuilds alone."""
    candidate=forge_material(role,SOURCE)
    if role=='liquid':
        exempt(candidate,'liquid')
    else:
        weather.compose_exterior(candidate,{'response':weather.STONE})
        unreal.MaterialEditingLibrary.recompile_material(candidate)
    return promote(candidate,ROOT+'M_alchemy_'+role)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the alchemy forge')
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.alchemy-forge.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Unsupported alchemy forge payload')
    path=(SOURCE/manifest['file']).resolve()
    if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=manifest['sha256']:
        raise ValueError('Alchemy forge payload hash mismatch')
    for name in ('crucible.hlsl','liquid.hlsl'):
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest()!=manifest['shaders'][name]:
            raise ValueError('Alchemy shader hash mismatch: '+name)
    finishes={role:finish(role) for role in ('crucible','liquid')}
    data=json.loads(path.read_text(encoding='ascii'))
    for part,geometry in data['parts'].items():
        if part in finishes:material=finishes[part]
        elif part=='brace':material=unreal.load_asset(ROOT+'M_forge_stone')
        else:material=unreal.load_asset(ROOT+('M_chandelier_' if part in ('iron','fitting') else 'M_forge_')+part)
        if not material:raise RuntimeError('Missing saved forge material: '+part)
        levels=((1.,1.),(.8,.35),(.65,.12),(.5,.04))
        # Preserve the close silhouette, then shed curved-wall and rivet detail.
        if part=='crucible':levels=((1.,1.),(.55,.35),(.25,.12),(.10,.04))
        if part=='fitting':levels=((1.,1.),(.5,.35),(.25,.12),(.125,.04))
        if part=='liquid':levels=((1.,1.),(.85,.35),(.7,.12),(.55,.04))
        mesh(geometry,material,ROOT+'SM_alchemy_forge_'+part,levels)
    print('ALCHEMY_FORGE_SAVED')


if __name__=='__main__':build()
