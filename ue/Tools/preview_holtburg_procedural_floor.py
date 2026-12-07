"""Reversible whole-tavern procedural floor material audition."""
from pathlib import Path
import runpy
import sys
import unreal


def restore():
    s=getattr(unreal,'_procedural_tavern_floor',None)
    if not s: return
    unreal.unregister_slate_post_tick_callback(s['tick'])
    for c,slot,old in s['slots']:
        if unreal.SystemLibrary.is_valid(c) and c.get_material(slot)==s['material']:
            c.set_material(slot,old)
    patch=s['patch']
    if getattr(unreal,'_holtburg_tavern_patch',None) is patch:
        patch['materials'][0]=s['old_floor']
        patch['originals']=[(c,slot,old,s['old_floor'] if new==s['material'] else new)
                            for c,slot,old,new in patch['originals']]
        for key,value in list(patch['interiors']['patch_overrides'].items()):
            if value==s['material']: patch['interiors']['patch_overrides'][key]=s['old_floor']
    unreal._procedural_tavern_floor=None


def preview(exports,source):
    restore()
    pilot=runpy.run_path(str(Path(__file__).with_name('preview_holtburg_procedural_wood.py')))
    pilot['preview'](exports,source)
    textures=unreal._procedural_wood_pilot['textures']
    pilot['restore']()
    patch=unreal._holtburg_tavern_patch
    relief=getattr(unreal,'_tavern_relief',None)
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    o=unreal.GameplayStatics.get_world_origin_location(w)
    # Continuous world-aligned UVs cover source flooring and geometric cladding.
    # Rows are 24 cm atlas strips; each row has a random stagger, some boards are
    # cut in two, and every board hashes its own strip, lengthwise offset, flip and
    # tint so the four-board atlas does not repeat visibly. End joints get a gap
    # and a chamfer in the suffix below.
    prefix=f'''float rowCoord=({-3459150-o.y:.6f}-P.y)/24.0;
float row=floor(rowCoord);
float rowStagger=frac(sin(row*12.9898+7.13)*43758.5453);
float along=(P.x-{3254600-o.x:.6f})/280.0+rowStagger;
float board=floor(along);
float a=frac(along);
float hSplit=frac(sin(row*127.1+board*311.7+1.7)*43758.5453);
float split=hSplit<.45?1.0:0.0;
float splitAt=.35+.30*frac(sin(row*269.5+board*183.3+2.9)*43758.5453);
float sub=(split>0.0&&a>splitAt)?1.0:0.0;
float hVar=frac(sin(row*113.5+board*271.9+sub*57.3+3.1)*43758.5453);
float hOff=frac(sin(row*191.7+board*97.3+sub*43.7+4.3)*43758.5453);
float hFlip=frac(sin(row*53.1+board*331.7+sub*77.7+5.7)*43758.5453);
float hTint=frac(sin(row*71.3+board*149.9+sub*29.1+6.1)*43758.5453);
float hHue=frac(sin(row*23.7+board*211.3+sub*61.9+7.9)*43758.5453);
float variant=floor(hVar*4.0);
float v=along+hOff; v=hFlip<.5?v:-v;
UV=float2((variant+.012+frac(rowCoord)*.976)/4.0,v);
float endDist=min(a,1.0-a)*280.0;
float endSign=a<.5?1.0:-1.0;
if(split>0.0){{ float d=abs(a-splitAt)*280.0; if(d<endDist){{ endDist=d; endSign=a>splitAt?1.0:-1.0; }} }}
'''
    suffix='''
{
float gapEnd=1.0-smoothstep(.25,.45,endDist);
float chamferEnd=1.0-smoothstep(0.0,1.4,endDist);
float3 boardTint=float3(1.0+.06*(hHue-.5),1.0,1.0-.09*(hHue-.5))*(.78+.44*hTint);
Colour*=boardTint*(1.0-.95*gapEnd)*(1.0-.35*chamferEnd*chamferEnd);
AO*=1.0-.45*chamferEnd;
Normal=normalize(Normal+float3(-endSign*.7*chamferEnd*chamferEnd,0,0));
}
'''
    shader=Path(unreal.Paths.project_saved_dir())/'procedural_floor_world.hlsl'
    original=Path(source).parent.parent/'holtburg-tavern-study'/'tavern_surface.hlsl'
    original_code=original.read_text().replace('Floor','Originalfloor')
    outputs=('Colour','Normal','Roughness','AO','Metallic')
    declarations='float3 OutColour,OutNormal; float OutRoughness,OutAO,OutMetallic;\n'
    assign='\n'+''.join(f'Out{k}={k};' for k in outputs)+'\n'
    code=declarations+f'if(P.z>{9450-o.z:.6f}) {{\n'+original_code+assign+'} else {\n'
    code+=prefix+Path(source).with_name('surface.hlsl').read_text()+suffix+assign+'}\n'
    code+='float3 Colour=OutColour,Normal=OutNormal; float Roughness=OutRoughness,AO=OutAO,Metallic=OutMetallic;'
    shader.write_text(code,encoding='ascii')
    helper=runpy.run_path(str(Path(__file__).with_name('preview_holtburg_tavern_patch.py')))
    maps=dict(patch['textures']); maps['originalfloor']=maps['floor']; maps['floor']=textures
    mat=helper['material'](maps,str(shader),0)
    old_floor=patch['materials'][0]
    slots=[]
    for c,slot,old,new in patch['originals']:
        if new==old_floor:
            slots.append((c,slot,new)); c.set_material(slot,mat)
            patch['interiors']['patch_overrides'][(c.get_path_name(),slot)]=mat
    patch['originals']=[(c,slot,old,mat if new==old_floor else new) for c,slot,old,new in patch['originals']]
    patch['materials'][0]=mat
    if relief:
        for a in relief['actors']:
            if not unreal.SystemLibrary.is_valid(a): continue
            for c in a.get_components_by_class(unreal.StaticMeshComponent):
                for slot in range(c.get_num_materials()):
                    old=c.get_material(slot)
                    if old==relief['materials']['floor']:
                        slots.append((c,slot,old)); c.set_material(slot,mat)
    s=dict(slots=slots,material=mat,textures=textures,patch=patch,old_floor=old_floor,restore=restore)
    unreal._procedural_tavern_floor=s
    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
            restore()
    s['tick']=unreal.register_slate_post_tick_callback(tick)
    print('PROCEDURAL_TAVERN_FLOOR',len(slots),'slots; 24x280cm, hashed stagger/split/variant/offset/flip/tint, end joints, reversible')


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(*sys.argv[1:])
