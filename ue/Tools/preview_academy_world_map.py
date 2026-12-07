"""Reversible carved-frame audition with native or selected authored cartography."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
# A worktree can audition through the open editor's shared preview owner.
import art_preview_session as preview
from academy_world_map_material import build as build_material

LOCAL = '/Game/_LocalArtAuditions/AcademyWorldMap'
PREPARED = '_academy_world_map_prepared'
SOURCE_TAG = 'AcSource_0x01002510'


def import_artwork(source):
    source = Path(source).resolve()
    manifest = json.loads((source/'manifests/assets/academy-world-map.json').read_bytes())
    record = manifest.get('artwork')
    if not record:
        return None
    path = (source/record['relative_path']).resolve()
    if (manifest['target_models']!=['0x01002510'] or not path.is_relative_to(source/'source/assets/academy-world-map')
            or hashlib.sha256(path.read_bytes()).hexdigest()!=record['sha256']):
        raise ValueError('Map artwork hash/path mismatch')
    task = unreal.AssetImportTask()
    for key,value in dict(filename=str(path),destination_path=LOCAL,destination_name='T_MapArtworkR2',
            automated=True,replace_existing=True,save=False,factory=unreal.TextureFactory()).items():
        task.set_editor_property(key,value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(LOCAL+'/T_MapArtworkR2')
    if not isinstance(texture,unreal.Texture2D):
        raise RuntimeError('Cannot import selected map artwork')
    texture.set_editor_property('srgb',True)
    texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT)
    texture.set_editor_property('power_of_two_mode',unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    texture.set_editor_property('never_stream',False)
    return texture


def prepare(source):
    if preview.world():
        raise RuntimeError('Stop PIE before preparing the frame')
    source = Path(source).resolve()
    folder = source/'source/assets/academy-world-map'
    if 'reference' in [p.lower() for p in folder.parts]:
        raise ValueError('Use original authored frame source only')
    recipe = json.loads((folder/'academy-world-map.recipe.json').read_bytes())
    manifest = json.loads((source/'manifests/assets/academy-world-map.json').read_bytes())
    if (recipe['target_models']!=['0x01002510'] or manifest['target_models']!=['0x01002510']
            or manifest['provenance']!='ProjectAuthored'):
        raise ValueError('Unexpected frame identity')
    for record in [manifest['recipe'],manifest['shader'],*manifest['lods'],
            *([manifest['artwork']] if manifest.get('artwork') else [])]:
        path = (source/record['relative_path']).resolve()
        if (not path.is_relative_to(source) or 'reference' in [p.lower() for p in path.parts]
                or hashlib.sha256(path.read_bytes()).hexdigest()!=record['sha256']):
            raise ValueError('Frame payload hash/path mismatch')
    material = unreal.load_asset(LOCAL+'/M_WorldMapCandidate')
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            'M_WorldMapCandidate',LOCAL,unreal.Material,unreal.MaterialFactoryNew())
    build_material(material,folder/'frame.hlsl',recipe['material']['gold_linear'])
    levels,counts = [],[]
    for number,screen in enumerate((1,.35,.14,.05)):
        data = json.loads((source/'exports/academy-world-map'/('frame-lod'+str(number)+'.mesh.json')).read_bytes())
        level = unreal.AcPreviewMeshLod()
        for key,value in dict(vertices=[unreal.Vector(x*100,-y*100,z*100) for x,y,z in data['vertices']],
                triangles=[i for face in data['triangles'] for i in reversed(face)],
                colors=[unreal.LinearColor(*c) for c in data['colors']],
                u_vs=[unreal.Vector2D(u,1-v) for u,v in data['uvs']],screen_size=screen).items():
            level.set_editor_property(key,value)
        levels.append(level)
        counts.append(len(data['triangles']))
    mesh = unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(levels,material)
    if not mesh or [mesh.get_num_triangles(i) for i in range(4)]!=counts:
        raise RuntimeError('Frame preview topology differs')
    setattr(unreal,PREPARED,dict(mesh=mesh,material=material,source=str(source),counts=counts,
        authored_artwork=import_artwork(source)))
    print('FRAME_PREPARED',counts)


def apply(lod=-1):
    prepared = getattr(unreal,PREPARED,None)
    if not prepared:
        raise RuntimeError('Prepare the authored frame outside PIE first')
    sources = [component for actor in unreal.GameplayStatics.get_all_actors_of_class(preview.world(),unreal.Actor)
        for component in actor.get_components_by_class(unreal.StaticMeshComponent)
        if SOURCE_TAG in [str(t) for t in component.component_tags]]
    if len(sources)!=1:
        raise RuntimeError('Expected one native map source, got '+str(len(sources)))
    source = sources[0]
    authored = prepared.get('authored_artwork')
    artwork = authored or source.get_material(0).get_texture_parameter_value('BaseColor')
    if not isinstance(artwork,unreal.Texture2D):
        raise RuntimeError('Native map artwork is unavailable; retain original drawing')
    material = unreal.MaterialLibrary.create_dynamic_material_instance(source,prepared['material'])
    material.set_texture_parameter_value('MapArtwork',artwork)
    # Runtime texture upload and native surface shaders agree through this flag.
    material.set_scalar_parameter_value('MapVFlip',0 if authored else source.get_material(0).get_scalar_parameter_value('VFlip'))
    preview.apply(dict(component=source.get_path_name(),mesh=prepared['mesh'],materials={0:material},lod=lod))
    prepared['live_material'],prepared['live_artwork'] = material,artwork
    print('FRAME_APPLIED',json.dumps(dict(artwork=artwork.get_path_name(),session=preview.current().status())))


def verify():
    prepared = getattr(unreal,PREPARED)
    session = preview.current()
    status = session.status()
    assert status['ready_for_capture'] and len(status['bindings'])==1
    source = unreal.load_object(None,status['bindings'][0]['source'])
    native = source.get_material(0)
    actual = prepared['live_material']
    authored = prepared.get('authored_artwork')
    assert actual.get_texture_parameter_value('MapArtwork')==(authored or native.get_texture_parameter_value('BaseColor'))
    assert actual.get_scalar_parameter_value('MapVFlip')==(0 if authored else native.get_scalar_parameter_value('VFlip'))
    if authored:
        assert not authored.get_editor_property('never_stream')
        assert not authored.get_editor_property('global_force_mip_levels_to_be_resident')
        assert authored.get_editor_property('power_of_two_mode')==unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO
    assert source.get_collision_enabled()==unreal.CollisionEnabled.QUERY_ONLY
    assert source.get_editor_property('hidden_in_game')
    copies = [c for a in unreal.GameplayStatics.get_all_actors_of_class(preview.world(),unreal.Actor)
        if 'MattekarArtPreviewSession' in [str(t) for t in a.tags]
        for c in a.get_components_by_class(unreal.InstancedStaticMeshComponent)]
    assert len(copies)==1 and copies[0].static_mesh==prepared['mesh']
    assert copies[0].get_material(0)==actual
    assert copies[0].get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    native_transform = source.get_world_transform()
    drawn_transform = copies[0].get_instance_transform(0,world_space=True)
    assert drawn_transform.translation.distance(native_transform.translation)<.001
    assert drawn_transform.scale3d.distance(native_transform.scale3d)<.00001
    rotations = (drawn_transform.rotation,native_transform.rotation)
    assert abs(sum(getattr(rotations[0],axis)*getattr(rotations[1],axis) for axis in ('x','y','z','w')))>1-.000001
    assert not unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(actual)
    print('FRAME_LIVE_VERIFY_PASS',json.dumps(dict(artwork=prepared['live_artwork'].get_path_name(),
        vflip=actual.get_scalar_parameter_value('MapVFlip'),lod=status['lod'],counts=prepared['counts'])))


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=('prepare','apply','restore','status','coarse','verify','artwork'))
    parser.add_argument('source',nargs='?')
    args = parser.parse_args()
    if args.action=='prepare':
        prepare(args.source)
    elif args.action=='artwork':
        prepared = getattr(unreal,PREPARED)
        prepared['authored_artwork'] = import_artwork(args.source)
        previous = getattr(unreal,preview.STATE,None)
        if previous:
            previous.restore()
        apply()
    elif args.action in ('apply','coarse'):
        previous = getattr(unreal,preview.STATE,None)
        if previous:
            previous.restore()
        apply(3 if args.action=='coarse' else -1)
    elif args.action=='restore':
        preview.current().restore()
    elif args.action=='verify':
        verify()
    else:
        print(json.dumps(preview.current().status()))
