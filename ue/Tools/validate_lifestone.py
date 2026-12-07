"""Check saved Life Stone geometry, material cost and public dependency closure."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from authored_roof_weather import RUNTIME

ROOT = '/Game/Mattekar/Rendition/Holtburg/LifeStone/'
SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/LifeStone'
# Compiled pixel instructions per saved finish: a tripwire for a runaway authored shader, not a
# GPU budget. The supports stand outdoors and carry the shared STONE exterior weather stage
# (import_holtburg_lifestone.materials, #2770), so they take the weathered exterior-prop budget
# the other authored exteriors use; the stage is most of their cost.
PIXEL_BUDGETS = {'M_Crystal': 3400, 'M_Supports': 1600}
DEFAULT_PIXEL_BUDGET = 700
# The finish whose weather stage references the shared weather packages. Those belong to the
# weather system, so the closure accepts them from this material only, without walking into them
# or counting them as Life Stone content.
WEATHER_MATERIAL = ROOT+'M_Supports'
SHARED_WEATHER = {RUNTIME+'/'+name for name in
                  ('MF_AcSurfaceWeather', 'MPC_AcWorld', 'MPC_AcWeather', 'T_AcCoverageDefault')}


def validate():
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        assert path.is_relative_to(SOURCE.resolve())
        assert hashlib.sha256(path.read_bytes()).hexdigest() == digest, name
    counts = [0]*4
    pending = [(ROOT+'M_HiddenSupports', None), (ROOT+'M_CrystalFar', None)]
    for role in ('crystal', 'support_a', 'support_b', 'energy'):
        mesh = unreal.load_asset(ROOT+'SM_'+role)
        assert mesh and mesh.get_num_lods() == 4, role
        assert len(mesh.get_editor_property('static_materials')) == 1, role
        assert not mesh.get_editor_property('allow_cpu_access'), role
        tris = [mesh.get_num_triangles(i) for i in range(4)]
        assert all(n > 0 for n in tris) and all(a > b for a,b in zip(tris,tris[1:])), tris
        counts = [a+b for a,b in zip(counts,tris)]
        pending.append((ROOT+'SM_'+role, None))
    assert counts[0] <= 34000 and counts[-1] <= 4200, counts
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
                                                    include_hard_package_references=True)
    checked = set()
    shared = set()
    materials = {}
    textures = {}
    while pending:
        path, referrer = pending.pop()
        path = path.split('.')[0]
        if path in checked or path.startswith(('/Engine/', '/Script/')):
            continue
        if referrer == WEATHER_MATERIAL and path in SHARED_WEATHER:
            assert unreal.load_asset(path), path
            shared.add(path)
            continue
        assert path.startswith(ROOT), (path, referrer)
        asset = unreal.load_asset(path)
        assert asset, path
        if isinstance(asset, unreal.Material):
            assert not unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset), path
            stats = unreal.MaterialEditingLibrary.get_statistics(asset)
            name = asset.get_name()
            materials[name] = dict(pixel_instructions=stats.num_pixel_shader_instructions,
                                   vertex_instructions=stats.num_vertex_shader_instructions,
                                   samplers=stats.num_samplers)
            budget = PIXEL_BUDGETS.get(name, DEFAULT_PIXEL_BUDGET)
            assert 0 < stats.num_pixel_shader_instructions <= budget, (name, budget, materials[name])
        if isinstance(asset, unreal.Texture2D):
            assert asset.get_editor_property('never_stream'), path
            assert asset.get_editor_property('mip_gen_settings') != unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS, path
            size = [asset.blueprint_get_size_x(), asset.blueprint_get_size_y()]
            assert max(size) <= 2048, (path,size)
            textures[asset.get_name()] = size
        checked.add(path)
        pending.extend((str(p), path) for p in registry.get_dependencies(path, options))
    assert len(textures) == 3, textures
    print('LIFESTONE_VALIDATED', json.dumps(dict(triangles=counts, sections=4, materials=materials,
                                               textures=textures, packages=len(checked),
                                               shared_weather=sorted(shared)),sort_keys=True))


if __name__ == '__main__':
    validate()
