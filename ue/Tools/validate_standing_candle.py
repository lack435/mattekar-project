"""Check the saved candle's LOD, material and public dependency budgets in the editor."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from import_standing_candle import SOURCE, ROOT


def validate():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before validating saved candle packages')
    record = json.loads((SOURCE / 'payload.json').read_text(encoding='ascii'))
    if record['spdx_license'] != 'MIT':
        raise ValueError('Unsupported candle license')
    for name, digest in record['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Invalid candle payload: ' + name)
    paths = {str(p).split('.')[0] for p in unreal.EditorAssetLibrary.list_assets(ROOT, True, False)}
    paths.add('/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_flame')
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending, checked, meshes, materials = list(paths), set(), {}, {}
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked or path.startswith(('/Engine/', '/Script/')):
            continue
        if not is_public_package(path):
            raise RuntimeError('Non-public candle dependency: ' + path)
        asset = unreal.load_asset(path)
        if not asset:
            raise RuntimeError('Missing candle dependency: ' + path)
        checked.add(path)
        if path.startswith(ROOT) and isinstance(asset, unreal.StaticMesh):
            counts = [asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
            if len(counts) != 4 or not all(t > 0 for t in counts) or any(a < b for a, b in zip(counts, counts[1:])):
                raise RuntimeError('Invalid candle LODs: ' + path + str(counts))
            if counts[0] > 7500 or counts[-1] > max(64, counts[0] * .04):
                raise RuntimeError('Candle geometry budget: ' + path + str(counts))
            if any(asset.get_num_sections(i) != 1 for i in range(4)):
                raise RuntimeError('Expected one candle section: ' + path)
            role = path.rsplit('/SM_', 1)[-1]
            if asset.get_material(0) != unreal.load_asset(ROOT+'M_'+role):
                raise RuntimeError('Incorrect saved candle material: '+path)
            meshes[path] = counts
        if path.startswith(ROOT) and isinstance(asset, unreal.Material):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(path + str(errors))
            stats = unreal.MaterialEditingLibrary.get_statistics(asset)
            if not 0 < stats.num_pixel_shader_instructions <= 650 or stats.num_samplers > 4:
                raise RuntimeError('Candle material budget: ' + path)
            blend = unreal.BlendMode.BLEND_ADDITIVE if path.endswith('/M_flame') else unreal.BlendMode.BLEND_OPAQUE
            if asset.get_editor_property('blend_mode') != blend:
                raise RuntimeError('Unexpected candle overdraw: ' + path)
            materials[path] = stats.num_pixel_shader_instructions
        pending.extend(str(p) for p in (registry.get_dependencies(path, options) or []))
    if len(meshes) != 4 or len(materials) != 5:
        raise RuntimeError('Incomplete saved standing candle')
    report = dict(packages=len(checked), meshes=meshes, pixel_instructions=materials)
    print('STANDING_CANDLE_VALIDATED', json.dumps(report, sort_keys=True))
    return report


if __name__ == '__main__':
    validate()
