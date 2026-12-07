"""Import the accepted jeweler kit from its self-contained public payload."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sho_smith import mesh
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session
import sho_jeweler_materials

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Jeweler'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Jeweler/'


def payload():
    document=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if document['schema']!='mattekar.sho-jeweler.v1' or document['spdx_license']!='MIT':
        raise ValueError('Invalid jeweler payload')
    for name,digest in document['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('jeweler payload mismatch: '+name)
    return document


def build():
    require_no_play_session('Importing the Sho jeweler')
    document=payload()
    finishes={role:unreal.load_asset(path) for role,path in json.loads((SOURCE/'reuse.json').read_text()).items()}
    if not all(finishes.values()):raise RuntimeError('Missing shared Sho material')
    finishes.update(sho_jeweler_materials.build())
    policies=json.loads((SOURCE/'counts.json').read_text())
    flag='Interchange.FeatureFlags.Import.FBX';previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:
        assets={owner:mesh(owner,finishes,policy,source=SOURCE,root=ROOT) for owner,policy in policies.items()}
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report=dict(source_revision=document['source_revision'],meshes={owner:dict(asset=asset.get_path_name(),
        triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())],
        collision_lod=asset.get_editor_property('lod_for_collision')) for owner,asset in assets.items()})
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'JewelerImportReport.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('JEWELER_SAVED',json.dumps(report))


if __name__=='__main__':build()
