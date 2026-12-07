"""Save accepted short/slender palms with their authored automatic LOD chains."""
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE));sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import short_palm_catalog as palms
from import_trader_shack import create_mesh
from import_shared_town_art import save_material
from material_graph_edit import require_no_play_session
from preview_small_beach_palm import material


def build():
    require_no_play_session('Importing permanent short palms')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for family in palms.FAMILIES:
        data=palms.validate_source(family);folder=palms.SOURCE/family['folder']
        candidate=material(folder,family['shader'])
        candidate.set_editor_property('dithered_lod_transition',True)
        finish=save_material(candidate,palms.material_path(family),True)
        path=palms.mesh_path(family).split('.')[0]
        mesh=create_mesh(data['lods'][0],finish,path)
        # Saved scratch meshes retain render buffers through source-LOD rebuilds.
        scratch_path=palms.ROOT+family['folder']+'/SM_ImportLOD'
        try:
            for level,geometry in enumerate(data['lods'][1:],1):
                scratch=create_mesh(geometry,finish,scratch_path)
                if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                    raise RuntimeError('Cannot install palm LOD '+str(level))
                unreal.EditorAssetLibrary.delete_asset(scratch_path)
        finally:
            if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if mesh.get_num_lods()!=5 or not editor.set_lod_screen_sizes(mesh,data['screen_sizes']):
            raise RuntimeError('Cannot configure short palm LOD chain')
        for level in range(5):
            settings=editor.get_lod_build_settings(mesh,level)
            settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False;settings.generate_lightmap_u_vs=False
            editor.set_lod_build_settings(mesh,level,settings)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        # Wind (36 cm) plus contact (54 cm), scaled by each native placement.
        for name in ('positive_bounds_extension','negative_bounds_extension'):
            mesh.set_editor_property(name,unreal.Vector(90,90,90))
        counts=[mesh.get_num_triangles(level) for level in range(5)]
        if counts!=[len(g['triangles'])//3 for g in data['lods']] or any(mesh.get_num_sections(i)!=1 for i in range(5)):
            raise RuntimeError('Short palm import changed authored topology/sections')
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
            raise RuntimeError('Cannot save short palm mesh')
        print('SHORT_PALM_IMPORTED',path,counts)
    print('SHORT_PALM_IMPORT_PASS')


if __name__=='__main__':build()
