"""Save and check the accepted stepped guardian from standalone authored data.

Actions: build, verify, live, classic. Imports never read the private art repository.
"""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cragstone_structures import ROOT as BASE, SOURCE as SOURCES, payload, save_mesh
from material_graph_edit import require_no_play_session
import collision_lod
import dungeon_lod
import dungeon_lod_budget as budget

FAMILY='GuardianPillars'
ROOT=BASE+FAMILY+'/'
FINISH=BASE+'Guardian/M_Stone'
SOURCE=SOURCES/FAMILY
MESH=ROOT+'SM_guardian'
IDENTITY='0200039C'


def source():
    parts=payload(FAMILY)
    if set(parts)!={'guardian'}:
        raise ValueError('Incomplete pillar guardian payload')
    part=parts['guardian']
    levels=[part['geometry'],*part['lods']]
    counts=[len(level['triangles'])//3 for level in levels]
    if part['identity']!=IDENTITY or part['material']!=FINISH or counts!=[9968,4884,2096,880]:
        raise ValueError('Pillar guardian identity, finish or topology differs')
    fit=json.loads((SOURCE/'fit.json').read_text(encoding='ascii'))
    if fit['scale']!=[.5,.5,.521674] or fit['translation_cm']!=[0,0,0]:
        raise ValueError('Unexpected accepted guardian fit')
    return part,fit


def lod_plan(mesh,fit):
    scale=max(fit['scale'])
    moves=dungeon_lod.measure(mesh)
    # Screen size uses the component's maximum scale. Express physical fixture
    # floors in this original model frame; model-space material masks stay intact.
    distances=budget.swap_distances(moves,[floor/scale for floor in budget.FIXTURE_MIN_SWAP_CM])
    return moves,distances,budget.screen_sizes(mesh.get_bounds().sphere_radius,distances)


def build():
    require_no_play_session('Saving the permanent pillar guardian')
    part,fit=source()
    finish=unreal.load_asset(FINISH)
    if not finish or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish):
        raise RuntimeError('Missing or invalid shared guardian finish')
    unreal.load_module('StaticMeshEditor')
    mesh=save_mesh(FAMILY,'guardian',part,finish,83.)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    moves,distances,sizes=lod_plan(mesh,fit)
    mesh.modify()
    if not editor.set_lod_screen_sizes(mesh,sizes):
        raise RuntimeError('Cannot set measured guardian levels')
    mesh.set_editor_property('lod_for_collision',2)
    collision_lod.apply(mesh)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save pillar guardian')
    return verify()


def verify():
    require_no_play_session('Verifying the saved pillar guardian')
    part,fit=source()
    mesh=unreal.load_asset(MESH)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    expected=[len(level['triangles'])//3 for level in [part['geometry'],*part['lods']]]
    if not mesh or mesh.get_num_lods()!=4 or [mesh.get_num_triangles(i) for i in range(4)]!=expected:
        raise RuntimeError('Saved guardian geometry differs')
    if any(mesh.get_num_sections(i)!=1 for i in range(4)) or mesh.get_material(0)!=unreal.load_asset(FINISH):
        raise RuntimeError('Saved guardian sections or shared finish differ')
    if mesh.get_editor_property('nanite_settings').enabled or editor.get_simple_collision_count(mesh) or editor.get_convex_collision_count(mesh):
        raise RuntimeError('The guardian must retain native gameplay collision')
    if (mesh.get_editor_property('lod_for_collision')!=2 or
            mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)):
        raise RuntimeError('Guardian query body differs from shared policy')
    low,high=dungeon_lod.level_extents(mesh)
    for axis in range(3):
        points=part['geometry']['vertices']
        if abs(low[axis]-min(p[axis] for p in points))>.05 or abs(high[axis]-max(p[axis] for p in points))>.05:
            raise RuntimeError('Saved guardian bounds differ')
    moves,wanted,_=lod_plan(mesh,fit)
    sizes=list(editor.get_lod_screen_sizes(mesh))
    swaps=[budget.distance_for_size(mesh.get_bounds().sphere_radius,size) for size in sizes[1:]]
    if len(swaps)!=3 or any(actual+1<minimum for actual,minimum in zip(swaps,wanted)):
        raise RuntimeError('Guardian levels exceed the measured surface-move budget')
    report=dict(triangles=expected,scale=fit['scale'],screens=sizes,
                swaps_m=[distance*max(fit['scale'])/100 for distance in swaps],
                pixels_at_4k=[budget.move_px(move,distance) for move,distance in zip(moves,swaps)],
                collision_lod=mesh.get_editor_property('lod_for_collision'),bounds_cm=[low,high])
    print('PILLAR_GUARDIAN_SAVED_PASS',json.dumps(report))
    return report


