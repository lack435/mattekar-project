"""Approved cobalt mineral family, public source boundary and native setup routes."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog
from tools.world_art.volcanic_vent_catalog import content_digest

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/CobaltCrystals'
ROOT='/Game/Mattekar/Rendition/WorldArt/CobaltCrystals'
RECIPE='mattekar-cobalt-crystals-v1'
CORES={'02000442':'crystal-short-single','02000440':'crystal-medium-single',
       '0200043F':'crystal-tall-single','02000241':'crystal-four-cluster',
       '02000441':'crystal-crown-cluster','02000443':'crystal-wide-cluster'}
ALIASES={'020008F3':'02000241','020008F4':'02000441','020008F5':'02000442',
         '020008F6':'02000440','020008F7':'0200043F','020008F8':'02000443'}
ROUTES={**CORES,**{alias:CORES[parent] for alias,parent in ALIASES.items()}}
# Native identities that pose an approved shape at another origin: the 0100414C-01004151
# direct GfxObjs (outdoor statics, landblocks 4730/4830) hang each part below an origin near
# its tip, and 020009E2 is the wide setup whose Resting frame (z 1.608, the frame statics use)
# lifts the part 0.625 m above 02000443's only frame. Each is an exact translation of the
# core setup's posed part, so the authored mesh is imported again with this offset (AC
# metres, setup/GfxObj local axes) and no native geometry is read.
ORIGIN_VARIANTS={'020009E2':('crystal-wide-cluster',(0,0,.625)),
    '0100414C':('crystal-four-cluster',(0,.1,-1)),'0100414D':('crystal-crown-cluster',(-.095,0,-1.7825)),
    '0100414E':('crystal-wide-cluster',(-.095,0,-2.4825)),'0100414F':('crystal-medium-single',(-.235,-.1875,-.7025)),
    '01004150':('crystal-short-single',(.075,-.0475,-.5075)),'01004151':('crystal-tall-single',(0,.05,-1))}
ATTRIBUTES=dict(color_r='GrowthFraction',color_g='FacetVariation',color_b='MineralPhase',color_a='One',uv0='SurfaceUV')


def mesh_path(name):return f'{ROOT}/{name}/StaticMeshes/{name}.{name}'


def variant_root(identity):return f'{ROOT}/OriginVariants/{identity}'


def variant_mesh_path(identity):
    name=ORIGIN_VARIANTS[identity][0];return f'{variant_root(identity)}/{name}/StaticMeshes/{name}.{name}'


def unreal_offset_cm(offset):
    """AC right-handed Z-up metres -> UE left-handed Z-up centimetres."""
    x,y,z=offset;return (x*100,-y*100,z*100)


def validate_source(source=SOURCE):
    source=Path(source).resolve();record=json.loads((source/'payload.json').read_bytes())
    if (record.get('schema')!='mattekar.cobalt-crystals.v1' or record.get('asset_id')!='cobalt-crystal-family'
            or record.get('provenance')!='ProjectAuthored' or record.get('spdx_license')!='MIT'
            or record.get('generated_collision')!='None' or record.get('collision_policy')!='RetainRetailPlacementAndCollision'
            or record.get('units')!='meters' or record.get('coordinate_system')!='BlenderZUpRightHanded'
            or record.get('rotation_correction_degrees')!=0 or record.get('routes')!=ROUTES
            or set(record.get('assets',{}))!=set(CORES.values()) or record.get('attributes')!=ATTRIBUTES):
        raise ValueError('Invalid crystal identity, native frame or collision contract')
    expected={name+('-lod'+str(level) if level else '')+'.glb' for name in CORES.values() for level in range(4)}
    expected.update(('mineral-interior-source.png','mineral-refinement.hlsl'))
    if set(record.get('files',{}))!=expected:raise ValueError('Incomplete crystal payload')
    for name,digest in record['files'].items():
        if content_digest(source/name)!=digest:raise ValueError('Crystal source hash mismatch: '+name)
    screens=record.get('screen_sizes',[])
    if (len(screens)!=4 or any(not math.isfinite(v) or not 0<v<=1 for v in screens)
            or any(a<=b for a,b in zip(screens,screens[1:]))):raise ValueError('Invalid crystal LOD screen sizes')
    for identity,name in CORES.items():
        asset=record['assets'][name];lods=asset['lods']
        if asset['core_setup']!=identity or len(lods)!=4:raise ValueError('Invalid crystal form')
        bounds=asset['bounds_m']
        if (len(bounds)!=2 or any(len(row)!=3 or any(not math.isfinite(v) for v in row) for row in bounds)
                or any(a>=b for a,b in zip(*bounds))):raise ValueError('Invalid crystal source bounds')
        previous=4101
        for level,(lod,budget) in enumerate(zip(lods,(4100,1500,900,450))):
            filename=name+('-lod'+str(level) if level else '')+'.glb';count=lod['triangles']
            if (lod['file']!=filename or lod['sha256']!=record['files'][filename] or type(count)!=int
                    or not 0<count<previous or count>budget):raise ValueError('Invalid crystal LOD budget')
            previous=count
    if record.get('material')!=dict(shader='mineral-refinement.hlsl',interior_map='mineral-interior-source.png',
            glow_strength=1500,tip_refinement=.35,fracture_accent=.65):
        raise ValueError('Crystal material differs from the approved refinement')
    return record


def build_specs(source=SOURCE):
    validate_source(source)
    def project(slug):return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,catalog.AssetIdentity.project_slug(slug))
    routes=[(identity,mesh_path(name),'') for identity,name in ROUTES.items()]
    routes+=[(identity,variant_mesh_path(identity),repr(offset)) for identity,(_,offset) in ORIGIN_VARIANTS.items()]
    records=[];bundles=[]
    for identity,path,offset in routes:
        # The offset joins the lineage only for origin variants, so the core routes keep their ids.
        def lineage(role):return hashlib.sha256('\0'.join((RECIPE,identity,path,role)+((offset,) if offset else ())).encode('ascii')).digest()
        did=int(identity,16);kind=catalog.AssetKind.GFX_OBJ if did>>24==1 else catalog.AssetKind.SETUP
        record=catalog.RecordSpec(payload_key=project('cobalt-crystal-'+identity.lower()),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,kind,catalog.AssetIdentity.did32(did)),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(path,),bundle_key=project('cobalt-crystal-bundle-'+identity.lower()),
            source_hash=lineage('source-v1'),authoring_hash=lineage('authoring-v1'),recipe_id=RECIPE,recipe_revision=1,
            provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,family_mask=1<<int(record.family),
            members=(catalog.BundleMemberSpec(record.core_id()),),recipe_id=RECIPE,recipe_revision=1))
    return tuple(records),tuple(bundles)
