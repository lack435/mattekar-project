"""Replace one visible stone pier with original geometry; preserve collision.

The material cutout removes only the selected render region. Original source
mesh data and client collision remain intact. No retail geometry is exported.
"""
from pathlib import Path
import runpy
import sys
import unreal

# Product-owned measured envelopes; authored geometry receives dimensions only.
REGIONS=[((3254600.,-3460100.,9473.),(3254700.,-3460050.,9710.),731),
         ((3255990.,-3460100.,9473.),(3256090.,-3460050.,9710.),732)]
for x in (3255300.,3255750.):
    for y0,y1 in ((-3460100.,-3460000.),(-3459200.,-3459150.)):
        REGIONS.append(((x,y0,9473.),(x+50,y1,9710.),733+len(REGIONS)))


def restore(reapply_edges=True):
    s=getattr(unreal,'_tavern_pier_replacement',None)
    if not s: return
    if s['tick'] is not None: unreal.unregister_slate_post_tick_callback(s['tick'])
    p=s['patch']
    for c,slot,before,masked in s['bindings']:
        if unreal.SystemLibrary.is_valid(c) and c.get_material(slot)==masked:
            c.set_material(slot,before)
        p['originals']=[(a,i,old,before if a==c and i==slot and new==masked else new)
                        for a,i,old,new in p['originals']]
        if unreal.SystemLibrary.is_valid(c):
            p['interiors'].get('patch_overrides',{})[(c.get_path_name(),slot)]=before
    for a in s['actors']:
        if unreal.SystemLibrary.is_valid(a): a.destroy_actor()
    s['relief']['suppressed_actors']=[]
    unreal._tavern_pier_replacement=None
    if reapply_edges and getattr(unreal,'_tavern_relief',None) is s['relief']:
        runpy.run_path(str(Path(__file__).with_name('preview_holtburg_stone_edges.py')))['preview'](s['edge_source'])


def cutout(mat,center,regions):
    mel=unreal.MaterialEditingLibrary
    mat.set_editor_property('blend_mode',unreal.BlendMode.BLEND_MASKED)
    world=mel.create_material_expression(mat,unreal.MaterialExpressionWorldPosition)
    obj=mel.create_material_expression(mat,unreal.MaterialExpressionObjectPositionWS)
    local=mel.create_material_expression(mat,unreal.MaterialExpressionSubtract)
    mel.connect_material_expressions(world,'',local,'A'); mel.connect_material_expressions(obj,'',local,'B')
    node=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    inp=unreal.CustomInput(); inp.set_editor_property('input_name','P')
    node.set_editor_property('inputs',[inp]); node.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    vector=lambda v:'float3('+','.join(f'{x:.8f}' for x in v)+')'
    tests=[]
    for low,high,seed in regions:
        lo=[low[i]-center[i]-.2 for i in range(3)]
        hi=[high[i]-center[i]+.2 for i in range(3)]
        tests.append(f'(all(P >= {vector(lo)}) && all(P <= {vector(hi)}))')
    node.set_editor_property('code','return ('+' || '.join(tests)+') ? 0.0 : 1.0;')
    mel.connect_material_expressions(local,'',node,'P')
    mel.connect_material_property(node,'',unreal.MaterialProperty.MP_OPACITY_MASK)
    mel.recompile_material(mat)


