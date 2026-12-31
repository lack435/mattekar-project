"""Seasonal response of the placed temperate trees, flowering bushes and ferns (ADR 0062).

Spring uses growth at each root to colour the full Default crown. Only the new shoots on the
outside of the fir catch the brighter green. Autumn turns the same full broadleaf crowns
at eligible sites (primitive data 15), leaving evergreen needles and fruit alone.

The winter response is the season weight MPC_AcWorld.SeasonWinter times the instance's winter cover (scenery HISM
custom float 2, the terrain's season cover at the plant's root, written by the streamer for the models in
AcSeasonVegetation::IsWinterResponsiveScenery). Broadleaf trees also read a static placement's winter affinity
(custom primitive data 12), and the fern a biome clump's cover (float 4). Default writes 0 to all season weights
and keeps the original plant. The responses sit outside the surface tier gates, independent of Weather Effects
and Surface Detail.

The responses:
- conifers take a fine needle dusting on their sky-exposed boughs;
- bare-crown broadleaf trees shed cards in Winter in the opacity mask at every wind distance.
  The oak retains the same low forks as its summer crown.
- wetland trees (M_SwampYellowLeaves) go dormant under sky-exposed snow dusting and glints (#8230); at the
  bare-crown cover they shed bough by bough and swap to their bare wood (#8584);
- the flowering bushes drop their blooms and mute their leaves;
- the tall fern dies back: most generated clumps disappear, the rest turn pale and frosted. A placement with retail
  collision (the scenery world fern) only browns and settles: AcSeasonCollisionGuard grants the cull (custom primitive
  data VANISH_PERMISSION_INDEX) to collision-free dressing alone (#8621).

Each step is idempotent: it finds its own nodes by description and refreshes or rebuilds them, so an importer and
apply_winter_vegetation.py can both run it.
"""
import unreal

import precision_field
from snow_glint_graph import SAMPLE_DESCRIPTION, SNOW_SHADING_INCLUDE, apply_surface_glints

WORLD_MPC = '/Game/Mattekar/RuntimeContent/MPC_AcWorld'
SPRING_INCLUDE = '/Plugin/AcBridge/Private/AcSpringCrown.ush'
AUTUMN_INCLUDE = '/Plugin/AcBridge/Private/AcAutumnCrown.ush'
SPRING_GROWTH = 'Spring growth at tree root'
FIR_TIP = 'Spring outer fir sprays'
COVER_INDEX = 2
# AcPrimitiveDataSlots::SeasonVanishAllowed: 1 lets a season retire a whole placement, 0 (unset) keeps it.
VANISH_PERMISSION_INDEX = 23

# Needles classify by vertex colour (green above red) and carry baked sky visibility in UV3.x.
DUSTED_CONIFERS = (
    'temperate-perky-tiered-fir', 'temperate-perky-green-fir', 'temperate-perky-sapling',
    'temperate-perky-large-sapling', 'temperate-perky-blue-fir', 'temperate-weathered-ochre-fir',
    'temperate-hanging-great-fir', 'temperate-perky-tall-fir', 'temperate-perky-giant-fir',
    'jungle-canopy', 'red-snag', 'red-spire', 'red-fir', 'darkmoss-fir')
# Leaf-only masters without a sky bake: exposure from the card's world normal.
NORMAL_DUSTED_CONIFERS = ('temperate-bent-evergreen-leaves',)
# Broadleaf crowns whose leaves classify by vertex colour (green above red).
VERTEX_LEAF_BROADLEAF = (
    'temperate-wind-broadleaf', 'temperate-woodland-broadleaf-tree', 'temperate-open-broadleaf-tree',
    'temperate-wide-broadleaf-tree', 'temperate-round-broadleaf-tree', 'temperate-columnar-broadleaf-tree',
    'academy-upright-broadleaf-tree', 'yaraq-apple-tree')
# The twin-trunk, weeping, birch and wetland family: leaf texels by UV role (UV.x < 1.5, 0 <= UV.y <= 1.01),
# the texels that transmit light (autumn_birch_material).
UV_LEAF_BROADLEAF = (
    'temperate-twin-trunk-broadleaf', 'temperate-small-twin-broadleaf', 'temperate-forked-weeping-tree',
    'temperate-marae-broadleaf', 'temperate-green-birch', 'temperate-autumn-birch')
# Leaf-only wetland master (M_SwampYellowLeaves): a dormant canopy under sky-exposed snow dusting (#8230) that sheds
# where the tree reaches the bare-crown cover and swaps to its SM_Bare_* wood (#8584), with Spring and Autumn colour.
DUSTED_WETLAND_LEAVES = ('temperate-wetland-leaves',)
LEAF_ONLY_BROADLEAF = DUSTED_WETLAND_LEAVES
# The wetland bark masters (M_SwampYellowBark, also worn by the forked water tree, and M_SwampLargeGreenBark): a frost
# line on the upper limbs of a tree that goes bare (#8598).
WETLAND_BARK = ('temperate-wetland-bark',)
# The flowering bushes (0x020007A2/A3/A4) and shared mound master (0x02001293/94).
BLOOM_BUSHES = ('temperate-low-bush', 'temperate-violet-bush', 'temperate-gold-bush', 'flowering-mounds')
# The tall fern (M_ForestTallFern), worn by the biome fern clumps and the scenery world fern.
FERNS = ('forest-tall-fern', 'temperate-giant-fern')
# The shrub-stones brush's fronds (M_temperate_world_fern, 0x0200035F, #8578): they stay in place and frost and brown
# in Winter. The brush has no clump role and its stone is a separate master.
FROSTED_BRUSH = ('temperate-world-fern',)

DUSTING = 'Winter needle dusting'
FERN_DIEBACK = 'Winter fern dieback'
FERN_HELPER = 'Winter fern helper'
BARE_CROWN = 'Winter bare crown'
BLOOM_CULL = 'Winter bloom cull'
BUSH_DORMANCY = 'Winter bush dormancy'
# The first-pass thinning on the wind broadleaf (68% of boughs), replaced by the even thinning.
LEGACY_THINNING = 'Winter crown thinning'

LEAF_MASKS = {
    'vertex': 'step(Mask.r+0.001,Mask.g)',
    'uv': '(1-step(1.5,Mask.x))*step(0,Mask.y)*step(Mask.y,1.01)',
    # A leaf-only master (the wetland leaves): every texel is a leaf. The large green wetland tree's leaf UVs
    # fall outside the uv role's range, so it stayed summer green under the uv mask.
    'all': '1.0',
}

# Needles open to the sky take a fine, cool dusting. Ordinary firs carry no UV3.y snow weights, so this never
# reads the resting-snow path. Each bough's pivot varies the load so the crown stays broken.
DUSTING_WEIGHT = '''
float Winter=saturate(Season)*saturate(Cover);
float Needle=NEEDLE;
float Exposed=EXPOSED;
float Bough=frac(sin(dot(floor(Pivot.xy*10.0),float2(12.9898,78.233)))*43758.5453);
float W=Winter*Needle*Exposed*min(0.78,lerp(0.45,0.78,Bough)*max(1.0,Cover));
'''
DUSTING_ALBEDO = 'AcSnowShadeAlbedo(AcSnowAlbedo*1.15,Parameters.TangentToWorld[2],0.6,Parameters.CameraVector)'
DUSTING_CODE = '''
[branch] if (Tip.x>0.0)
{
    float Flush=Tip.y*lerp(0.30,1.0,Exposed)*lerp(0.66,1.0,Bough);
    return AcSpringNeedle(Surface,Tip.x*Needle,Flush,Transmission);
}
float3 Snow=DUSTING_ALBEDO;
LEAF_DETAIL
return lerp(Surface,Snow*Gain,W);
'''
# The dusting is the shared settled snow (AcSnowShading.ush, #7939), a little brighter on the needle tips, with a
# softer sky tint: a card's normal is only roughly the bough's.
SKY_EXPOSURE = 'smoothstep(0.12,0.55,Sky.x)'
NORMAL_EXPOSURE = 'smoothstep(0.15,0.75,abs(normalize(Sky).z))'

# A bare broadleaf crown (#7943). Trees go bare with the climate, not with the snow at their own root: a tree on
# a marsh edge or a cleared yard beside winter land is still a winter tree. The weight is the season times the
# larger of the scenery instance's root cover (HISM float 2) and a static placement's winter affinity (custom
# primitive data 12, AcPrimitiveDataSlots::WinterAffinity, written for every outdoor static), reaching full winter from
# 16% cover. Clamp the climate first so even a fully covered tree follows the entire toggle ease.
# Riverbank root cover can be as low as 0.18 in a fully wintry stand.
# Finish dropping leaves before the reduced scaffold can be selected.
# Mirrors HasWinterRoots in AcVegetationWindDomain.
TREE_WEIGHT_CODE = 'return saturate(Season)*saturate(max(Instance,Static)/0.16);'
STATIC_AFFINITY_INDEX = 12
# Spring pigment on the scenery component, independent of the season and the instance's cover.
SPRING_PALETTE_INDEX = 13
WINTER_WIND_INDEX = 14
# BindAutumnCrown enables outdoor deciduous components outside protected climates.
AUTUMN_CROWN_INDEX = 15
# Set to 1 once settled Winter has swapped onto the pose-baked SM_Bare_* mesh (#8514).
WINTER_POSE_BAKED_INDEX = 16
# Timing offset and copper fraction. Later turners hold olive in low, wet ground.
AUTUMN_COLOURS = {
    'temperate-wind-broadleaf': (0.04, 0.84),
    'temperate-round-broadleaf-tree': (0.08, 0.96),
    'temperate-open-broadleaf-tree': (0.05, 0.28),
    'temperate-twin-trunk-broadleaf': (0.00, 0.67),
    'temperate-small-twin-broadleaf': (0.07, 0.92),
    'temperate-marae-broadleaf': (0.04, 0.72),
    'temperate-green-birch': (0.08, 0.06),
    'temperate-autumn-birch': (0.12, 0.45),
    'temperate-forked-weeping-tree': (-0.18, 0.12),
    'temperate-wetland-leaves': (-0.23, 0.08),
    'yaraq-apple-tree': (-0.04, 0.08),
}
# Inner leaves, outer sprays, flecks and an ochre base on the early twins.
RUSSET = ((0.76, 0.052, 0.068), (1.08, 0.22, 0.048), (0.74, 0.72, 0.08), (0.46, 0.385, 0.054))
SPRING_PALETTES = {
    'temperate-twin-trunk-broadleaf': RUSSET,
    'temperate-small-twin-broadleaf': RUSSET,
    'temperate-autumn-birch': ((1.17, 0.055, 0.13), (2.53, 0.19, 0.18)),
    'temperate-green-birch': ((1.58, 0.30, 0.035), (2.51, 1.67, 0.07), (2.74, 2.57, 0.085)),
}
# Winter sheds foliage in the mask. Wind offsets stop at a distance, which
# would otherwise unfold every twig back into a full crown (#8143).
BOUGH_MASK_CODE = '''
if (Winter<=0.0 || LEAF<0.5) return Surface;
float Gate=frac(dot(floor(Pivot*0.5),float3(0.754878,0.569841,0.438579))+Random);
return Winter>Gate ? 0.0 : Surface;
'''
# A masked material clips all leaves at once if we multiply opacity by 1-Winter. Stagger the fall
# by the authored red tint (constant across a card) or small sprays on each wind bough. Use
# stable gates so reversing the ease restores the same sprays, including in the shadow pass.
CROWN_MASK = 'Winter bare crown mask'
LEGACY_LACE = 'Winter bare crown lace'
CARD_MASK_CODE = '''
float Gate=frac(round(Mask.r*255.0)*0.618034+Random);
return Winter>Gate && LEAF>0.5 ? 0.0 : Surface;
'''
ORCHARD_MASK_CODE = '''
if (LEAF<0.5 && (Flags.y>0.5 || Mask.r<0.12))
{
    // Fruit and stalks go together even on a fully leafed-out spring tree.
    float FruitGate=0.6*frac(Pivot.z*0.137+Random);
    return max(Winter,Growth.x)>FruitGate ? 0.0 : Surface;
}
'''

