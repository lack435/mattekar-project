"""Check saved props/dressing, LOD reduction, textures and dependency closure."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from holtburg_interior_source import validate as validate_rugs

PROPS = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'
INTERIOR = '/Game/Mattekar/Rendition/Holtburg/Tavern/Interior/'
SHARED_WEATHER = {'/Game/Mattekar/RuntimeContent/' + name for name in
                  ('MF_AcSurfaceWeather', 'MPC_AcWorld', 'MPC_AcWeather', 'T_AcCoverageDefault')}


def validate():
    validate_rugs()
    source = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Props'
    manifest = json.loads((source / 'provenance.json').read_text())
    pending = []
    budgets = {}
    for entry in manifest['assets']:
        raw = (source / entry['file']).read_bytes()
        assert hashlib.sha256(raw).hexdigest() == entry['sha256'], entry['file']
        if entry.get('lods') != 4:
            continue
        total = [0] * 4
        for role in json.loads(raw)['parts']:
            path = PROPS + 'SM_' + entry['role'].replace('-', '_') + '_' + role.replace('-', '_')
            mesh = unreal.load_asset(path)
            assert mesh and mesh.get_num_lods() == 4, path
            assert mesh.get_material(0), path
            counts = [mesh.get_num_triangles(i) for i in range(4)]
            assert all(c > 0 for c in counts) and all(a >= b for a, b in zip(counts, counts[1:])), (path, counts)
            total = [a + b for a, b in zip(total, counts)]
            pending.append(path)
        # Cooperage retains the close fit between separate staves and hoops.
        # The generic aggressive target visibly pushed wood through the bands.
        far_budget = .7 if entry['family'] in ('cooperage', 'bed') else .2
        # Tiny hard-edged props hit a topology floor before the ratio target.
        assert total[-1] <= max(200, total[0] * far_budget), (entry['role'], total)
        budgets[entry['role']] = total
    data = unreal.load_asset(INTERIOR + 'DA_Interior')
    tavern = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/DA_Tavern')
    centers = [p.get_editor_property('center') for p in tavern.get_editor_property('parts')]
    pieces = []
    for part in data.get_editor_property('parts'):
        assert any(part.get_editor_property('center').equals(c) for c in centers)
        for piece in part.get_editor_property('pieces'):
            mesh = piece.get_editor_property('mesh')
            assert mesh and mesh.get_num_lods() == 3
            assert piece.get_editor_property('transforms')
            collision = piece.get_editor_property('camera_collision')
            assert collision == mesh.get_name().startswith('SM_DoorPier_')
            if collision:
                body = mesh.get_editor_property('body_setup')
                assert body.get_editor_property('collision_trace_flag') == unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
            pieces.append(mesh)
    assert len(pieces) == 5
    pending += [INTERIOR + 'DA_Interior', PROPS + 'M_ChandelierFlame']
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    checked = set()
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked or path.startswith(('/Engine/', '/Script/')):
            continue
        assert is_public_package(path), path
        asset = unreal.load_asset(path)
        assert asset, path
        if isinstance(asset, unreal.Material):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            assert not errors, (path, list(errors))
        # The shared coverage fallback is constant data, not an authored color map.
        if isinstance(asset, unreal.Texture2D) and path not in SHARED_WEATHER:
            assert not asset.get_editor_property('never_stream'), path
            assert asset.get_editor_property('mip_gen_settings') != unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS, path
        checked.add(path)
        pending.extend(str(p) for p in registry.get_dependencies(path, options))
    print('INTERIOR_VALIDATED', len(checked), 'saved packages; five room-owned pieces; LOD triangles:', budgets)


if __name__ == '__main__':
    validate()
