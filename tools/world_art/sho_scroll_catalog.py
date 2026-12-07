"""Accepted Sho wall-scroll mounts with paintings supplied by native surfaces."""
import hashlib
import json
import math
from pathlib import Path
from tools.rendition import catalog_v1 as catalog

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/Sho/WallScrolls'
ASSET_ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/WallScrolls'
MATERIAL_PATH=ASSET_ROOT+'/M_WallScroll'
TEXTURES={'Wood':'/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/T_bench_wood_base',
          'Backing':ASSET_ROOT+'/T_Parchment','Response':ASSET_ROOT+'/T_ParchmentResponse'}
MESHES={key:ASSET_ROOT+'/SM_'+name for key,name in [
    ('falling-leaves','FallingLeaves'),('falling-leaves-resting','FallingLeavesResting'),
    ('bending-willow','BendingWillow'),('bending-willow-resting','BendingWillowResting')]}
ROUTES={0x01000E9F:('falling-leaves',0x08000223),0x01000EB7:('falling-leaves',0x08000223),
        0x02000E87:('falling-leaves-resting',0x08000223),
        0x01000EB9:('bending-willow',0x08000228),0x01000EB8:('bending-willow',0x08000228),
        0x02000E88:('bending-willow-resting',0x08000228)}


def validate_source(source=SOURCE):
    source=Path(source)
    payload=json.loads((source/'payload.json').read_bytes())
    files={key+'.mesh.json' for key in MESHES}|{'scroll.hlsl','parchment-base.png','parchment-response.png'}
    bindings={int(row['native_identity'],16):(row['mesh'],int(row['painting_surface'],16)) for row in payload.get('bindings',[])}
    if (payload.get('schema')!='mattekar.sho-wall-scrolls.v1' or payload.get('spdx_license')!='MIT'
            or payload.get('provenance')!='ProjectAuthored' or payload.get('generated_collision')!='None'
            or payload.get('painting_binding')!='NativeSurfaceBaseColor' or bindings!=ROUTES
            or len(payload['bindings'])!=len(ROUTES) or set(payload.get('files',{}))!=files
            or payload.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or payload.get('triangles')!=[2840,760,316] or payload.get('screen_sizes')!=[1,.30,.10]):
        raise ValueError('Invalid wall-scroll identity, native painting binding or payload boundary')
    for name,digest in payload['files'].items():
        if hashlib.sha256((source/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Wall-scroll payload hash mismatch: '+name)
    meshes={}
    for key in MESHES:
        data=json.loads((source/(key+'.mesh.json')).read_bytes())
        identities={identity for identity,(mesh,_) in ROUTES.items() if mesh==key}
        if (int(data['source_id'],16) not in identities or data.get('screen_sizes')!=payload['screen_sizes']
                or data.get('coordinate_system')!=payload['coordinate_system'] or len(data.get('lods',[]))!=3):
            raise ValueError('Invalid wall-scroll mesh identity/LODs')
        for geometry,expected in zip(data['lods'],payload['triangles'],strict=True):
            vertices,indices=geometry['vertices'],geometry['triangles']
            if (not vertices or len(vertices)>10000 or len(indices)!=expected*3
                    or any(type(i)!=int or not 0<=i<len(vertices) for i in indices)):
                raise ValueError('Invalid wall-scroll topology')
            for channel,width in [('vertices',3),('uvs',2),('colors',4)]:
                if len(geometry[channel])!=len(vertices) or any(len(row)!=width or not all(math.isfinite(v) for v in row) for row in geometry[channel]):
                    raise ValueError('Invalid wall-scroll channel: '+channel)
            low=[min(p[axis] for p in vertices) for axis in range(3)]
            high=[max(p[axis] for p in vertices) for axis in range(3)]
            bounds=([-37.5,-95.563,-.85],[37.5,100.5625,6.65]) if key.endswith('-resting') else ([-37.5,-3.75,-.5625],[37.5,3.75,195.563])
            if any(abs(a-b)>.001 for a,b in zip(low+high,bounds[0]+bounds[1],strict=True)):
                raise ValueError('Wall-scroll native pose/envelope changed')
            volume=0
            for start in range(0,len(indices),3):
                a,b,c=[vertices[i] for i in indices[start:start+3]]
                u,v=[b[i]-a[i] for i in range(3)],[c[i]-a[i] for i in range(3)]
                cross=[u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]]
                if sum(value*value for value in cross)<1e-12:
                    raise ValueError('Degenerate wall-scroll triangle')
                volume+=sum(a[i]*cross[i] for i in range(3))/6
            if volume>=0:
                raise ValueError('Wall scroll requires clockwise front faces')
        meshes[key]=data
    return payload,meshes


def build_specs():
    payload,_=validate_source()
    digest=hashlib.sha256(json.dumps(payload,sort_keys=True,separators=(',',':')).encode('ascii')).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,catalog.AssetIdentity.project_slug(slug))
    records,bundles=[],[]
    for identity,(key,_) in ROUTES.items():
        record=catalog.RecordSpec(payload_key=project('sho-scroll-'+key+'-payload'),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,catalog.AssetIdentity.did32(identity)),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(MESHES[key]+'.'+MESHES[key].rsplit('/',1)[1],),
            bundle_key=project('sho-scroll-for-%08x'%identity),source_hash=digest,authoring_hash=digest,
            recipe_id='mattekar-sho-wall-scrolls-v1',recipe_revision=1,
            provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,license_id='MIT',
            relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,family_mask=1<<int(record.family),
            members=(catalog.BundleMemberSpec(record.core_id()),),recipe_id=record.recipe_id,recipe_revision=1))
    return tuple(records),tuple(bundles)
