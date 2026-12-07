"""Route native scenery boulders to their accepted saved cave-kit meshes."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9'
MESH_PATH='/Game/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9/SM_Boulder.SM_Boulder'
LARGE_SOURCE=SOURCE.parents[1]/'GrayBoulders'
LARGE_MESH_PATH=MESH_PATH.rsplit('/',1)[0]+'/SM_Boulder6CF.SM_Boulder6CF'
MATERIAL_PATH=MESH_PATH.rsplit('/',1)[0]+'/M_Exterior.M_Exterior'
ROUTES={0x020005C9:MESH_PATH,0x01000A7E:MESH_PATH,
        0x020006CF:LARGE_MESH_PATH,0x0100063D:LARGE_MESH_PATH}
IDENTITIES=tuple(ROUTES)


def validate_source(source=SOURCE):
    metadata=json.loads((source/'provenance.json').read_bytes())
    files={'cave.mesh.json','exterior.hlsl','interior.hlsl','native-cut.hlsl','rock-source-v1.png'}
    if (metadata.get('schema')!='mattekar.gharundim-cave.v1' or metadata.get('spdx_license')!='MIT'
            or set(metadata.get('files',{}))!=files):
        raise ValueError('Invalid cave boulder payload identity/license/files')
    for name,digest in metadata['files'].items():
        if hashlib.sha256((source/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Cave boulder payload hash mismatch: '+name)
    # Bind the complete existing source payload without changing its files or
    # making the generated catalog depend on provenance JSON line endings.
    return hashlib.sha256(json.dumps(metadata['files'],sort_keys=True,separators=(',',':')).encode('ascii')).digest()


def validate_large_source(source=LARGE_SOURCE):
    source=Path(source)
    payload=json.loads((source/'payload.json').read_bytes())
    if (payload.get('schema')!='mattekar.large-gray-boulder.v1' or payload.get('spdx_license')!='MIT'
            or payload.get('provenance')!='ProjectAuthored' or payload.get('material')!=MATERIAL_PATH
            or payload.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or payload.get('routes')!=['020006CF','0100063D']
            or payload.get('screen_sizes')!=[1,.35,.12]
            or payload.get('maximum_horizontal_radius_cm')!=140
            or set(payload.get('files',{}))!={'boulder-6cf.mesh.json'}):
        raise ValueError('Invalid large boulder identity/license/routes/material')
    data=(source/'boulder-6cf.mesh.json').read_bytes()
    if hashlib.sha256(data).hexdigest()!=payload['files']['boulder-6cf.mesh.json']:
        raise ValueError('Large boulder payload hash mismatch')
    levels=json.loads(data)['lods']
    counts=payload.get('triangles',[])
    if (len(levels)!=3 or len(counts)!=3 or not all(0<n<=10000 for n in counts)
            or any(a<=b for a,b in zip(counts,counts[1:]))):
        raise ValueError('Invalid large boulder LOD chain')
    for level,count in zip(levels,counts):
        vertices,indices=level['vertices'],level['triangles']
        if len(indices)!=count*3 or not vertices or any(type(i)!=int or not 0<=i<len(vertices) for i in indices):
            raise ValueError('Invalid large boulder topology')
        for name,width in (('vertices',3),('colors',4),('uvs',2)):
            if (len(level[name])!=len(vertices) or any(len(row)!=width or
                    any(not math.isfinite(value) for value in row) for row in level[name])):
                raise ValueError('Invalid large boulder vertex channel')
        if max(math.hypot(x,y) for x,y,z in vertices)>=140:
            raise ValueError('Large boulder exceeds collision footprint')
        if abs(min(v[2] for v in vertices)+9)>.001 or abs(max(v[2] for v in vertices)-360)>.001:
            raise ValueError('Large boulder lost grounding or crown height')
    return payload


def build_specs():
    original_digest=validate_source()
    large=validate_large_source()
    large_digest=bytes.fromhex(large['files']['boulder-6cf.mesh.json'])
    records,bundles=[],[]
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    for identity,path in ROUTES.items():
        boulder='cave-boulder' if path==MESH_PATH else 'large-gray-boulder'
        digest=original_digest if path==MESH_PATH else large_digest
        kind=catalog.AssetKind.GFX_OBJ if identity>>24==1 else catalog.AssetKind.SETUP
        record=catalog.RecordSpec(payload_key=project(boulder+'-payload'),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,kind,catalog.AssetIdentity.did32(identity)),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(path,),
            bundle_key=project(boulder+'-for-'+format(identity,'08x')),source_hash=digest,authoring_hash=digest,
            recipe_id='mattekar-'+boulder+'-v1',recipe_revision=1,provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
            license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
            family_mask=1<<int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=record.recipe_id,recipe_revision=1))
    return tuple(records),tuple(bundles)
