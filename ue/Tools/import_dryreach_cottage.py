"""Import the authored outlying cottage, five independently streamed rooms and the oven's coal bed."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import import_shared_fortifications as importer
from import_cottage_props import require
from manifest_io import write_json_atomic

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/DryreachCottage'
ROOT='/Game/Mattekar/Rendition/WorldArt/DryreachCottage/'
OWNERS=('01001050','03DE0000','03DE0001','03DE0002','03DE0003','03DE0004','oven_coal_bed')


def preserve_entrance_lods(mesh):
    # The generic small-prop 35% reduction folds the thin entrance stones into
    # their mortar backing. Keep these small architectural surfaces intact.
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    reductions=[]
    for ratio,screen in ((1.,1.),(.80,.18),(.65,.06)):
        setting=unreal.StaticMeshReductionSettings()
        setting.percent_triangles=ratio;setting.screen_size=screen
        reductions.append(setting)
    options=unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size=False;options.reduction_settings=reductions
    if editor.set_lods(mesh,options)<0: raise RuntimeError('Could not create entrance LODs')
    for level in range(mesh.get_num_lods()):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False
        editor.set_lod_build_settings(mesh,level,settings)
    importer.save(mesh)


def build(owners=OWNERS):
    """Save the named owners (default all seven) after verifying the whole payload."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before cottage import')
    owners=frozenset(owners)
    if not owners: raise RuntimeError('Select at least one cottage owner')
    if not owners<=set(OWNERS):
        raise RuntimeError('Unknown cottage owner: '+', '.join(sorted(owners-set(OWNERS))))
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.dryreach-cottage.v1' or manifest['spdx_license']!='MIT':
        raise RuntimeError('Unsupported cottage payload')
    if sorted(e['owner'] for e in manifest['assets'])!=sorted(OWNERS):
        raise RuntimeError('Cottage requires the exterior, all five room owners and the coal bed')
    for entry in manifest['assets']:
        path=(SOURCE/entry['file']).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=manifest['files'].get(entry['file']):
            raise RuntimeError('Cottage payload hash mismatch: '+entry['file'])
    fort='/Game/Mattekar/Rendition/WorldArt/SharedFortifications/'
    town='/Game/Mattekar/Rendition/Holtburg/'
    materials={name:require(path) for name,path in dict(
        stone=town+'Grocer/Interior/M_sill',mortar=fort+'M_fort_4',oak=fort+'M_fort_2',
        thatch=town+'Grocer/M_Thatch',ties=town+'Tavern/M_EaveFascia',
        foundation=fort+'M_fort_7').items()}
    interior={name:require(fort+'M_sheltered_'+str(role)) for name,role in (('stone',0),('mortar',4),('oak',2))}
    interior['soot']=interior['stone']
    interior['stone']=materials['stone']
    # The oven's coal bed (placed by its fire) takes the stone fireplace's ash, crust and live coal.
    for name in ('ash','char','ember'):
        interior[name]=require(town+'Fixtures/Props/M_hearth_'+name)
    for name,material in [*materials.items(),*interior.items()]:
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors: raise RuntimeError(name+': '+str(errors))
    previous_source,previous_root=importer.SOURCE,importer.ROOT
    importer.SOURCE,importer.ROOT=SOURCE,ROOT
    flag='Interchange.FeatureFlags.Import.FBX'
    previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    unreal.SystemLibrary.execute_console_command(world,flag+' 0')
    report={}
    try:
        for entry in manifest['assets']:
            owner=entry['owner']
            if owner not in owners: continue
            report[owner]=importer.import_mesh(entry,materials if owner=='01001050' else interior)
            if owner in ('03DE0000','03DE0001'):
                mesh=require(ROOT+'SM_'+owner)
                preserve_entrance_lods(mesh)
                report[owner]['triangles']=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
                report[owner]['sections']=[mesh.get_num_sections(i) for i in range(mesh.get_num_lods())]
            write_json_atomic(Path(unreal.Paths.project_saved_dir())/'DryreachCottageImportReport.json',report,indent=2)
    finally:
        importer.SOURCE,importer.ROOT=previous_source,previous_root
        unreal.SystemLibrary.execute_console_command(world,flag+' '+str(previous))
    print('DRYREACH_COTTAGE_SAVED',len(report),'owners')


if __name__=='__main__': build(tuple(sys.argv[1:]) or OWNERS)
