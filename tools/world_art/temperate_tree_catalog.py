"""Permanent authored World Art binding for the authored temperate trees."""
import hashlib
import json
from pathlib import Path
from tools.rendition import catalog_v1 as catalog

CONTRACT = 'WorldArtSetupMeshV1'
SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/Rendition/WorldArt/TemperateWind'
LFS_POINTER = b'version https://git-lfs.github.com/spec/v1\n'
SHRUB_STONE_MATERIAL = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_ShrubStone'


BROADLEAF_MESH_PATH = '/Game/Mattekar/Rendition/WorldArt/TemperateBroadleaf/temperate-wind-broadleaf/StaticMeshes/temperate-wind-broadleaf.temperate-wind-broadleaf'

CORNER_CONIFERS = {
    0x020002D3: 'temperate-perky-green-fir',
    0x02000256: 'temperate-perky-large-sapling',
    0x02000257: 'temperate-perky-sapling',
    0x02000258: 'temperate-perky-tiered-fir',
    0x020002D8: 'temperate-perky-blue-fir',
    0x020002D9: 'temperate-weathered-ochre-fir',
    0x020002DA: 'temperate-hanging-great-fir',
    0x020002DB: 'temperate-perky-tall-fir',
    0x020003A1: 'temperate-perky-giant-fir',
    # Snow/tundra and ice: the authored variants add resting snow over colder greens.
    # These share the retail geometry of the sapling, blue, tiered and green firs...
    0x020003A2: 'snow-laden-sapling',
    0x020003A7: 'snow-laden-blue-fir',
    0x020003A4: 'snow-laden-tiered-fir',
    0x020012FB: 'snow-laden-green-fir',
    # ...while this one uses the 0x020003A2 parts at 2x, as 0x02000256 does 0x02000257's.
    0x020003A3: 'snow-laden-large-sapling',
}

# Retail setups that are exact duplicates of a bound conifer (same parts, textures and
# collision) reuse its payload under their own bundle.
CONIFER_ALIASES = {
    0x02000F06: 'temperate-perky-green-fir',
}

# This half-size sibling shares the accepted family visuals while retaining its
# own two native collision cylinders (020002D7 has a single native cylinder).
BROADLEAF_ALIASES = {
    0x020002DC: 'temperate-small-twin-broadleaf',
}

CORNER_FOLIAGE = {
    0x020003EA: 'temperate-bent-evergreen-tree',
    0x020003EB: 'temperate-small-bent-evergreen-tree',
    0x020003ED: 'temperate-low-green-wetland',
    0x020003EE: 'temperate-swamp-large-green-tree',
    0x020003EF: 'temperate-short-green-wetland',
    0x02000A38: 'forked-water-tree',
    0x020012FC: 'temperate-compact-yellow-wetland',
    0x020012FD: 'temperate-swamp-yellow-tree',
    0x0200062B: 'temperate-autumn-birch',
    0x0200062C: 'temperate-green-birch',
    0x020004BE: 'temperate-forked-weeping-tree',
    0x02000251: 'temperate-twin-trunk-broadleaf',
    0x020002D7: 'temperate-small-twin-broadleaf',
    0x02000B38: 'giant-mushroom-parasol',
    0x02000B39: 'giant-mushroom-flatcap',
    0x02000B3A: 'giant-mushroom-bellcap',
    0x02000B3B: 'giant-mushroom-dome',
    0x02000C68: 'shoreline-tall-parasol',
    0x02000C69: 'shoreline-flat-cap',
    0x02000C6A: 'shoreline-bell-cap',
    0x02000C6B: 'pale-bank-mushroom',
    0x02000CA4: 'fungus-pod-crimson',
    0x02000CA5: 'fungus-pod-green',
    0x02000CA6: 'fungus-pod-amber',
    # Fruiting orchard tree; native placements, scale and collision stay authoritative.
    0x02000322: 'yaraq-apple-tree',
    # Retail's "shrubs" here are small leafy trees (short trunk, full crown), so they bind
    # the leaf-atlas small broadleaf family rather than the ground-branching shrubs.
    0x02000240: 'temperate-woodland-broadleaf-tree',
    0x020002F1: 'academy-upright-broadleaf-tree',
    0x020003F8: 'academy-yellow-wildflower',
    0x020003D1: 'water-lily-plain',
    0x020003D2: 'water-lily-flowering',
    0x020003D3: 'shoreline-cattails',
    0x0200009E: 'academy-strap-leaf-rosette',
    0x020002F2: 'temperate-open-broadleaf-tree',
    0x020002F3: 'temperate-columnar-broadleaf-tree',
    0x020002F4: 'temperate-wide-broadleaf-tree',
    0x020002F5: 'temperate-round-broadleaf-tree',
    0x020007A2: 'temperate-low-bush',
    0x020007A3: 'temperate-violet-bush',
    0x020007A4: 'temperate-gold-bush',
    0x02001063: 'temperate-sparse-grass',
    0x02001064: 'temperate-world-fern',
    0x0200035F: 'temperate-shrub-stones',
    0x02001065: 'temperate-fern-stones',
}


