"""Approved cloud scenery: bounded payload intake and exact native setup routes."""
import hashlib
import json
import math
from pathlib import Path
import struct

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/CloudScenery'
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/CloudScenery'
RECIPE = 'mattekar-cloud-scenery-v1'
GARDEN = {'02000214':'Plants/SM_BroadPalm','02000C85':'Plants/SM_Sunflower',
          '02001964':'Plants/SM_PinkLotus','02000F76':'Plants/SM_DryGrain',
          '010012B1':'Plants/SM_BareTree'}
SILVER = '020013D2'
MOSS_BLOOMS = {'02000A37':'Plants/SM_MossAmber','02000B2D':'Plants/SM_MossPink',
               '02000B2E':'Plants/SM_MossPurple','02000B2F':'Plants/SM_MossVermilion'}
LARGE_FANS = {
    '020014AF':'Plants/SM_CoralRosette','020014B0':'Plants/SM_MintRosette',
    '020014B1':'Plants/SM_TurquoiseRosette','020014A5':'Plants/SM_CoralCrown',
    '020014A7':'Plants/SM_MintCrown','020014A8':'Plants/SM_TurquoiseCrown',
}
SPOTTED_BUDS = {
    '020014AA':'Plants/SM_CoralBud','020014A9':'Plants/SM_MintBud','020014AB':'Plants/SM_TurquoiseBud',
    '020014AE':'Plants/SM_TurquoiseWedge','020017E8':'Plants/SM_JadeFin',
    '020017EC':'Plants/SM_TurquoiseShoreBud','020017ED':'Plants/SM_CoralShoreBud',
    '01003C05':'Plants/SM_SeaWedge','01003C0A':'Plants/SM_SeaBud','01003C0B':'Plants/SM_SeaFork',
    '01003C0C':'Plants/SM_SeaFin','01003C0D':'Plants/SM_SeaDrop',
}
SPOTTED_FANS = {**LARGE_FANS,**SPOTTED_BUDS}
FLOWER_STALKS = {
    '02000E8F':'Plants/SM_IceFlower',
    # The setup translates its part 3 cm along local Y. Keep both origins.
    '020003F9':'Plants/SM_YellowWallVine','0100113C':'Plants/SM_YellowWallVinePart',
}
MARSH_SNAGS = {
    '020010C7':'Plants/SM_LowWeepingSnag','020010CD':'Plants/SM_WeepingSnag',
    '020010C5':'Plants/SM_GiantMarshSnag',
}
MARSH_PARASOLS = {
    '020010C9':'Plants/SM_MarshParasol','020010CF':'Plants/SM_LowMarshParasol',
    '020010C8':'Plants/SM_MarshSpire','020010CE':'Plants/SM_BentMarshSpire',
}
MARSH_RUSHES = {
    '020010CC':'Plants/SM_CrimsonRush','020010C6':'Plants/SM_DryRush',
    '020010D0':'Plants/SM_DryRushPatch','020010C4':'Plants/SM_DryCattails',
    '020010CB':'Plants/SM_MarshCycad','0100104E':'Plants/SM_SeaCattails',
}
ROUTES = {'020003E3':'Rocks/SM_DarkMound','020003F7':'Plants/SM_SparseStalk',
          '02001292':'Plants/SM_UprightTuft','020007A6':'Plants/SM_YellowGroundcover',
          '020007A5':'Plants/SM_OrangeGroundcover',**MOSS_BLOOMS,**SPOTTED_FANS,**MARSH_RUSHES,
          **MARSH_PARASOLS,**MARSH_SNAGS,**FLOWER_STALKS,**GARDEN,SILVER:'Plants/SM_MossSilver'}
