"""Save the complete Sho smith room kit and shared fixture LODs from public sources."""
import hashlib
import importlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import sho_interior_materials as finishes
from import_sho_smith import mesh
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session

SOURCE=finishes.SOURCE


def payload():
    document=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if document['schema']!='mattekar.sho-smith-interior.v1' or document['spdx_license']!='MIT':
        raise ValueError('Invalid Sho interior payload')
    for name,digest in document['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Sho interior payload mismatch: '+name)
    return document


def build():
    require_no_play_session('Importing the Sho smith interior')
    document=payload();importlib.reload(finishes);materials=finishes.build()
    policies=json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    flag='Interchange.FeatureFlags.Import.FBX';previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:
        meshes={owner:mesh(owner,materials,policy,source=SOURCE,root=policy['asset_root'],asset_name=policy['asset_name'])
                for owner,policy in policies.items()}
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report=dict(source_revision=document['source_revision'],
        meshes={owner:dict(asset=asset.get_path_name(),triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],
            sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())]) for owner,asset in meshes.items()},
        materials={role:material.get_path_name() for role,material in materials.items()})
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoSmithInteriorImportReport.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_SMITH_INTERIOR_SAVED',json.dumps(report))


if __name__=='__main__':build()
