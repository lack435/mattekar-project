"""Import the permanent shop using only the public authored payload."""
import hashlib
import json
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from gharundim_tower_house_materials import detail_gate
from import_cottage_props import promote
from import_sho_smith import mesh
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Archmage'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Archmage/'


def payload():
    document=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if document['schema']!='mattekar.sho-archmage.v1' or document['spdx_license']!='MIT':raise ValueError('Invalid archmage payload')
    for name,digest in document['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Archmage payload mismatch: '+name)
    return document


def materials():
    result={role:unreal.load_asset(path) for role,path in json.loads((SOURCE/'reuse.json').read_text()).items()}
    textures={name:unreal.load_asset(path) for name,path in json.loads((SOURCE/'textures.json').read_text()).items()}
    if not all(result.values()) or not all(textures.values()):raise RuntimeError('Missing original shared Sho material or map')
    helper=runpy.run_path(str(Path(__file__).with_name('sho_smith_materials.py')))['tangent_finish']
    helper.__globals__['SOURCE']=SOURCE
    for role,row in json.loads((SOURCE/'finishes.json').read_text()).items():
        material=helper(row.get('response_role',role),row,textures)
        detail_gate(material)
        path=ROOT+'M_'+role;result[role]=promote(material,path)
    return result


def build():
    require_no_play_session('Importing the Sho archmage')
    document=payload();finishes=materials()
    policies=json.loads((SOURCE/'counts.json').read_text())
    flag='Interchange.FeatureFlags.Import.FBX';previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:
        meshes={owner:mesh(owner,finishes,policy,source=SOURCE,root=ROOT) for owner,policy in policies.items()}
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report=dict(source_revision=document['source_revision'],
        meshes={owner:dict(asset=asset.get_path_name(),triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],
            sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())]) for owner,asset in meshes.items()},
        materials={role:material.get_path_name() for role,material in finishes.items()})
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoArchmageImportReport.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_ARCHMAGE_SAVED',json.dumps(report))


if __name__=='__main__':build()