def live(classic=False):
    from art_preview_session import TAG
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start fresh saved-only PIE at the pillar guardians')
    _,fit=source()
    placement=unreal.Transform(scale=unreal.Vector(*fit['scale']))
    rows=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if actor.actor_has_tag(TAG):
            raise RuntimeError('A transient audition remains active')
        for native in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not native.component_has_tag('AcSource_0x'+IDENTITY):
                continue
            pieces=[child for child in native.get_children_components(False)
                    if isinstance(child,unreal.StaticMeshComponent) and child.static_mesh
                    and child.static_mesh.get_path_name().split('.')[0]==MESH]
            if len(pieces)!=1 or native.get_collision_enabled()!=unreal.CollisionEnabled.QUERY_ONLY:
                raise RuntimeError('Missing saved guardian or altered native collision')
            visual=pieces[0]
            if native.is_visible()!=classic or visual.is_visible()==classic:
                raise RuntimeError('Guardian presentation visibility differs')
            if not visual.get_relative_transform().equals(placement) or visual.get_editor_property('forced_lod_model')!=0:
                raise RuntimeError('Guardian fit or automatic LOD differs')
            fires=[component for component in actor.get_components_by_class(unreal.SceneComponent)
                   if component.get_class().get_name()=='AcFireComponent']
            # An Effects transition may retire its unused fire component in Classic.
            if len(fires)>1 or (not classic and len(fires)!=1):
                raise RuntimeError('Expected one shared-kit fire on the guardian')
            drawn=[]
            if fires:
                fire=fires[0]
                expected=native.get_world_transform().transform_location(unreal.Vector(*fit['fire']['base']))
                if (fire.get_world_location()-expected).length()>.1:
                    raise RuntimeError('Fire differs from the accepted ledge location')
                drawn=[child for child in fire.get_children_components(False)
                       if isinstance(child,unreal.StaticMeshComponent) and child.is_visible()]
            if bool(drawn)==classic:
                raise RuntimeError('Fire did not follow the rendition')
            if not classic:
                materials=[piece.get_material(0) for piece in drawn]
                volumes=[material for material in materials if material.get_editor_property('parent').get_name()=='M_AcFireVolume']
                if len(volumes)!=1:
                    raise RuntimeError('Missing shared fire volume')
                for parameter,key in (('Width','width'),('Depth','depth'),('FlameHeight','height')):
                    if abs(volumes[0].get_scalar_parameter_value(parameter)-fit['fire']['volume'][key])>.01:
                        raise RuntimeError('Saved fire differs from the accepted profile: '+parameter)
                tongues=[material for material in materials if material.get_editor_property('parent').get_name()=='M_AcFireTongue']
                widths=sorted(material.get_scalar_parameter_value('CardWidth') for material in tongues)
                expected_widths=sorted(card[1] for card in fit['fire']['cards']['cards'])
                if widths!=expected_widths:
                    raise RuntimeError('The fire tongue layout differs from the accepted profile')
            lights=actor.get_components_by_class(unreal.PointLightComponent)
            if len(lights)!=1 or lights[0].component_has_tag('MattekarExteriorSchedule'):
                raise RuntimeError('The beacon lost its single continuous native light')
            rows.append(dict(source=native.get_path_name(),fire_pieces=len(drawn),light_intensity=lights[0].intensity))
    if not rows:
        raise RuntimeError('No real pillar guardian is resident')
    print('PILLAR_GUARDIAN_LIVE_PASS',json.dumps(dict(classic=classic,placements=rows)))
    return rows


if __name__=='__main__':
    mode=sys.argv[1] if len(sys.argv)>1 else 'build'
    {'build':build,'verify':verify,'live':live,'classic':lambda:live(True)}[mode]()
