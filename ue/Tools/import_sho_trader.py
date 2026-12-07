"""Import the permanent trader kit using only public authored sources."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from gharundim_bazaar_materials import finish
from import_cottage_props import promote
from import_sho_smith import mesh
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Trader'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Trader/'


def payload():
    document=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if document['schema']!='mattekar.sho-trader.v1' or document['spdx_license']!='MIT':raise ValueError('Invalid trader payload')
    for name,digest in document['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Trader payload mismatch: '+name)
    return document


def materials():
    result={role:unreal.load_asset(path) for role,path in json.loads((SOURCE/'reuse.json').read_text()).items()}
    if not all(result.values()):raise RuntimeError('Missing shared Sho material')
    plate=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Sho/Smith/T_stone_grain_base')
    if not plate:raise RuntimeError('Missing shared authored Sho grain plate')
    for role,shader in (('trader_paving','courtyard_paving.hlsl'),('paving_moss','courtyard_moss.hlsl')):
        inputs=dict(Model={'semantic':'Model'},ModelNormal={'semantic':'ModelNormal'},Vertex={'semantic':'Vertex'},
            Edge={'semantic':'Packing'},Fine={'semantic':'HighQualityDepth','metres':1.},Plate={'texture':'grain'})
        material=finish(SOURCE,'sho_trader_'+role,dict(shader='shaders/'+shader,specular=.14,
            weather_role='stone',inputs=inputs),{'grain':plate})
        result[role]=promote(material,ROOT+'M_'+role)
    return result


def build():
    require_no_play_session('Importing the Sho trader')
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
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoTraderImportReport.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_TRADER_SAVED',json.dumps(report))


if __name__=='__main__':build()
