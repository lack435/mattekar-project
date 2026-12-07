"""Save the shared salvaging forge from public authored inputs."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import mesh, promote
from salvaging_forge_materials import material as forge_material
import authored_roof_weather as weather
from material_weather_intent import exempt

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/SalvagingForge'
ROOT='/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'


def finish(role):
    """The saved finish with its weather intent (#2770). Needs no textures, so it rebuilds alone."""
    candidate=forge_material(role,SOURCE)
    if role=='charge':
        exempt(candidate,'emissive')
    else:
        weather.compose_exterior(candidate,{'response':weather.STONE})
        unreal.MaterialEditingLibrary.recompile_material(candidate)
    return promote(candidate,ROOT+'M_salvaging_'+role)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the salvaging forge')
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.salvaging-forge.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Unsupported salvaging forge payload')
    path=(SOURCE/manifest['file']).resolve()
    if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=manifest['sha256']:
        raise ValueError('Salvaging forge payload hash mismatch')
    data=json.loads(path.read_text(encoding='ascii'))
    for name in ('crucible.hlsl','charge.hlsl'):
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest()!=manifest['shaders'][name]:
            raise ValueError('Salvaging shader hash mismatch: '+name)
    finishes={role:finish(role) for role in ('crucible','charge')}
    for part,geometry in data['parts'].items():
        if part in ('iron','brace','fitting'):
            material=unreal.load_asset(ROOT+'M_chandelier_'+('iron' if part=='brace' else part))
        else:
            material=finishes['crucible'] if part=='crucible' else finishes['charge'] if part=='coal' else unreal.load_asset(ROOT+'M_forge_'+part)
        if not material:raise RuntimeError('Missing saved forge material: '+part)
        levels=((1.,1.),(.8,.35),(.65,.12),(.5,.04))
        # Smooth bowls and small peened heads simplify well; fitted stone and
        # narrow straps retain the conservative floor to avoid gaps.
        if part=='crucible':levels=((1.,1.),(.55,.35),(.25,.12),(.10,.04))
        if part=='fitting':levels=((1.,1.),(.5,.35),(.25,.12),(.125,.04))
        if part=='coal':levels=((1.,1.),(1.,.35),(1.,.12),(1.,.04))
        asset=mesh(geometry,material,ROOT+'SM_salvaging_forge_'+part,levels)
        if part=='coal':
            # Ember WPO rises 65 world cm; include it in visibility bounds.
            asset.set_editor_property('positive_bounds_extension',unreal.Vector(8,8,80))
            asset.set_editor_property('negative_bounds_extension',unreal.Vector(8,8,0))
            unreal.EditorAssetLibrary.save_loaded_asset(asset)
    print('SALVAGING_FORGE_SAVED')


if __name__=='__main__':build()
