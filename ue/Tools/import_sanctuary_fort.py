"""Save the accepted modular fort with authored distance and query LODs."""
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import collision_lod
from import_cragstone_structures import ROOT as BASE, SOURCE as SOURCES, payload, save_mesh
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic
from validate_sho_inn import validate_building

FAMILY='Fort'
ROOT=BASE+FAMILY+'/'
SOURCE=SOURCES/FAMILY
VARIANTS={'straight':'0100177B','straight_mirrored':'0100177C',
          'corner':'0100177E','corner_mirrored':'0100177F',
          'gateway':'01001780','platform':'01000F67'}
FAMILIES={FAMILY:VARIANTS,'FracturedFort':{'broken':'010017B9','undercut':'010017BA'}}
FINISHES={'stone':BASE+'Tower/M_Stone','red':BASE+'Coastal/M_Iron'}


def validate_source(family=FAMILY):
    parts=payload(family)
    expected={variant+'_'+role:(identity,role) for variant,identity in FAMILIES[family].items()
              for role in (('stone',) if variant in ('gateway','platform') else ('stone','red'))}
    if set(parts)!=set(expected):raise ValueError('Incomplete fort bundle')
    for name,part in parts.items():
        identity,role=expected[name]
        if part['identity']!=identity or part['role']!=role or part['material']!=FINISHES[role] or len(part['lods'])!=3:
            raise ValueError('Invalid fort part: '+name)
        levels=[part['geometry'],*part['lods']]
        counts=[len(row['triangles'])//3 for row in levels]
        if counts[0]>25000 or counts[-1]>2000 or any(far>=near for near,far in zip(counts,counts[1:])):
            raise ValueError('Fort LOD budget: '+name)
        for row in levels:
            count=len(row['vertices']);indices=row['triangles']
            if not 0<count<=100000 or not indices or len(indices)%3 or any(type(i)!=int or not 0<=i<count for i in indices):
                raise ValueError('Invalid fort indices: '+name)
            for channel,width in (('vertices',3),('colors',4),('uvs',2)):
                if len(row[channel])!=count or any(len(v)!=width or not all(math.isfinite(x) for x in v) for v in row[channel]):
                    raise ValueError('Invalid fort channel: '+name)
    return parts


def validate(family=FAMILY):
    require_no_play_session('Validating the saved Sanctuary fort')
    parts=validate_source(family)
    root=BASE+family+'/'
    source=SOURCES/family
    manifest=lambda:json.loads((source/'provenance.json').read_text(encoding='ascii'))
    report=validate_building(manifest,source,root,'Sanctuary fort','Sanctuary'+family,pixel_budget=2000)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,part in parts.items():
        mesh=unreal.load_asset(root+'SM_'+name)
        if mesh.get_num_lods()!=4 or mesh.get_editor_property('lod_for_collision')!=3 or unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)!=3:
            raise RuntimeError('Fort query or distance LODs: '+name)
        if mesh.get_material(0)!=unreal.load_asset(part['material']):raise RuntimeError('Fort shared finish changed: '+name)
        if any(abs(a-b)>1e-5 for a,b in zip(editor.get_lod_screen_sizes(mesh),(1,.48,.20,.08))):
            raise RuntimeError('Fort automatic LOD screens: '+name)
    # Newly saved packages can precede the registry's dependency refresh. Check
    # the two shared finishes directly as well as walking saved dependencies.
    for path in FINISHES.values():
        finish=unreal.load_asset(path)
        if not finish or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish):
            raise RuntimeError('Invalid shared fort shader: '+path)
        stats=unreal.MaterialEditingLibrary.get_statistics(finish)
        cost=dict(pixel=stats.num_pixel_shader_instructions,vertex=stats.num_vertex_shader_instructions,samplers=stats.num_samplers)
        if not 0<cost['pixel']<=2000 or not 0<=cost['samplers']<=8 or finish.get_editor_property('blend_mode')!=unreal.BlendMode.BLEND_OPAQUE:
            raise RuntimeError('Fort shared shader budget: '+str((path,cost)))
        report['materials'][path]=cost
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/('Sanctuary'+family+'Validation.json'),report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('FORT_VALIDATED',json.dumps(report))
    return report


def build(family=FAMILY):
    require_no_play_session('Saving the Sanctuary fort')
    parts=validate_source(family)
    unreal.load_module('StaticMeshEditor')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,part in parts.items():
        finish=unreal.load_asset(part['material'])
        if not finish or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish):
            raise RuntimeError('Missing shared fort finish: '+name)
        mesh=save_mesh(family,name,part,finish,projected_repeat_centimeters=83 if part['role']=='stone' else 80)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('lod_for_collision',3)
        collision_lod.apply(mesh)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
            raise RuntimeError('Cannot save fort part: '+name)
    validate(family)


if __name__=='__main__':build(sys.argv[1] if len(sys.argv)>1 else FAMILY)