def preview(source,shader):
    restore(False)
    relief=getattr(unreal,'_tavern_relief',None)
    if not relief: raise RuntimeError('Apply tavern relief first')
    patch=relief['patch']; w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    origin=unreal.GameplayStatics.get_world_origin_location(w)
    helper=runpy.run_path(str(Path(__file__).with_name('preview_holtburg_tavern_patch.py')))
    s=dict(relief=relief,patch=patch,bindings=[],actors=[],meshes=[],materials=[],tick=None,restore=restore,
           edge_source=str(Path(source).with_name('stone_edges.py')))
    unreal._tavern_pier_replacement=s
    try:
        for c,slot,old,new in list(patch['originals']):
            if not helper['valid'](c) or new!=patch['materials'][1]: continue
            center,extent,_=unreal.SystemLibrary.get_component_bounds(c)
            absolute=(center.x+origin.x,center.y+origin.y,center.z+origin.z)
            ext=(extent.x,extent.y,extent.z)
            regions=[r for r in REGIONS if not any(absolute[i]+ext[i]<r[0][i]-.5 or absolute[i]-ext[i]>r[1][i]+.5 for i in range(3))]
            if not regions: continue
            mat=helper['material'](patch['textures'],shader,1); cutout(mat,absolute,regions)
            s['materials'].append(mat); s['bindings'].append((c,slot,new,mat))
            c.set_material(slot,mat)
            patch['originals']=[(a,i,orig,mat if a==c and i==slot else target) for a,i,orig,target in patch['originals']]
            patch['interiors']['patch_overrides'][(c.get_path_name(),slot)]=mat
        if not s['bindings']: raise RuntimeError('Replacement pier render region is not loaded')
        mortar=unreal.new_object(unreal.Material)
        mel=unreal.MaterialEditingLibrary
        col=mel.create_material_expression(mortar,unreal.MaterialExpressionConstant3Vector)
        col.set_editor_property('constant',unreal.LinearColor(.028,.025,.021,1))
        mel.connect_material_property(col,'',unreal.MaterialProperty.MP_BASE_COLOR)
        rough=mel.create_material_expression(mortar,unreal.MaterialExpressionConstant); rough.set_editor_property('r',1)
        mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS); mel.recompile_material(mortar)
        s['materials'].append(mortar)
        build=runpy.run_path(source)['build']
        for low,high,seed in REGIONS:
          for name,data in build(*(high[i]-low[i] for i in range(3)),seed=seed).items():
            mat=mortar if name=='mortar' else relief['materials']['stone']
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*v) for v in data['vertices']],data['triangles'],
                [unreal.LinearColor(*v) for v in data['colors']],[unreal.Vector2D(*v) for v in data['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh: raise RuntimeError('Pier mesh failed: '+name)
            t=unreal.Transform(location=unreal.Vector(low[0]-origin.x,low[1]-origin.y,low[2]-origin.z))
            c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
            if not c: raise RuntimeError('Pier placement failed')
            actor=c.get_owner(); actor.tags=['HoltburgReplacementPierAudition']
            s['actors'].append(actor); s['meshes'].append(mesh)
            if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION: raise RuntimeError('Pier must not add collision')
        relief['suppressed_actors']=[a for a in relief['actors'] if any(c.get_material(0)==relief['materials']['stone'] for c in a.get_components_by_class(unreal.StaticMeshComponent))]
        runpy.run_path(str(Path(__file__).with_name('preview_holtburg_stone_edges.py')))['preview'](s['edge_source'])
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_tavern_relief',None) is not relief or not all(helper['valid'](c) for c,slot,before,masked in s['bindings']):
                restore(False)
        s['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_REPLACEMENT_PIER',len(s['bindings']),'masked source slots,',len(REGIONS),'piers, 72 stones and recessed mortar, NoCollision')
    except Exception:
        restore(); raise


def refresh_geometry(source):
    """Recover an existing audition after an editor rebuild of its render meshes.

    Preserve source cutouts, material bindings, transforms and owner lifetimes.
    The camera helper discovers each fresh mesh and queries it directly.
    """
    s=getattr(unreal,'_tavern_pier_replacement',None)
    if not s:raise RuntimeError('Apply the replacement pier audition first')
    build=runpy.run_path(source)['build']
    data=[d for low,high,seed in REGIONS
          for d in build(*(high[i]-low[i] for i in range(3)),seed=seed).values()]
    if len(data)!=len(s['actors']):raise RuntimeError('Pier owner count changed')
    meshes=[]
    for actor,d in zip(s['actors'],data):
        c=actor.get_components_by_class(unreal.StaticMeshComponent)[0]
        mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in d['vertices']],d['triangles'],
            [unreal.LinearColor(*v) for v in d['colors']],
            [unreal.Vector2D(*v) for v in d['uvs']],c.get_material(0), vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:raise RuntimeError('Pier render mesh recovery failed')
        c.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        c.set_static_mesh(mesh);meshes.append(mesh)
    s['meshes']=meshes
    print('TAVERN_PIER_REFRESH',len(REGIONS),'piers rebuilt; existing cutouts and transforms preserved')


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    elif sys.argv[1]=='refresh': refresh_geometry(sys.argv[2])
    else: preview(*sys.argv[1:])