SOURCE_HASHES = {
    **dict.fromkeys([*GARDEN,SILVER],'42dee69bf5bac3014e633e79df06b04a741a2f86fac4264728a78d6497a214af'),
    **dict.fromkeys(FLOWER_STALKS,'f29f8afabaca9b8269d700f42014fea2e93eb404afc1f5667a67ebaf109179f4'),
    **dict.fromkeys(MARSH_SNAGS,'508d5ff15a297b15e2b89d6abb06d971e87848f7c76657d843093d4d7547d8ec'),
    **dict.fromkeys(MARSH_PARASOLS,'187b355a14111e2096f5e9d21e730080947246ae118643dccc61a8debda69123'),
    **dict.fromkeys(SPOTTED_FANS,'37379ee87978ffa5f16d60380072cb1060b571ebb63176337b21d683445cc50d'),
    **dict.fromkeys(MARSH_RUSHES,'5b0c505db8c8d667b59d0f1d5f6fb159b317719d92e76038ccbf213aae91cf0a'),
    **dict.fromkeys(MOSS_BLOOMS,'7b1f14acf1ab7c84c9dfafb68086315beeeb093d93b20e473c2656140bf72f7d'),
    '020007A5':'b00587175c72a80eade7f187cdbfba2a37716567e05bb0586a8435e38cede2c7',
    '020003E3':'5447e96051d64c029d120d70a6cbe30181d5482b5b8192f673cef6c9a07d8485',
    '020003F7':'a3ec7dccbcbdcfa7aecfef0507fcab092c2566210be71ec6985b9f2bad487590',
    '02001292':'6c3599ad05b30776385712492c34e5d8f703fea3ad1f2b14682c127585f6224a',
    '020007A6':'cd88304adb622b5f06054e488b0626d8b70f602adc9f44bcdbe49dc66a80f43d',
}
# Exact geometry aliases of a route (the scenery audit's same-geometry-same-texture fits): they reuse
# its payload under their own bundle and keep their own native collision and scripts (0x02001A22 runs
# its default script). 0x01001085 is a bare GfxObj placement of the dark mound.
ALIASES = {0x02001A22:'020003E3',0x01001085:'020003E3',
           0x010032CD:'020010CC',0x010032C9:'020010C4',
           0x02000ACA:'02000B2E',0x02000ACB:'02000B2D',0x02000ACC:'02000B2F'}
COLLISION = {setup:({'sphere_center_cm':[0,0,110],'sphere_radius_cm':110}
                    if setup=='020003F7' else {}) for setup in ROUTES}
for setup in MOSS_BLOOMS:
    COLLISION[setup] = {'capsule_radius_cm':24.8001,'capsule_height_cm':102.4}
COLLISION['020010C7'] = {'capsule_radius_cm':75.1,'capsule_height_cm':954.8}
COLLISION['020010CD'] = {'capsule_radius_cm':75.1,'capsule_height_cm':877.6}
COLLISION['020010C5'] = {'capsule_radius_cm':212.1,'capsule_height_cm':1711.0}
COLLISION['02000E8F'] = {'sphere_center_cm':[0,0,14.5],'sphere_radius_cm':14.6}
COLLISION['02000C85'] = COLLISION['02000E8F']
COLLISION['02000214'] = {'capsule_radius_cm':110.9,'capsule_height_cm':777,'capsule_base_cm':-5}
COLLISION[SILVER] = {'sphere_center_cm':[0,0,50],'sphere_radius_cm':50}
for setup in ('020014A5','020014A7','020014A8'):
    COLLISION[setup] = {'capsule_radius_cm':363.9,'capsule_height_cm':4093.2,'capsule_base_cm':-619.614}
for setup in ('020014AA','020014A9','020014AB','020017EC','020017ED'):
    radius = 68.5 if setup.startswith('020017') else 16.1
    COLLISION[setup] = {'sphere_center_cm':[0,0,radius],'sphere_radius_cm':radius}
# Native local coordinates converted to UE centimetres, including reflected Y.
COLLISION['020014AE'] = {'sphere_centers_cm':[[-4.48011,21.6925,23.6],[-4.48011,-7.7313,23.6]],
                         'sphere_radius_cm':23.6}
COLLISION['020017E8'] = {'capsule_radius_cm':108.9,'capsule_height_cm':421.6,
                         'capsule_offsets_y_cm':[-88.8324,88.583]}


