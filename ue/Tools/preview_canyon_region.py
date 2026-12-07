"""Stream baked canyon pilot blocks with their resident retail terrain in PIE.

Run from the editor after canyon_preview has prepared the two study samples.
The material and mesh recipes are the local art study's unpromoted sources.
"""
import json
import math
import random
import runpy
from pathlib import Path

import unreal as u


repo = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
art = Path(art_source)
pilot = globals().get('pilot_directory')
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
packager = globals().get('kit_writer')
world = editor.get_editor_world() if packager else editor.get_game_world()
assert world
lib = u.AcHoltburgPreviewLibrary
valid = u.SystemLibrary.is_valid


class Scene:
    def __init__(self,path):
        self.path = path.parent
        self.spec = json.loads(path.read_text())
        self.x0,self.y0 = divmod(self.spec['sw'],256)
        self.x1,self.y1 = divmod(self.spec['ne'],256)
        self.origin = self.spec['origin_absolute_ue_cm']
        self.width = (self.x1-self.x0+1)*128
        self.offset = self.spec.get("offset_m", [0,0])
        self.mask = (self.path/'weight.bin').read_bytes()
        self.materials = {}

    def height(self,x,y):
        x,y=x-self.offset[0],y-self.offset[1]
        gx,gy = x/24,(self.y1-self.y0+1)*8-y/24
        i,j = math.floor(gx),math.floor(gy)
        a,b = gx-i,gy-j
        table = self.spec['heights']
        if not (-1<=i<len(table[0])-2 and -1<=j<len(table)-2):
            return None
        ll,lr,tl,tr = table[j+1][i+1],table[j+1][i+2],table[j+2][i+1],table[j+2][i+2]
        xx,yy = self.x0*8+i,self.y0*8+j
        split = (((xx*0x0CCAC033+0x6C1AC587)*yy-xx*0x421BE3BD-0x519B8F25)&0xffffffff)<0x80000000
        bend = max(a+b-1.,0.) if split else min(a,b)
        return ll+a*(lr-ll)+b*(tl-ll)+bend*(ll+tr-lr-tl)

    def weight(self,x,y):
        i,j = math.floor((x-self.offset[0])/1.5),math.floor((y-self.offset[1])/1.5)
        if not (0<=i<self.width and 0<=j<len(self.mask)//self.width):
            return 0
        return self.mask[j*self.width+i]

    def frame(self):
        origin = u.GameplayStatics.get_world_origin_location(world)
        return u.Vector(self.origin[0]-origin.x,self.origin[1]-origin.y,-origin.z)

    def material(self,mode):
        if not self.materials:
            spec = self.spec
            layout = dict(fully_procedural=True,**{key:spec[key] for key in
                          ('bounds','origin_absolute_ue_cm','pavement_region')},
                          levels=list(range(12,330,15)),bench_m=0,phase=.84,deposits=[],wash_gravel={},
                          floor=dict(bounds=spec['bounds'],datum=0,phase=.84))
            self.recipe = runpy.run_path(str(art/'ground_material.py'),init_globals=dict(
                materials_only=True,trial_layout=layout,mask_directory=self.path,author_world=world,continuous_chunk=False))
            self.master = self.recipe['mat']
        if mode not in self.materials:
            mat = u.MaterialLibrary.create_dynamic_material_instance(world,self.master)
            mat.set_scalar_parameter_value('Shelf',mode)
            self.materials[mode]=mat
        self.rebase()
        return self.materials[mode]

    def rebase(self):
        frame = self.frame()
        offset = u.LinearColor(-frame.x,-frame.y,-frame.z,1)
        for mat in self.materials.values():
            mat.set_vector_parameter_value('FrameOffset',offset)

plants = runpy.run_path(str(art/'canyon_plants.py'))
kit = runpy.run_path(str(art/'canyon_plant_meshes.py'))
wash = runpy.run_path(str(art/'wash_gravel.py'))
foreground = runpy.run_path(str(art/'foreground.py'))
stone_shapes = runpy.run_path(str(art/'bench_relief.py'))
split_edges = runpy.run_path(str(art/'debris_fit.py'))['split_at_terrain_edges']
cliffs = runpy.run_path(str(art/'cliff_courses.py'))
mesh_cache = {}
plant_materials = {}


def lod_mesh(levels, material, kind, variant, part=0):
    if packager:
        return packager.lods(levels,material,f'{kind}_{variant}_{part}')
    return lib.create_preview_mesh_lods(levels,material)


def meshes(kind,v):
    key = kind,v
    if key in mesh_cache:
        return mesh_cache[key]
    if kind=='gravel':
        if kind not in plant_materials:
            plant_materials[kind] = wash['stone_material']()
        mat = plant_materials[kind]
        levels = [wash['stone_lod'](v,n,profile,size) for n,profile,size in (
            (22,((.94,-3.),(1.,.7),(.96,3.8),(.83,6.5),(.61,8.45),(.34,9.6)),1.),
            (13,((.94,-3.),(.995,1.9),(.81,6.6),(.42,9.3)),.026),
            (8,((1.,-1.3),(.78,5.4),(.36,9.2)),.008))]
        parts=[(lod_mesh(levels,mat,kind,v),mat,31000)]
    elif kind=='chips':
        rng=random.Random(217*19+v)
        stones=[]
        for index in range(rng.randint(18,42)):
            t=rng.random()
            radius=.028+.19*(1-t)*rng.random()**1.5 if index else .26
            stones.append([2.3*t-1.05+rng.uniform(-.35,.35),.28*math.sin(4*t)+rng.gauss(0,.12+.22*t),
                           radius,rng.randrange(100000)])
        vertices,faces,colors=[],[],[]
        foreground['chips'](stones,lambda x,y:0.,vertices,faces,colors)
        for p in vertices:
            p.z=min(p.z,5.)
        indices=[i for f in faces for i in (f.x,f.y,f.z)]
        uv=[u.Vector2D(p.x*.01,p.y*.01) for p in vertices]
        mat=meshes('gravel',0)[0][1]
        if packager:
            lod=u.AcPreviewMeshLod(vertices=vertices,triangles=indices,colors=colors,u_vs=uv,screen_size=1.)
            mesh=lod_mesh([lod],mat,kind,v)
            lib.override_mesh_texture_density(mesh,36.)
        else:
            mesh=lib.create_grass_mesh(vertices,indices,colors,uv,mat,projected_repeat_centimeters=36.)
        parts=[(mesh,mat,14000)]
    elif kind=='grass':
        mesh=u.load_asset('/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgDryGrass')
        mat=u.MaterialLibrary.create_dynamic_material_instance(world,mesh.get_material(0))
        mat.set_vector_parameter_value('BiomeColorTint',u.LinearColor(.90,.69,.40,1))
        mat.set_scalar_parameter_value('BiomeRooted',1.)
        parts=[(mesh,mat,16000)]
    else:
        if 'leaves' not in plant_materials:
            for name,leafy,flex in [('leaves',True,True),('stems',False,True),('stone',False,False)]:
                plant_materials[name]=plants['material'](art,leafy,flex)
        def material(name):
            base=plant_materials[name]
            if kind not in ('sage','rust','rosette') or name=='stone':
                return base
            if (kind,name) not in plant_materials:
                plant_materials[kind,name]=plants['short_plant_material'](world,base,kind)
            return plant_materials[kind,name]
        if kind in ('gold','olive','sage','rust'):
            near,far=kit['shrub'](kind,v,False),kit['shrub'](kind,v,True)
            source=[(near[0],far[0],material('leaves'),45000)]
            if near[1].indices:
                source.append((near[1],far[1] if far[1].indices else near[1],material('stems'),8000))
        else:
            make=kit[{'lichen':'slab','wood':'branch','rosette':'rosette'}[kind]]
            source=[(make(v,False),make(v,True),material('stems' if kind=='rosette' else 'stone'),22000)]
        parts=[(lod_mesh([plants['level'](a,1.),plants['level'](b,.026)],m,kind,v,i),m,end)
               for i,(a,b,m,end) in enumerate(source)]
    if packager:
        parts = [packager.kit(kind,v,index,mesh,mat,end) for index,(mesh,mat,end) in enumerate(parts)]
    mesh_cache[key]=parts
    return parts


def details(scene,word,cell_origin,groups):
    rows=json.loads((scene.path/f'{word:04x}.json').read_bytes())
    bx,by=divmod(word,256)
    left,bottom=(bx-scene.x0)*192+scene.offset[0],(scene.y1-by)*192+scene.offset[1]
    frame=u.Vector(*scene.origin)-cell_origin
    def add(kind,v,x,y,scale,angle,hard):
        x+=left
        y+=bottom
        span=scene.spec['bounds']
        distance=min(x,span[1]-x,y,span[3]-y)
        if distance<78.:
            strength=max(0.,distance/78.)
            chance=(math.sin(x*127.1+y*311.7)*43758.5453)%1.
            if chance>=strength*strength*(3.-2.*strength):
                return
        z=scene.height(x,y)
        dx=(scene.height(x+.25,y)-z)*4
        dy=(scene.height(x,y+.25)-z)*4
        if math.hypot(dx,dy)>(.65 if hard else .91):
            return
        c,s=math.cos(math.radians(angle)),math.sin(math.radians(angle))
        if hard:
            major,minor={'wood':(.99,.48),'lichen':(.53,.39),'gravel':(.35,.35),'chips':(1.6,.65)}[kind]
            for a,b in ((-1,-1),(1,-1),(-1,1),(1,1)):
                px,py=c*a*major*scale[0]-s*b*minor*scale[1],s*a*major*scale[0]+c*b*minor*scale[1]
                if abs(scene.height(x+px,y+py)-z-dx*px-dy*py)>.012:
                    return
        tilt=1. if hard or kind=='rosette' else .55
        rotation=u.MathLibrary.make_rot_from_xz(u.Vector(c,s,(c*dx+s*dy)*tilt),u.Vector(-dx*tilt,-dy*tilt,1))
        pose=u.Transform(location=frame+u.Vector(x*100,y*100,z*100-(.35 if kind=='gravel' else 1.)),
                         rotation=rotation,scale=u.Vector(*scale))
        groups.setdefault((kind,v),[]).append(pose)
    for kind,series in rows['canyon_plants'].items():
        for x,y,scale,yaw,v in series:
            add(kind,v,x,y,(scale,)*3,yaw,kind in ('wood','lichen'))
    for x,y,radius,aspect,rise,yaw,v in rows['wash_gravel']['stones']:
        add('gravel',v,x,y,(radius/30,radius*aspect/30,rise/10),yaw,True)
    for x,y,scale,yaw in rows['grass']+rows['wash_gravel']['grass']:
        add('grass',0,x,y,(scale,scale,scale*1.32),yaw,False)
    for x,y,angle,scale,v in rows['chip_patches']:
        add('chips',v,x,y,(scale,scale,1.),math.degrees(angle),True)

    mesh=u.new_object(u.DynamicMesh)
    materials=[]
    local=u.Vector(left*100,bottom*100,0.)
    def append(vertices,faces,colors,material):
        if not faces:
            return
        if material not in materials:
            materials.append(material)
        mesh.append_buffers_to_mesh(u.GeometryScriptSimpleMeshBuffers(
            vertices=[p-local for p in vertices],triangles=faces,vertex_colors=colors,
            uv0=[u.Vector2D((p.x-local.x)*.01,(p.y-local.y)*.01) for p in vertices]),
            material_id=materials.index(material))
    if rows['plates']:
        def emit(name,slot,verts,faces,colors,limit):
            for p in verts:
                p.z=min(p.z,100*(scene.height(p.x*.01,p.y*.01)+limit))
            split_edges(verts,faces,colors,0,scene.height,*scene.origin[:2])
            append(verts,faces,colors,scene.material(3))
        plates=[[x+left,y+bottom,*tail] for x,y,*tail in rows['plates']]
        stone_shapes['build'](plates,scene.height,mesh,emit)
    def cliff_height(x,y):
        return scene.height(x,y) if scene.weight(x,y)>=254 else None
    layout=dict(seed=217,levels=list(range(12,330,15)),origin_absolute_ue_cm=scene.origin,
                bounds=[left,left+192,bottom,bottom+192])
    for verts,faces,colors in cliffs['buffers'](layout,cliff_height):
        append(verts,faces,colors,scene.material(-4))
    if not materials:
        return None
    mesh.compute_split_normals(u.GeometryScriptSplitNormalsOptions(split_by_opening_angle=True,
                               opening_angle_deg=41.),u.GeometryScriptCalculateNormalsOptions())
    target=u.new_object(u.StaticMesh)
    options=u.GeometryScriptCopyMeshToAssetOptions()
    options.set_editor_property('replace_materials',True)
    options.set_editor_property('new_materials',materials)
    result=u.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
        mesh,target,options,u.GeometryScriptMeshWriteLOD())
    if u.GeometryScriptOutcomePins.SUCCESS not in (result if isinstance(result,tuple) else (result,)):
        raise RuntimeError(f'{word:04x} relief conversion: {result}')
    return group(target,materials,[u.Transform(location=frame+local)],0)


