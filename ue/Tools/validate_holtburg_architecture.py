"""Bounded commandlet validation of saved architecture and its public dependencies."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate as tavern_source
from holtburg_town_source import validate as town_source
from holtburg_grocer_source import validate as grocer_source


def validate():
    tavern_source()
    town_source()
    grocer_source()
    roots = ('/Game/Mattekar/Rendition/Holtburg/Tavern','/Game/Mattekar/Rendition/Holtburg/Town',
             '/Game/Mattekar/Rendition/Holtburg/Grocer')
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
                                                    include_hard_package_references=True)
    checked = set()
    meshes = 0
    pending = [path for root in roots for path in unreal.EditorAssetLibrary.list_assets(root,True,False)]
    if not pending:
        raise RuntimeError('Saved architecture assets are missing')
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked:
            continue
        if path.startswith(('/Game/AcAssets/', '/Game/_LocalArtAuditions/')):
            raise RuntimeError('Saved authored asset references a retail or trial package: '+path)
        if not path.startswith('/Game/'):
            continue
        asset = unreal.load_asset(path)
        if not asset:
            raise RuntimeError('Missing saved dependency: '+path)
        checked.add(path)
        if isinstance(asset,unreal.StaticMesh) and path.startswith(roots):
            # Cottage accepted at LOD0; LOD/performance work explicitly deferred.
            if not path.startswith(roots[2]) and asset.get_num_lods() < 3:
                raise RuntimeError('Architecture lacks distance LODs: '+path)
            meshes += 1
        pending.extend(str(p) for p in registry.get_dependencies(path,options))
    for path in (roots[0]+'/DA_Tavern',roots[1]+'/DA_Surrounds'):
        asset = unreal.load_asset(path)
        if not asset or not asset.get_editor_property('parts'):
            raise RuntimeError('Native presentation has no saved parts: '+path)
    cottage = next((p for p in asset.get_editor_property('parts')
                    if abs(p.get_editor_property('center').x - 3252683.709) < 5), None)
    if not cottage or not cottage.get_editor_property('additions') or not cottage.get_editor_property('surfaces'):
        raise RuntimeError('Cottage native presentation is incomplete')
    if any(not p for p in cottage.get_editor_property('additions')) or any(
            not p.get_editor_property('material') for p in cottage.get_editor_property('surfaces')):
        raise RuntimeError('Cottage native presentation has missing dependencies')
    unreal.log_warning(f'HOLTBURG_ARCHITECTURE_VALIDATED {len(checked)} packages, '
                       f'{meshes} meshes; public dependencies only; cottage LOD/perf deferred')


if __name__ == '__main__':
    validate()