def asset_root(setup):
    if setup in FLOWER_STALKS:
        return '/Game/Mattekar/Rendition/WorldArt/FlowerStalks'
    if setup in MARSH_SNAGS:
        return '/Game/Mattekar/Rendition/WorldArt/MarshSnags'
    if setup in MARSH_PARASOLS:
        return '/Game/Mattekar/Rendition/WorldArt/MarshParasols'
    if setup in MARSH_RUSHES:
        return '/Game/Mattekar/Rendition/WorldArt/MarshRushes'
    if setup in SPOTTED_FANS:
        return '/Game/Mattekar/Rendition/WorldArt/SpottedFans'
    return '/Game/Mattekar/Rendition/WorldArt/MossBlooms' if setup in MOSS_BLOOMS or setup==SILVER else ASSET_ROOT


def atlas_count(setup):
    return 1 if (setup in SPOTTED_FANS or setup in MOSS_BLOOMS or setup in MARSH_RUSHES
                 or setup in MARSH_PARASOLS or setup in MARSH_SNAGS or setup in FLOWER_STALKS
                 or setup in GARDEN or setup in ('020003E3','020007A5',SILVER)) else 4


def atlas_owner(setup,channel):
    if setup in FLOWER_STALKS:
        return '02000E8F'
    if setup in MARSH_SNAGS:
        return '020010C7'
    if setup in MARSH_PARASOLS:
        return '020010C9'
    if setup in MARSH_RUSHES:
        return '020010CC'
    # The silver garden cultivar retains its original shape and object-space normals.
    return '02000B2E' if setup in MOSS_BLOOMS and channel!='base' else setup


def glb_document(path):
    data = path.read_bytes()
    if len(data)<28 or struct.unpack_from('<III',data)!=(0x46546C67,2,len(data)):
        raise ValueError('Invalid cloud GLB header')
    size,kind = struct.unpack_from('<II',data,12)
    if kind!=0x4E4F534A or size>len(data)-20:
        raise ValueError('Invalid cloud GLB document')
    return json.loads(data[20:20+size])


def validate_lod(path,record,level):
    document = glb_document(path)
    if (len(document['meshes'])!=1 or len(document['nodes'])!=1
            or any(k in document['nodes'][0] for k in ('matrix','translation','rotation','scale'))
            or 'uri' in document['buffers'][0] or document.get('images') or document.get('materials')):
        raise ValueError('Cloud GLB must contain one setup-space mesh and no preview materials')
    primitives = document['meshes'][0]['primitives']
    if len(primitives)!=1 or primitives[0].get('mode',4)!=4:
        raise ValueError('Cloud GLB must contain one triangle section')
    primitive = primitives[0]
    accessors = document['accessors']
    attributes = primitive['attributes']
    wanted = {'POSITION','NORMAL','TEXCOORD_0','COLOR_0'}
    if record['setup_id']!='020003E3':
        wanted |= {'TEXCOORD_1','TEXCOORD_2'}
    if set(attributes)!=wanted:
        raise ValueError('Cloud GLB lost required vertex attributes')
    points = accessors[attributes['POSITION']]
    count = points['count']
    if (not 0<count<=30000 or accessors[primitive['indices']]['count']!=record['triangles'][level]*3
            or any(accessors[index]['count']!=count for index in attributes.values())
            or any(accessors[attributes[name]]['componentType']!=5126 for name in wanted-{'COLOR_0'})
            or accessors[attributes['COLOR_0']]['type']!='VEC4'):
        raise ValueError('Invalid cloud topology or motion channels')
    lo,hi = record['source_bounds_m']
    expected = ([lo[0],lo[2],-hi[1]],[hi[0],hi[2],-lo[1]])
    if any(not math.isfinite(v) or abs(v-e)>.00002 for key,row in zip(('min','max'),expected)
           for v,e in zip(points[key],row)):
        raise ValueError('Cloud native envelope changed')