# Selected outer shoots shed their dry leaves last, before the handoff to wood alone.
WIND_MASK_CODE = '''
[branch] if (Loss<=0.0 || LEAF<0.5)
{
    return Surface;
}
if (Loss>=1.0) return 0.0;
float2 Axis=normalize(End.xy-Pivot.xy+float2(0.0001,0.0));
float3 V=Local-Pivot;
float Along=dot(V.xy,Axis);
float Across=dot(V.xy,float2(-Axis.y,Axis.x));
float H=frac(sin(dot(floor(Pivot),float3(31.1,19.9,73.5)))*43758.5453);
float Bough=frac(H*31.0+Random);
float Tip=lerp(100.0,155.0,frac(H*17.0));
float3 D=float3(Along-Tip,Across,V.z-0.13*Along);
if (H<0.18 && dot(D,D)<100.0) return Loss>lerp(0.8,1.0,Bough) ? 0.0 : Surface;
// Hundreds of leaves overlap on a wind bough. Thin its sprays progressively in rest space
// so the last boughs lose density too, even when their wood is still moving with the ease.
float Spray=frac(52.982*frac(dot(floor(V/14.0),float3(0.06711,0.00584,0.03371))+Bough));
float Gate=0.5*(Bough+Spray);
return Loss>Gate*Gate ? 0.0 : Surface;
'''
# The orchard mesh ends in a single taper above its six scaffolds. Bend that leader into the
# crown and open the outer shoots above the crotch. The lowest 260 cm stay at their rest positions.
ORCHARD_CODE = '''
Scale=1.0;
[branch] if (Baked>0.5) return Local;
float T=saturate((Local.z-260.0)/420.0);
float3 Bend=float3(90.0*T*T,48.0*sin(5.0*T)*T,-136.0*T);
[branch] if (Pivot.z>30.0)
{
    // The bare orchard exposes a gap. Twig roots lie on the straight chord of each curved limb.
    // Match its authored azimuth to the six tip offsets (cm) in yaraq-apple-tree and seat the
    // root rings (4.2 cm radius) on the arc, leaving the limb and the outer shoots in place.
    float2 A=(End.xy-Pivot.xy)*0.01;
    float3 Tip=A.x>0.0 ?
        (A.y<0.0 ? float3(89.5,-221.5,313.5) : A.y<0.5 ? float3(258.6,48.7,274.7) : float3(146.5,223.5,349.2)) :
        (A.y<0.0 ? float3(-99.4,-260.0,383.8) : A.y<0.5 ? float3(-256.7,28.0,304.2) : float3(-168.0,205.6,385.7));
    float3 V=Local-Pivot;
    float U=dot(V,Tip)/dot(Tip,Tip);
    float3 Radial=V-U*Tip;
    float Root=(U>0.34 && U<0.92 && dot(Radial,Radial)<36.0)?1.0:0.0;
    float3 Seat=float3(A.y*17.5,-A.x*17.5,-24.0)*(4.0*U*(1.0-U)*Root);
    Bend=Seat+float3(V.xy+Seat.xy,0.0)*0.18*saturate((Local.z+Seat.z-260.0)/420.0);
    // Roll the outer shoots up and a little across the limb, clear of the seated roots.
    float Shoot=saturate((length(Radial)-35.0)/80.0);
    Bend+=float3(-A.y*9.0,A.x*9.0,16.0)*Shoot*Shoot;
}
return Local+Bend*saturate(Winter);
'''
BOUGH_LIFT_TARGET = 'Winter bough lift'
BARE_OFFSET_CODE = 'return (Baked<0.5 && Winter>0.0)?Target-Position+Offset*Scale:Offset;'
AUTUMN_COLOUR = '''
[branch] if (Autumn.x>0.0)
{
    return AcAutumnLeaf(Surface,Autumn,Local,LEAF,TRANSMISSION);
}
'''
# Push the Marae tree's copper end toward russet. Autumn.z is the
# family's stable root pigment (negative for gold). Keep late trees
# olive until they turn and preserve the same variation through LODs.
MARAE_AUTUMN_COLOUR = '''
[branch] if (Autumn.x>0.0)
{
    float3 Tint=AcAutumnLeaf(Surface,Autumn,Local,LEAF,TRANSMISSION);
    float Russet=smoothstep(0.28,0.85,Autumn.z)*smoothstep(0.42,0.75,Autumn.y);
    return Tint*lerp(float3(1,1,1),float3(1.13,0.37,0.62),Russet*Autumn.x*LEAF);
}
'''
# These crowns share the pale backlit flush on the Holtburg shore.
# Keep the choice on the master, independent of mesh level or distance.
LIMIT_MATURE = (
    'temperate-wind-broadleaf', 'temperate-woodland-broadleaf-tree',
    'temperate-open-broadleaf-tree', 'temperate-round-broadleaf-tree', 'yaraq-apple-tree')
SPRING_COLOUR = '''
[branch] if (Growth.x>0.0)
{
    return AcSpringLeaf(Surface,Growth,Local,LEAF,TRANSMISSION,LIMIT_MATURE,false,NightBlend);
}
'''
# Blossom opens over the apple's pale leaf cards. Suppress transmitted lime
# in the sheltered interior, keeping the tips sunlit and the wood visible.
SPRING_ORCHARD = '''
[branch] if (Growth.x>0.0)
{
    if (LEAF < 0.5)
    {
        float3 Wood=Surface*1.35+float3(0.042,0.024,0.012);
        return lerp(Surface,Wood,Growth.x*(1.0-TRANSMISSION));
    }
    float3 Young=AcSpringLeaf(Surface,Growth,Local,1.0,TRANSMISSION,LIMIT_MATURE,false,NightBlend);
    float3 Radius=(Local-float3(0,26.6,564))/float3(413,413,245);
    float Exposed=smoothstep(0.35,0.99,length(Radius));
    float Shade=lerp(0.48,0.93,Exposed)*lerp(1.0,0.58,TRANSMISSION);
    return Young*lerp(1.0,float3(0.78,0.93,1.12)*Shade,Growth.x);
}
'''
# The frost line on the upper faces of bare limbs (BARE_CODE, WETLAND_FROST_CODE): Snow (0..1) and its brightness
# Load. The line follows the smooth vertex normal, its threshold broken by a smooth 18 cm value noise, so ledges and
# forks get a soft, uneven snowline. The flat per-triangle slope only rejects near-vertical faces: the trunk shares
# smoothed normals with the crotch, and without it the first fork grew a white collar. Gating on that slope across
# its whole range made every ledge triangle one value, hard plates along the mesh edges.
LIMB_SNOW = '''\
float3 Cell=floor(Local/18.0);
float3 Blend=frac(Local/18.0);
Blend=Blend*Blend*(3.0-2.0*Blend);
float Noise=0.0;
for (int Corner=0; Corner<8; Corner++)
{
    float3 Offset=float3(Corner&1,(Corner>>1)&1,(Corner>>2)&1);
    float3 Weight=lerp(1.0-Blend,Blend,Offset);
    Noise+=Weight.x*Weight.y*Weight.z*frac(sin(dot(Cell+Offset,float3(12.9898,78.233,37.719)))*43758.5453);
}
float3 Face=cross(ddx(Local),ddy(Local));
float Slope=abs(Face.z)*rsqrt(max(dot(Face,Face),1e-12));
float Snow=smoothstep(0.46,0.82,N.z+(Noise-0.5)*0.3)*smoothstep(0.05,0.30,Slope)*smoothstep(45.0,110.0,Local.z);
float Load=lerp(0.68,0.90,Noise);
'''
# Upper edges of the limbs take a narrow line of frost. The residual leaves stay dark on both sides.
BARE_CODE = '''\
float3 N=normalize(Normal);
float V=frac(sin(dot(floor(Local/24.0),float3(12.9898,78.233,37.719)))*43758.5453);
float3 Dead=float3(0.095,0.045,0.018)*lerp(0.68,1.24,V);
''' + LIMB_SNOW + '''\
float3 Bark=lerp(TIMBER,float3(0.74,0.79,0.84),Snow*Load);
return lerp(Surface,lerp(Bark,Dead,LEAF),saturate(Winter));
'''
BARE_TRANSMISSION_CODE = '''\
return lerp(Surface,float3(0.018,0.008,0.003),saturate(Winter)*LEAF);
'''
# The authored bough frame each tree family's wind reads (local centimetres).
BOUGH_FRAMES = (('Branch pivot in centimetres', 'Branch rest direction endpoint'),
                ('Authored bough root in centimetres', 'Authored bough rest direction'))
TREE_WEIGHT = 'Winter tree weight'
TWIG_TARGET = 'Winter twig target'
BARE_OFFSET = 'Winter bare crown offset'
BARE_HELPER = 'Winter bare crown helper'
# Earlier passes, removed on a rebuild: the even thinning (55% of 30 cm cells folded onto their centre) and the
# first wind-broadleaf thinning (68% of boughs).
THINNING = 'Winter even crown thinning'
THINNING_CELL = 'Winter thinning cell centre'

# The bloom colours temperate_flower_lods.py classifies (violet petals, gold petals), as ratios so they hold
# whether the vertex colour reads linear or sRGB. Bark and leaves fail both. Each bough's blooms go once the
# season's eased weight passes that bough's own gate, so a bush sheds them across the toggle rather than all at its
# midpoint (ADR 0062 section 8); at weight 1 every gate is passed, the same blooms as on ground over half cover.
BLOOM_CODE = '''
float3 C=Color.rgb;
float Violet=step(0.08,C.b)*step(C.g*1.5,C.r)*step(C.g*1.5,C.b);
float Gold=step(0.25,C.r)*step(C.g,C.r)*step(C.b,C.r*0.5)*step(C.b*1.5,C.g);
float Gate=frac(sin(dot(floor(Pivot.xy*10.0),float2(12.9898,78.233)))*43758.5453);
float Cull=saturate(Violet+Gold)*(Cover>0.5?1.0:0.0)*(saturate(Season)>Gate?1.0:0.0);
return lerp(Offset,Pivot-Position,Cull);
'''

