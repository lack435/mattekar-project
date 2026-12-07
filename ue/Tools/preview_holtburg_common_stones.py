"""Transient, source-fitted small stones for the lower common; restore removes them."""
import math
from pathlib import Path
import random
import sys
import unreal

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.biome import production_v1 as production, town_wear_v2
from tools.biome.holtburg_grass_study import admitted, road_coverage
from tools.biome.holtburg_common import noise
from tools.biome.terrain_outcrops import terrain_sample

TAG = 'HoltburgCommonStoneAudition'


def preview(remove=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    for actor in unreal.GameplayStatics.get_all_actors_with_tag(world, TAG):
        actor.destroy_actor()
    if remove:
        print('COMMON_STONES restored')
        return
    content = ROOT/'ue/Content/AcAssets'
    source = production.read_source(content/'biome_production_source_v1.acbs')
    control = production.read_terrain_control(content/'terrain_control.bin')
    scenery = production.read_scenery_footprints(content/'biome_scenery_footprints_v1.acbf',required_targets=(0xA9B4,))
    if 0xA9B4 in scenery.failed_words:
        raise RuntimeError('Common source clearance unavailable')
    mask = scenery.fine_masks[128][0xA9B4]
    wear = town_wear_v2.read(ROOT / 'ue/Content/Mattekar/Rendition/BiomeTownWear/acbw_0000_255.acbw')
    mesh = unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/SM_ForestMossRock')
    if not mesh:
        raise RuntimeError('Promoted moss stone mesh unavailable')
    bounds = mesh.get_bounding_box()
    radius = math.hypot(max(abs(bounds.min.x),abs(bounds.max.x)),max(abs(bounds.min.y),abs(bounds.max.y)))
    mesh_height = bounds.max.z-bounds.min.z
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    rng = random.Random(904313)
    candidates = []
    # Unequal islands with a few isolated pieces. Do not add a regular gravel grid.
    for _ in range(180):
        cx, cy = rng.uniform(4700,14500), rng.uniform(13900,19000)
        pocket = noise(cx/380+19,cy/380+31)
        shoulder = max(road_coverage(control,cx+300,cy),road_coverage(control,cx-300,cy),
                       road_coverage(control,cx,cy+300),road_coverage(control,cx,cy-300))
        if pocket < .43 and shoulder < .03:
            continue
        for _ in range(rng.randint(3,7)):
            angle, distance = rng.uniform(0,math.tau), rng.uniform(0,145)
            candidates.append((cx+math.cos(angle)*distance,cy+math.sin(angle)*distance))
    for _ in range(35):
        candidates.append((rng.uniform(4800,14200),rng.uniform(14200,18800)))
    transforms, accepted = [], []
    for x,y in candidates:
        r = rng.uniform(17,37)
        if not admitted(control,mask,x,y,r+45):
            continue
        if any(wear.sample(0xA9B4,x+dx,y+dy)>.12 for dx,dy in ((0,0),(r,0),(-r,0),(0,r),(0,-r))):
            continue
        if any(math.hypot(x-a,y-b)<r+c+8 for a,b,c in accepted):
            continue
        samples = [terrain_sample(source.blocks,3244800+x+dx,-3456000-y-dy)
                   for dx,dy in ((0,0),(r,0),(-r,0),(0,r),(0,-r))]
        if min(n for z,n in samples)<.92 or max(z for z,n in samples)-min(z for z,n in samples)>12:
            continue
        if source.blocks[0xA9B4].raw_water_mask & (1<<(int(y//2400)*8+int(x//2400))):
            continue
        height = rng.uniform(13,23)
        xy, sz = r/radius, height/mesh_height
        z = min(z for z,n in samples)-bounds.min.z*sz-3
        transforms.append(unreal.Transform(location=unreal.Vector(3244800+x-origin.x,-3456000-y-origin.y,z-origin.z),
            rotation=unreal.Rotator(yaw=rng.uniform(-180,180)),scale=unreal.Vector(xy,xy,sz)))
        accepted.append((x,y,r))
    component = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,transforms)
    if not component:
        raise RuntimeError('Could not create stone audition')
    component.get_owner().tags = [TAG]
    assert component.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    print('COMMON_STONES',len(transforms),'small source-fitted stones; no collision')


if __name__ == '__main__':
    preview(len(sys.argv)>1 and sys.argv[1]=='restore')
