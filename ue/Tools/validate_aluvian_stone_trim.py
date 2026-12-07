"""Bounded saved-asset checks for Aluvian trim; select the matching prefab flag."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import surface_shader_variants as tiers
from aluvian_stone_trim_source import load,SMITH_ROOT,FLETCHER_ROOT,MAGE_ROOT,STORE_ROOT
from holtburg_town_source import validate as town_source
from holtburg_town_geometry import build as town_geometry

ROOT='/Game/Mattekar/Rendition/Holtburg'


def validate(smith=False,fletcher=False,mage=False,store=False):
    parts=(load(STORE_ROOT,source_model='0x01000A2B') if store else
           load(MAGE_ROOT,source_model='0x0100082E') if mage else
           load(FLETCHER_ROOT,source_model='0x01000830') if fletcher else
           load(SMITH_ROOT,source_model='0x01000C1E') if smith else load())
    accepted_frames=parts.pop('MageFrames') if mage else parts.pop('FletcherFrames') if fletcher else None
    role='east' if mage else 'cottage' if fletcher else 'armorer' if smith else 'turret'
    prefix='SM_' if store else 'SM_MageStone_' if mage else 'SM_FletcherStone_' if fletcher else 'SM_SmithStone_' if smith else 'SM_TailorStone_'
    expected={f'{prefix}{name}_{index}':(min(18000,len(data['triangles'])-start)//3,
              'M_Mortar' if name.endswith('Mortar') else 'M_Foundation')
              for name,data in parts.items() for index,start in enumerate(range(0,len(data['triangles']),18000))}
    if store:
        additions=[unreal.load_asset(ROOT+'/Town/GeneralStore/'+name) for name in expected]
        if not all(additions):
            raise RuntimeError('Missing saved general-store corner mesh')
        meshes=additions
        frames=None
    else:
        bundle=unreal.load_asset(ROOT+'/Town/'+('DA_Mage' if mage else 'DA_Surrounds'))
        owners=[p for p in bundle.get_editor_property('parts') if p.get_editor_property('mesh') and
                p.get_editor_property('mesh').get_name()=='SM_Surround_'+role]
        if len(owners)!=1:
            raise RuntimeError('Expected one saved '+role+' route')
        additions=[m for m in owners[0].get_editor_property('additions') if m and
                   m.get_name().startswith(prefix)]
        meshes=[*additions,owners[0].get_editor_property('mesh')]
        frames=accepted_frames or next(data for owner,data in town_geometry(town_source()) if owner['name']==role)
    if len(additions)!=len(expected) or {m.get_name() for m in additions}!=set(expected):
        raise RuntimeError('Missing or duplicate stone-trim routes')
    records=[]
    for mesh in meshes:
        counts=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        if len(counts)!=3 or not all(counts) or any(b>a for a,b in zip(counts,counts[1:])):
            raise RuntimeError('Invalid saved distance LODs: '+mesh.get_name())
        if mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
            raise RuntimeError('Invalid camera collision LOD: '+mesh.get_name())
        material=mesh.get_material(0)
        count,finish=expected[mesh.get_name()] if store else expected.get(mesh.get_name(),(len(frames['triangles'])//3,'M_Surround'))
        folder='Town' if finish=='M_Surround' else 'Tavern'
        expected_material=ROOT+'/'+folder+'/'+finish+'.'+finish
        if counts[0]!=count or not material or material.get_path_name()!=expected_material:
            raise RuntimeError('Saved mesh/finish differs from accepted payload: '+mesh.get_name())
        records.append((mesh.get_name(),counts,material.get_path_name()))
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
                                                 include_hard_package_references=True)
    pending=[m.get_path_name().split('.')[0] for m in meshes]
    finishes=('M_MageDoorStone','M_MageDoorBrace') if mage else ('M_FletcherDoorStone',) if fletcher else ()
    for name in finishes:
        path=ROOT+'/Town/Remaster/'+name
        material=unreal.load_asset(path)
        if not material or material.get_editor_property('blend_mode')!=unreal.BlendMode.BLEND_OPAQUE:
            raise RuntimeError('Missing opaque doorway finish: '+name)
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:raise RuntimeError('Doorway shader '+name+': '+str(errors))
        pending.append(path)
    if mage:
        brace=unreal.load_asset(ROOT+'/Town/Remaster/M_MageDoorBrace')
        if not unreal.MaterialEditingLibrary.get_material_property_input_node(brace,unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError('Missing brace fitting deformation')
        for tier in tiers.TIERS:
            path=ROOT+'/Town/Remaster/SurfaceTiers/MI_MageDoorBrace_Surface'+tier.title()
            if not unreal.load_asset(path):raise RuntimeError('Missing brace surface tier: '+tier)
            pending.append(path)
    visited=set()
    while pending:
        path=pending.pop()
        if path in visited or not path.startswith('/Game/'):
            continue
        if path.startswith(('/Game/AcAssets/','/Game/_LocalArtAuditions/')) or not unreal.load_asset(path):
            raise RuntimeError('Missing or non-product dependency: '+path)
        visited.add(path)
        pending.extend(str(p) for p in registry.get_dependencies(path,options) or [])
    print('ALUVIAN_STONE_SAVED_VALIDATED',records,'public dependency packages',len(visited))


if __name__=='__main__':validate('--smith' in sys.argv[1:],'--fletcher' in sys.argv[1:],
                              '--mage' in sys.argv[1:],'--store' in sys.argv[1:])