DORMANCY_CODE = '''
float Winter=saturate(Season*Cover);
float Leaf=step(Color.r+0.001,Color.g);
float L=dot(Surface,float3(0.2126,0.7152,0.0722));
return lerp(Surface,L*float3(1.20,0.98,0.66),Winter*Leaf*0.6);
'''


# Ferns die back in winter. A biome clump carries its winter cover in HISM float 4 and its role in custom primitive
# data 1 (ACBD-HISM-v3, EAcBiomeWinterRole, a fern is a herb); the scenery world fern carries it in float 2 like the
# trees, and reads no role. Cull in the mask because hill ferns have wind offsets disabled, and only where the guard
# allows it (Allow, VANISH_PERMISSION_INDEX): a fern with retail collision is never culled (#8621). The remaining
# fronds take frost on their upper parts and settle to 60% height (a kept fern to 85%) where the wind budget allows
# offsets.
FERN_WEIGHT_CODE = 'return saturate(Season*(Role>0.5?Clump:Scenery));'
FERN_COLOR_CODE = '''
float W=saturate(Winter);
float Height=dot(Position-Origin,normalize(UpPoint-Origin));
float Rust=Autumn*(Role>0.5?ClumpStand:max(WorldStand,0.0));
// The standalone fern carries a meadow stand channel. UV2 carries
// the wind heading of the whole frond, UV0 runs from rib (V=1) to tip.
bool Standalone=Role<0.5 && WorldStand>=0.0;
float Leaf=1.0-step(1.5,Blade.x);
float T=saturate(1.0-Blade.y);
[branch] if(Rust>0.0)
{
    Surface=AcAutumnPasture(Surface,Rust,Height,0.0);
    if(Standalone)
    {
        float Age=0.5+0.5*sin(FrameUV.y*12.56637+0.8);
        float Ends=smoothstep(0.88-0.37*Age,1.0,T)*Age*Leaf;
        float3 Pigment=lerp(float3(1.1,1.09,0.94),float3(0.65,0.32,0.55),Age);
        Surface*=lerp(1.0, Pigment*lerp(float3(1,1,1),float3(.39,.41,.32),Ends),Rust);
    }
}
float L=dot(Surface,float3(0.2126,0.7152,0.0722));
[branch] if(W>0.0 && Standalone)
{
    float Fold=saturate(abs(Blade.x*2.0-1.0));
    float Body=smoothstep(0.0,0.43,T)*(1.0-smoothstep(0.66,1.0,T))*Leaf;
    float3 Bracken=lerp(float3(.028,.012,.005),float3(.129,.056,.024),Body);
    Bracken*=lerp(.62,1.24,saturate(L*5.0))*(.76+.24*Fold);
    // Sample across adjacent pinnae, independent of the repeated blade
    // UVs. Use the unbent position so the patches travel with the plant.
    float3 P=Position-Origin;
    float2 Grid=(P.xy+P.z*float2(.36,-.22))*.041;
    float Noise=0.0;
    [unroll] for(int Octave=0;Octave<2;++Octave)
    {
        float2 F=frac(Grid);
        F=F*F*(3.0-2.0*F);
        float Key=dot(floor(Grid),float2(17.13,61.71));
        float4 Corners=frac(sin(Key+float4(0,17.13,61.71,78.84))*43758.54);
        float2 Rows=lerp(Corners.xz,Corners.yw,F.x);
        Noise+=lerp(Rows.x,Rows.y,F.y)*(Octave==0?.72:.28);
        Grid=Grid*4.13+17.0;
    }
    float Facing=smoothstep(.35,.92,Parameters.TangentToWorld[2].z);
    float Catch=Facing*Leaf*smoothstep(.62,.82,Noise+.075*Fold+.06*T);
    return lerp(Surface,lerp(Bracken,float3(.72,.77,.82),Catch*FROST_GAIN),W*DIEBACK_GAIN);
}
float3 Dead=lerp(L*float3(1.55,1.18,0.70),float3(0.20,0.15,0.09),lerp(0.62,0.45,Allow));
// A fern the guard keeps (Allow 0: it collides) stays a dark, dormant clump with only a light frost, so it reads
// against the snow where the player meets it; culled dressing keeps the heavier frost on its survivors.
float Frost=smoothstep(5.0,26.0,Height)*lerp(0.22,0.72,Allow);
return lerp(Surface,lerp(Dead,float3(0.74,0.77,0.82),Frost),W*0.92);
'''
FERN_OFFSET_CODE = '''
float W=saturate(Winter);
float3 Axis=normalize(UpPoint-Origin);
float Height=dot(Position-Origin,Axis);
// A kept fern (Allow 0: it collides) settles less, so it still stands where the player meets it.
return Offset*(1.0-W)-Axis*(Height*lerp(0.15,0.4,Allow)*W);
'''


def strip_winter_fern(material):
    """Remove any earlier fern dieback, restoring the colour and offset it wrapped."""
    mel = unreal.MaterialEditingLibrary
    mask = find_custom(material, FERN_DIEBACK + ' mask')
    if mask is not None:
        mel.delete_material_expression(material, mask)
        material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_OPAQUE)
    for prop, description in ((unreal.MaterialProperty.MP_BASE_COLOR, FERN_DIEBACK),
                              (unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET, FERN_DIEBACK + ' offset')):
        node = find_custom(material, description)
        if node is None:
            continue
        if mel.get_material_property_input_node(material, prop) != node:
            raise RuntimeError('%s has a detached %s; rebuild it' % (material.get_name(), description))
        inputs = pins(material, node)
        key = 'Surface' if prop == unreal.MaterialProperty.MP_BASE_COLOR else 'Offset'
        found = mel.get_input_node_output_name_for_material_expression(node, inputs[key])
        if isinstance(found, tuple):
            ok, output = found if isinstance(found[0], bool) else (found[1], found[0])
            output = output if ok else ''
        else:
            output = found or ''
        assert mel.connect_material_property(inputs[key], str(output), prop)
        mel.delete_material_expression(material, node)
    for node in list(mel.get_material_expressions(material)):
        if node.get_editor_property('desc') == FERN_HELPER or (
                isinstance(node, unreal.MaterialExpressionCustom)
                and node.get_editor_property('description') == FERN_DIEBACK + ' weight'):
            mel.delete_material_expression(material, node)


