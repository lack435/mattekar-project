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
ROUTES = {'020003E3':'Rocks/SM_DarkMound','020003F7':'Plants/SM_SparseStalk',
          '02001292':'Plants/SM_UprightTuft','020007A6':'Plants/SM_YellowGroundcover'}
SOURCE_HASHES = {
    '020003E3':'5447e96051d64c029d120d70a6cbe30181d5482b5b8192f673cef6c9a07d8485',
    '020003F7':'a3ec7dccbcbdcfa7aecfef0507fcab092c2566210be71ec6985b9f2bad487590',
    '02001292':'6c3599ad05b30776385712492c34e5d8f703fea3ad1f2b14682c127585f6224a',
    '020007A6':'cd88304adb622b5f06054e488b0626d8b70f602adc9f44bcdbe49dc66a80f43d',
}
COLLISION = {setup:({'sphere_center_cm':[0,0,110],'sphere_radius_cm':110}
                    if setup=='020003F7' else {}) for setup in ROUTES}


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
        if (len(screens)!=4 or len(counts)!=4 or not all(math.isfinite(v) and 0<v<=1 for v in screens)
                or any(a<=b for a,b in zip(screens,screens[1:]))
                or not 0<counts[-1]<=640 or counts[0]>12000
                or any(type(v)!=int or v<=0 for v in counts)
                or any(a<=b for a,b in zip(counts,counts[1:]))):
            raise ValueError('Invalid cloud LOD budget')
        expected = {'lod'+str(i)+'.glb' for i in range(4)}
        expected |= ({'mound_'+c+'.png' for c in ('base','rough','normal')} if setup=='020003E3'
                     else {'lod'+str(i)+'_'+c+'.png' for i in range(4) for c in ('base','rough','normal')})
        if set(record['files'])!=expected:
            raise ValueError('Incomplete cloud runtime payload')
        for name,digest in record['files'].items():
            path = source/setup/name
            if hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
                raise ValueError('Cloud payload hash mismatch: '+setup+'/'+name)
        for level in range(4):
            validate_lod(source/setup/('lod'+str(level)+'.glb'),record,level)
    return payload


def mesh_path(setup):
    path = ASSET_ROOT+'/'+ROUTES[setup]
    return path+'.'+path.rsplit('/',1)[1]


def build_specs():
    payload = validate_source()
    digest = hashlib.sha256((SOURCE/'payload.json').read_bytes()).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    records,bundles = [],[]
    for setup in payload['routes']:
        record = catalog.RecordSpec(payload_key=project('cloud-scenery-'+setup.lower()),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,
                                       catalog.AssetIdentity.did32(int(setup,16))),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(mesh_path(setup),),
            bundle_key=project('cloud-scenery-for-'+setup.lower()),source_hash=digest,authoring_hash=digest,
            recipe_id=RECIPE,recipe_revision=1,provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
            license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
            family_mask=1<<int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE,recipe_revision=1))
    return tuple(records),tuple(bundles)
