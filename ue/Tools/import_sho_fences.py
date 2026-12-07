"""Import the permanent fence variants using only public authored sources."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sho_smith import mesh
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Fences'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Fences/'


def payload():
    document=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if document['schema']!='mattekar.sho-fences.v1' or document['spdx_license']!='MIT':raise ValueError('Invalid fence payload')
    for name,digest in document['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Fence payload mismatch: '+name)
    return document


def materials():
    from import_cottage_props import save
    result={role:unreal.load_asset(path) for role,path in json.loads((SOURCE/'reuse.json').read_text()).items()}
    if not all(result.values()):
        raise RuntimeError('Missing shared Sho finish')
    tools=unreal.AssetToolsHelpers.get_asset_tools()
    editing=unreal.MaterialEditingLibrary
    for role,metadata in json.loads((SOURCE/'bells.json').read_text()).items():
        material=unreal.load_asset(ROOT+'M_'+role)
        if not material:
            material=tools.create_asset('M_'+role,ROOT.rstrip('/'),unreal.MaterialInstanceConstant,
                unreal.MaterialInstanceConstantFactoryNew())
        if not isinstance(material,unreal.MaterialInstanceConstant):
            raise RuntimeError('Invalid saved fence bell instance: '+role)
        editing.set_material_instance_parent(material,result['ornament'])
        editing.set_material_instance_scalar_parameter_value(material,'BellMotion',1.)
        for name,key in (('BellPivot','bell_pivot'),('ClapperPivot','clapper_pivot')):
            editing.set_material_instance_vector_parameter_value(material,name,unreal.LinearColor(*metadata[key],1.))
        editing.update_material_instance(material)
        result[role]=save(material)
    return result


def build():
    require_no_play_session('Importing the Sho fences')
    document=payload();finishes=materials()
    policies=json.loads((SOURCE/'counts.json').read_text())
    flag='Interchange.FeatureFlags.Import.FBX';previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:
        meshes={}
        for owner,policy in policies.items():
            # The shared importer normalizes numbered FBX slots to "bell".
            # Each bell still binds its own saved pivot instance.
            slots=dict(finishes,bell=finishes[owner]) if owner.startswith('bell_') else finishes
            meshes[owner]=mesh(owner,slots,policy,source=SOURCE,root=ROOT)
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report=dict(source_revision=document['source_revision'],
        meshes={owner:dict(asset=asset.get_path_name(),triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],
            sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())]) for owner,asset in meshes.items()},
        materials={role:material.get_path_name() for role,material in finishes.items()})
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoFencesImportReport.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_FENCES_SAVED',json.dumps(report))


if __name__=='__main__':build()
