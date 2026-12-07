"""Save the accepted Advocate memorial using only the public authored payload."""
import hashlib
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_trader_shack import create_mesh
from material_graph_edit import require_no_play_session

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/Town/AdvocateMemorial'
ROOT='/Game/Mattekar/Rendition/Holtburg/Town/AdvocateMemorial/'
FINISH='/Game/Mattekar/Rendition/Holtburg/Town/M_pedestal'


def payload():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if (manifest['schema']!='mattekar.advocate-memorial.v1' or manifest['spdx_license']!='MIT'
            or manifest['native_identity']!='0100213F' or manifest['material']!=FINISH
            or set(manifest['files'])!={'memorial.mesh.json'}):
        raise ValueError('Invalid memorial payload identity/license')
    if hashlib.sha256((SOURCE/'memorial.mesh.json').read_bytes()).hexdigest()!=manifest['files']['memorial.mesh.json']:
        raise ValueError('Memorial payload integrity mismatch')
    levels=json.loads((SOURCE/'memorial.mesh.json').read_text(encoding='ascii'))['lods']
    if len(levels)!=3 or manifest['screens']!=[1,.35,.12]:
        raise ValueError('Memorial requires three reviewed LODs')
    for mesh in levels:
        vertices=mesh['vertices'];indices=mesh['triangles']
        if not vertices or len(vertices)>20000 or not indices or len(indices)>30000 or len(indices)%3:
            raise ValueError('Memorial exceeds 10k-triangle budget')
        if any(type(i)!=int or i<0 or i>=len(vertices) for i in indices):
            raise ValueError('Invalid memorial triangle index')
        for key,width in (('vertices',3),('colors',4),('uvs',2)):
            if len(mesh[key])!=len(vertices) or any(len(row)!=width or any(not math.isfinite(v) for v in row) for row in mesh[key]):
                raise ValueError('Invalid memorial vertex channel')
    if [len(mesh['triangles'])//3 for mesh in levels]!=manifest['triangles']:
        raise ValueError('Memorial triangle count mismatch')
    return levels


def build():
    require_no_play_session('Importing the Advocate memorial')
    levels=payload()
    finish=unreal.load_asset(FINISH)
    if not finish:raise RuntimeError('Missing shared saved bronze finish')
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:raise RuntimeError('; '.join(errors))
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    path=ROOT+'SM_Pedestal'
    mesh=create_mesh(levels[0],finish,path)
    options=unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size=False
    options.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1,screen_size=1)]
    if editor.set_lods(mesh,options)<0:raise RuntimeError('Cannot initialize memorial LODs')
    for index in (1,2):
        scratch_path=ROOT+'SM_ImportLOD'
        scratch=create_mesh(levels[index],finish,scratch_path)
        if editor.set_lod_from_static_mesh(mesh,index,scratch,0,True)!=index:
            raise RuntimeError('Cannot install memorial LOD '+str(index))
        if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
            raise RuntimeError('Cannot remove memorial import scratch')
    if mesh.get_num_lods()!=3 or not editor.set_lod_screen_sizes(mesh,[1,.35,.12]):
        raise RuntimeError('Cannot configure memorial LODs')
    for index in range(3):
        settings=editor.get_lod_build_settings(mesh,index)
        settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False
        editor.set_lod_build_settings(mesh,index,settings)
    counts=[mesh.get_num_triangles(index) for index in range(3)]
    if counts!=[len(level['triangles'])//3 for level in levels]:
        raise RuntimeError('Memorial import changed authored topology')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Cannot save memorial')
    print('ADVOCATE_MEMORIAL_SAVED',json.dumps({'triangles':counts,'material':FINISH,
          'statistics':str(unreal.MaterialEditingLibrary.get_statistics(finish))}))


if __name__=='__main__':build()
