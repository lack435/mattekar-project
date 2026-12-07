"""Authored volcanic conifer source boundary and permanent native setup route."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog
from tools.world_art.volcanic_vent_catalog import content_digest

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/VolcanicLichenConifer'
ROOT='/Game/Mattekar/Rendition/WorldArt/VolcanicLichenConifer'
ASSET='volcanic-lichen-conifer'
MESH_PATH=f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}.{ASSET}'
CONTRACT='WorldArtSetupMeshV1'
RECIPE='mattekar-volcanic-lichen-conifer-v1'


def validate_source(source=SOURCE):
    source=Path(source);record=json.loads((source/'payload.json').read_bytes())
    if (record.get('schema')!='mattekar.volcanic-lichen-conifer.v1' or record.get('asset_id')!=ASSET
            or record.get('target_setup')!='0200071F' or record.get('provenance')!='ProjectAuthored'
            or record.get('spdx_license')!='MIT' or record.get('generated_collision')!='None'
            or record.get('collision_policy')!='RetainRetailPlacementAndCollision'
            or record.get('coordinate_system')!='BlenderZUpRightHanded' or record.get('units')!='meters'):
        raise ValueError('Invalid conifer identity, license or native collision contract')
    names=[ASSET+('-lod'+str(i) if i else '')+'.glb' for i in range(4)]
    expected=set(names)|{'bark-lesions-'+role+'.png' for role in ('basecolor','normal','mask')}
    if set(record.get('files',{}))!=expected or len(record.get('lods',[]))!=4:
        raise ValueError('Incomplete conifer payload')
    for name,digest in record['files'].items():
        if content_digest(source/name)!=digest:raise ValueError('Conifer source hash mismatch: '+name)
    screens=record['screen_sizes']
    if (len(screens)!=4 or any(not math.isfinite(v) or not 0<v<=1 for v in screens)
            or any(a<=b for a,b in zip(screens,screens[1:]))):
        raise ValueError('Invalid conifer LOD screen sizes')
    previous=32001
    for level,(name,lod,budget) in enumerate(zip(names,record['lods'],(32000,16000,9000,4000))):
        count=lod['triangles'];sections=lod['material_triangles']
        if (lod['file']!=name or lod['sha256']!=record['files'][name] or type(count)!=int
                or not 0<count<previous or count>budget or len(sections)!=2
                or any(type(v)!=int or v<=0 for v in sections) or sum(sections)!=count):
            raise ValueError('Invalid conifer LOD section budget: '+str(level))
        previous=count
    if (record.get('blender_z_turn_degrees')!=0 or record.get('motion')!=dict(
            color_alpha='SecondaryBoughWeight',uv1='BranchPivotXYMeters',uv2='PivotZHeadingTurns',maximum_offset_cm=65)):
        raise ValueError('Invalid conifer facing or semantic wind channels')
    return record


def build_specs(source=SOURCE):
    validate_source(source)
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,catalog.AssetIdentity.project_slug(slug))
    def lineage(role):return hashlib.sha256('\0'.join((RECIPE,CONTRACT,MESH_PATH,role)).encode('ascii')).digest()
    record=catalog.RecordSpec(payload_key=project(ASSET+'-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,catalog.AssetIdentity.did32(0x0200071F)),
        family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh',paths=(MESH_PATH,),bundle_key=project(ASSET),
        source_hash=lineage('source-v1'),authoring_hash=lineage('authoring-v1'),recipe_id=RECIPE,recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract=CONTRACT,provides_contract_revision=1)
    bundle=catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,family_mask=1<<int(record.family),
        members=(catalog.BundleMemberSpec(record.core_id()),),recipe_id=RECIPE,recipe_revision=1)
    return (record,),(bundle,)
