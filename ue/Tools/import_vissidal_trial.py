"""Build the Vissidal trial meshes with PIE stopped."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import import_cloud_scenery as cloud
from material_graph_edit import require_no_play_session


WORLD = '/Game/Mattekar/Rendition/WorldArt/'
PLANTS = WORLD+'SpottedFans/Plants/VissidalTrial'
MATERIALS = WORLD+'SpottedFans/Materials/VissidalTrial'
STONES = WORLD+'VissidalTrial'
# Chosen from forced, adjacent LOD pairs at the 4K play-camera focal length.
# The open slits lose their outline sooner than surface distances suggest.
SCREEN_SIZES = {
    '020014A5': [2.0, 1.06, .411, .300, .136],
    '020014AF': [1.0, .224, .106, .068, .032],
}
FLUTES = r'''// The cylinder has a continuous gradient across the angle cut.
float2 Radial = ReefMetres.xy / max(.001,length(ReefMetres.xy));
float2 Along = float2(Radial.y,-Radial.x);
float Height = ReefMetres.z/PlantScale;
float2 Belt = float2(atan2(dot(Across,Radial),dot(Arm,Radial)+1e-6)*.15915494,
                     clamp((Height+.12)/5.6,.005,.995));
float2 DX = ddx(Belt), DY = ddy(Belt);
DX.x -= round(DX.x);
DY.x -= round(DY.x);
float4 Cast = Texture2DSampleGrad(LeafCast,LeafCastSampler,Belt,DX*.82,DY*.82);
float4 Bed = Texture2DSampleGrad(LeafBed,LeafBedSampler,Belt,DX*.82,DY*.82);
// Follow the centreline as the upper flutes bend.
float Upper = smoothstep(3.29,5.27,Height);
float2 Offset = float2(.34*sin(.27*Height),.43*sin(.21*Height))*smoothstep(3.4,6.7,Height);
float2 Core = ReefMetres.xy/PlantScale - Offset.x*Arm - Offset.y*Across;
float2 Shaft = float2(atan2(dot(Across,Core),dot(Arm,Core)+1e-6)*.15915494,
                      clamp((Height-2.6)/18.4,.001,.999));
float2 SX = ddx(Shaft), SY = ddy(Shaft);
SX.x -= round(SX.x);
SY.x -= round(SY.x);
float4 UpperBed = Texture2DSampleGrad(LeafStem,LeafStemSampler,Shaft,SX*.81,SY*.81);
float4 UpperCast = Texture2DSampleGrad(LeafShaft,LeafShaftSampler,Shaft,SX*.81,SY*.81);
Bed = lerp(Bed,UpperBed,Upper);
Cast = lerp(Cast,UpperCast,Upper);
Radial = normalize(lerp(Radial,Core,Upper)+1.e-7);
Along = float2(Radial.y,-Radial.x);
float Width = lerp(2.85,1.48,smoothstep(3.9,12.,Height));
float Barrel = 1-smoothstep(Width,Width+.83,length(Core));
float Carved = lerp(1-smoothstep(3.28,4.1,length(ReefMetres.xy)/PlantScale),Barrel,Upper);
Carved *= 1-smoothstep(17,20.5,Height);
float2 Plane = Cast.xy*2-1;
float3 Unit = float3(Plane,1-abs(Plane.x)-abs(Plane.y));
Unit.xy -= sign(Plane)*saturate(-Unit.z);
float3 Wall = normalize(float3(Radial*Unit.z+Along*Unit.x,Unit.y));

// Repeat whole colonies, in metres. Two phases cross at the relief edge.
// Quantise the count, never the position, so the last wraps onto the first.
float Count = max(1,round(5.05*PlantScale));
float2 Cells = float2(Belt.x*Count,ReefMetres.z/3.2);
DX.y = ddx(Height)/5.6;
DY.y = ddy(Height)/5.6;
float2 Span = float2(Count,5.6*PlantScale/3.2);
float2 D1 = DX*Span*.74, D2 = DY*Span*.74;
float2 Other = Cells+float2(.314,.438);
float4 Pits = Texture2DSampleGrad(LeafPores,LeafPoresSampler,Cells,D1,D2);
float4 Pits2 = Texture2DSampleGrad(LeafPores,LeafPoresSampler,Other,D1,D2);
float4 Grit = Texture2DSampleGrad(LeafGrit,LeafGritSampler,Cells,D1,D2);
float4 Grit2 = Texture2DSampleGrad(LeafGrit,LeafGritSampler,Other,D1,D2);
float Share = smoothstep(.38,.625,Patina+.69*(Pits2.b-Pits.b));
Pits = lerp(Pits,Pits2,Share);
Grit = lerp(Grit,Grit2,Share);
float2 Micro = Pits.xy*2-1;
float3 Pore = float3(Micro,1-abs(Micro.x)-abs(Micro.y));
Pore.xy -= sign(Micro)*saturate(-Pore.z);
Pore = normalize(Pore);
float3 Cut = float3(Along*Pore.x,Pore.y);
float Intact = smoothstep(.10,.88,Cast.a)*smoothstep(.05,.60,dot(Wall.xy,Radial));
float3 Ground = normalize(lerp(Wall,Axis,Intact*(.53-.32*Upper)));
Wall = normalize(Ground*max(.34,Pore.z)+(Cut-dot(Cut,Ground)*Ground)*(.68+.45*Intact));
float4 Stone = lerp(Bed,Grit,(.17+.62*Intact)*(1-.51*Upper));
float Shell = Cast.a*lerp(1,Pits.a,Intact);
float3 Body = Stone.rgb*lerp(.24,1.,Shell)+float3(.026,.002,.001)*(1-Shell);
Colour = lerp(Colour,Body,Carved);
Normal = normalize(lerp(Normal,Wall,Carved));
Roughness = lerp(Roughness,Stone.a,Carved);
ReefOcclusion = lerp(ReefOcclusion,max(.38,Shell),Carved);
Deposit.a = lerp(Deposit.a,Shell,Carved);
'''

FAN_SCALE = r'''
float2 Chart = frac((UV.xy+float2(1,0))*float2(4,2));
float Inset = min(.465-abs(Chart.x-.5),.211-abs(frac(2*Chart.y)*.5-.25));

'''

CUT_GRAIN = r'''// Mix stone at two fixed physical scales rather than stretching a chart.
float Fine = 1-smoothstep(-.002,.017,Inset);
float3 GrainDX = ddx(Site)*1.98;
float3 GrainDY = ddy(Site)*1.98;
[branch] if (UV.x < 0 && Fine > 0)
{
    float3 EdgeSite = Site * 3;
    EdgeSite.z *= -1;
    GrainDX.z *= -1;
    GrainDY.z *= -1;
    E = lerp(E, Texture2DSampleGrad(LeafRough,LeafRoughSampler,EdgeSite.yz,GrainDX.yz,GrainDY.yz),Fine);
    N = lerp(N, Texture2DSampleGrad(LeafRough,LeafRoughSampler,EdgeSite.xz,GrainDX.xz,GrainDY.xz),Fine);
    U = lerp(U, Texture2DSampleGrad(LeafRough,LeafRoughSampler,EdgeSite.xy,GrainDX.xy,GrainDY.xy),Fine);
}
'''

HANGING = r'''// The near fan has a chart on each side and a split inside its throat.
float FanChalk = 0;
float2 Petal = UV.xy+float2(1,0);
float4 SkinBed = Texture2DSampleBias(LeafFan,LeafFanSampler,Petal,-.38);
float4 SkinCast = Texture2DSampleBias(LeafFace,LeafFaceSampler,Petal,-.38);
if (UV.x < 0)
{
    float2 Oct = SkinCast.xy*2-1;
    float3 Local = float3(Oct,1-abs(Oct.x)-abs(Oct.y));
    Local.xy -= sign(Oct)*saturate(-Local.z);
    const float3 Bearings[8] = {
        float3(-0.81915204,-0.57357644,1),
        float3(0.74314483,0.66913061,-1),
        float3(-0.99254615,-0.12186934,1),
        float3(0.97029573,0.24192190,-1),
        float3(-0.50000000,0.86602540,1),
        float3(0.40673664,-0.91354546,1),
        float3(-0.93358043,-0.35836795,1),
        float3(0.48480962,-0.87461971,-1)
    };
    float2 Page = Petal * float2(4,2);
    float3 Basis = Bearings[min(7,(int)Page.x+4*(int)Page.y)];
    float2 Direction = Basis.xy;
    float2 Surface = Direction*Local.x + float2(-Direction.y,Direction.x)*Local.z*Basis.z*(frac(Page.y)>.5?1:-1);
    float3 Bent = normalize(float3(Arm*Surface.x+Across*Surface.y,Local.y));
    float3 Fold = normalize(Bent+(Detail-Bent*dot(Detail,Bent))*.38);
    // Warm iron below the lip. The floor keeps diffuse colour in shade.
    float Hollow = 1-smoothstep(.32,.89,SkinCast.a);
    float3 Bowl = lerp(SkinBed.rgb,SkinBed.rgb*float3(.56,.29,.16)+float3(.022,.002,.0006),Hollow);
    // Both sides use the same root-to-tip interval. Keep the dark veins
    // and recessed cups, with chalk creeping farther down between them.
    float Age = saturate((Chart.x-.035)/.93);
    float Tip = smoothstep(.59,.95,Age+.11*(Patina-.5)+.046*(Crust-.5));
    float TipSalt = Tip*smoothstep(.18,.48,SkinBed.r)*smoothstep(.46,.96,SkinCast.a);
    float3 ShellTint = float3(.86,.312,.21)*(.86+.18*Patina);
    Bowl = lerp(Bowl,max(Bowl,ShellTint),TipSalt*.58*(1-saturate(abs(ReefPigment))));
    float3 Calyx = Bowl*lerp(.29,1.,SkinCast.a)*(.78+.32*Crust);
    // At the return the unwrap is pinched around each notch. Reuse the
    // projected eight-metre crust on the entire cut, including the normal.
    float Rim = 1-smoothstep(-.001,.009,Inset);
    float Broken = saturate(.61*Crust+.53*Patina+.22*Tip-.14);
    float3 CutGrain = lerp(float3(.56,.222,.117),float3(.815,.51,.338),Broken);
    // The blue channel marks pinched UVs in deep folds. Replace the
    // stretched impression there with stone in physical metres.
    float Pinch = smoothstep(.06,.81,SkinCast.b);
    float3 Notch = lerp(float3(.37,.069,.04),ShellTint,Tip*.58);
    Calyx = lerp(Calyx,Notch*(.69+.33*Crust),Pinch);
    // A fresh break on the red fans exposes chalk in patches. The
    // return near the trunk is still iron-rich, even on the thin cuts.
    float3 GrainPhase = ReefMetres.xyz;
    float Scallop = sin(dot(GrainPhase,float3(3.1,4.5,6.2)))
                  + .57*sin(dot(GrainPhase,float3(-7.4,9.7,4.1)));
    float Worn = smoothstep(-.10,.34,Scallop+.46*(Patina-.5)+.28*(Crust-.5));
    float Reach = smoothstep(.22,.68,Age+.055*Scallop);
    float3 Iron = lerp(float3(.273,.039,.021),float3(.389,.08,.038),Broken);
    float3 Edge = lerp(Iron,CutGrain,Reach*(.12+.88*Worn));
    CutGrain = lerp(Edge,CutGrain,saturate(abs(ReefPigment)));
    Calyx = lerp(Calyx,CutGrain*(.83+.20*Crust),Rim);
    Rim = max(Rim,Pinch);
    Fold = normalize(lerp(Fold,Axis+(Detail-Axis*dot(Detail,Axis))*.95,Rim));
    SkinBed.a = lerp(SkinBed.a,.83,Rim);
    SkinCast.a = lerp(SkinCast.a,.62+.38*Crust,Rim);
    Hollow *= 1-Rim;
    float Present = smoothstep(.8,2.3,length(Core));
    // Recover the pale outer crust after pigmenting the body. Protect
    // dark cups and veins with the same growth and relief terms as coral.
    FanChalk = Present*TipSalt*(1-Pinch)*(1-Rim);
    Colour = lerp(Colour,Calyx,Present);
    Normal = normalize(lerp(Normal,Fold,Present));
    Roughness = lerp(Roughness,lerp(SkinBed.a,.96,Hollow),Present);
    ReefOcclusion = lerp(ReefOcclusion,max(.35,SkinCast.a),Present);
    Deposit.a = lerp(Deposit.a,SkinCast.a,Present);
}
'''

LOBES = r'''// Top and return are separate charts with outward poles.
if (UV.x>1.5)
{
    float2 Print = UV.xy-float2(2,0);
    float4 Bed = Texture2DSampleBias(LeafBed,LeafBedSampler,Print,-.32);
    float4 Cast = Texture2DSampleBias(LeafCast,LeafCastSampler,Print,-.32);
    float2 Plane = Cast.xy*2-1;
    float3 Unit = float3(Plane,1-abs(Plane.x)-abs(Plane.y));
    Unit.xy -= sign(Plane)*saturate(-Unit.z);
    Unit.z *= frac(Print.y*3)>.658 ? -1 : 1;
    float3 Wall = normalize(float3(Arm*Unit.x+Across*Unit.y,Unit.z));
    Normal = normalize(Wall+(Detail-dot(Detail,Wall)*Wall)*.32);
    // Fade from the petal impression to physically projected grain on its narrow return.
    float2 Cell = frac(Print*float2(4,3));
    float Margin = min(.465-abs(Cell.x-.5),Cell.y > .658 ? .155-abs(Cell.y-.83) : .294-abs(Cell.y-.329));
    float Return = 1-smoothstep(-.008,.009,Margin);
    float3 GrainNormal = normalize(Axis+(Detail-dot(Detail,Axis)*Axis)*.81);
    Normal = normalize(lerp(Normal,GrainNormal,Return));
    ReefOcclusion = max(.36,Cast.a);
    Colour = Bed.rgb*lerp(.23,1.,Cast.a)*(.80+.24*Crust);
    Colour = lerp(Colour,float3(.68,.394,.241)*(.38+.72*Skin.x),Return*.74);
    Roughness = Bed.a;
    Deposit.a = Cast.a;
}
'''

PIGMENT = r'''
// The red channel carries the mineral body. The other two channels
// recover the pale crust without washing out the veins and cup floors.
float3 Jade = float3(.026,.245,.016)*Colour.r + float3(.043,.226,.037)*Colour.g;
float3 Turquoise = float3(.024,.311,.354)*Colour.r + float3(.205,.37,.315)*Colour.g;
// Keep mineral colour in pits and lift the open faces towards teal.
float BlueCrown = saturate(ReefPigment-1);
float FaceWeight = smoothstep(.018,.135,Colour.r)*smoothstep(.30,.71,Deposit.a);
float3 SeaBlue = Colour.r*float3(.26,1.50,2.29)+Colour.g*float3(.12,.38,.61);
SeaBlue = min(SeaBlue,float3(.27,.60,.865));
Turquoise = lerp(Turquoise,SeaBlue,.025+.975*FaceWeight);
ReefOcclusion = lerp(ReefOcclusion,1.,BlueCrown*FaceWeight*.42);
Colour = lerp(Colour,lerp(Jade,Turquoise,BlueCrown),saturate(ReefPigment));
'''

# Keep the mineral colours on the crowns. The rosettes have a paler
# ground except down the pits and in the centre.
ROSETTE_PIGMENT = r'''
float Bloom = smoothstep(.095,.36,Colour.r)*smoothstep(.41,.87,Deposit.a);
float3 Lime = Colour.r*float3(.045,.78,.039)+Colour.g*float3(.073,.18,.055);
float3 Aqua = Colour.r*float3(.068,.686,.786)+Colour.g*float3(.219,.31,.35);
Lime *= lerp(.32,1.14,Bloom);
Aqua *= lerp(.43,1.16,Bloom);
// Carry pigment down the cup wall. A shallow lip goes back to the
// ground colour first, so small cups read smaller than the deep ones.
float Basin = 1-smoothstep(.09,.30,Colour.r)*smoothstep(.35,.74,Deposit.a);
float Fill = Basin*(.73+.41*Crust);
Lime = max(Lime,float3(.029,.207,.041)*Fill);
Aqua = max(Aqua,float3(.015,.201,.206)*Fill);
Colour = lerp(Colour,lerp(Lime,Aqua,saturate(abs(ReefPigment)-1)),saturate(abs(ReefPigment)));
'''

# Sample the same direct cast used on the stalk. The weights below select
# the pore mouths from sculpted depth, independent of mineral brightness.
BUD_HEEL = r'''
// The bud's recessed walls have their own UV strip on every level.
// Blend the wall lighting toward the outer shell around the heel.
// Keep the lip itself and the narrower upper part of the bud unchanged.
float WallDepth = min(UV.y,1-UV.y);
float Heel = step(.808,UV.x)*smoothstep(.02,.14,WallDepth)*(1-smoothstep(.28,.54,Height));
float3 Shell = normalize(float3(ReefMetres.xy,.012*PlantScale));
StoneAxis = normalize(lerp(StoneAxis,Shell,.79*Heel));
'''

BUDS = r'''
float3 StoneAxis = normalize(Parameters.TangentToWorld[2]);
float PlantScale = max(.01,length(ReefBearing.xy));
float Height = saturate(ReefMetres.z/(PlantScale*LOCAL_HEIGHT));
HEEL_NORMAL
float3 Site = ReefMetres.xyz/lerp(.63,1.09,saturate(PlantScale*.33));
float3 Weights = pow(abs(StoneAxis),6);
Weights /= max(dot(Weights,1),.001);
float2 X = float2(Site.y,-Site.z);
float2 Y = float2(Site.x,-Site.z)+float2(.37,.41);
float2 Z = Site.xy+float2(.52,.24);
float4 E = Texture2DSampleBias(LeafCast,LeafCastSampler,X,-.45);
float4 N = Texture2DSampleBias(LeafCast,LeafCastSampler,Y,-.45);
float4 U = Texture2DSampleBias(LeafCast,LeafCastSampler,Z,-.45);
float4 Pore = E*Weights.x+N*Weights.y+U*Weights.z;
float4 Bed = Texture2DSample(LeafBase,LeafBaseSampler,X)*Weights.x
           + Texture2DSample(LeafBase,LeafBaseSampler,Y)*Weights.y
           + Texture2DSample(LeafBase,LeafBaseSampler,Z)*Weights.z;
float3 Slope = float3(0,E.x-.5,.5-E.y)*Weights.x
             + float3(N.x-.5,0,.5-N.y)*Weights.y
             + float3(U.x-.5,U.y-.5,0)*Weights.z;
// The underside rolls through all three projections in a few pixels.
// Ease the normal near the contact line to avoid sharp isolated glints.
float Relief = lerp(.55,1.94,smoothstep(.08,.29,Height));
float3 Normal = normalize(StoneAxis+(Slope-StoneAxis*dot(Slope,StoneAxis))*Relief);
float Cavity = 1-smoothstep(.15,.45,Pore.b);
float Depth = lerp(.45,1.,smoothstep(.22,.84,Pore.a));
float Highlight = saturate(.8*Bed.r+.38*Bed.g+.32*Pore.b);
float3 Colour = BODY_COLOUR;
Colour *= (.50+Highlight)*Depth;
float Roughness = lerp(.82,.96,max(Cavity,1-smoothstep(.04,.26,Height)));
float ReefOcclusion = max(.36,Pore.a);
float Frost = ReefWinter*smoothstep(.015,.62,max(ReefCover,ReefAffinity));
Colour = lerp(Colour,float3(.62,.716,.78),Frost*smoothstep(.32,.93,Normal.z)*Pore.a*.35);
'''

def install_small_reef(name, mat, source, destination):
    # Copy the authored meshes in the editor only. This preserves their
    # collision, reductions, vertex spring masks and placement pivots.
    target = destination+'/SM_'+name
    library = unreal.EditorAssetLibrary
    mesh = unreal.load_asset(target) if library.does_asset_exist(target) else library.duplicate_asset(source,target)
    if not mesh or len(mesh.get_editor_property('static_materials')) != 1:
        raise RuntimeError('Unexpected material layout on '+source)
    mesh.set_material(0,mat)
    if not library.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+target)
    levels = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem).get_lod_count(mesh)
    original = unreal.load_asset(source)
    counts = [mesh.get_num_triangles(i) for i in range(levels)]
    if counts != [original.get_num_triangles(i) for i in range(levels)]:
        raise RuntimeError('Unexpected mesh change on '+target)
    print(name, counts)


def bud_materials(records):
    for setup, name, height, tint in [
        ('020014AA','ReefBud','.465662',
         'lerp(lerp(float3(.24,.024,.008),float3(.56,.086,.028),Height),'
         'float3(.85,.55,.35),smoothstep(.55,.99,Height))'
         '*lerp(float3(1,1,1),float3(.43,.12,.11),Cavity)'),
        ('020014AE','ReefWedge','.350125',
         'lerp(float3(.010,.066,.063),float3(.086,.366,.375),smoothstep(.035,.335,Height))'
         '*lerp(float3(1,1,1),float3(.17,.31,.232),Cavity)')]:
        maps = {k:unreal.load_asset(MATERIALS+'/T_'+t) for k,t in [('base','TBed'),('cast','TCast')]}
        shader = BUDS.replace('LOCAL_HEIGHT',height).replace('BODY_COLOUR',tint)
        shader = shader.replace('HEEL_NORMAL', BUD_HEEL if name == 'ReefBud' else '')
        candidate = cloud.vegetation.build_surface(maps, records[setup], reef_code=shader)
        mat = cloud.save_material(candidate, MATERIALS+'/M_'+name)
        mesh = 'SM_CoralBud' if name == 'ReefBud' else 'SM_TurquoiseWedge'
        install_small_reef(name, mat, WORLD+'SpottedFans/Plants/'+mesh, PLANTS)


def trial_finish(name, source, begin, end, replacement):
    # Trial materials are separate packages. Keep the authored texture
    # bindings and weather graph, including the site's winter cover.
    library = unreal.EditorAssetLibrary
    target = MATERIALS+'/M_'+name
    original = unreal.load_asset(source).get_material(0)
    master = (unreal.load_asset(target) if library.does_asset_exist(target)
              else library.duplicate_asset(original.get_path_name().split('.')[0],target))
    def surface(mat):
        nodes = [node for node in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
                 if node.get_outer() == mat and end in node.get_editor_property('code').replace('\r','')]
        if len(nodes) != 1:
            raise RuntimeError('Missing or ambiguous surface for '+name)
        return nodes[0]
    code = surface(original).get_editor_property('code').replace('\r','')
    start = code.index(begin)
    updated = code[:start] + replacement + code[code.index(end,start):]
    surface(master).set_editor_property('code',updated)
    unreal.MaterialEditingLibrary.recompile_material(master)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(master)
    if errors or not library.save_loaded_asset(master,only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save {target}: {errors}')
    return master


SCHIST = r'''
// Keep the low stones mostly bare. Gather colonies on the shoulders
// and damp hollows of the shafts and on the bearing below the slab.
float colony = .5+.23*sin(7*q.x+4*q.y+1.3*sin(q.z*4))+.24*cos(6*q.z-5*q.y+3*q.x);
float shelf = smoothstep(.06,.76,ModelNormal.z);
float hollow = 1-smoothstep(.10,.57,surface.a);
float habitat = .42*mineral.g+.58*colony+.12*shelf+.11*hollow;
float lichen = smoothstep(.43,.74,habitat);
float cover = smoothstep(.33,.635,habitat);
float patch = lerp(.42*smoothstep(.7,.99,lichen),.94*cover,Vertex);
float pore = 1-smoothstep(.165,.316,mineral.r);
float inclusion = smoothstep(.58,.89,.68*mineral.g+.32*(1-mineral.b));
float ash = .021+.105*mineral.r+.216*mineral.r*mineral.r+.017*(mineral.b-.5);
float3 stone = float3(1.015,1,.975);
float3 growth = lerp(float3(.052,.127,.051),float3(.179,.367,.134),mineral.b);
growth = lerp(growth,lerp(float3(.035,.126,.060),float3(.105,.355,.155),mineral.b),Vertex);
float3 Colour = ash*lerp(stone,growth,patch)*(1-.68*pore)*(1-.47*inclusion);
float Metallic = 0;
float Roughness = .60+.27*surface.b;
float AO = lerp(.57,1,surface.a);
'''

def lichen_material():
    path = WORLD+'LichenPillars/SM_Lichen'
    finish = trial_finish('ReefSchist',path+'Balance','float exposed =','MkOutNormal=Normal;MkOutRoughness=Roughness;MkOutAO=AO;MkOutMetallic=Metallic;return Colour;',SCHIST)
    for suffix in ('Balance','Taper','Column','Low'):
        install_small_reef('Reef'+suffix,finish,path+suffix,STONES)


CHALK = r'''
float3 TintedChalk = lerp(float3(.47,.714,.466),float3(.443,.762,.865),BlueCrown);
Colour = lerp(Colour,max(Colour,TintedChalk*(.86+.18*Patina)*(.78+.32*Crust)*lerp(.29,1.,SkinCast.a)),.58*FanChalk*saturate(abs(ReefPigment)));
'''

BANKS = r'''
float Shore = 1-smoothstep(8,38,ReefMetres.w);
float Line = ReefMetres.z+.48*(Patina-.5)+.10*(Crust-.7);
float Wet = (1-smoothstep(.24,.71,Line))*lerp(.82,.98,Shore);
float Weed = smoothstep(.245,.62,Patina+.14*(1-Deposit.a))*Wet;
float Salt = (1-smoothstep(.02,.08,min(abs(Line-.53),abs(Line-1.32))))*smoothstep(.4,.7,Patina);
Colour = lerp(Colour,float3(.75,.402,.223),.18*Salt*Crust);
Colour = lerp(Colour,float3(.112,.146,.066)*(.44+.76*Crust),Weed);
Roughness -= Wet*.11;
if (UV.x > 1.5)
{
    Colour = float3(.69,.55,.37)*saturate(UV.y*UV.y);
    ReefOcclusion = .9;
}
Colour *= lerp(1.,1.15,BlueCrown);
'''

SHADER = r'''// Pre-wind placement in metres keeps small pits independent of scale.
// Store slopes, pore shade and salt together to avoid a second tri-planar read.
float4 Deposit = Texture2DSample(LeafBase,LeafBaseSampler,UV.xy);
float PlantScale = max(.01,length(ReefBearing.xy));
float2 Arm = ReefBearing.xy/PlantScale;
float2 Across = float2(Arm.y,-Arm.x);
float3 Axis = normalize(Parameters.TangentToWorld[2]);
float3 Weight = pow(abs(Axis),3);
Weight /= max(dot(Weight,float3(1,1,1)),0.001);
float3 Site = ReefMetres.xyz/8.0;
FAN_SCALE
float4 E = Texture2DSampleBias(LeafRough,LeafRoughSampler,float2(Site.y,-Site.z),-.6);
float4 N = Texture2DSampleBias(LeafRough,LeafRoughSampler,float2(Site.x,-Site.z),-.6);
float4 U = Texture2DSampleBias(LeafRough,LeafRoughSampler,Site.xy,-.6);
CUT_GRAIN
float2 Skin = E.ba*Weight.x+N.ba*Weight.y+U.ba*Weight.z;
float Crust = PORES;
float Patina = Skin.y;
float3 Detail = float3(0,E.xy*2-1)*Weight.x + float3(N.x*2-1,0,N.y*2-1)*Weight.y
              + float3(U.x*2-1,1-U.y*2,0)*Weight.z;
float3 Normal = normalize(Axis + (Detail-dot(Detail,Axis)*Axis)*CRUST_STRENGTH);
float ReefOcclusion = (.67+.33*Deposit.a)*(.81+.19*Crust);
float3 Colour = Deposit.rgb * lerp(.66,1.09,Crust) * (.76+.42*Patina);
float Ridge = smoothstep(.57,.996,Skin.x)*Deposit.a*Deposit.a;
Colour = lerp(Colour,float3(.85,.45,.218),Ridge*RIDGE_GAIN);
float Roughness = .69+.17*Patina+.048*Deposit.a;
CARVING
WEATHERING
// Keep the crystal on the exposed rims. The floor of a calyx is sheltered.
float Frost = ReefWinter*smoothstep(.015,.62,max(ReefCover,ReefAffinity));
Frost *= smoothstep(.52,.98,Deposit.a)*smoothstep(.20,.92,Normal.z)*(.23+.18*Ridge);
Colour = lerp(Colour,float3(.62,.716,.78),Frost);
'''


def texture(folder, name, normal=False, colour=False):
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(folder/(name+'.png')), destination_path=MATERIALS,
                           destination_name='T_'+name, replace_existing=True, automated=True,
                           save=False, factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(MATERIALS+'/T_'+name)
    settings = unreal.TextureCompressionSettings
    tex.set_editor_property('compression_settings', settings.TC_NORMALMAP if normal else settings.TC_BC7)
    tex.set_editor_property('srgb', colour)
    tex.set_editor_property('never_stream', False)
    if not unreal.EditorAssetLibrary.save_loaded_asset(tex, only_if_is_dirty=False):
        raise RuntimeError(name)
    return tex


def install(folder, setup, name, record, mat, sizes):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    path = PLANTS+'/SM_'+name
    saved = cloud.SOURCE, cloud.STAGING
    try:
        cloud.SOURCE, cloud.STAGING = folder, '/Game/_LocalArtAuditions/Vissidal/Temporary'
        sources = [cloud.import_level(setup, n) for n in range(len(sizes))]
    finally:
        cloud.SOURCE, cloud.STAGING = saved
    mesh = (unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path)
            else unreal.EditorAssetLibrary.duplicate_asset(sources[0].get_path_name(), path))
    # Replacing the first five levels alone would keep the obsolete
    # distant proxy on an existing six-level trial mesh.
    if editor.get_lod_count(mesh) > len(sizes) and not editor.remove_lods(mesh):
        raise RuntimeError('Cannot clear stale levels on '+name)
    for level, source in enumerate(sources):
        if editor.set_lod_from_static_mesh(mesh, level, source, 0, True) != level:
            raise RuntimeError('Missing reef level')
        if editor.get_num_uv_channels(mesh, level) != 3:
            raise RuntimeError('Reef UVs changed')
    if setup == '020014AF':
        # UV0.x carries a tile id. Half floats above two move an edge by
        # up to four texels on the unique inside wall of a rosette cup.
        for level in range(len(sizes)):
            settings = editor.get_lod_build_settings(mesh, level)
            settings.set_editor_property('use_full_precision_u_vs', True)
            editor.set_lod_build_settings(mesh, level, settings)
    mesh.set_editor_property('static_materials', [unreal.StaticMaterial(material_interface=mat,
        material_slot_name='Stone')])
    for level in range(len(sizes)):
        editor.set_lod_material_slot(mesh, 0, level, 0)
    set_switches(mesh, sizes)
    extent = record['maximum_local_displacement_cm']
    for direction in ('positive', 'negative'):
        mesh.set_editor_property(direction+'_bounds_extension', unreal.Vector(extent, extent, extent))
    cloud.collision(mesh, record)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+name)
    print(name, [mesh.get_num_triangles(i) for i in range(len(sizes))],
          mesh.get_bounds().sphere_radius, list(editor.get_lod_screen_sizes(mesh)))


def set_switches(mesh, sizes):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not editor.set_lod_screen_sizes(mesh, sizes):
        raise RuntimeError('Cannot set reef switches')
    actual = list(editor.get_lod_screen_sizes(mesh))
    if len(actual) != len(sizes) or any(abs(a-b) > 1e-5 for a,b in zip(actual, sizes)):
        raise RuntimeError('Incorrect reef switches: '+str(actual))


def build(folder, materials_only=False, crown_only=False):
    require_no_play_session('Vissidal study')
    records = json.loads((cloud.SOURCE/'payload.json').read_bytes())['assets']
    maps = dict(base=texture(folder,'Growth',colour=True), rough=texture(folder,'Crust'))
    for setup, name, strength in [('020014A5','ReefCrown','1.13'),('020014AF','ReefRosette','.46')]:
        crown = name == 'ReefCrown'
        prefix = 'C' if crown else 'R'
        maps = dict(base=maps['base'], rough=maps['rough'],
                    bed=texture(folder,prefix+'Bed',colour=True),
                    cast=texture(folder,prefix+'Cast'))
        if crown:
            maps.update(fan=texture(folder,'FBed',colour=True), face=texture(folder,'FCast'),
                        stem=texture(folder,'SBed',colour=True),shaft=texture(folder,'SCast'))
            maps.update(grit=texture(folder,'TBed',colour=True), pores=texture(folder,'TCast'))
        shader = SHADER.replace('CRUST_STRENGTH',strength)
        shader = shader.replace('FAN_SCALE', FAN_SCALE if crown else '')
        shader = shader.replace('CUT_GRAIN', CUT_GRAIN if crown else '')
        shader = shader.replace('CARVING', FLUTES if crown else LOBES)
        shader = shader.replace('WEATHERING',HANGING+PIGMENT+CHALK+BANKS if crown else ROSETTE_PIGMENT)
        shader = shader.replace('RIDGE_GAIN','(.072+.094*Patina)' if crown else '.035')
        shader = shader.replace('PORES','smoothstep(.02,.84,Skin.x)' if crown else '.55+.45*Skin.x')
        record = records[setup]
        candidate = cloud.vegetation.build_surface(maps, record, reef_code=shader)
        mat = cloud.save_material(candidate, MATERIALS+'/M_'+name)
        if not materials_only and (crown or not crown_only):
            install(folder, setup, name, record, mat, SCREEN_SIZES[setup])
    bud_materials(records)
    lichen_material()
    print('REEF READY', PLANTS, STONES)
