"""Inspect saved cottage/prop budgets and public dependency closure in the editor."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_closure import is_public_package

BASE = '/Game/Mattekar/Rendition/Holtburg/'
SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/CottageProps'


def validate():
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        assert path.is_relative_to(SOURCE.resolve())
        assert hashlib.sha256(path.read_bytes()).hexdigest() == digest, name
    # The open well is the Meshy prop (#4203); its payload entry is source only, but the stone map
    # it named is still imported here for the kits that sample it.
    pending = [BASE+'Grocer/DA_Cottage', BASE+'Fixtures/Props/T_OpenWell_Stone']
    budgets = {}
    for entry in manifest['assets']:
        family, role = entry['family'], entry['role']
        if family == 'well': continue
        parts = json.loads((SOURCE/entry['file']).read_text(encoding='ascii'))['parts']
        if family == 'cottage':
            root, prefix, lods = BASE+'Grocer/Interior/', '', 3
        else:
            root, prefix, lods = BASE+'Fixtures/Props/', role.replace('-','_')+'_', 4
        counts = [0]*lods
        for part in parts:
            path = root+'SM_'+prefix+part
            mesh = unreal.load_asset(path)
            assert mesh and mesh.get_num_lods() == lods, (path,mesh.get_num_lods() if mesh else 0)
            assert len(mesh.get_editor_property('static_materials')) == 1, path
            material = mesh.get_material(0)
            assert material and material.get_path_name().startswith('/Game/'), path
            tris = [mesh.get_num_triangles(i) for i in range(lods)]
            assert all(n>0 for n in tris) and all(a>=b for a,b in zip(tris,tris[1:])), (path,tris)
            counts = [a+b for a,b in zip(counts,tris)]
            pending.append(path)
        if role == 'lettuce': assert counts[0] <= 8000, counts
        assert counts[-1] < counts[0], (role,counts)
        budgets[role] = dict(triangles=counts, material_sections=len(parts))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
                                                    include_hard_package_references=True)
    checked = set()
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked or path.startswith(('/Engine/','/Script/')): continue
        assert is_public_package(path), path
        asset = unreal.load_asset(path)
        assert asset, path
        if isinstance(asset, unreal.Material):
            assert not unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset), path
        if path.rsplit('/',1)[-1] == 'T_OpenWell_Stone':
            assert not asset.get_editor_property('never_stream'), path
            assert asset.get_editor_property('mip_gen_settings') != unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS, path
            assert max(asset.blueprint_get_size_x(),asset.blueprint_get_size_y()) <= 2048, path
        checked.add(path)
        pending.extend(str(p) for p in registry.get_dependencies(path,options))
    print('COTTAGE_VALIDATED',len(checked),'saved packages;',json.dumps(budgets,sort_keys=True))


if __name__ == '__main__': validate()