# These share visual parts, but retain each setup's distinct native collision/script.
MUSHROOM_ALIASES = {
    0x02000ABF: 'giant-mushroom-parasol',
    0x02000AC0: 'giant-mushroom-parasol',
    0x02000AC1: 'giant-mushroom-flatcap',
    0x02000AC2: 'giant-mushroom-flatcap',
    0x02000AC3: 'giant-mushroom-bellcap',
    0x02000AC4: 'giant-mushroom-bellcap',
    0x02000AC5: 'giant-mushroom-dome',
    0x02000AC6: 'giant-mushroom-dome',
    0x02000AC7: 'fungus-pod-crimson',
    0x02000AC9: 'fungus-pod-green',
    0x02000AC8: 'fungus-pod-amber',
}


def _lineage_hash(recipe, path, role):
    """A record's stable authoring lineage (ADR 0028): its recipe, contract, runtime path and role. The
    exact payload bytes stay pinned in the provenance file, so a re-export does not re-key its Base record."""
    return hashlib.sha256('\0'.join((recipe, CONTRACT, path, role)).encode('ascii')).digest()


def _content_sha256(path):
    """SHA-256 of a file's committed content. CI checks the GLBs out as LFS pointers, and a
    pointer's oid is that same digest, so the provenance check needs no LFS download."""
    data = path.read_bytes()
    if data.startswith(LFS_POINTER):
        for line in data.decode('ascii').splitlines():
            if line.startswith('oid sha256:'):
                return line[len('oid sha256:'):]
        raise ValueError(f'{path.name} is an LFS pointer without a sha256 oid')
    return hashlib.sha256(data).hexdigest()


def validate_shrub_stone_surface(source):
    """Bind the dedicated stone surface and its bounded coordinate-frame contract."""
    source = Path(source)
    record = json.loads((source/'temperate-shrub-stones.provenance.json').read_bytes())
    surface = record.get('surface',{})
    materials = ['/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_temperate_world_fern',
                 SHRUB_STONE_MATERIAL]
    if (record.get('provenance') != 'ProjectAuthored' or record.get('spdx_license') != 'MIT'
            or surface.get('shared_materials') != materials
            or surface.get('shader') != 'shrub-stone.hlsl'
            or surface.get('coordinate_frame') != 'WorldMinusObjectPositionBeforeFloat'):
        raise ValueError('Invalid shrub stone surface identity/frame')
    if _content_sha256(source/'shrub-stone.hlsl') != surface.get('shader_sha256'):
        raise ValueError('Shrub stone shader does not match provenance')
    return surface