def winter_fern(material):
    """Fern dieback (FERN_*_CODE): rebuilt from scratch on every run."""
    mel = unreal.MaterialEditingLibrary
    strip_winter_fern(material)

    def helper(cls, x, y):
        node = mel.create_material_expression(material, cls, x, y)
        node.set_editor_property('desc', FERN_HELPER)
        return node

    season = helper(unreal.MaterialExpressionCollectionParameter, 2600, 1700)
    season.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
    season.set_editor_property('parameter_name', 'SeasonWinter')
    clump = helper(unreal.MaterialExpressionPerInstanceCustomData, 2600, 1780)
    clump.set_editor_property('data_index', 4)
    clump.set_editor_property('const_default_value', 1.0)
    scenery = helper(unreal.MaterialExpressionPerInstanceCustomData, 2600, 1860)
    scenery.set_editor_property('data_index', COVER_INDEX)
    scenery.set_editor_property('const_default_value', 0.0)
    role = helper(unreal.MaterialExpressionScalarParameter, 2600, 1940)
    role.set_editor_property('parameter_name', 'BiomeWinterRole')
    role.set_editor_property('default_value', 0.0)
    role.set_editor_property('use_custom_primitive_data', True)
    role.set_editor_property('primitive_data_index', 1)
    weight = custom_node(material, FERN_DIEBACK + ' weight', FERN_WEIGHT_CODE,
                         [('Season', season, ''), ('Clump', clump, ''), ('Scenery', scenery, ''), ('Role', role, '')],
                         unreal.CustomMaterialOutputType.CMOT_FLOAT1, 2900, 1700)
    position = helper(unreal.MaterialExpressionWorldPosition, 2600, 2020)
    position.set_editor_property('world_position_shader_offset',
                                 unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    zero = helper(unreal.MaterialExpressionConstant3Vector, 2400, 2100)
    up = helper(unreal.MaterialExpressionConstant3Vector, 2400, 2180)
    up.set_editor_property('constant', unreal.LinearColor(0.0, 0.0, 100.0, 0.0))
    origin = instance_position(material, zero, True, 2600, 2100)
    origin.set_editor_property('desc', FERN_HELPER)
    up_point = instance_position(material, up, True, 2600, 2180)
    up_point.set_editor_property('desc', FERN_HELPER)
    random = helper(unreal.MaterialExpressionPerInstanceRandom, 2600, 2260)
    autumn = helper(unreal.MaterialExpressionCollectionParameter, 2600, 2340)
    autumn.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
    autumn.set_editor_property('parameter_name', 'SeasonAutumn')
    stand = helper(unreal.MaterialExpressionPerInstanceCustomData, 2600, 2420)
    stand.set_editor_property('data_index', 8)  # AutumnStandCustomData
    stand.set_editor_property('const_default_value', 0.0)
    world = helper(unreal.MaterialExpressionPerInstanceCustomData, 2600, 2500)
    world.set_editor_property('data_index', 3)  # SceneryFernStandCustomData
    world.set_editor_property('const_default_value', -1.0)  # Absent on fern-stones.
    blade = helper(unreal.MaterialExpressionTextureCoordinate, 2400, 2500)
    frame = helper(unreal.MaterialExpressionTextureCoordinate, 2400, 2580)
    frame.set_editor_property('coordinate_index', 2)
    allow = helper(unreal.MaterialExpressionScalarParameter, 2600, 2580)
    allow.set_editor_property('parameter_name', 'SeasonVanishAllowed')
    allow.set_editor_property('default_value', 0.0)
    allow.set_editor_property('use_custom_primitive_data', True)
    allow.set_editor_property('primitive_data_index', VANISH_PERMISSION_INDEX)
    source, output = root_input(material, unreal.MaterialProperty.MP_BASE_COLOR)
    # Keep the longer giant pinnae legible through the winter coat.
    giant = material.get_name() == 'M_GiantFern'
    code = FERN_COLOR_CODE.replace('FROST_GAIN', '.55' if giant else '.8')
    code = code.replace('DIEBACK_GAIN', '.72' if giant else '1.')
    color = custom_node(material, FERN_DIEBACK, code,
                        [('Surface', source, output), ('Winter', weight, ''), ('Position', position, ''),
                         ('Origin', origin, ''), ('UpPoint', up_point, ''), ('Autumn', autumn, ''),
                         ('Role', role, ''), ('ClumpStand', stand, ''), ('WorldStand', world, ''),
                         ('Blade', blade, ''), ('FrameUV', frame, ''), ('Allow', allow, '')],
                        unreal.CustomMaterialOutputType.CMOT_FLOAT3, 3300, 1500)
    color.set_editor_property('include_file_paths', ['/Plugin/AcBridge/Private/AcAutumnPasture.ush'])
    assert mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
    source, output = root_input(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    offset = custom_node(material, FERN_DIEBACK + ' offset', FERN_OFFSET_CODE,
                         [('Offset', source, output), ('Winter', weight, ''), ('Position', position, ''),
                          ('Origin', origin, ''), ('UpPoint', up_point, ''), ('Allow', allow, '')],
                         unreal.CustomMaterialOutputType.CMOT_FLOAT3, 3300, 1900)
    assert mel.connect_material_property(offset, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    if material.get_editor_property('blend_mode') != unreal.BlendMode.BLEND_OPAQUE:
        raise RuntimeError('Expected an opaque fern before winter dieback')
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    mask = custom_node(material, FERN_DIEBACK + ' mask',
                        'return Allow>0.5 && (Role>0.5?Clump:Scenery)>0.5 && Random<0.7*saturate(Season) ? 0.0 : 1.0;',
                        [('Season', season, ''), ('Clump', clump, ''), ('Scenery', scenery, ''),
                         ('Role', role, ''), ('Random', random, ''), ('Allow', allow, '')],
                       unreal.CustomMaterialOutputType.CMOT_FLOAT1, 3300, 2100)
    assert mel.connect_material_property(mask, '', unreal.MaterialProperty.MP_OPACITY_MASK)


BRUSH_FROST = 'Winter brush frost'
# A scenery brush carries its root cover in float 2, a static placement its winter affinity in custom primitive data
# 12. Half cover is a full winter; the fronds bleach to dead straw and the upward faces take a light frost.
BRUSH_FROST_CODE = '''
float W=saturate(Season)*saturate(max(Cover,Static)*2.0);
[branch] if (W<=0.0) return Surface;
float L=dot(Surface,float3(0.2126,0.7152,0.0722));
float V=frac(sin(dot(floor(Local/18.0),float3(12.9898,78.233,37.719)))*43758.5453);
float3 Dead=lerp(L*float3(1.30,0.94,0.50),float3(0.17,0.11,0.055),lerp(0.45,0.70,V))*Gain;
float Up=smoothstep(0.35,0.90,normalize(Normal).z);
float3 Frosted=lerp(Dead,float3(0.70,0.72,0.76)*Gain,Up*0.22);
return lerp(Surface,Frosted,W*0.92);
'''


def frost_brush(material):
    """The brush fern's Winter frost and browning (BRUSH_FROST_CODE). Refreshes its code in place when present."""
    mel = unreal.MaterialEditingLibrary
    targets = [(unreal.MaterialProperty.MP_BASE_COLOR, BRUSH_FROST, '1.0', 1500)]
    if mel.get_material_property_input_node(material, unreal.MaterialProperty.MP_SUBSURFACE_COLOR) is not None:
        targets.append((unreal.MaterialProperty.MP_SUBSURFACE_COLOR, BRUSH_FROST + ' transmission', '0.45', 1600))
    existing = [find_custom(material, description) for _prop, description, _gain, _y in targets]
    if all(existing):
        for node, (_prop, _description, gain, _y) in zip(existing, targets):
            node.set_editor_property('code', BRUSH_FROST_CODE.replace('Gain', gain))
        return
    if any(existing):
        raise RuntimeError(material.get_name() + ' has half a brush frost; rebuild it')
    season, cover = season_inputs(material, 2600, 1700)
    static = _wetland_static_affinity(material, mel)
    normal = mel.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS, 2600, 1860)
    position = mel.create_material_expression(material, unreal.MaterialExpressionWorldPosition, 2600, 1940)
    position.set_editor_property('world_position_shader_offset',
                                 unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    local = instance_position(material, position, False, 2750, 1940)
    for prop, description, gain, y in targets:
        source, output = root_input(material, prop)
        node = custom_node(material, description, BRUSH_FROST_CODE.replace('Gain', gain),
                           [('Surface', source, output), ('Season', season, ''), ('Cover', cover, ''),
                            ('Static', static, ''), ('Normal', normal, ''), ('Local', local, '')],
                           unreal.CustomMaterialOutputType.CMOT_FLOAT3, 3300, y)
        assert mel.connect_material_property(node, '', prop)


def find_custom(material, description):
    for node in unreal.MaterialEditingLibrary.get_material_expressions(material):
        if (isinstance(node, unreal.MaterialExpressionCustom)
                and node.get_editor_property('description') == description):
            return node
    return None


def custom_node(material, description, code, bindings, kind, x, y):
    mel = unreal.MaterialEditingLibrary
    node = mel.create_material_expression(material, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property('description', description)
    node.set_editor_property('output_type', kind)
    pins = []
    for name, _, _ in bindings:
        pin = unreal.CustomInput()
        pin.set_editor_property('input_name', name)
        pins.append(pin)
    node.set_editor_property('inputs', pins)
    node.set_editor_property('code', code)
    for name, source, output in bindings:
        if not mel.connect_material_expressions(source, output, node, name):
            raise RuntimeError('Cannot bind %s: %s' % (description, name))
    return node


def season_inputs(material, x, y):
    """The season weight and the instance's winter cover, shared by every response in the material."""
    mel = unreal.MaterialEditingLibrary
    season = cover = None
    for node in mel.get_material_expressions(material):
        if (isinstance(node, unreal.MaterialExpressionCollectionParameter)
                and str(node.get_editor_property('parameter_name')) == 'SeasonWinter'):
            season = node
        elif (isinstance(node, unreal.MaterialExpressionPerInstanceCustomData)
                and node.get_editor_property('data_index') == COVER_INDEX):
            cover = node
    if season is None:
        season = mel.create_material_expression(material, unreal.MaterialExpressionCollectionParameter, x, y)
        season.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
        season.set_editor_property('parameter_name', 'SeasonWinter')
    if cover is None:
        cover = mel.create_material_expression(material, unreal.MaterialExpressionPerInstanceCustomData, x, y + 80)
        cover.set_editor_property('data_index', COVER_INDEX)
        cover.set_editor_property('const_default_value', 0.0)
    return season, cover


def root_input(material, prop):
    mel = unreal.MaterialEditingLibrary
    node = mel.get_material_property_input_node(material, prop)
    if node is None:
        raise RuntimeError('%s has no %s input' % (material.get_name(), prop))
    return node, mel.get_material_property_input_node_output_name(material, prop)


def offset_inputs(material):
    """The world pivot and position the tree or bush WPO node already reads."""
    mel = unreal.MaterialEditingLibrary
    offset, _ = root_input(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    inputs = dict(zip(mel.get_material_expression_input_names(offset),
                      mel.get_inputs_for_material_expression(material, offset)))
    if not inputs.get('Pivot') or not inputs.get('Position'):
        raise RuntimeError(material.get_name() + ' WPO does not read a branch pivot and position')
    return inputs['Pivot'], inputs['Position']


def instance_position(material, source, to_world, x, y):
    """source transformed between instance space and absolute world space."""
    space = unreal.MaterialPositionTransformSource
    node = unreal.MaterialEditingLibrary.create_material_expression(
        material, unreal.MaterialExpressionTransformPosition, x, y)
    node.set_editor_property('transform_source_type',
                             space.TRANSFORMPOSSOURCE_INSTANCE if to_world else space.TRANSFORMPOSSOURCE_WORLD)
    node.set_editor_property('transform_type',
                             space.TRANSFORMPOSSOURCE_WORLD if to_world else space.TRANSFORMPOSSOURCE_INSTANCE)
    if not unreal.MaterialEditingLibrary.connect_material_expressions(source, '', node, ''):
        raise RuntimeError('Cannot transform a position in ' + material.get_name())
    return node


def spring_growth(material, species):
    """One instance-space root per tree, also valid for a standalone placement."""
    code = f'return AcSpringCrown(Spring,Root+Origin,Variation,AC_SPRING_SPECIES_{species});'
    growth = find_custom(material, SPRING_GROWTH)
    if growth is None:
        def create(cls, x, y):
            return unreal.MaterialEditingLibrary.create_material_expression(material, cls, x, y)

        spring = create(unreal.MaterialExpressionCollectionParameter, 2200, 2600)
        spring.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
        spring.set_editor_property('parameter_name', 'SeasonSpring')
        zero = create(unreal.MaterialExpressionConstant3Vector, 2000, 2700)
        zero.set_editor_property('constant', unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
        root = instance_position(material, zero, True, 2200, 2700)
        origin = precision_field.add_world_origin_cm(create, WORLD_MPC, 2200, 2800)
        variation = create(unreal.MaterialExpressionPerInstanceRandom, 2200, 2900)
        growth = custom_node(material, SPRING_GROWTH, code,
                             [('Spring', spring, ''), ('Root', root, ''), ('Origin', origin, ''),
                              ('Variation', variation, '')], unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2500, 2600)
    else:
        growth.set_editor_property('code', code)
    growth.set_editor_property('include_file_paths', [SPRING_INCLUDE])
    return growth


def _fir_tips(material):
    growth = spring_growth(material, 'CONIFER')
    code = 'return AcSpringFirTip(Growth,Spray.y);'
    tip = find_custom(material, FIR_TIP)
    if tip is None:
        spray = unreal.MaterialEditingLibrary.create_material_expression(
            material, unreal.MaterialExpressionTextureCoordinate, 2750, 2700)
        tip = custom_node(material, FIR_TIP, code, [('Growth', growth, ''), ('Spray', spray, '')],
                          unreal.CustomMaterialOutputType.CMOT_FLOAT2, 3000, 2600)
    else:
        tip.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        tip.set_editor_property('code', code)
    tip.set_editor_property('include_file_paths', [SPRING_INCLUDE])
    return tip


UMBRELLA_SKY = 'Sky access and leaflet snow retention'
UMBRELLA_LOAD = '''
// Sky.x holds the sheltered spray exposure. Curled margins and individual
// blades shed a different share of that load. Keep the mask on the glints too.
W*=smoothstep(.21,.82,Sky.y+.13*(Bough-.5));
'''
UMBRELLA_SNOW = '''
// Keep the leaflet's shading visible through the settled layer.
Snow*=float3(1.25,1.16,1.04)*lerp(.66,1.23,Sky.z);
'''


CONIFER_ROOT_COVER = 'Conifer winter cover on generated and static placements'


def conifer_root_cover(material, instance):
    """The same asset can be a scenery instance or a statically placed tree."""
    existing = find_custom(material, CONIFER_ROOT_COVER)
    if existing is not None:
        return existing
    static = _wetland_static_affinity(material, unreal.MaterialEditingLibrary)
    return custom_node(material, CONIFER_ROOT_COVER, 'return max(Instance,Static);',
                       [('Instance', instance, ''), ('Static', static, '')],
                       unreal.CustomMaterialOutputType.CMOT_FLOAT1, 2800, 900)


def dust_conifer(material, sky=True, umbrella_sky=None, young_fir=False):
    """Sky-exposed needle dusting on base and transmission colour. Without a sky bake, the card's world normal
    stands in for its exposure and every texel of the (leaf-only) master is a needle."""
    weight = (DUSTING_WEIGHT.replace('NEEDLE', 'step(Color.r,Color.g)' if sky else '1.0')
              .replace('EXPOSED', SKY_EXPOSURE if sky else NORMAL_EXPOSURE))
    albedo = DUSTING_ALBEDO
    detail = UMBRELLA_SNOW if umbrella_sky is not None else ''
    if umbrella_sky is not None:
        weight += UMBRELLA_LOAD
    if young_fir:
        from conifer_snow_material import SPRAY_FACE, SPRAY_LIGHT
        # Gather winter load on the exposed shoots instead of tinting every
        # needle pale blue. Keep the season transition and first spring flush.
        weight += '''
float Pad = Sky.x + (Bough-.5)*.32 + (Color.r-.15)*.54;
W = Winter*Needle*smoothstep(.32,.39,Pad);
''' + SPRAY_FACE
        albedo = 'float3(.86,.885,.91)'
        detail = SPRAY_LIGHT
    colour = DUSTING_CODE.replace('DUSTING_ALBEDO', albedo).replace('LEAF_DETAIL', detail)
    dust = _dusting_colour(material, sky, weight + colour, umbrella_sky)
    mel = unreal.MaterialEditingLibrary
    # Share the exact mask with colour, without pulling the base colour graph into the normal path.
    inputs = {str(name): source for name, source in zip(mel.get_material_expression_input_names(dust),
                                                       mel.get_inputs_for_material_expression(material, dust))
              if str(name) not in ('Surface', 'Tip')}

    snow_facets(material, weight, inputs)

    # Saved graphs can still read only the scenery instance. Refresh all three
    # masks together so the snow facets stay on the dusted needles (#10407).
    cover = conifer_root_cover(material, inputs['Cover'])
    for node in (dust, find_custom(material, DUSTING + ' transmission'), find_custom(material, SAMPLE_DESCRIPTION)):
        if pins(material, node)['Cover'] != cover:
            if not mel.connect_material_expressions(cover, '', node, 'Cover'):
                raise RuntimeError(material.get_name() + ' cannot bind conifer winter cover')


def snow_facets(material, weight, inputs):
    """Use the same rest-space snow normals for permanent and seasonal cover."""
    mel = unreal.MaterialEditingLibrary

    def rest_position():
        # Sample before wind displacement so the facets stay on the moving needles.
        def create(cls, x, y):
            node = mel.create_material_expression(material, cls, x, y)
            if cls == unreal.MaterialExpressionWorldPosition:
                node.set_editor_property('world_position_shader_offset',
                                         unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
            return node

        return precision_field.add_world_position_cm(create, WORLD_MPC, 2600, 1520)

    apply_surface_glints(material, rest_position, weight, inputs)


def _dry_base_for_transmission(material, tx_source):
    """Find the unscaled dry pigment node feeding a material's default transmission node."""
    tx_pins = pins(material, tx_source)
    for name in ('Color', 'Field', 'A'):
        if name in tx_pins:
            return tx_pins[name]
    raise RuntimeError(f'{material.get_name()}: cannot find dry base pigment on {tx_source.get_name()}')


def _dusting_colour(material, sky, code, umbrella_sky):
    mel = unreal.MaterialEditingLibrary

    def shader(transmission):
        text = code.replace('Gain', '0.55' if transmission else '1.0').replace(
            'Transmission', '1.0' if transmission else '0.0')
        if transmission:
            text = text.replace(
                'return AcSpringNeedle(Surface,Tip.x*Needle,Flush,1.0);',
                'return AcSpringTransmission(BaseSpring,Surface,DryBase);')
        return text

    tip = _fir_tips(material)
    existing = find_custom(material, DUSTING)
    if existing is not None:
        tx_node = find_custom(material, DUSTING + ' transmission')
        for transmission, node in enumerate((existing, tx_node)):
            if 'Tip' not in pins(material, node):
                pin = unreal.CustomInput()
                pin.set_editor_property('input_name', 'Tip')
                node.set_editor_property('inputs', list(node.get_editor_property('inputs')) + [pin])
                if not mel.connect_material_expressions(tip, '', node, 'Tip'):
                    raise RuntimeError(material.get_name() + ' cannot bind fir tips')
            if transmission:
                dry_base = _dry_base_for_transmission(material, pins(material, node)['Surface'])
                _ensure_custom_pin(material, mel, node, 'BaseSpring', existing)
                _ensure_custom_pin(material, mel, node, 'DryBase', dry_base)
            node.set_editor_property('include_file_paths', [SNOW_SHADING_INCLUDE, SPRING_INCLUDE])
            node.set_editor_property('code', shader(transmission))
        return existing
    season, cover = season_inputs(material, 2600, 900)
    cover = conifer_root_cover(material, cover)
    color = mel.create_material_expression(material, unreal.MaterialExpressionVertexColor, 2600, 1060)
    if umbrella_sky is not None:
        exposure = umbrella_sky
    elif sky:
        exposure = mel.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate, 2600, 1140)
        exposure.set_editor_property('coordinate_index', 3)
    else:
        exposure = mel.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS, 2600, 1140)
    pivot = mel.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate, 2600, 1220)
    pivot.set_editor_property('coordinate_index', 1)
    dust = None
    for prop, description, transmission, y in (
            (unreal.MaterialProperty.MP_BASE_COLOR, DUSTING, False, 700),
            (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, DUSTING + ' transmission', True, 820)):
        source, output = root_input(material, prop)
        bindings = [('Surface', source, output), ('Color', color, ''), ('Sky', exposure, ''),
                    ('Pivot', pivot, ''), ('Season', season, ''), ('Cover', cover, ''), ('Tip', tip, '')]
        if transmission:
            dry_base = _dry_base_for_transmission(material, source)
            bindings.extend([('BaseSpring', dust, ''), ('DryBase', dry_base, '')])
        node = custom_node(material, description, shader(transmission),
                       bindings, unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2900, y)
        node.set_editor_property('include_file_paths', [SNOW_SHADING_INCLUDE, SPRING_INCLUDE])
        assert mel.connect_material_property(node, '', prop)
        if not transmission:
            dust = node
    return find_custom(material, DUSTING)


def unwrap_offset(material, descriptions):
    """The world position offset under our crown node (any of descriptions), removing that node."""
    mel = unreal.MaterialEditingLibrary
    offset, output = root_input(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    for description in descriptions:
        node = find_custom(material, description)
        if node is None:
            continue
        if node != offset:
            raise RuntimeError('%s has a detached %s; rebuild it' % (material.get_name(), description))
        inputs = pins(material, node)
        offset, output = inputs['Offset'], ''
        mel.delete_material_expression(material, node)
        if isinstance(inputs.get('Centre'), unreal.MaterialExpressionTransformPosition):
            mel.delete_material_expression(material, inputs['Centre'])
    cell = find_custom(material, THINNING_CELL)
    if cell is not None:
        mel.delete_material_expression(material, cell)
    return offset, output


def pins(material, node):
    mel = unreal.MaterialEditingLibrary
    return dict(zip([str(name) for name in mel.get_material_expression_input_names(node)],
                    mel.get_inputs_for_material_expression(material, node)))


def strip_bare_broadleaf(material):
    """Remove any earlier bare-crown response, restoring the colour, transmission and offset it wrapped."""
    mel = unreal.MaterialEditingLibrary
    deleted = set()

    def delete(node):
        if node is not None and node.get_name() not in deleted:
            deleted.add(node.get_name())
            mel.delete_material_expression(material, node)

    for prop, description in ((unreal.MaterialProperty.MP_BASE_COLOR, BARE_CROWN),
                              (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, BARE_CROWN + ' transmission'),
                              (unreal.MaterialProperty.MP_OPACITY_MASK, LEGACY_LACE),
                              (unreal.MaterialProperty.MP_OPACITY_MASK, CROWN_MASK)):
        node = find_custom(material, description)
        if node is None:
            continue
        if mel.get_material_property_input_node(material, prop) != node:
            raise RuntimeError('%s has a detached %s; rebuild it' % (material.get_name(), description))
        inputs = pins(material, node)
        surface = inputs['Surface']
        if surface.get_editor_property('desc') == BARE_HELPER:
            # The mask's own full-opacity constant: the master was opaque before it.
            material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_OPAQUE)
            delete(node)
            continue
        found = mel.get_input_node_output_name_for_material_expression(node, surface)
        if isinstance(found, tuple):
            ok, output = found if isinstance(found[0], bool) else (found[1], found[0])
            output = output if ok else ''
        else:
            output = found or ''
        assert mel.connect_material_property(surface, str(output), prop)
        # The first pass made its own leaf mask and positions (untagged); this one tags its helpers.
        for name in ('Mask', 'Local'):
            helper = inputs.get(name)
            if helper is None or helper.get_name() in deleted or helper.get_editor_property('desc'):
                continue
            if name == 'Local':
                for source in mel.get_inputs_for_material_expression(material, helper):
                    if isinstance(source, unreal.MaterialExpressionWorldPosition):
                        delete(source)
            delete(helper)
        delete(node)
    offset, output = unwrap_offset(material, (LEGACY_THINNING, THINNING, BARE_OFFSET))
    assert mel.connect_material_property(offset, output, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    for node in list(mel.get_material_expressions(material)):
        if (node.get_editor_property('desc') == BARE_HELPER or
                (isinstance(node, unreal.MaterialExpressionCustom) and
                 node.get_editor_property('description') in (TWIG_TARGET, TREE_WEIGHT, BOUGH_LIFT_TARGET))):
            delete(node)


def bough_frame(material):
    """The local-centimetre pivot and rest-direction endpoint of the bough each vertex hangs from."""
    for pivot_name, end_name in BOUGH_FRAMES:
        pivot, end = find_custom(material, pivot_name), find_custom(material, end_name)
        if pivot is not None and end is not None:
            return pivot, end
    raise RuntimeError(material.get_name() + ' has no authored bough frame')


def autumn_crown(material, asset, helper, growth):
    season = helper(unreal.MaterialExpressionCollectionParameter, 2200, 3100)
    season.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
    season.set_editor_property('parameter_name', 'SeasonAutumn')
    eligible = helper(unreal.MaterialExpressionScalarParameter, 2200, 3200)
    eligible.set_editor_property('parameter_name', 'AutumnCrown')
    eligible.set_editor_property('default_value', 0.0)
    eligible.set_editor_property('use_custom_primitive_data', True)
    eligible.set_editor_property('primitive_data_index', AUTUMN_CROWN_INDEX)
    # Reuse Spring's absolute root and per-tree variation. Keep Autumn out of
    # growth itself because the orchard's opacity mask reads Spring growth.
    root = pins(material, growth)
    timing, copper = AUTUMN_COLOURS.get(asset, (0.0, 0.52))
    code = f'return AcAutumnCrown(Season,Eligible,Root+Origin,Variation,{timing},{copper});'
    crown = custom_node(material, 'Autumn crown at tree root', code,
                        [('Season', season, ''), ('Eligible', eligible, '')] +
                        [(name, root[name], '') for name in ('Root', 'Origin', 'Variation')],
                        unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2500, 3100)
    crown.set_editor_property('desc', BARE_HELPER)
    crown.set_editor_property('include_file_paths', [AUTUMN_INCLUDE])
    return crown


def bare_broadleaf(material, asset, leaf, orchard=False, palette=None, birch=False):
    """Mask leaves independently of wind. Rebuild from the original graph on each run."""
    mel = unreal.MaterialEditingLibrary
    strip_bare_broadleaf(material)
    oak = asset == 'temperate-wind-broadleaf'
    mask_code = LEAF_MASKS[leaf]
    season, cover = season_inputs(material, 2600, 1700)

    def helper(cls, x, y):
        node = mel.create_material_expression(material, cls, x, y)
        node.set_editor_property('desc', BARE_HELPER)
        return node

    static = helper(unreal.MaterialExpressionScalarParameter, 2600, 1780)
    static.set_editor_property('parameter_name', 'WinterAffinity')
    static.set_editor_property('default_value', 0.0)
    static.set_editor_property('use_custom_primitive_data', True)
    static.set_editor_property('primitive_data_index', STATIC_AFFINITY_INDEX)
    weight = custom_node(material, TREE_WEIGHT, TREE_WEIGHT_CODE,
                         [('Season', season, ''), ('Instance', cover, ''), ('Static', static, '')],
                         unreal.CustomMaterialOutputType.CMOT_FLOAT1, 2900, 1700)
    growth = spring_growth(material, 'APPLE' if orchard else 'BROADLEAF')
    autumn = autumn_crown(material, asset, helper, growth)
    mask = helper(unreal.MaterialExpressionVertexColor if leaf == 'vertex'
                  else unreal.MaterialExpressionTextureCoordinate, 2600, 1860)
    position = helper(unreal.MaterialExpressionWorldPosition, 2600, 1940)
    position.set_editor_property('world_position_shader_offset',
                                 unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    local = instance_position(material, position, False, 2750, 1940)
    local.set_editor_property('desc', BARE_HELPER)
    normal = helper(unreal.MaterialExpressionVertexNormalWS, 2600, 2180)
    random = helper(unreal.MaterialExpressionPerInstanceRandom, 2600, 2020)

    woodland = asset == 'temperate-woodland-broadleaf-tree'
    weeping = asset == 'temperate-forked-weeping-tree'

    def fill(code):
        timber = 'Surface' if birch else 'Surface*float3(0.67,0.59,0.53)'
        if woodland:
            timber = 'Surface*float3(.91,.80,.67)'
        return code.replace('LEAF', mask_code).replace('TIMBER', timber)

    pigment = SPRING_ORCHARD if orchard else SPRING_COLOUR
    pigment = pigment.replace('LIMIT_MATURE', 'true' if asset in LIMIT_MATURE else 'false')
    night_blend = helper(unreal.MaterialExpressionCollectionParameter, 2850, 1410)
    night_blend.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
    night_blend.set_editor_property('parameter_name', 'NightBlend')
    colour_inputs = [('NightBlend', night_blend, '')]
    if palette:
        variant = helper(unreal.MaterialExpressionScalarParameter, 2850, 1490)
        variant.set_editor_property('parameter_name', 'SpringPalette')
        variant.set_editor_property('default_value', 0.0)
        variant.set_editor_property('use_custom_primitive_data', True)
        variant.set_editor_property('primitive_data_index', SPRING_PALETTE_INDEX)
        colour_inputs += [('Variant', variant, ''), ('Variation', random, '')]
        if palette == RUSSET:
            # One hue per authored spray. High-frequency position noise
            # cuts stripes through the leaf blades of the tall twins.
            tint = helper(unreal.MaterialExpressionVertexColor, 2600, 2300)
            colour_inputs.append(('SprayTint', tint, ''))
            red, copper, gold, olive = palette
            pigment = f'''
float Patch=smoothstep(.75,.85,frac(SprayTint.r*13+SprayTint.b*5+Variation));
float3 Deep=lerp(float3{red},float3{olive},Patch);
float3 Tip=lerp(float3{copper},float3{gold},Patch);
Surface=AcSpringPalette(Surface,Growth,Local,LEAF,TRANSMISSION,Variant,Variation,
                        Deep,Tip,0.0,0.0,NightBlend);
'''
        else:
            # Pad optional Fleck/Mottle defaults to 4 float3s before NightBlend
            padded = list(palette) + [(0.0, 0.0, 0.0)] * (4 - len(palette))
            colours = ','.join(f'float3{colour}' for colour in padded)
            pigment = (f'Surface=AcSpringPalette(Surface,Growth,Local,LEAF,TRANSMISSION,Variant,Variation,'
                       f'{colours},NightBlend);\n')
    autumn_code = MARAE_AUTUMN_COLOUR if asset == 'temperate-marae-broadleaf' else AUTUMN_COLOUR
    base_node = None
    for prop, description, code, transmission, y in (
            (unreal.MaterialProperty.MP_BASE_COLOR, BARE_CROWN, BARE_CODE, '0.0', 1500),
            (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, BARE_CROWN + ' transmission',
             BARE_TRANSMISSION_CODE, '1.0', 1600)):
        source, output = root_input(material, prop)
        bindings = [('Surface', source, output), ('Mask', mask, ''), ('Local', local, ''),
                    ('Winter', weight, ''), ('Normal', normal, ''), ('Growth', growth, ''),
                    ('Autumn', autumn, '')] + colour_inputs
        if oak:
            # The blue channel on the wood carries its snow-bearing width.
            # The tips are too fine to support the broad limbs' mantle.
            code = code.replace('Snow*Load', 'Snow*Load*Mask.b')
        if woodland and transmission == '0.0':
            # On thin limbs the difference between adjacent positions can
            # round to zero at arm's length, stippling the snow in 2x2
            # blocks. Use the smooth branch normal for both slope tests.
            code = code.replace('cross(ddx(Local),ddy(Local))', 'N')
            # Use the same anchored 18 cm field as the larger trees. Open
            # gaps on exposed runs and retain thicker caps in fork pockets.
            code = code.replace('Snow*Load', 'Snow*Load*smoothstep(.26,.54,Noise+.32*Mask.b)')
        if weeping and transmission == '0.0':
            # Keep winter snow strictly on upper faces with a soft, multi-scale broken edge
            # in the fork crotch and along upper limbs (no hard white oval, no 18 cm dotted dabs).
            code = code.replace(LIMB_SNOW, '''\
float3 CellC=floor(Local/44.0);
float3 BlendC=frac(Local/44.0);
BlendC=BlendC*BlendC*(3.0-2.0*BlendC);
float NoiseC=0.0;
for (int Corner=0; Corner<8; Corner++)
{
    float3 Offset=float3(Corner&1,(Corner>>1)&1,(Corner>>2)&1);
    float3 Weight=lerp(1.0-BlendC,BlendC,Offset);
    NoiseC+=Weight.x*Weight.y*Weight.z*frac(sin(dot(CellC+Offset,float3(12.9898,78.233,37.719)))*43758.5453);
}
float3 CellF=floor(Local/7.5);
float3 BlendF=frac(Local/7.5);
BlendF=BlendF*BlendF*(3.0-2.0*BlendF);
float NoiseF=0.0;
for (int Corner2=0; Corner2<8; Corner2++)
{
    float3 Offset=float3(Corner2&1,(Corner2>>1)&1,(Corner2>>2)&1);
    float3 Weight=lerp(1.0-BlendF,BlendF,Offset);
    NoiseF+=Weight.x*Weight.y*Weight.z*frac(sin(dot(CellF+Offset,float3(39.346,11.135,83.155)))*43758.5453);
}
float BarkLuma=dot(Surface,float3(0.299,0.587,0.114));
float BarkRidge=smoothstep(0.05,0.22,BarkLuma);
float Breakup=NoiseC*0.48+NoiseF*0.38+BarkRidge*0.14;
float UpOnly=smoothstep(0.58,0.96,N.z+(Breakup-0.5)*0.56)*smoothstep(0.45,0.75,N.z);
float SoftPatch=smoothstep(0.32,0.82,Breakup+0.12*saturate((N.z-0.72)*2.4));
float TrunkRidgeMask=1.0-(1.0-smoothstep(0.76,0.90,N.z))*(1.0-smoothstep(355.0,400.0,Local.z));
float Snow=UpOnly*SoftPatch*smoothstep(295.0,350.0,Local.z)*TrunkRidgeMask;
float Load=lerp(0.14,0.68,smoothstep(0.10,0.88,Snow*0.70+NoiseF*0.30));
''')
        node_pigment = pigment + autumn_code
        if transmission == '1.0' and not orchard:
            dry_base = _dry_base_for_transmission(material, source)
            bindings.extend([('BaseSpring', base_node, ''), ('DryBase', dry_base, '')])
            tx_spring = (ELM_TRANSMISSION if palette == RUSSET else SPRING_TRANSMISSION)
            if palette:
                tx_spring += pigment
            node_pigment = tx_spring + autumn_code
        node = custom_node(material, description, fill(node_pigment.replace('TRANSMISSION', transmission) + code),
                           bindings, unreal.CustomMaterialOutputType.CMOT_FLOAT3, 3300, y)
        node.set_editor_property('include_file_paths', [SPRING_INCLUDE, AUTUMN_INCLUDE])
        assert mel.connect_material_property(node, '', prop)
        if transmission == '0.0':
            base_node = node

    if material.get_editor_property('blend_mode') == unreal.BlendMode.BLEND_OPAQUE:
        source, output = helper(unreal.MaterialExpressionConstant, 3100, 2300), ''
        source.set_editor_property('r', 1.0)
        material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    else:
        source, output = root_input(material, unreal.MaterialProperty.MP_OPACITY_MASK)
    code = fill(BOUGH_MASK_CODE if leaf != 'vertex' else WIND_MASK_CODE if oak else CARD_MASK_CODE)
    bindings = [('Surface', source, output), ('Mask', mask, ''),
                ('Loss' if oak else 'Winter', weight, ''),
                ('Random', random, '')]
    if leaf != 'vertex':
        bindings.append(('Pivot', bough_frame(material)[0], ''))
    if oak:
        pivot, end = bough_frame(material)
        bindings.extend([('Local', local, ''), ('Pivot', pivot, ''), ('End', end, '')])
    if orchard:
        # UV3.y marks fruit. The separate stalks use dark wood (red 0.085 vs 0.16 for bark).
        flags = helper(unreal.MaterialExpressionTextureCoordinate, 2600, 2340)
        flags.set_editor_property('coordinate_index', 3)
        bindings.extend([('Flags', flags, ''), ('Pivot', bough_frame(material)[0], ''), ('Growth', growth, '')])
        code = fill(ORCHARD_MASK_CODE) + code
    node = custom_node(material, CROWN_MASK, code, bindings,
                       unreal.CustomMaterialOutputType.CMOT_FLOAT1, 3300, 2300)
    assert mel.connect_material_property(node, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    if not orchard:
        return
    # The branch pose still needs WPO where sway stops. Feed the same independent
    # radius as grass burial to the motion function, before the bough rotation.
    motion, = (node for node in mel.get_material_expressions(material)
               if isinstance(node, unreal.MaterialExpressionMaterialFunctionCall)
               and node.get_editor_property('material_function')
               and node.get_editor_property('material_function').get_name() == 'MF_AcBiomeMotion')
    radius = helper(unreal.MaterialExpressionScalarParameter, -500, 950)
    radius.set_editor_property('parameter_name', 'BiomeWinterWindRadiusCm')
    radius.set_editor_property('default_value', 0.0)
    radius.set_editor_property('use_custom_primitive_data', True)
    radius.set_editor_property('primitive_data_index', WINTER_WIND_INDEX)
    if not mel.connect_material_expressions(radius, '', motion, 'WinterWindRadiusCm'):
        raise RuntimeError(material.get_name() + ' cannot set the Winter sway radius')
    baked = helper(unreal.MaterialExpressionScalarParameter, 2600, 2260)
    baked.set_editor_property('parameter_name', 'WinterPoseBaked')
    baked.set_editor_property('default_value', 0.0)
    baked.set_editor_property('use_custom_primitive_data', True)
    baked.set_editor_property('primitive_data_index', WINTER_POSE_BAKED_INDEX)
    pivot, end = bough_frame(material)
    inputs = [('Mask', mask, ''), ('Local', local, ''), ('Winter', weight, ''),
              ('Random', random, ''), ('Pivot', pivot, ''), ('End', end, ''), ('Baked', baked, '')]
    twig = custom_node(material, TWIG_TARGET, fill(ORCHARD_CODE),
                       inputs, unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2900, 2100)
    scale = unreal.CustomOutput()
    scale.set_editor_property('output_name', 'Scale')
    scale.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    twig.set_editor_property('additional_outputs', [scale])
    target = instance_position(material, twig, True, 3100, 2100)
    target.set_editor_property('desc', BARE_HELPER)
    offset, output = root_input(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    crown = custom_node(material, BARE_OFFSET, BARE_OFFSET_CODE,
                        [('Offset', offset, output), ('Position', position, ''), ('Target', target, ''),
                         ('Scale', twig, 'Scale'), ('Winter', weight, ''), ('Baked', baked, '')],
                        unreal.CustomMaterialOutputType.CMOT_FLOAT3, 3300, 1900)
    assert mel.connect_material_property(crown, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)


def cull_blooms(material):
    """Collapse bloom petals onto their bough pivot in winter, and mute the leaves."""
    mel = unreal.MaterialEditingLibrary
    cull = find_custom(material, BLOOM_CULL)
    dormancy = find_custom(material, BUSH_DORMANCY)
    if cull is not None and dormancy is not None:
        cull.set_editor_property('code', BLOOM_CODE)
        for node in mel.get_material_expressions(material):
            if (isinstance(node, unreal.MaterialExpressionCustom)
                    and node.get_editor_property('description').startswith(BUSH_DORMANCY)):
                node.set_editor_property('code', DORMANCY_CODE)
        return
    if cull is not None or dormancy is not None:
        raise RuntimeError(material.get_name() + ' has half a winter bloom response; rebuild it')
    season, cover = season_inputs(material, 2600, 1400)
    color = mel.create_material_expression(material, unreal.MaterialExpressionVertexColor, 2600, 1560)
    pivot, position = offset_inputs(material)
    offset, output = root_input(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    node = custom_node(material, BLOOM_CULL, BLOOM_CODE,
                   [('Offset', offset, output), ('Pivot', pivot, ''), ('Position', position, ''),
                    ('Color', color, ''), ('Season', season, ''), ('Cover', cover, '')],
                   unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2900, 1400)
    assert mel.connect_material_property(node, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    for prop, y in ((unreal.MaterialProperty.MP_BASE_COLOR, 1200),
                    (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, 1300)):
        source, output = root_input(material, prop)
        mute = custom_node(material, BUSH_DORMANCY if prop == unreal.MaterialProperty.MP_BASE_COLOR
                       else BUSH_DORMANCY + ' transmission', DORMANCY_CODE,
                       [('Surface', source, output), ('Color', color, ''), ('Season', season, ''),
                        ('Cover', cover, '')], unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2900, y)
        assert mel.connect_material_property(mute, '', prop)


WETLAND_DUSTING = 'Winter wetland leaf dusting'
WETLAND_DUST_WEIGHT = '''
float Load=max(Cover,Static);
float Winter=saturate(Season)*saturate(Load);
float Exposed=smoothstep(0.15,0.75,abs(normalize(Normal).z));
float Bough=frac(sin(dot(floor(Pivot.xy*10.0),float2(12.9898,78.233)))*43758.5453);
float W=Winter*Exposed*min(0.78,lerp(0.45,0.78,Bough)*max(1.0,Load));
'''
# #8578: the canopy cannot shed (no connected bare wood), so it goes dormant with the climate the way the bare
# broadleaves do (TREE_WEIGHT_CODE's 16% cover): dry olive to brown leaves, varied by bough, under the dusting.
WETLAND_DUST_CODE = '''
float Dormant=saturate(Season)*saturate(Load/0.16);
float L=dot(Surface,float3(0.2126,0.7152,0.0722));
float3 Dry=L*lerp(float3(1.30,1.06,0.52),float3(1.52,0.94,0.50),Bough);
float3 Leaf=lerp(Surface,Dry,Dormant*0.88);
float3 Snow=AcSnowShadeAlbedo(AcSnowAlbedo*1.15,Parameters.TangentToWorld[2],0.6,Parameters.CameraVector);
return lerp(Leaf,Snow*Gain,W);
'''
# #8584: a wetland tree at the bare-crown cover (AcSeasonVegetation::BareTreeRootCoverThreshold, the
# 0.16 that HasWinterRoots and the scenery batch split use) sheds its dormant leaves bough by bough with
# the season and then swaps to its SM_Bare_* wood. Below it the tree never swaps, so it keeps the whole
# dormant canopy: its leafy mesh's coarse wood and petioles were never meant to be seen.
WETLAND_SHED_CODE = '''
float Shed=saturate(Season)*step(0.16,max(Cover,Static));
if (Shed<=0.0) return Surface;
float Bough=frac(sin(dot(floor(Pivot.xy*10.0),float2(12.9898,78.233)))*43758.5453);
return Shed>frac(Bough+Random) ? 0.0 : Surface;
'''


def _wetland_shed_mask(material, mel, inputs):
    """The bough-by-bough leaf fall of a bare-eligible wetland tree (WETLAND_SHED_CODE), as CROWN_MASK so
    strip_bare_broadleaf removes it again and restores an opaque master."""
    def helper(cls, x, y):
        node = mel.create_material_expression(material, cls, x, y)
        node.set_editor_property('desc', BARE_HELPER)
        return node

    # An importer rebuilding the graph keeps the saved blend mode, so a masked master can arrive with no mask input.
    if (material.get_editor_property('blend_mode') == unreal.BlendMode.BLEND_OPAQUE or
            mel.get_material_property_input_node(material, unreal.MaterialProperty.MP_OPACITY_MASK) is None):
        source, output = helper(unreal.MaterialExpressionConstant, 3100, 2300), ''
        source.set_editor_property('r', 1.0)
        material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    else:
        source, output = root_input(material, unreal.MaterialProperty.MP_OPACITY_MASK)
    random = helper(unreal.MaterialExpressionPerInstanceRandom, 2600, 2340)
    node = custom_node(material, CROWN_MASK, WETLAND_SHED_CODE,
                       [('Surface', source, output), ('Season', inputs['Season'], ''), ('Cover', inputs['Cover'], ''),
                        ('Static', inputs['Static'], ''), ('Pivot', inputs['Pivot'], ''), ('Random', random, '')],
                       unreal.CustomMaterialOutputType.CMOT_FLOAT1, 3300, 2300)
    assert mel.connect_material_property(node, '', unreal.MaterialProperty.MP_OPACITY_MASK)


def standing_frost(material, surface):
    """Retain the pigment of evergreen fans and dead snags under local frost."""
    mel = unreal.MaterialEditingLibrary
    winter, cover = season_inputs(material, 2500, 1900)
    static = _wetland_static_affinity(material, mel)
    up = mel.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS, 2500, 2300)
    bindings = [('Pigment', surface, ''), ('Winter', winter, ''), ('Cover', cover, ''),
                ('Affinity', static, ''), ('Facing', up, '')]
    code = '''
float Load = Winter * smoothstep(.015, .62, max(Cover, Affinity));
float Frost = Load * (.13 + .54 * smoothstep(.18, .93, Facing.z));
float Value = dot(Pigment, float3(.27, .61, .12));
return lerp(Pigment, float3(.73, .82, .88) * (.42 + .56 * sqrt(saturate(Value))), Frost);
'''
    return custom_node(material, 'Local frost on standing growth', code, bindings,
                       unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2900, 1900)


def _wetland_bindings(material, surface):
    mel = unreal.MaterialEditingLibrary
    winter, cover = season_inputs(material, 2500, 1900)
    static = _wetland_static_affinity(material, mel)
    bindings = [('Pigment', surface, ''), ('Winter', winter, ''),
                ('Cover', cover, ''), ('Affinity', static, '')]
    for index, name in enumerate(('Spring', 'Autumn')):
        weight = mel.create_material_expression(material, unreal.MaterialExpressionCollectionParameter,
                                               2500, 2100 + index*100)
        weight.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
        weight.set_editor_property('parameter_name', 'Season' + name)
        bindings.append((name, weight, ''))
    return bindings


def marsh_rush(material, surface):
    """Keep the stems standing. Bleach only the winter-admitted clumps."""
    bindings = _wetland_bindings(material, surface)
    code = '''
float3 Fresh = Pigment * float3(.96, 1.23, 1.06);
float3 Aged = Pigment * float3(1.16, .89, .73);
float3 Colour = lerp(lerp(Pigment, Fresh, Spring), Aged, Autumn);
float Value = dot(Colour, float3(.27, .61, .12));
float Frost = Winter * smoothstep(.015, .50, max(Cover, Affinity));
return lerp(Colour, Value * float3(1.29, 1.08, .83) + .045, .72 * Frost);
'''
    return custom_node(material, 'Standing rush seasons', code, bindings,
                       unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2900, 1900)


def yellow_wall_vine(material, surface):
    """Keep the blooms gold in shade. Frost collects on exposed curled lips."""
    mel = unreal.MaterialEditingLibrary
    bindings = _wetland_bindings(material, surface)
    # The shared stalk atlas has stem at U 0-.25 and petals at .25-.5.
    uv = mel.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate, 2500, 2300)
    normal = mel.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS, 2500, 2400)
    bindings.extend([('Atlas', uv, ''), ('Facing', normal, '')])
    code = '''
float Petal = step(.25, Atlas.x);
float3 Fresh = Pigment * lerp(float3(.96, 1.23, 1.06), float3(1.12, 1.01, .94), Petal);
float3 Aged = Pigment * float3(1.16, .89, .73);
float3 Colour = lerp(lerp(Pigment, Fresh, Spring), Aged, Autumn);
float Load = Winter * smoothstep(.015, .50, max(Cover, Affinity));
float3 Olive = Pigment * float3(1.28, .78, .75) + float3(.014, .008, .001);
float3 Straw = Pigment * float3(1.02, .76, .70) + float3(.023, .012, .004);
float3 Dry = lerp(Olive, Straw, Petal);
float Rim = smoothstep(.72, .98, abs(cos(6.2831853 * ((Atlas.x * 1024 - 264) / 240))));
float Edge = max(Rim, smoothstep(.84, .98, 1.0 - Atlas.y));
float Frost = smoothstep(.31, .93, Facing.z) * lerp(.14, .24 * Edge, Petal);
return lerp(Colour, lerp(Dry, float3(.71, .80, .88), Frost), Load);
'''
    return custom_node(material, 'Seasonal wall vine', code, bindings,
                       unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2900, 1900)


def moss_bloom(material, surface):
    """Tint the pigment before the foliage transmission and weather stages."""
    bindings = _wetland_bindings(material, surface)
    code = '''
float3 Fresh = Pigment * float3(1.04, 1.18, 1.09);
float3 Aged = Pigment * float3(1.08, .84, .72);
float3 Colour = lerp(lerp(Pigment, Fresh, Spring), Aged, Autumn);
float Value = dot(Colour, float3(.27, .61, .12));
float Dormancy = Winter * smoothstep(.01, .34, max(Cover, Affinity));
return lerp(Colour, Value * float3(1.19, .92, .61), .91 * Dormancy);
'''
    return custom_node(material, 'Folded Moss bloom seasons', code, bindings,
                       unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2900, 1900)


def _wetland_static_affinity(material, mel):
    for node in mel.get_material_expressions(material):
        if (isinstance(node, unreal.MaterialExpressionScalarParameter) and
                node.get_editor_property('use_custom_primitive_data') and
                node.get_editor_property('primitive_data_index') == STATIC_AFFINITY_INDEX):
            return node
    static = mel.create_material_expression(material, unreal.MaterialExpressionScalarParameter, 2600, 1780)
    static.set_editor_property('parameter_name', 'WinterAffinity')
    static.set_editor_property('default_value', 0.0)
    static.set_editor_property('use_custom_primitive_data', True)
    static.set_editor_property('primitive_data_index', STATIC_AFFINITY_INDEX)
    return static


def _ensure_custom_pin(material, mel, node, name, source):
    if name in pins(material, node):
        return
    pin = unreal.CustomInput()
    pin.set_editor_property('input_name', name)
    node.set_editor_property('inputs', list(node.get_editor_property('inputs')) + [pin])
    if not mel.connect_material_expressions(source, '', node, name):
        raise RuntimeError(material.get_name() + ' cannot bind ' + name)


ELM_TRANSMISSION = '''
[branch] if (Growth.x>0.0)
{
    // Spring lifts dark leaves toward the square root of their luminance.
    // Keep the atlas contrast in the sheltered underside of the canopy.
    float DryLight=dot(DryBase,float3(.2126,.7152,.0722));
    float Backlight=lerp(.24,1.0,smoothstep(.012,.095,DryLight));
    return AcSpringTransmission(BaseSpring,Surface,DryBase)*lerp(1.0,Backlight,Growth.x);
}
'''

SPRING_TRANSMISSION = '''
[branch] if (Growth.x>0.0)
{
    return AcSpringTransmission(BaseSpring,Surface,DryBase);
}
'''

def dusted_wetland_leaves(material, asset):
    """Wetland leaves go dormant in Winter under sky-exposed settled snow dusting (#8230), and fall where the tree
    swaps to bare wood (#8584); plus Spring and Autumn."""
    mel = unreal.MaterialEditingLibrary
    strip_bare_broadleaf(material)

    def shader(transmission):
        t = '1.0' if transmission else '0.0'
        gain = '0.55' if transmission else '1.0'
        spring = SPRING_TRANSMISSION if transmission else SPRING_COLOUR.replace('LIMIT_MATURE,false,NightBlend', 'true,true')
        pigment = (spring + AUTUMN_COLOUR).replace('LEAF', '1.0').replace('TRANSMISSION', t)
        return pigment + WETLAND_DUST_WEIGHT + WETLAND_DUST_CODE.replace('Gain', gain)

    static = _wetland_static_affinity(material, mel)
    existing = find_custom(material, WETLAND_DUSTING)
    if existing is not None:
        tx_node = find_custom(material, WETLAND_DUSTING + ' transmission')
        dry_base = _dry_base_for_transmission(material, pins(material, tx_node)['Surface'])
        for transmission, node in enumerate((existing, tx_node)):
            _ensure_custom_pin(material, mel, node, 'Static', static)
            if transmission:
                _ensure_custom_pin(material, mel, node, 'BaseSpring', existing)
                _ensure_custom_pin(material, mel, node, 'DryBase', dry_base)
            node.set_editor_property('include_file_paths', [SNOW_SHADING_INCLUDE, SPRING_INCLUDE, AUTUMN_INCLUDE])
            node.set_editor_property('code', shader(transmission))
        dust = existing
    else:
        season, cover = season_inputs(material, 2600, 1700)
        normal = mel.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS, 2600, 1860)
        pivot = mel.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate, 2600, 1940)
        pivot.set_editor_property('coordinate_index', 1)
        position = mel.create_material_expression(material, unreal.MaterialExpressionWorldPosition, 2600, 2020)
        position.set_editor_property('world_position_shader_offset',
                                     unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        local = instance_position(material, position, False, 2750, 2020)
        growth = spring_growth(material, 'BROADLEAF')

        def helper(cls, x, y):
            return mel.create_material_expression(material, cls, x, y)

        autumn = autumn_crown(material, asset, helper, growth)
        # Keep Autumn crown untouched by any future bare-strip pass; this master uses WETLAND_DUSTING.
        autumn.set_editor_property('desc', '')
        dust = None
        for prop, description, transmission, y in (
                (unreal.MaterialProperty.MP_BASE_COLOR, WETLAND_DUSTING, False, 1500),
                (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, WETLAND_DUSTING + ' transmission', True, 1600)):
            source, output = root_input(material, prop)
            bindings = [('Surface', source, output), ('Normal', normal, ''), ('Pivot', pivot, ''),
                        ('Season', season, ''), ('Cover', cover, ''), ('Static', static, ''),
                        ('Local', local, ''), ('Growth', growth, ''), ('Autumn', autumn, '')]
            if transmission:
                dry_base = _dry_base_for_transmission(material, source)
                bindings.extend([('BaseSpring', dust, ''), ('DryBase', dry_base, '')])
            node = custom_node(material, description, shader(transmission),
                               bindings, unreal.CustomMaterialOutputType.CMOT_FLOAT3, 3300, y)
            node.set_editor_property('include_file_paths', [SNOW_SHADING_INCLUDE, SPRING_INCLUDE, AUTUMN_INCLUDE])
            assert mel.connect_material_property(node, '', prop)
            if not transmission:
                dust = node

    inputs = {str(name): source for name, source in zip(mel.get_material_expression_input_names(dust),
                                                       mel.get_inputs_for_material_expression(material, dust))
              if str(name) in ('Season', 'Cover', 'Static', 'Normal', 'Pivot')}

    def rest_position():
        def create(cls, x, y):
            node = mel.create_material_expression(material, cls, x, y)
            if cls == unreal.MaterialExpressionWorldPosition:
                node.set_editor_property('world_position_shader_offset',
                                         unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
            return node

        return precision_field.add_world_position_cm(create, WORLD_MPC, 2600, 1520)

    sample = find_custom(material, SAMPLE_DESCRIPTION)
    if sample is not None:
        _ensure_custom_pin(material, mel, sample, 'Static', static)
    apply_surface_glints(material, rest_position, WETLAND_DUST_WEIGHT, inputs)
    _wetland_shed_mask(material, mel, inputs)


WETLAND_FROST = 'Winter wetland bark frost'
# #8598: the wetland bark masters (M_SwampYellowBark, M_SwampLargeGreenBark) take BARE_CODE's narrow frost line on
# the upper limb faces, on the trees that go bare (WETLAND_SHED_CODE's step); a dormant canopy keeps plain bark.
WETLAND_FROST_CODE = '''
float Bare=saturate(Season)*step(0.16,max(Cover,Static));
if (Bare<=0.0) return Surface;
float3 N=normalize(Normal);
''' + LIMB_SNOW + '''\
return lerp(Surface,float3(0.74,0.79,0.84),Bare*Snow*Load);
'''


def wetland_bark_frost(material):
    """The frost line on a bare wetland tree's upper limbs (WETLAND_FROST_CODE), over the finished bark colour."""
    mel = unreal.MaterialEditingLibrary
    existing = find_custom(material, WETLAND_FROST)
    if existing is not None:
        existing.set_editor_property('code', WETLAND_FROST_CODE)
        return
    season, cover = season_inputs(material, 2600, 1700)
    static = _wetland_static_affinity(material, mel)
    normal = mel.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS, 2600, 1860)
    position = mel.create_material_expression(material, unreal.MaterialExpressionWorldPosition, 2600, 1940)
    position.set_editor_property('world_position_shader_offset',
                                 unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    local = instance_position(material, position, False, 2750, 1940)
    source, output = root_input(material, unreal.MaterialProperty.MP_BASE_COLOR)
    node = custom_node(material, WETLAND_FROST, WETLAND_FROST_CODE,
                       [('Surface', source, output), ('Season', season, ''), ('Cover', cover, ''),
                        ('Static', static, ''), ('Normal', normal, ''), ('Local', local, '')],
                       unreal.CustomMaterialOutputType.CMOT_FLOAT3, 3300, 1500)
    assert mel.connect_material_property(node, '', unreal.MaterialProperty.MP_BASE_COLOR)


def apply(material, asset):
    """The seasonal response for asset (its catalog slug, or the shared wetland/bent-evergreen leaf master's
    key above), if it has one."""
    if asset in DUSTED_CONIFERS:
        umbrella = find_custom(material, UMBRELLA_SKY)
        dust_conifer(material, umbrella_sky=umbrella,
                     young_fir=asset in ('temperate-perky-sapling', 'temperate-perky-large-sapling'))
    elif asset in NORMAL_DUSTED_CONIFERS:
        dust_conifer(material, sky=False)
    elif asset in VERTEX_LEAF_BROADLEAF:
        bare_broadleaf(material, asset, 'vertex', orchard=asset == 'yaraq-apple-tree')
    elif asset in UV_LEAF_BROADLEAF:
        bare_broadleaf(material, asset, 'uv', palette=SPRING_PALETTES.get(asset), birch=asset.endswith('-birch'))
    elif asset in DUSTED_WETLAND_LEAVES:
        dusted_wetland_leaves(material, asset)
    elif asset in WETLAND_BARK:
        wetland_bark_frost(material)
    elif asset in BLOOM_BUSHES:
        cull_blooms(material)
    elif asset in FERNS:
        winter_fern(material)
    elif asset in FROSTED_BRUSH:
        frost_brush(material)
