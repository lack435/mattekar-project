"""Bounded, reversible ochre-rug audition using the shared art preview owner."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
import art_preview_session as preview
from academy_rug_material import build as build_material

LOCAL = '/Game/_LocalArtAuditions/AcademyOchreRug'
PREPARED = '_academy_rug_prepared'
SOURCE_TAG = 'AcSource_0x02000FFD'


def prepare(source):
    if preview.world():
        raise RuntimeError('Stop PIE before preparing the rug')
    source = Path(source).resolve()
    folder = source/'source/assets/academy-ochre-rug'
    if 'reference' in [p.lower() for p in folder.parts]:
        raise ValueError('Use authored source only')
    recipe = json.loads((folder/'academy-ochre-rug.recipe.json').read_bytes())
    manifest = json.loads((source/'manifests/assets/academy-ochre-rug.json').read_bytes())
    if manifest['target_setups']!=['0x02000FFD'] or manifest['provenance']!='ProjectAuthored':
        raise ValueError('Unexpected authored rug identity')
    for record in [manifest['recipe'],manifest['shader'],*manifest['textures'].values(),*manifest['lods']]:
        path = (source/record['relative_path']).resolve()
        if (not path.is_relative_to(source) or 'reference' in [p.lower() for p in path.parts]
                or hashlib.sha256(path.read_bytes()).hexdigest()!=record['sha256']):
            raise ValueError('Rug payload hash/path mismatch')
    textures = {}
    for kind in ('Albedo','Normal','Roughness'):
        task = unreal.AssetImportTask()
        for key,value in dict(filename=str(folder/('rug-'+kind.lower()+'.png')),destination_path=LOCAL,
                destination_name='T_Rug'+kind,automated=True,replace_existing=True,save=False,
                factory=unreal.TextureFactory()).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(LOCAL+'/T_Rug'+kind)
        if not texture:
            raise RuntimeError('Rug texture import failed: '+kind)
        texture.set_editor_property('srgb',kind=='Albedo')
        texture.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
        texture.set_editor_property('never_stream',False)
        texture.set_editor_property('compression_settings',{'Albedo':unreal.TextureCompressionSettings.TC_DEFAULT,
            'Normal':unreal.TextureCompressionSettings.TC_NORMALMAP,
            'Roughness':unreal.TextureCompressionSettings.TC_MASKS}[kind])
        textures[kind] = texture
    material = unreal.load_asset(LOCAL+'/M_RugCandidate')
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            'M_RugCandidate',LOCAL,unreal.Material,unreal.MaterialFactoryNew())
    build_material(material,textures,folder/'weave.hlsl',recipe['base_color_gain'],
        recipe['tint_linear'],recipe['desaturation'])
    levels,counts = [],[]
    # Temporary inspection thresholds; saved promotion derives the final policy.
    for number,screen in enumerate((1,.30,.12,.04)):
        data = json.loads((source/'exports/academy-ochre-rug'/('rug-lod'+str(number)+'.mesh.json')).read_bytes())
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
        raise RuntimeError('Rug preview topology differs')
    setattr(unreal,PREPARED,dict(mesh=mesh,material=material,textures=textures,source=str(source),counts=counts))
    print('RUG_PREPARED',counts)


def apply(lod=-1):
    prepared = getattr(unreal,PREPARED,None)
    if not prepared:
        raise RuntimeError('Prepare the authored rug outside PIE first')
    world = preview.world()
    sources = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        components = actor.get_components_by_class(unreal.StaticMeshComponent)
        native = [c for c in components if SOURCE_TAG in [str(t) for t in c.component_tags]]
        for source in native:
            # FurnishedChamber owns a lifted drawing copy. Audition that copy,
            # retaining the hidden native source and its collision exactly.
            drawn = [c for c in components if c.static_mesh==source.static_mesh and c.is_visible()
                and not c.get_editor_property('hidden_in_game')]
            sources.extend(drawn)
    if len(sources)!=1:
        raise RuntimeError('Expected one visible native rug copy, got '+str(len(sources)))
    preview.apply(dict(component=sources[0].get_path_name(),mesh=prepared['mesh'],lod=lod))
    print('RUG_APPLIED',json.dumps(preview.current().status()))


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=('prepare','apply','restore','status','coarse'))
    parser.add_argument('source',nargs='?')
    args = parser.parse_args()
    if args.action=='prepare':
        prepare(args.source)
    elif args.action in ('apply','coarse'):
        previous = getattr(unreal,preview.STATE,None)
        if previous:
            previous.restore()
        apply(3 if args.action=='coarse' else -1)
    elif args.action=='restore':
        preview.current().restore()
    else:
        print(json.dumps(preview.current().status()))