def _tree_specs(source, asset, mesh_path, setup_did, recipe, revision, bundle_slug=None):
    provenance = json.loads((source / (asset + '.provenance.json')).read_bytes())
    if provenance['provenance'] != 'ProjectAuthored' or provenance['spdx_license'] != 'MIT':
        raise ValueError('Temperate tree must have original MIT provenance')
    if asset == 'temperate-shrub-stones':
        validate_shrub_stone_surface(source)
    if asset == 'academy-low-open-fern':
        surface = provenance['surface']
        if (_content_sha256(source / surface['shader']) != surface['shader_sha256']
                or _content_sha256(source / (asset + '.mesh.json')) != provenance['promotion']['sha256']):
            raise ValueError('Academy fern surface or mesh payload does not match provenance')
    if _content_sha256(source / (asset + '.glb')) != provenance['export']['sha256']:
        raise ValueError('Temperate tree GLB does not match provenance')
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    bundle_key = project(bundle_slug or asset)
    record = catalog.RecordSpec(
        payload_key=project(asset + '-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,
                                   catalog.AssetIdentity.did32(setup_did)),
        family=catalog.PresentationFamily.WORLD_ART,
        rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh', paths=(mesh_path,),
        bundle_key=bundle_key, source_hash=_lineage_hash(recipe, mesh_path, 'source-v1'),
        authoring_hash=_lineage_hash(recipe, mesh_path, 'authoring-v1'),
        recipe_id=recipe, recipe_revision=revision,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract=CONTRACT, provides_contract_revision=1)
    bundle = catalog.BundleSpec(
        key=bundle_key, rendition=catalog.Rendition.REMASTERED,
        family_mask=1 << int(catalog.PresentationFamily.WORLD_ART),
        members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id=record.recipe_id, recipe_revision=record.recipe_revision)
    return (record,), (bundle,)


def build_specs():
    broadleaf = _tree_specs(SOURCE.with_name('TemperateBroadleaf'),
                            'temperate-wind-broadleaf', BROADLEAF_MESH_PATH, 0x02000246,
                            'mattekar-temperate-wind-broadleaf-v1', 1)
    records, bundles = broadleaf
    aliases = {setup: (asset, f'{asset}-for-{setup:08x}')
               for setup, asset in (CONIFER_ALIASES | BROADLEAF_ALIASES | MUSHROOM_ALIASES).items()}
    primary = {setup: (asset, None) for setup, asset in (CORNER_CONIFERS | CORNER_FOLIAGE).items()}
    for setup, (asset, bundle_slug) in (primary | aliases).items():
        mesh = f'/Game/Mattekar/Rendition/WorldArt/TemperateCorner/{asset}/StaticMeshes/{asset}.{asset}'
        revision = (3 if asset == 'academy-strap-leaf-rosette' else
                    2 if asset == 'academy-upright-broadleaf-tree' else
                    3 if asset in ('temperate-shrub-stones', 'temperate-world-fern') else
                    2 if asset in ('temperate-low-bush', 'temperate-fern-stones') else 1)
        extra = _tree_specs(SOURCE.with_name('TemperateCorner'), asset, mesh, setup,
                            f'mattekar-{asset}-v{revision}', revision, bundle_slug)
        records += extra[0]
        bundles += extra[1]
    asset = 'academy-low-open-fern'
    mesh = f'/Game/Mattekar/Rendition/WorldArt/AcademyFern/{asset}/StaticMeshes/{asset}.{asset}'
    extra = _tree_specs(SOURCE.with_name('AcademyFern'), asset, mesh, 0x02000254,
                        'mattekar-academy-low-open-fern-v1', 1)
    records += extra[0]
    bundles += extra[1]
    asset = 'temperate-upright-fern-v1'
    mesh = f'/Game/Mattekar/Rendition/WorldArt/UprightFern/{asset}/StaticMeshes/{asset}.{asset}'
    extra = _tree_specs(SOURCE.with_name('UprightFern'), asset, mesh, 0x02000253,
                        'mattekar-temperate-upright-fern-v1', 1)
    return records + extra[0], bundles + extra[1]