def validate_source(source=SOURCE):
    source = Path(source).resolve()
    payload = json.loads((source/'payload.json').read_bytes())
    if (payload.get('schema')!='mattekar.cloud-scenery.v1' or payload.get('routes')!=ROUTES
            or payload.get('provenance')!='ProjectAuthored' or payload.get('spdx_license')!='MIT'
            or set(payload.get('assets',{}))!=set(ROUTES)):
        raise ValueError('Invalid cloud identity/license/routes')
    for setup,record in payload['assets'].items():
        if (record['setup_id']!=setup or record['source_sha256']!=SOURCE_HASHES[setup]
                or record['collision']!=COLLISION[setup]):
            raise ValueError('Wrong approved cloud source/version or collision contract')
        if setup!='020003E3':
            angle = record['max_angle_radians']+record.get('body_contact_max_angle_radians',0)
            radius = record['maximum_leaf_radius_m']
            displacement = 200*radius*math.sin(min(math.pi,angle)/2)
            if (not all(math.isfinite(v) for v in (angle,radius,displacement)) or radius<=0
                    or angle<=0 or record['maximum_local_displacement_cm']<displacement):
                raise ValueError('Cloud motion bounds do not contain the supported deformation')
        screens,counts = record['screen_sizes'],record['triangles']
        # Keep the separated, opaque strands of the three marsh crowns through
        # the last swap. Smaller plants retain their existing budgets.
        first_limit,last_limit = (24000,2200) if setup in MARSH_SNAGS or setup=='010012B1' else (12000,640)
        if (len(screens)!=4 or len(counts)!=4 or not all(math.isfinite(v) and 0<v<=1 for v in screens)
                or any(a<=b for a,b in zip(screens,screens[1:]))
                or not 0<counts[-1]<=last_limit or counts[0]>first_limit
                or any(type(v)!=int or v<=0 for v in counts)
                or any(a<=b for a,b in zip(counts,counts[1:]))):
            raise ValueError('Invalid cloud LOD budget')
        expected = {'lod'+str(i)+'.glb' for i in range(4)}
        expected |= ({'mound_'+c+'.png' for c in ('base','rough','normal')} if setup=='020003E3'
                     else {'lod'+str(i)+'_'+c+'.png' for i in range(atlas_count(setup))
                           for c in ('base','rough','normal')})
        if set(record['files'])!=expected:
            raise ValueError('Incomplete cloud runtime payload')
        for channel in ('base','rough','normal'):
            owner = atlas_owner(setup,channel)
            name = 'lod0_'+channel+'.png'
            if owner!=setup and record['files'][name]!=payload['assets'][owner]['files'][name]:
                raise ValueError('Shared cloud atlas differs from its owner: '+setup+'/'+name)
        for name,digest in record['files'].items():
            path = source/setup/name
            if hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
                raise ValueError('Cloud payload hash mismatch: '+setup+'/'+name)
        for level in range(4):
            validate_lod(source/setup/('lod'+str(level)+'.glb'),record,level)
    return payload


def mesh_path(setup):
    path = asset_root(setup)+'/'+ROUTES[setup]
    return path+'.'+path.rsplit('/',1)[1]


def build_specs():
    payload = validate_source()
    digest = hashlib.sha256((SOURCE/'payload.json').read_bytes()).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    records,bundles = [],[]
    routes = [(int(setup,16),setup) for setup in payload['routes']]
    routes += sorted(ALIASES.items())
    for model,setup in routes:
        kind = catalog.AssetKind.GFX_OBJ if model>>24==1 else catalog.AssetKind.SETUP
        record = catalog.RecordSpec(payload_key=project('cloud-scenery-'+setup.lower()),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,kind,catalog.AssetIdentity.did32(model)),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(mesh_path(setup),),
            bundle_key=project(f'cloud-scenery-for-{model:08x}'),source_hash=digest,authoring_hash=digest,
            recipe_id=RECIPE,recipe_revision=1,provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
            license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
            family_mask=1<<int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE,recipe_revision=1))
    return tuple(records),tuple(bundles)
