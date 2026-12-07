"""Import the permanent gate kit using only public authored sources."""
import hashlib
import importlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sho_smith import mesh
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Gates'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Gates/'


def payload():
    document=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if document['schema']!='mattekar.sho-gates.v1' or document['spdx_license']!='MIT':raise ValueError('Invalid gate payload')
    for name,digest in document['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Gate payload mismatch: '+name)
    return document


def materials():
    import sho_gate_materials
    importlib.reload(sho_gate_materials)
    return sho_gate_materials.build()


def build():
    require_no_play_session('Importing the Sho gate')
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
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoGateImportReport.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_GATE_SAVED',json.dumps(report))


if __name__=='__main__':build()
