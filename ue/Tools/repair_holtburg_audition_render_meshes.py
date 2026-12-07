"""Replace GPU-only audition meshes with shared render and camera-query meshes.

Rebuilds each transient audition mesh that lacks CPU triangles from its retained
mesh description, with CPU access set before the only build, so the camera helper
can query the visible mesh. Never edits CPU access on a live mesh: that runs the
editor's full rebuild of its render data and the mesh stops drawing. UVs, vertex
colour masks, materials, transforms and preview lifetimes remain intact.
"""
import sys
import unreal
from preview_holtburg_camera_collision import audition_actors, has_query_triangles


def repair(only_tag=None):
    replacements={}
    repaired=[]
    for actor in audition_actors():
        if only_tag and only_tag not in [str(t) for t in actor.tags]:continue
        for c in actor.get_components_by_class(unreal.StaticMeshComponent):
            old=c.static_mesh
            if not old or has_query_triangles(old):continue
            if old not in replacements:
                description=old.get_static_mesh_description(0)
                if not description or not description.get_triangle_count():
                    raise RuntimeError('Missing retained mesh description: '+old.get_path_name())
                mesh=unreal.new_object(unreal.StaticMesh)
                mesh.set_editor_property('static_materials',old.get_editor_property('static_materials'))
                # Suppress the edit notification: on an unbuilt mesh it only sets the
                # flag that BuildFromMeshDescriptions reads for the CPU index copy.
                mesh.set_editor_property('allow_cpu_access',True,unreal.PropertyAccessChangeNotifyMode.NEVER)
                mesh.build_from_static_mesh_descriptions([description],False,True)
                actual=unreal.ProceduralMeshLibrary.get_section_from_static_mesh(mesh,0,0)
                expected=unreal.ProceduralMeshLibrary.get_section_from_static_mesh(old,0,0)
                if len(actual[1])!=len(expected[1]):raise RuntimeError('Recovered triangle count differs')
                replacements[old]=mesh
            c.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
            c.set_static_mesh(replacements[old]);repaired.append(actor.get_name())
    # Keep preview state references consistent without recreating owner callbacks.
    for name in dir(unreal):
        if not name.startswith(('_tavern_','_holtburg_tavern')):continue
        state=getattr(unreal,name)
        if not isinstance(state,dict):continue
        if isinstance(state.get('mesh'),unreal.StaticMesh):
            state['mesh']=replacements.get(state['mesh'],state['mesh'])
        if 'meshes' in state:
            state['meshes']=[replacements.get(m,m) for m in state['meshes']]
    print('TAVERN_RENDER_RECOVERY',len(repaired),'components;',len(replacements),'meshes',repaired)


if __name__=='__main__':repair(sys.argv[1] if len(sys.argv)>1 else None)