def group(mesh,materials,poses,end):
    result=u.AcRegionalMeshGroup()
    for key,value in dict(mesh=mesh,materials=materials,instances=poses,cull_distance_cm=end).items():
        result.set_editor_property(key,value)
    return result


def compile_region(scene):
    region=u.new_object(u.AcRegionalSceneryData)
    region.set_editor_property('material_origin_cm',u.Vector(*scene.origin))
    scene.material(0)
    region.set_editor_property('terrain_variants',terrain_variants(scene))
    cells=[]
    for cx in range(scene.x0//2,scene.x1//2+1):
        for cy in range(scene.y0//2,scene.y1//2+1):
            words=[x*256+y for x in range(max(scene.x0,cx*2),min(scene.x1,cx*2+1)+1)
                   for y in range(max(scene.y0,cy*2),min(scene.y1,cy*2+1)+1)]
            origin=u.Vector(cx*38400,-(cy+1)*38400,0)
            groups=[]
            placements={}
            for word in words:
                u.log(f'Baking canyon scenery {word:04x}')
                relief=details(scene,word,origin,placements)
                if relief is not None:
                    groups.append(relief)
            for (kind,variant),poses in placements.items():
                for mesh,mat,end in meshes(kind,variant):
                    surface=scene.material(4) if kind=='chips' else mat
                    groups.append(group(mesh,[surface],poses,end))
            cell=u.AcRegionalSceneryCell()
            cell.set_editor_property('origin_cm',origin)
            cell.set_editor_property('landblocks',words)
            cell.set_editor_property('groups',groups)
            cells.append(cell)
    region.set_editor_property('cells',cells)
    if scene.spec.get('grass_masks'):
        load_masks = runpy.run_path(str(repo/'ue/Tools/canyon_grass_masks.py'))['grass_masks']
        words = [word for cell in cells for word in cell.get_editor_property('landblocks')]
        region.set_editor_property('grass_masks',load_masks(scene.path,words))
    region.set_editor_property('detail_frame_materials',list(scene.materials.values()))
    return region


def install():
    if pilot is None:
        raise ValueError('Supply pilot_directory and art_source for a transient preview')
    scenes=[Scene(path) for path in sorted(pilot.glob('Canyon*/scene.json'))]
    if not scenes:
        raise ValueError('No prepared canyon pilot regions')
    regions=[compile_region(scene) for scene in scenes]
    subsystem=next(s for s in u.ObjectIterator(u.AcRegionalScenerySubsystem) if s.get_outer()==world)
    if getattr(u,'direlands_pilot',None):
        u.direlands_pilot['stop']()
        del u.direlands_pilot
    subsystem.set_regions(regions)
    # Resident native grass may already have been planned with the previous masks.
    u.SystemLibrary.execute_console_command(world,'ac.biome.ReloadGroundFields')
    u.log(f'Installed {len(regions)} native canyon regions')


terrain_variants=runpy.run_path(str(repo/'ue/Tools/canyon_terrain_material.py'))['terrain_variants']
if not packager:
    install()
