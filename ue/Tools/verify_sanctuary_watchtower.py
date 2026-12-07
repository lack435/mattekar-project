"""Check saved LOD/material bindings and permanent in-world tower ownership."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sanctuary_watchtower import ROOT, validate_source


def saved():
    _record,parts=validate_source()
    for name,part in parts.items():
        mesh=unreal.load_asset(ROOT+'SM_'+name)
        if not mesh or mesh.get_num_lods()!=4:
            raise RuntimeError('Missing saved watchtower LODs: '+name)
        if [mesh.get_num_triangles(i) for i in range(4)]!=[len(row['triangles'])//3 for row in part['lods']]:
            raise RuntimeError('Saved watchtower topology differs: '+name)
        if any(mesh.get_num_sections(i)!=1 for i in range(4)):
            raise RuntimeError('Unexpected saved watchtower sections')
        finish=mesh.get_material(0)
        expected=part['material']+'.'+part['material'].rsplit('/',1)[1]
        if not finish or finish.get_path_name()!=expected:
            raise RuntimeError('Saved watchtower material differs: '+name)
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError(str(errors))
    print('WATCHTOWER_SAVED_PASS',len(parts),'meshes; four LODs; saved materials and valid shaders')


def live():
    from art_preview_session import TAG
    current=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not current:
        raise RuntimeError('Start PIE before checking permanent watchtower routing')
    owners=[]
    pieces=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(current,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('An art preview is still active')
        for source in actor.get_components_by_class(unreal.MeshComponent):
            if 'SanctuaryWatchtowerBound' in [str(tag) for tag in source.component_tags]:
                owners.append(source)
            if 'SanctuaryWatchtowerAuthored' not in [str(tag) for tag in source.component_tags]:
                continue
            if not source.get_editor_property('visible') or source.get_attach_parent() is None:
                raise RuntimeError('Detached or hidden watchtower replacement')
            if source.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)!=unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Visual has taken over pawn collision')
            if not source.static_mesh.get_path_name().startswith('/Game/'):
                raise RuntimeError('Transient watchtower mesh remains')
            pieces.append(source)
    if len(owners)<8 or len(pieces)<9:
        raise RuntimeError('Incomplete nearby tower bundle: '+str((len(owners),len(pieces))))
    expected_counts={0x01001106:2,0x020003EC:7,0x020003B4:3,0x020003B5:6}
    for owner in owners:
        if owner.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION:
            raise RuntimeError('Native source lost collision')
        identity=next((int(str(tag)[9:],0) for tag in owner.component_tags
                       if str(tag).startswith('AcSource_')),None)
        expected=expected_counts.get(identity,0)
        actual=sum(piece.get_attach_parent()==owner for piece in pieces)
        if actual!=expected:
            raise RuntimeError('Incomplete source replacement: '+str((identity,actual,expected)))
    print('WATCHTOWER_LIVE_PASS',len(owners),'native sources;',len(pieces),'saved visuals; no audition')


if __name__=='__main__':
    live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
