"""Live behavioral check of camera queries and channel isolation for tavern additions."""
import unreal
s=unreal._tavern_camera_collision
hits=[];misses=[];hidden=0;families=set();sample=None
for key,(c,mesh) in s['components'].items():
 a=c.get_owner()
 assert c.get_collision_response_to_channel(unreal.CollisionChannel.ECC_CAMERA)==unreal.CollisionResponseType.ECR_BLOCK
 assert c.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
 assert c.get_collision_response_to_channel(unreal.CollisionChannel.ECC_VISIBILITY)==unreal.CollisionResponseType.ECR_IGNORE
 assert not c.is_simulating_physics()
 if a.hidden or not c.is_visible():
  assert c.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
  hidden+=1;continue
 assert c.get_collision_enabled()==unreal.CollisionEnabled.QUERY_ONLY
 d=unreal.ProceduralMeshLibrary.get_section_from_static_mesh(mesh,0,0)
 t=c.get_instance_transform(0,world_space=True) if isinstance(c,unreal.InstancedStaticMeshComponent) else c.get_world_transform()
 hit=False
 for j in range(0,min(len(d[1]),90),3):
  p,q,r=[unreal.MathLibrary.transform_location(t,d[0][i]) for i in d[1][j:j+3]]
  n=unreal.MathLibrary.cross_vector_vector(q-p,r-p)
  if n.length()<.001:continue
  n=unreal.MathLibrary.normal(n);centre=(p+q+r)/3
  start=centre+n*10;end=centre-n*10
  if c.line_trace_component(start,end,True,False,False):
   hit=True
   if 'TavernRoofAudition' in [str(tag) for tag in a.tags]:sample=(start,end)
   break
 (hits if hit else misses).append(a.get_name())
 families.update(str(tag) for tag in a.tags)
print('TAVERN_CAMERA_VERIFY',len(hits),'real triangle hits;',hidden,'hidden disabled; misses',misses,'families',sorted(families))
if sample:
 w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
 hit=unreal.SystemLibrary.line_trace_single(w,*sample,unreal.TraceTypeQuery.ECC_CAMERA,True,[],unreal.DrawDebugTrace.NONE,True)
 assert hit is not None,'Camera channel world trace missed the roof'
 print('TAVERN_CAMERA_WORLD_TRACE passed')
assert not misses
