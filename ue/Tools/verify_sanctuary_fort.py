"""Verify saved fort ownership in normal play; optional argument: classic."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_sanctuary_fort import BASE,FAMILIES


def live(classic=False,family='Fort'):
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE near a Sanctuary fort')
    expected={int(identity,16):[variant+'_'+role for role in
              (('stone',) if variant in ('gateway','platform') else ('stone','red'))]
              for variant,identity in FAMILIES[family].items()}
    root=BASE+family+'/'
    owners=0;visuals=0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(t) for t in actor.tags]:raise RuntimeError('An art preview is still active')
        components=actor.get_components_by_class(unreal.MeshComponent)
        for source in components:
            identity=next((int(str(t)[9:],0) for t in source.component_tags if str(t).startswith('AcSource_')),None)
            if identity not in expected:continue
            pieces=[p for p in components if p.get_attach_parent()==source and p.component_has_tag('CragstoneAuthored')]
            paths=sorted(p.static_mesh.get_path_name().split('.')[0] for p in pieces)
            if paths!=sorted(root+'SM_'+name for name in expected[identity]):
                raise RuntimeError('Incomplete saved fort variant: '+str((hex(identity),paths)))
            if source.is_visible()!=classic:raise RuntimeError('Native fort visibility differs from rendition')
            if source.get_collision_enabled()!=unreal.CollisionEnabled.QUERY_ONLY:
                raise RuntimeError('Native fort query collision changed')
            for piece in pieces:
                if piece.is_visible()==classic or not piece.get_world_transform().equals(source.get_world_transform()):
                    raise RuntimeError('Saved fort visibility or fit differs')
                if piece.get_editor_property('forced_lod_model')!=0 or piece.static_mesh.get_num_lods()!=4:
                    raise RuntimeError('Saved fort automatic LODs are missing or forced')
                if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)!=unreal.CollisionResponseType.ECR_IGNORE:
                    raise RuntimeError('Fort presentation took pawn collision')
                if not classic:
                    finish=piece.get_material(0)
                    if not isinstance(finish,unreal.MaterialInstanceDynamic) or finish.get_scalar_parameter_value('AuthoredExterior')!=1:
                        raise RuntimeError('Fort weather binding is missing')
            owners+=1;visuals+=len(pieces)
    if not owners:raise RuntimeError('Stream at least one real fort module or platform')
    print('FORT_LIVE_PASS',owners,'native sources;',visuals,'saved parts;',
          'Classic' if classic else 'Remastered','; automatic LODs; native collision; no audition')
    return owners,visuals


if __name__=='__main__':live('classic' in sys.argv[1:],'FracturedFort' if 'fractured' in sys.argv[1:] else 'Fort')
