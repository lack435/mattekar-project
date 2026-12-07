# Physics Objects RE Reference

Core physics simulation structs: CPhysicsObj, CObjectMaint, CPartArray, AFrame, CSetup, CPhysicsPart, and related types. This is the primary read path for the bridge.

Source: `Chorizite.NativeClientBootstrapper/AcClient/Physics.cs` ; `Chorizite.NativeClientBootstrapper/AcClient/Maint.cs`

---

## CPhysics (system-level container)

### Struct fields

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | obj_maint | CObjectMaint* | CObjectMaint* | pointer to world object table |
| 1 | smartbox | SmartBox* | SmartBox* | |
| 2 | player | CPhysicsObj* | CPhysicsObj* | local player physics obj |
| 3 | iter | LongHashIter\<CPhysicsObj\>* | LongHashIter\<CPhysicsObj\>* | |

### Globals

| name | VA | RVA | type |
|---|---|---|---|
| static_animating_objects | 0x00841C40 | 0x441C40 | AC1Legacy::SmartArray\<CPhysicsObj*\>* |
| texture_velocity_gids | 0x00841C4C | 0x441C4C | AC1Legacy::SmartArray\<GfxVelocityDesc*\>* |

### Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| SetObjectMovement (full) | 0x00509690 | 0x109690 | thiscall | int CPhysics::SetObjectMovement(CPhysicsObj*, void*, uint, uint16 movement_timestamp, uint16 server_control_timestamp, int autonomous) |
| SetObjectMovement (simple) | 0x00509790 | 0x109790 | thiscall | int CPhysics::SetObjectMovement(CPhysicsObj*, void*, uint) |
| UpdateTexVelocity | 0x00509820 | 0x109820 | cdecl | void CPhysics::UpdateTexVelocity(float) |
| UseTime | 0x00509950 | 0x109950 | thiscall | void CPhysics::UseTime() |
| __Ctor | 0x00509A60 | 0x109A60 | thiscall | void CPhysics::CPhysics(CObjectMaint*, SmartBox*) |
| AddStaticAnimatingObject | 0x00509AF0 | 0x109AF0 | cdecl | void CPhysics::AddStaticAnimatingObject(CPhysicsObj*) |
| RemoveStaticAnimatingObject | 0x00509760 | 0x109760 | cdecl | void CPhysics::RemoveStaticAnimatingObject(CPhysicsObj*) |
| AddGfxVelocity | 0x00509B60 | 0x109B60 | cdecl | void CPhysics::AddGfxVelocity(IDClass gfx_id, float du, float dv) |

---

## GfxVelocityDesc

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | id | UInt32 | gfx object DID |
| 1 | offset | CVec2Duv | |
| 2 | total | CVec2Duv | |

---

## CPhysicsObj

The central per-object physics record. Every world object (including the player) is a CPhysicsObj.

### Struct fields

Has `Double update_time` and `fixed int update_times[9]` -- offsets omitted (mixed widths).

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | LongHashData | LongHashData | hash table linkage; contains object_id |
| 1 | netblob_list | NIList\<NetBlob\>* | NIList\<NetBlob\>* | queued network blobs |
| 2 | part_array | CPartArray* | CPartArray* | geometry / animation parts; see CPartArray |
| 3 | player_vector | AC1Legacy.Vector3 | Vector3 | vector toward viewer/player |
| 4 | player_distance | Single | float | |
| 5 | CYpt | Single | float | viewer Y projection |
| 6 | sound_table | CSoundTable* | CSoundTable* | |
| 7 | m_bExaminationObject | Byte | bool | |
| 8 | script_manager | ScriptManager* | ScriptManager* | |
| 9 | physics_script_table | PhysicsScriptTable* | PhysicsScriptTable* | |
| 10 | default_script | PScriptType | PScriptType (enum) | |
| 11 | default_script_intensity | Single | float | |
| 12 | parent | CPhysicsObj* | CPhysicsObj* | parent object (e.g. wielded items) |
| 13 | children | CHILDLIST* | CHILDLIST* | |
| 14 | m_position | Position | Position | current cell + frame; the authoritative world position |
| 15 | cell | CObjCell* | CObjCell* | current physics cell |
| 16 | num_shadow_objects | UInt32 | uint | |
| 17 | shadow_objects | DArray\<CShadowObj\> | DArray\<CShadowObj\> | inline expansion |
| 18 | state | UInt32 | uint | PhysicsState bitfield |
| 19 | transient_state | UInt32 | uint | TransientPhysicsState bitfield |
| 20 | elasticity | Single | float | |
| 21 | translucency | Single | float | |
| 22 | translucencyOriginal | Single | float | |
| 23 | friction | Single | float | |
| 24 | massinv | Single | float | inverse mass |
| 25 | movement_manager | MovementManager* | MovementManager* | |
| 26 | position_manager | PositionManager* | PositionManager* | |
| 27 | last_move_was_autonomous | int | int | |
| 28 | jumped_this_frame | int | int | |
| 29 | update_time | Double | double (8 bytes) | |
| 30 | m_velocityVector | AC1Legacy.Vector3 | Vector3 | |
| 31 | m_accelerationVector | AC1Legacy.Vector3 | Vector3 | |
| 32 | m_omegaVector | AC1Legacy.Vector3 | Vector3 | angular velocity |
| 33 | hooks | PhysicsObjHook* | PhysicsObjHook* | |
| 34 | anim_hooks | AC1Legacy.SmartArray\<CAnimHook*\> | SmartArray\<CAnimHook*\> | inline |
| 35 | m_scale | Single | float | uniform scale factor |
| 36 | attack_radius | Single | float | |
| 37 | detection_manager | DetectionManager* | DetectionManager* | |
| 38 | attack_manager | AttackManager* | AttackManager* | |
| 39 | target_manager | TargetManager* | TargetManager* | |
| 40 | particle_manager | ParticleManager* | ParticleManager* | |
| 41 | weenie_obj | ACCWeenieObject* | CWeenieObject* | game-logic object |
| 42 | contact_plane | Plane | Plane | inline expansion |
| 43 | contact_plane_cell_id | UInt32 | uint | |
| 44 | sliding_normal | AC1Legacy.Vector3 | Vector3 | |
| 45 | cached_velocity | AC1Legacy.Vector3 | Vector3 | |
| 46 | collision_table | LongNIValHash\<CollisionRecord\>* | LongNIValHash\<CPhysicsObj::CollisionRecord\>* | |
| 47 | colliding_with_environment | int | int | |
| 48 | update_times[9] | fixed int[9] | int[9] | per-timestamp array |

### CPhysicsObj::CollisionRecord (nested struct)

| # | field | C# type | notes |
|---|---|---|---|
| 0 | touched_time | Double | 8-byte double |
| 1 | ethereal | int | |

### Globals

| name | VA | RVA | type |
|---|---|---|---|
| obj_maint | 0x00844D64 | 0x444D64 | CObjectMaint** |
| player_object | 0x00844D68 | 0x444D68 | CPhysicsObj** |

### Functions (selected -- core read/write path)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00512EF0 | 0x112EF0 | thiscall | void CPhysicsObj::CPhysicsObj() |
| Destroy | 0x005145D0 | 0x1145D0 | thiscall | void CPhysicsObj::Destroy() |
| makeObject(template) | 0x00514FB0 | 0x114FB0 | cdecl | CPhysicsObj* CPhysicsObj::makeObject(CPhysicsObj* pTemplate) |
| makeObject(did,iid,dyn) | 0x00514470 | 0x114470 | cdecl | CPhysicsObj* CPhysicsObj::makeObject(IDClass data_did, uint object_iid, int bDynamic) |
| makeNullObject | 0x00513100 | 0x113100 | cdecl | CPhysicsObj* CPhysicsObj::makeNullObject(uint object_iid, int bDynamic) |
| makeParticleObject | 0x00513140 | 0x113140 | cdecl | CPhysicsObj* CPhysicsObj::makeParticleObject(uint num_parts, CSphere*) |
| makeAnimObject | 0x0050F400 | 0x0F400 | thiscall | int CPhysicsObj::makeAnimObject(IDClass setup_id, int bCreateParts) |
| InitObjectBegin | 0x00510A50 | 0x110A50 | thiscall | int CPhysicsObj::InitObjectBegin(uint object_iid, int bDynamic) |
| InitObjectEnd | 0x00510AB0 | 0x110AB0 | thiscall | int CPhysicsObj::InitObjectEnd() |
| InitPartArrayObject | 0x005131B0 | 0x1131B0 | thiscall | int CPhysicsObj::InitPartArrayObject(IDClass data_did, int bCreateParts) |
| InitNullObject | 0x00514410 | 0x114410 | thiscall | int CPhysicsObj::InitNullObject(IDClass data_did) |
| InitDefaults | 0x005144D0 | 0x1144D0 | thiscall | void CPhysicsObj::InitDefaults(CSetup*) |
| GetSetupID | 0x0050F430 | 0x0F430 | thiscall | IDClass* CPhysicsObj::GetSetupID(IDClass* result) |
| GetDataID | 0x0050F460 | 0x0F460 | thiscall | IDClass* CPhysicsObj::GetDataID(IDClass* result) |
| GetObjectA (static) | 0x0050FF60 | 0x0FF60 | cdecl | CPhysicsObj* CPhysicsObj::GetObjectA(uint object_id) |
| SetObjectMaintainer | 0x0050FF80 | 0x0FF80 | cdecl | void CPhysicsObj::SetObjectMaintainer(CObjectMaint*) |
| SetPlayer | 0x0050FF90 | 0x0FF90 | cdecl | void CPhysicsObj::SetPlayer(CPhysicsObj*) |
| enter_world(slide) | 0x00516C70 | 0x116C70 | thiscall | int CPhysicsObj::enter_world(int slide) |
| enter_world(pos) | 0x00516E10 | 0x116E10 | thiscall | int CPhysicsObj::enter_world(Position*) |
| leave_world | 0x005160A0 | 0x1160A0 | thiscall | void CPhysicsObj::leave_world() |
| exit_world | 0x00515960 | 0x115960 | thiscall | void CPhysicsObj::exit_world() |
| leave_visibility | 0x00514D20 | 0x114D20 | thiscall | void CPhysicsObj::leave_visibility() |
| reenter_visibility | 0x00516D50 | 0x116D50 | thiscall | int CPhysicsObj::reenter_visibility() |
| prepare_to_enter_world | 0x00512A70 | 0x112A70 | thiscall | void CPhysicsObj::prepare_to_enter_world() |
| prepare_to_leave_visibility | 0x00512A10 | 0x112A10 | thiscall | int CPhysicsObj::prepare_to_leave_visibility() |
| update_object | 0x00516810 | 0x116810 | thiscall | void CPhysicsObj::update_object() |
| UpdateObjectInternal | 0x005161B0 | 0x1161B0 | thiscall | void CPhysicsObj::UpdateObjectInternal(float quantum) |
| UpdatePhysicsInternal | 0x005111D0 | 0x1111D0 | thiscall | void CPhysicsObj::UpdatePhysicsInternal(float quantum, Frame* offset_frame) |
| update_position | 0x00515020 | 0x115020 | thiscall | void CPhysicsObj::update_position() |
| UpdatePositionInternal | 0x00513730 | 0x113730 | thiscall | void CPhysicsObj::UpdatePositionInternal(float quantum, Frame* o_newFrame) |
| UpdateChildrenInternal | 0x005148A0 | 0x1148A0 | thiscall | void CPhysicsObj::UpdateChildrenInternal() |
| UpdateChild | 0x00513850 | 0x113850 | thiscall | void CPhysicsObj::UpdateChild(CPhysicsObj* child, uint part_index, Frame*) |
| UpdateViewerDistance() | 0x00511600 | 0x111600 | thiscall | void CPhysicsObj::UpdateViewerDistance() |
| UpdateViewerDistance(cypt,hdg) | 0x0050FE10 | 0x0FE10 | thiscall | void CPhysicsObj::UpdateViewerDistance(float CYpt, Vector3*) |
| UpdateViewerDistanceRecursive | 0x00511720 | 0x111720 | thiscall | void CPhysicsObj::UpdateViewerDistanceRecursive() |
| DrawRecursive | 0x00511760 | 0x111760 | thiscall | void CPhysicsObj::DrawRecursive() |
| SetPosition | 0x00516BC0 | 0x116BC0 | thiscall | SetPositionError CPhysicsObj::SetPosition(SetPositionStruct*) |
| SetPositionSimple | 0x00516DB0 | 0x116DB0 | thiscall | SetPositionError CPhysicsObj::SetPositionSimple(Position*, int sliding) |
| SetPositionInternal(p,sps,tr) | 0x005166D0 | 0x1166D0 | thiscall | SetPositionError CPhysicsObj::SetPositionInternal(Position*, SetPositionStruct*, CTransition*) |
| SetPositionInternal(sps,tr) | 0x00516B40 | 0x116B40 | thiscall | SetPositionError CPhysicsObj::SetPositionInternal(SetPositionStruct*, CTransition*) |
| SetPositionInternal(tr) | 0x00515E30 | 0x115E30 | thiscall | int CPhysicsObj::SetPositionInternal(CTransition*) |
| SetScatterPositionInternal | 0x00516A00 | 0x116A00 | thiscall | SetPositionError CPhysicsObj::SetScatterPositionInternal(SetPositionStruct*, CTransition*) |
| set_frame | 0x00514B90 | 0x114B90 | thiscall | void CPhysicsObj::set_frame(Frame*) |
| set_initial_frame | 0x00514C20 | 0x114C20 | thiscall | void CPhysicsObj::set_initial_frame(Frame*) |
| get_frame | 0x00452950 | 0x052950 | thiscall | Frame* CPhysicsObj::get_frame() |
| set_heading | 0x00514C60 | 0x114C60 | thiscall | void CPhysicsObj::set_heading(float degrees, int send_event) |
| get_heading | 0x00512010 | 0x112010 | thiscall | float CPhysicsObj::get_heading() |
| store_position | 0x00514CA0 | 0x114CA0 | thiscall | void CPhysicsObj::store_position(Position*) |
| set_state | 0x005158D0 | 0x1158D0 | thiscall | int CPhysicsObj::set_state(uint new_state, int send_event) |
| set_active | 0x00510710 | 0x110710 | thiscall | int CPhysicsObj::set_active(int) |
| set_nodraw | 0x00510770 | 0x110770 | thiscall | int CPhysicsObj::set_nodraw(int, int send_event) |
| SetNoDraw | 0x00510470 | 0x110470 | thiscall | void CPhysicsObj::SetNoDraw(int) |
| set_ethereal | 0x00512710 | 0x112710 | thiscall | int CPhysicsObj::set_ethereal(int, int send_event) |
| set_cell_id | 0x0050FFC0 | 0x0FFC0 | thiscall | void CPhysicsObj::set_cell_id(uint) |
| set_cell_id_recursive | 0x00511870 | 0x111870 | thiscall | void CPhysicsObj::set_cell_id_recursive(uint) |
| enter_cell | 0x005119A0 | 0x1119A0 | thiscall | void CPhysicsObj::enter_cell(CObjCell*) |
| leave_cell | 0x00511A20 | 0x111A20 | thiscall | void CPhysicsObj::leave_cell(int is_changing_cell) |
| change_cell | 0x00513E90 | 0x113E90 | thiscall | void CPhysicsObj::change_cell(CObjCell*) |
| add_obj_to_cell | 0x005164E0 | 0x1164E0 | thiscall | void CPhysicsObj::add_obj_to_cell(CObjCell*, Frame*) |
| AddObjectToSingleCell | 0x005154E0 | 0x1154E0 | thiscall | void CPhysicsObj::AddObjectToSingleCell(CObjCell*) |
| RemoveObjectFromSingleCell | 0x00513EF0 | 0x113EF0 | thiscall | void CPhysicsObj::RemoveObjectFromSingleCell(CObjCell*) |
| ForceIntoCell | 0x00516160 | 0x116160 | thiscall | SetPositionError CPhysicsObj::ForceIntoCell(CObjCell*, Position*) |
| add_shadows_to_cells | 0x005155E0 | 0x1155E0 | thiscall | void CPhysicsObj::add_shadows_to_cells(CELLARRAY*) |
| remove_shadows_from_cells | 0x00511D00 | 0x111D00 | thiscall | void CPhysicsObj::remove_shadows_from_cells() |
| AddPartToShadowCells | 0x005118D0 | 0x1118D0 | thiscall | void CPhysicsObj::AddPartToShadowCells(CPhysicsPart*) |
| RemovePartFromShadowCells | 0x00511940 | 0x111940 | thiscall | void CPhysicsObj::RemovePartFromShadowCells(CPhysicsPart*) |
| remove_parts | 0x0050FFF0 | 0x0FFF0 | thiscall | void CPhysicsObj::remove_parts(CObjCell*) |
| SetMotionTableID | 0x00513280 | 0x113280 | thiscall | int CPhysicsObj::SetMotionTableID(IDClass mtable_id) |
| DoMotion | 0x00510AF0 | 0x110AF0 | thiscall | uint CPhysicsObj::DoMotion(uint motion, MovementParameters*, int send_event) |
| StopMotion | 0x00510BA0 | 0x110BA0 | thiscall | uint CPhysicsObj::StopMotion(uint motion, MovementParameters*, int send_event) |
| DoInterpretedMotion | 0x0050F540 | 0x0F540 | thiscall | uint CPhysicsObj::DoInterpretedMotion(uint motion, MovementParameters*) |
| StopInterpretedMotion | 0x0050F560 | 0x0F560 | thiscall | uint CPhysicsObj::StopInterpretedMotion(uint motion, MovementParameters*) |
| StopCompletely | 0x00510C50 | 0x110C50 | thiscall | void CPhysicsObj::StopCompletely(int send_event) |
| StopCompletely_Internal | 0x0050F5A0 | 0x0F5A0 | thiscall | void CPhysicsObj::StopCompletely_Internal() |
| InqInterpretedMotionState | 0x005108D0 | 0x1108D0 | thiscall | InterpretedMotionState* CPhysicsObj::InqInterpretedMotionState() |
| InqRawMotionState | 0x005108B0 | 0x1108B0 | thiscall | RawMotionState* CPhysicsObj::InqRawMotionState() |
| MakeMovementManager | 0x00510D40 | 0x110D40 | thiscall | void CPhysicsObj::MakeMovementManager(int init_motion) |
| MakePositionManager | 0x00510CE0 | 0x110CE0 | thiscall | void CPhysicsObj::MakePositionManager() |
| get_position_manager | 0x00512C00 | 0x112C00 | thiscall | PositionManager* CPhysicsObj::get_position_manager() |
| get_minterp | 0x00512B90 | 0x112B90 | thiscall | CMotionInterp* CPhysicsObj::get_minterp() |
| add_child(obj,part,frame) | 0x005103C0 | 0x1103C0 | thiscall | int CPhysicsObj::add_child(CPhysicsObj*, uint part_index, Frame*) |
| add_child(obj,where) | 0x00510340 | 0x110340 | thiscall | int CPhysicsObj::add_child(CPhysicsObj*, uint where) |
| set_parent(obj,part,frame) | 0x00516650 | 0x116650 | thiscall | int CPhysicsObj::set_parent(CPhysicsObj*, uint part_index, Frame*) |
| set_parent(obj,where) | 0x00516590 | 0x116590 | thiscall | int CPhysicsObj::set_parent(CPhysicsObj*, uint where) |
| unset_parent | 0x00513F70 | 0x113F70 | thiscall | void CPhysicsObj::unset_parent() |
| unparent_children | 0x00513FE0 | 0x113FE0 | thiscall | void CPhysicsObj::unparent_children() |
| stick_to_object | 0x005132E0 | 0x1132E0 | thiscall | void CPhysicsObj::stick_to_object(uint object_id) |
| unstick_from_object | 0x0050F5B0 | 0x0F5B0 | thiscall | void CPhysicsObj::unstick_from_object() |
| get_sticky_object_id | 0x0050F5C0 | 0x0F5C0 | thiscall | uint CPhysicsObj::get_sticky_object_id() |
| set_description | 0x00515A40 | 0x115A40 | thiscall | int CPhysicsObj::set_description(PhysicsDesc*, int set_movement) |
| MorphToExistingObject | 0x00510580 | 0x110580 | thiscall | int CPhysicsObj::MorphToExistingObject(CPhysicsObj*) |
| DoObjDescChanges | 0x00510500 | 0x110500 | thiscall | int CPhysicsObj::DoObjDescChanges(ObjDesc*) |
| DoObjDescChangesFromDefault | 0x00510480 | 0x110480 | thiscall | int CPhysicsObj::DoObjDescChangesFromDefault(ObjDesc*) |
| SetScale | 0x005141A0 | 0x1141A0 | thiscall | void CPhysicsObj::SetScale(float new_scale, double delta) |
| SetScaleStatic | 0x00512680 | 0x112680 | thiscall | void CPhysicsObj::SetScaleStatic(float) |
| SetTranslucency | 0x005120C0 | 0x1120C0 | thiscall | void CPhysicsObj::SetTranslucency(float, double delta) |
| SetTranslucency2 | 0x00510620 | 0x110620 | thiscall | void CPhysicsObj::SetTranslucency2(float start, float end, double delta) |
| SetTranslucencyInternal | 0x00510430 | 0x110430 | thiscall | void CPhysicsObj::SetTranslucencyInternal(float) |
| SetTranslucencyHierarchical | 0x00512190 | 0x112190 | thiscall | void CPhysicsObj::SetTranslucencyHierarchical(float) |
| SetPlacementFrame | 0x00511E50 | 0x111E50 | thiscall | int CPhysicsObj::SetPlacementFrame(uint frame_id, int send_event) |
| SetPlacementFrameInternal | 0x00510160 | 0x110160 | thiscall | int CPhysicsObj::SetPlacementFrameInternal(uint frame_id) |
| SetLighting | 0x00512550 | 0x112550 | thiscall | void CPhysicsObj::SetLighting(float luminosity, float diffuse) |
| SetLuminosity | 0x00512360 | 0x112360 | thiscall | void CPhysicsObj::SetLuminosity(float start, float end, double delta) |
| SetDiffusion | 0x005124B0 | 0x1124B0 | thiscall | void CPhysicsObj::SetDiffusion(float start, float end, double delta) |
| RestoreLighting | 0x00512580 | 0x112580 | thiscall | void CPhysicsObj::RestoreLighting() |
| GetHeight | 0x0050F4B0 | 0x0F4B0 | thiscall | float CPhysicsObj::GetHeight() |
| GetRadius | 0x0050F490 | 0x0F490 | thiscall | float CPhysicsObj::GetRadius() |
| GetStepUpHeight | 0x0050F4D0 | 0x0F4D0 | thiscall | float CPhysicsObj::GetStepUpHeight() |
| GetStepDownHeight | 0x0050F4F0 | 0x0F4F0 | thiscall | float CPhysicsObj::GetStepDownHeight() |
| GetBoundingBox | 0x00510910 | 0x110910 | thiscall | bool CPhysicsObj::GetBoundingBox(BBox*) |
| GetSelectionSphere | 0x0050F510 | 0x0F510 | thiscall | int CPhysicsObj::GetSelectionSphere(CSphere*) |
| on_ground | 0x00528730 | 0x128730 | thiscall | int CPhysicsObj::on_ground() |
| is_newer (static) | 0x00451B10 | 0x051B10 | cdecl | int CPhysicsObj::is_newer(uint16 timestamp, uint16 new_time) |
| newer_event | 0x00451B50 | 0x051B50 | thiscall | int CPhysicsObj::newer_event(PhysicsTimeStamp stamp, uint16 new_time) |
| AdjustPosition (static) | 0x00512850 | 0x112850 | cdecl | int CPhysicsObj::AdjustPosition(Position*, Vector3* low_pt, CObjCell**, int, int) |
| set_weenie_obj_ptr | 0x0050FFA0 | 0x0FFA0 | thiscall | void CPhysicsObj::set_weenie_obj_ptr(CWeenieObject*) |
| set_velocity | 0x00511EC0 | 0x111EC0 | thiscall | void CPhysicsObj::set_velocity(Vector3*, int send_event) |
| set_local_velocity | 0x00511FA0 | 0x111FA0 | thiscall | void CPhysicsObj::set_local_velocity(Vector3*, int send_event) |
| get_velocity | 0x00511E90 | 0x111E90 | thiscall | Vector3* CPhysicsObj::get_velocity(Vector3* result) |
| get_local_physics_velocity | 0x00512C10 | 0x112C10 | thiscall | void CPhysicsObj::get_local_physics_velocity(Vector3* retval) |
| set_omega | 0x005101A0 | 0x1101A0 | thiscall | void CPhysicsObj::set_omega(Vector3*, int send_event) |
| play_sound | 0x0050FF30 | 0x0FF30 | thiscall | int CPhysicsObj::play_sound(SoundType, float volume) |
| play_script(id) | 0x00511800 | 0x111800 | thiscall | int CPhysicsObj::play_script(IDClass script_id) |
| play_script(type,mod) | 0x00513D60 | 0x113D60 | thiscall | int CPhysicsObj::play_script(PScriptType, float mod) |
| play_default_script() | 0x00513DB0 | 0x113DB0 | thiscall | int CPhysicsObj::play_default_script() |
| play_default_script(part) | 0x00513E00 | 0x113E00 | thiscall | int CPhysicsObj::play_default_script(uint part_index) |
| animate_static_object | 0x005148F0 | 0x1148F0 | thiscall | void CPhysicsObj::animate_static_object() |
| queue_netblob | 0x00514270 | 0x114270 | thiscall | void CPhysicsObj::queue_netblob(NetBlob*) |
| unpack_movement | 0x00512B10 | 0x112B10 | thiscall | void CPhysicsObj::unpack_movement(void**, uint size) |
| create_particle_emitter | 0x0050FE30 | 0x0FE30 | thiscall | uint CPhysicsObj::create_particle_emitter(IDClass, uint part_index, Frame*, uint emitter_id) |
| create_blocking_particle_emitter | 0x0050FE80 | 0x0FE80 | thiscall | uint CPhysicsObj::create_blocking_particle_emitter(IDClass, uint part_index, Frame*, uint emitter_id) |
| destroy_particle_emitter | 0x0050FED0 | 0x0FED0 | thiscall | int CPhysicsObj::destroy_particle_emitter(uint emitter_id) |
| stop_particle_emitter | 0x0050FEF0 | 0x0FEF0 | thiscall | int CPhysicsObj::stop_particle_emitter(uint emitter_id) |
| get_num_emitters | 0x0050FF10 | 0x0FF10 | thiscall | uint CPhysicsObj::get_num_emitters() |
| teleport_hook | 0x005159D0 | 0x1159D0 | thiscall | void CPhysicsObj::teleport_hook(int hide) |
| transition | 0x005138C0 | 0x1138C0 | thiscall | CTransition* CPhysicsObj::transition(Position* old, Position* new, int admin_move) |
| InterpolateTo | 0x00510FC0 | 0x110FC0 | thiscall | void CPhysicsObj::InterpolateTo(Position*, int keep_heading) |
| MoveOrTeleport | 0x00516E30 | 0x116E30 | thiscall | int CPhysicsObj::MoveOrTeleport(Position*, uint16 teleport_timestamp, int contact, Vector3* velocity) |
| MoveToObject | 0x00513360 | 0x113360 | thiscall | void CPhysicsObj::MoveToObject(uint object_id, MovementParameters*) |
| TurnToObject | 0x00513440 | 0x113440 | thiscall | void CPhysicsObj::TurnToObject(uint object_id, MovementParameters*) |
| TurnToHeading | 0x00513480 | 0x113480 | thiscall | void CPhysicsObj::TurnToHeading(MovementParameters*) |
| cancel_moveto | 0x00510CC0 | 0x110CC0 | thiscall | void CPhysicsObj::cancel_moveto() |
| get_landscape_coord | 0x00511850 | 0x111850 | thiscall | int CPhysicsObj::get_landscape_coord(int* x, int* y) |
| get_curr_frame_number | 0x00510250 | 0x110250 | thiscall | uint CPhysicsObj::get_curr_frame_number() |
| HasAnims | 0x00510240 | 0x110240 | thiscall | int CPhysicsObj::HasAnims() |
| motions_pending | 0x0050F580 | 0x0F580 | thiscall | int CPhysicsObj::motions_pending() |
| movement_is_autonomous | 0x0050F600 | 0x0F600 | thiscall | int CPhysicsObj::movement_is_autonomous() |
| IsInterpolating | 0x0050F620 | 0x0F620 | thiscall | int CPhysicsObj::IsInterpolating() |
| IsMovingTo | 0x0050F5E0 | 0x0F5E0 | thiscall | int CPhysicsObj::IsMovingTo() |
| is_completely_visible | 0x00511D90 | 0x111D90 | thiscall | int CPhysicsObj::is_completely_visible() |
| obj_within_block | 0x00511B00 | 0x111B00 | thiscall | int CPhysicsObj::obj_within_block() |
| is_valid_walkable | 0x00510000 | 0x110000 | thiscall | int CPhysicsObj::is_valid_walkable(Vector3* normal) |
| get_walkable_z | 0x00510030 | 0x110030 | thiscall | float CPhysicsObj::get_walkable_z() |
| CacheHasPhysicsBSP | 0x00510040 | 0x110040 | thiscall | int CPhysicsObj::CacheHasPhysicsBSP() |
| check_contact | 0x00510080 | 0x110080 | thiscall | int CPhysicsObj::check_contact(int contact) |
| set_on_walkable | 0x00511DE0 | 0x111DE0 | thiscall | void CPhysicsObj::set_on_walkable(int) |
| calc_cross_cells | 0x00515D30 | 0x115D30 | thiscall | void CPhysicsObj::calc_cross_cells() |
| calc_cross_cells_static | 0x00515C60 | 0x115C60 | thiscall | void CPhysicsObj::calc_cross_cells_static() |
| recalc_cross_cells | 0x00516530 | 0x116530 | thiscall | void CPhysicsObj::recalc_cross_cells() |
| find_bbox_cell_list | 0x00511A90 | 0x111A90 | thiscall | void CPhysicsObj::find_bbox_cell_list(CELLARRAY*) |
| process_hooks | 0x00512020 | 0x112020 | thiscall | void CPhysicsObj::process_hooks() |
| process_fp_hook | 0x005140C0 | 0x1140C0 | thiscall | void CPhysicsObj::process_fp_hook(int type, float cur_value, void* user_data) |
| add_anim_hook | 0x00515720 | 0x115720 | thiscall | void CPhysicsObj::add_anim_hook(CAnimHook*) |
| UpdatePartsInternal | 0x00510140 | 0x110140 | thiscall | void CPhysicsObj::UpdatePartsInternal() |
| set_sequence_animation | 0x005101C0 | 0x1101C0 | thiscall | void CPhysicsObj::set_sequence_animation(IDClass anim_id, int interrupt, uint start_frame, float frame_rate) |
| clear_sequence_anims | 0x00510230 | 0x110230 | thiscall | void CPhysicsObj::clear_sequence_anims() |
| set_hidden | 0x00515760 | 0x115760 | thiscall | void CPhysicsObj::set_hidden(int hidden, int send_event) |
| set_lights | 0x005107C0 | 0x1107C0 | thiscall | void CPhysicsObj::set_lights(int lights_on, int send_event) |
| get_distance_to_object | 0x00510270 | 0x110270 | thiscall | float CPhysicsObj::get_distance_to_object(CPhysicsObj*, int use_cyls) |
| GetAutonomyBlipDistance | 0x0050F640 | 0x0F640 | thiscall | float CPhysicsObj::GetAutonomyBlipDistance() |
| GetStartConstraintDistance | 0x0050F690 | 0x0F690 | thiscall | float CPhysicsObj::GetStartConstraintDistance() |
| GetMaxConstraintDistance | 0x0050F6E0 | 0x0F6E0 | thiscall | float CPhysicsObj::GetMaxConstraintDistance() |
| IsFullyConstrained | 0x0050F730 | 0x0F730 | thiscall | int CPhysicsObj::IsFullyConstrained() |
| ConstrainTo | 0x00510FF0 | 0x110FF0 | thiscall | void CPhysicsObj::ConstrainTo(Position*, float start_distance, float max_distance) |
| set_target_quantum | 0x0050F870 | 0x0F870 | thiscall | void CPhysicsObj::set_target_quantum(double) |
| get_target_quantum | 0x0050F890 | 0x0F890 | thiscall | float CPhysicsObj::get_target_quantum() |
| set_target | 0x0050F800 | 0x0F800 | thiscall | void CPhysicsObj::set_target(uint context_id, uint object_id, float radius, double quantum) |
| clear_target | 0x0050F860 | 0x0F860 | thiscall | void CPhysicsObj::clear_target() |
| receive_target_update | 0x0050F8B0 | 0x0F8B0 | thiscall | void CPhysicsObj::receive_target_update(TargetInfo*) |
| HandleUpdateTarget | 0x005136C0 | 0x1136C0 | thiscall | void CPhysicsObj::HandleUpdateTarget(TargetInfo) |
| add_voyeur | 0x0050F8D0 | 0x0F8D0 | thiscall | void CPhysicsObj::add_voyeur(uint object_id, float radius, float quantum) |
| remove_voyeur | 0x0050F920 | 0x0F920 | thiscall | int CPhysicsObj::remove_voyeur(uint object_id) |
| FindObjCollisions | 0x0050FB20 | 0x0FB20 | thiscall | TransitionState CPhysicsObj::FindObjCollisions(CTransition*) |
| check_collision | 0x005139D0 | 0x1139D0 | thiscall | int CPhysicsObj::check_collision(CPhysicsObj*) |
| check_attack | 0x0050F750 | 0x0F750 | thiscall | uint CPhysicsObj::check_attack(Position*, float scale, AttackCone*, float attack_radius) |
| attack | 0x00513570 | 0x113570 | thiscall | void CPhysicsObj::attack(AttackCone*) |
| report_attacks | 0x00511010 | 0x111010 | thiscall | void CPhysicsObj::report_attacks(AttackInfo*) |
| report_collision_start | 0x00514AD0 | 0x114AD0 | thiscall | void CPhysicsObj::report_collision_start() |
| report_collision_end | 0x00515120 | 0x115120 | thiscall | void CPhysicsObj::report_collision_end(int force_end) |
| report_object_collision | 0x00513B60 | 0x113B60 | thiscall | int CPhysicsObj::report_object_collision(CPhysicsObj*, int prev_has_contact) |
| report_object_collision_end | 0x00511560 | 0x111560 | thiscall | int CPhysicsObj::report_object_collision_end(uint object_id) |
| report_environment_collision | 0x00513AC0 | 0x113AC0 | thiscall | int CPhysicsObj::report_environment_collision(int prev_has_contact) |
| handle_all_collisions | 0x00515280 | 0x115280 | thiscall | int CPhysicsObj::handle_all_collisions(COLLISIONINFO*, int prev_has_contact, int prev_on_walkable) |
| track_object_collision | 0x00514A10 | 0x114A10 | thiscall | int CPhysicsObj::track_object_collision(CPhysicsObj*, int prev_has_contact) |
| build_collision_profile | 0x005100D0 | 0x1100D0 | thiscall | int CPhysicsObj::build_collision_profile(ObjCollisionProfile*, CPhysicsObj*, Vector3* vel, int,int,int) |
| calc_friction | 0x0050F940 | 0x0F940 | thiscall | void CPhysicsObj::calc_friction(float quantum, float velocity_mag2) |
| calc_acceleration | 0x00511420 | 0x111420 | thiscall | void CPhysicsObj::calc_acceleration() |
| CheckForCompletedMotions | 0x00510900 | 0x110900 | thiscall | void CPhysicsObj::CheckForCompletedMotions() |
| MotionDone | 0x00510880 | 0x110880 | thiscall | void CPhysicsObj::MotionDone(uint motion, int success) |
| Hook_AnimDone | 0x00510870 | 0x110870 | thiscall | void CPhysicsObj::Hook_AnimDone() |
| StopInterpolating | 0x0050F610 | 0x0F610 | thiscall | void CPhysicsObj::StopInterpolating() |
| RemoveLinkAnimations | 0x005108F0 | 0x1108F0 | thiscall | void CPhysicsObj::RemoveLinkAnimations() |
| ShouldDrawParticles | 0x00510930 | 0x110930 | thiscall | bool CPhysicsObj::ShouldDrawParticles(float degrade_distance) |
| GetObjectA (static) | 0x0050FF60 | 0x0FF60 | cdecl | CPhysicsObj* CPhysicsObj::GetObjectA(uint object_id) |
| receive_detection_update | 0x005110A0 | 0x1110A0 | thiscall | void CPhysicsObj::receive_detection_update(DetectionInfo*) |
| CallPES | 0x005125C0 | 0x1125C0 | thiscall | void CPhysicsObj::CallPES(IDClass pes, double delta) |
| CallPESInternal | 0x00512590 | 0x112590 | thiscall | void CPhysicsObj::CallPESInternal(IDClass pes, float cur_value) |
| clear_transient_states | 0x005126C0 | 0x1126C0 | thiscall | void CPhysicsObj::clear_transient_states() |

---

## CObjectMaint

The global world-object registry.

### Struct fields

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | a0 | Interface | Interface | vtable/COM base |
| 1 | a1 | NoticeHandler | NoticeHandler | inline notification handler |
| 2 | m_cTurbineRefCount | Turbine_RefCount | Turbine_RefCount | ref-counted COM object |
| 3 | is_active | Int32 | int | |
| 4 | lost_cell_table | IntrusiveHashTable\<UInt32,CLostCell\> | IntrusiveHashTable | |
| 5 | object_table | LongHash\<CPhysicsObj\> | LongHash\<CPhysicsObj\> | primary id->CPhysicsObj map |
| 6 | null_object_table | LongHash\<CPhysicsObj\> | LongHash\<CPhysicsObj\> | null/placeholder objects |
| 7 | weenie_object_table | LongHash\<CWeenieObject\> | LongHash\<CWeenieObject\> | |
| 8 | null_weenie_object_table | LongHash\<CWeenieObject\> | LongHash\<CWeenieObject\> | |
| 9 | visible_object_table | HashSet\<UInt32\> | HashSet\<uint\> | currently visible object ids |
| 10 | destruction_object_table | HashTable\<UInt32,Double\> | HashTable\<uint,double\> | |
| 11 | object_inventory_table | LongHash\<CObjectInventory\> | LongHash\<CObjectInventory\> | |
| 12 | object_destruction_queue | AC1Legacy.PQueueArray\<Double\> | PQueueArray\<double\> | |

### Globals

| name | VA | RVA | type |
|---|---|---|---|
| s_pcInstance | 0x00842ADC | 0x442ADC | CObjectMaint** |

### Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005090A0 | 0x1090A0 | thiscall | void CObjectMaint::CObjectMaint() |
| AddObject | 0x00508810 | 0x108810 | thiscall | void CObjectMaint::AddObject(CPhysicsObj*) |
| AddWeenieObject | 0x00508850 | 0x108850 | thiscall | void CObjectMaint::AddWeenieObject(CWeenieObject*) |
| CreateObject | 0x00509410 | 0x109410 | thiscall | CPhysicsObj* CObjectMaint::CreateObject(uint objectID, VisualDesc*, PhysicsDesc*, WeenieDesc*) |
| DeleteObject(ptr) | 0x00508F30 | 0x108F30 | thiscall | void CObjectMaint::DeleteObject(CPhysicsObj*) |
| DeleteObject(id) | 0x00508FA0 | 0x108FA0 | thiscall | int CObjectMaint::DeleteObject(uint object_id) |
| DestroyObjects | 0x00509700 | 0x109700 | thiscall | void CObjectMaint::DestroyObjects() |
| GetObjectA(id) | 0x00508890 | 0x108890 | thiscall | CPhysicsObj* CObjectMaint::GetObjectA(uint object_id) |
| GetObjectA(id,phys,weenie) | 0x00508A40 | 0x108A40 | thiscall | int CObjectMaint::GetObjectA(uint, CPhysicsObj**, CWeenieObject**) |
| GetNullObject | 0x00509AB0 | 0x109AB0 | thiscall | CPhysicsObj* CObjectMaint::GetNullObject(uint object_id, int create_new) |
| GetNullWeenieObject | 0x00509B60 | 0x109B60 | thiscall | CWeenieObject* CObjectMaint::GetNullWeenieObject(uint, int create_new) |
| GetWeenieObject | 0x005088E0 | 0x1088E0 | thiscall | CWeenieObject* CObjectMaint::GetWeenieObject(uint object_id) |
| GetObjectInventory | 0x00508930 | 0x108930 | thiscall | CObjectInventory* CObjectMaint::GetObjectInventory(uint object_id) |
| GetLostCell | 0x00508C70 | 0x108C70 | thiscall | CLostCell* CObjectMaint::GetLostCell(uint cell_id) |
| GotoLostCell | 0x00508CE0 | 0x108CE0 | thiscall | void CObjectMaint::GotoLostCell(CPhysicsObj*, uint new_cell_id) |
| RemoveFromLostCell | 0x00508A80 | 0x108A80 | thiscall | void CObjectMaint::RemoveFromLostCell(CPhysicsObj*) |
| InitObjCell | 0x00508D30 | 0x108D30 | thiscall | void CObjectMaint::InitObjCell(CObjCell*) |
| ReleaseObjCell | 0x005086E0 | 0x1086E0 | thiscall | void CObjectMaint::ReleaseObjCell(CObjCell*) |
| AddObjectToBeDestroyed | 0x00509A40 | 0x109A40 | thiscall | void CObjectMaint::AddObjectToBeDestroyed(uint object_id) |
| RemoveObjectToBeDestroyed | 0x00508F10 | 0x108F10 | thiscall | void CObjectMaint::RemoveObjectToBeDestroyed(uint object_id) |
| UpdateVisibleObjectList | 0x00508E60 | 0x108E60 | thiscall | void CObjectMaint::UpdateVisibleObjectList() |
| QueueBlobForObject | 0x00509DA0 | 0x109DA0 | thiscall | void CObjectMaint::QueueBlobForObject(uint object_id, NetBlob*) |
| QueueBlobForWeenieObject(id,stamp,blob) | 0x00509DE0 | 0x109DE0 | thiscall | void CObjectMaint::QueueBlobForWeenieObject(uint, uint stamp, NetBlob*) |
| QueueBlobForWeenieObject(id,blob) | 0x00509E10 | 0x109E10 | thiscall | void CObjectMaint::QueueBlobForWeenieObject(uint, NetBlob*) |
| SetChildren | 0x00509E40 | 0x109E40 | thiscall | void CObjectMaint::SetChildren(CPhysicsObj*, PhysicsDesc*) |
| UseTime | 0x00509480 | 0x109480 | thiscall | void CObjectMaint::UseTime() |
| OnShutdown | 0x005087C0 | 0x1087C0 | thiscall | void CObjectMaint::OnShutdown() |
| UnRegisterAllNoticeHandlers | 0x00508980 | 0x108980 | thiscall | void CObjectMaint::UnRegisterAllNoticeHandlers(NoticeHandler*) |
| QueryInterface | 0x00508360 | 0x108360 | thiscall | TResult* CObjectMaint::QueryInterface(TResult*, Turbine_GUID*, void**) |
| Release | 0x00509450 | 0x109450 | thiscall | uint CObjectMaint::Release() |

---

## ACCObjectMaint (extends CObjectMaint)

### Struct fields

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | CObjectMaint | base class, inline expansion |
| 1 | player_objdesc | ObjDesc* | current player visual desc |

### Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| CreateObject | 0x005594B0 | 0x1594B0 | thiscall | CPhysicsObj* ACCObjectMaint::CreateObject(uint, VisualDesc*, PhysicsDesc*, WeenieDesc*) |
| DeleteObject | 0x00558330 | 0x158330 | thiscall | int ACCObjectMaint::DeleteObject(uint object_id) |
| GetPlayerVisualDesc | 0x00558320 | 0x158320 | thiscall | VisualDesc* ACCObjectMaint::GetPlayerVisualDesc() |
| SetPlayerVisualDesc | 0x005582C0 | 0x1582C0 | thiscall | void ACCObjectMaint::SetPlayerVisualDesc(VisualDesc*) |
| SetVisualDesc | 0x005582A0 | 0x1582A0 | thiscall | void ACCObjectMaint::SetVisualDesc(CPhysicsObj*, VisualDesc*) |
| SetWeenieDesc | 0x00558660 | 0x158660 | thiscall | void ACCObjectMaint::SetWeenieDesc(CWeenieObject*, WeenieDesc*, int recreated) |
| StopViewingObjectContents | 0x00559770 | 0x159770 | thiscall | void ACCObjectMaint::StopViewingObjectContents(uint object_id) |
| UpdateObjectInventory | 0x0055A190 | 0x15A190 | thiscall | void ACCObjectMaint::UpdateObjectInventory(uint, PackableList\<InventoryPlacement\>*) |
| ViewObjectContents | 0x005596B0 | 0x1596B0 | thiscall | void ACCObjectMaint::ViewObjectContents(uint, PackableList\<ContentProfile\>*) |

---

## ClientObjMaintSystem (extends ClientSystem -> ACCObjectMaint)

### Struct fields

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | ClientSystem | base class |
| 1 | a1 | ACCObjectMaint | extends the maint system |

### Functions (core only -- omits the large Handle_Qualities batch)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005597B0 | 0x1597B0 | thiscall | void ClientObjMaintSystem::ClientObjMaintSystem() |
| Allocate (static) | 0x00559EA0 | 0x159EA0 | cdecl | ClientObjMaintSystem* ClientObjMaintSystem::Allocate() |
| GetPhysicsObject (static) | 0x00558410 | 0x158410 | cdecl | CPhysicsObj* ClientObjMaintSystem::GetPhysicsObject(uint i_iid) |
| GetWeenieObject (static) | 0x005583F0 | 0x1583F0 | cdecl | ACCWeenieObject* ClientObjMaintSystem::GetWeenieObject(uint i_iid) |
| AddRef | 0x0056B950 | 0x16B950 | thiscall | uint ClientObjMaintSystem::AddRef() |
| Release | 0x00558490 | 0x158490 | thiscall | uint ClientObjMaintSystem::Release() |
| QueryInterface | 0x00558540 | 0x158540 | thiscall | TResult* ClientObjMaintSystem::QueryInterface(TResult*, Turbine_GUID*, void**) |
| OnShutdown | 0x00559860 | 0x159860 | thiscall | void ClientObjMaintSystem::OnShutdown() |
| UpdateStackSize | 0x005587E0 | 0x1587E0 | thiscall | bool ClientObjMaintSystem::UpdateStackSize(char ts, uint item, uint amount, uint newValue) |

---

## CPartArray

The part + animation array owned by CPhysicsObj. Links to CSetup (the setup_id geometry definition).

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | pa_state | UInt32 | uint | part-array state flags |
| 1 | owner | CPhysicsObj* | CPhysicsObj* | back-pointer to owning physics object |
| 2 | sequence | CSequence | CSequence | inline animation sequence state |
| 3 | motion_table_manager | MotionTableManager* | MotionTableManager* | |
| 4 | setup | CSetup* | CSetup* | pointer to the setup DAT record (setup_id) |
| 5 | num_parts | UInt32 | uint | count of parts array entries |
| 6 | parts | CPhysicsPart** | CPhysicsPart** | array of num_parts part pointers |
| 7 | scale | Vector3 | Vector3 | per-axis scale |
| 8 | pals | Palette** | Palette** | palette override array |
| 9 | lights | LIGHTLIST* | LIGHTLIST* | |
| 10 | last_animframe | AnimFrame* | AnimFrame* | most recently applied animation frame |

---

## CSetup (DAT setup record -- keyed by setup_id)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | serializeUsingPackDBObj | SerializeUsingPackDBObj | SerializeUsingPackDBObj | vtable/DB base |
| 1 | num_parts | UInt32 | uint | number of gfx parts in this setup |
| 2 | parts | UInt32* | IDClass\<_tagDataID\>* | array of num_parts gfxobj DID values |
| 3 | parent_index | UInt32* | uint* | parent part index array |
| 4 | default_scale | Vector3* | Vector3* | per-part default scale array |
| 5 | num_cylsphere | UInt32 | uint | |
| 6 | cylsphere | CCylSphere* | CCylSphere* | physics cylinder-spheres |
| 7 | num_sphere | UInt32 | uint | |
| 8 | sphere | CSphere* | CSphere* | physics sphere array |
| 9 | has_physics_bsp | Int32 | int | |
| 10 | allow_free_heading | Int32 | int | |
| 11 | height | Single | float | |
| 12 | radius | Single | float | |
| 13 | step_down_height | Single | float | |
| 14 | step_up_height | Single | float | |
| 15 | sorting_sphere | CSphere | CSphere | inline |
| 16 | selection_sphere | CSphere | CSphere | inline |
| 17 | num_lights | UInt32 | uint | |
| 18 | lights | LIGHTINFO* | LIGHTINFO* | |
| 19 | anim_scale | Vector3 | Vector3 | inline |
| 20 | holding_locations | LongHash\<LocationType\>* | LongHash\<LocationType\>* | attachment point slots |
| 21 | connection_poInt32s | LongHash\<LocationType\>* | LongHash\<LocationType\>* | wield/connect sockets |
| 22 | placement_frames | LongHash\<PlacementType\> | LongHash\<PlacementType\> | inline |
| 23 | default_anim_id | UInt32 | IDClass | DAT DID |
| 24 | default_script_id | UInt32 | IDClass | DAT DID |
| 25 | default_mtable_id | UInt32 | IDClass | motion-table DAT DID |
| 26 | default_stable_id | UInt32 | IDClass | sound-table DAT DID |
| 27 | default_phstable_id | UInt32 | IDClass | physics-script-table DAT DID |

---

## AFrame (animation frame -- position + quaternion)

All fields are 4-byte floats -- offsets are sequential.

| offset | field | C# type | notes |
|---|---|---|---|
| 0x00 | m_fOrigin | Vector3 | position (12 bytes) |
| 0x0C | qw | Single | quaternion W |
| 0x10 | qx | Single | |
| 0x14 | qy | Single | |
| 0x18 | qz | Single | |

---

## AnimFrame (per-part frame data with hooks)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | frame | AFrame* | position/orientation for this frame |
| 1 | num_frame_hooks | UInt32 | |
| 2 | hooks | CAnimHook* | array of num_frame_hooks hooks |
| 3 | num_parts | UInt32 | parts covered by this frame |

---

## AnimSequenceNode

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | packObj | PackObj | base |
| 1 | dLListData | DLListData | doubly-linked list node |
| 2 | anim | CAnimation* | pointer to animation DAT record |
| 3 | framerate | Single | playback rate |
| 4 | low_frame | Int32 | start frame (inclusive) |
| 5 | high_frame | Int32 | end frame (inclusive) |

---

## CAnimation (DAT animation record)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | serializeUsingPackDBObj | SerializeUsingPackDBObj | vtable/DB base |
| 1 | pos_frames | AFrame* | root position frames, num_frames entries |
| 2 | part_frames | AnimFrame* | per-part animation frames |
| 3 | has_hooks | Int32 | bool: any frame hooks present |
| 4 | num_parts | UInt32 | |
| 5 | num_frames | UInt32 | |

---

## CPhysicsPart (individual renderable part)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|---|---|---|---|
| 0 | CYpt | Single | float | viewer Y projection for this part |
| 1 | viewer_heading | AC1Legacy.Vector3 | Vector3 | |
| 2 | degrades | GfxObjDegradeInfo* | GfxObjDegradeInfo* | LOD degrade info |
| 3 | deg_level | UInt32 | uint | current degrade level |
| 4 | deg_mode | int | int | |
| 5 | draw_state | int | PartDrawState enum (see below) | |
| 6 | gfxobj | CGfxObj** | CGfxObj** | array of gfx object pointers per degrade level |
| 7 | gfxobj_scale | AC1Legacy.Vector3 | Vector3 | |
| 8 | pos | Position | Position | world position of this part |
| 9 | draw_pos | Position | Position | last drawn position |
| 10 | material | CMaterial* | CMaterial* | |
| 11 | surfaces | CSurface** | CSurface** | texture surface array |
| 12 | original_palette_id | UInt32 | IDClass | original (un-shifted) palette DID |
| 13 | curTranslucency | Single | float | |
| 14 | curDiffuse | Single | float | |
| 15 | curLuminosity | Single | float | |
| 16 | shiftPal | Palette* | Palette* | applied palette shift |
| 17 | m_current_render_frame_num | UInt32 | uint | |
| 18 | physobj | CPhysicsObj* | CPhysicsObj* | owning physics object |
| 19 | physobj_index | int | int | part index within owner |

### CPhysicsPart::PartDrawState enum

```
DEFAULT_DS = 0x0
NODRAW_DS  = 0x1
```

### CPhysicsPart Globals

| name | VA | RVA | type |
|---|---|---|---|
| viewcone_check_object_id | 0x00844BFC | 0x444BFC | uint* |
| selected_object_in_view | 0x00844C00 | 0x444C00 | int* |
| creature_mode | 0x00844C04 | 0x444C04 | int* |
| player_iid | 0x00844C08 | 0x444C08 | uint* |

### CPhysicsPart Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x0050E550 | 0x0E550 | thiscall | void CPhysicsPart::CPhysicsPart() |
| makePhysicsPart(template) | 0x0050ED00 | 0x0ED00 | cdecl | CPhysicsPart* CPhysicsPart::makePhysicsPart(CPhysicsPart*) |
| makePhysicsPart(gfxid) | 0x0050F230 | 0x0F230 | cdecl | CPhysicsPart* CPhysicsPart::makePhysicsPart(IDClass gfxobj_id) |
| SetPart | 0x0050F1D0 | 0x0F1D0 | thiscall | int CPhysicsPart::SetPart(IDClass gfxobj_id) |
| SetGfxObjArray | 0x0050EDB0 | 0x0EDB0 | thiscall | void CPhysicsPart::SetGfxObjArray(GfxObjDegradeInfo*, CGfxObj**) |
| SetTextureMap | 0x0050E900 | 0x0E900 | thiscall | int CPhysicsPart::SetTextureMap(IDClass old_tex_id, IDClass new_tex_id) |
| Draw | 0x0050E270 | 0x0E270 | thiscall | void CPhysicsPart::Draw(int building_flag) |
| SetNoDraw | 0x0050E0E0 | 0x0E0E0 | thiscall | void CPhysicsPart::SetNoDraw(int) |
| GetDrawnThisFrame | 0x0050DFA0 | 0x0DFA0 | thiscall | bool CPhysicsPart::GetDrawnThisFrame() |
| SetDrawnThisFrame | 0x0050DFC0 | 0x0DFC0 | thiscall | void CPhysicsPart::SetDrawnThisFrame() |
| UpdateViewerDistance(cypt,hdg) | 0x0050EC70 | 0x0EC70 | thiscall | void CPhysicsPart::UpdateViewerDistance(float CYpt, Vector3*) |
| UpdateViewerDistance() | 0x0050EB00 | 0x0EB00 | thiscall | void CPhysicsPart::UpdateViewerDistance() |
| calc_draw_frame | 0x0050EA70 | 0x0EA70 | thiscall | void CPhysicsPart::calc_draw_frame() |
| GetBoundingBox | 0x0050E0D0 | 0x0E0D0 | thiscall | BBox* CPhysicsPart::GetBoundingBox() |
| GetMaxDegradeDistance | 0x0050DFE0 | 0x0DFE0 | thiscall | float CPhysicsPart::GetMaxDegradeDistance() |
| SetTranslucency | 0x0050F140 | 0x0F140 | thiscall | void CPhysicsPart::SetTranslucency(float) |
| SetLighting | 0x0050EED0 | 0x0EED0 | thiscall | void CPhysicsPart::SetLighting(float luminosity, float diffuse) |
| SetLuminosity | 0x0050F0C0 | 0x0F0C0 | thiscall | void CPhysicsPart::SetLuminosity(float) |
| SetDiffusion | 0x0050F040 | 0x0F040 | thiscall | void CPhysicsPart::SetDiffusion(float) |
| RestoreLighting | 0x0050EF70 | 0x0EF70 | thiscall | void CPhysicsPart::RestoreLighting() |
| RestoreMaterial | 0x0050EA40 | 0x0EA40 | thiscall | void CPhysicsPart::RestoreMaterial() |
| RestorePalette | 0x0050E080 | 0x0E080 | thiscall | void CPhysicsPart::RestorePalette() |
| RestoreSurfaces | 0x0050E200 | 0x0E200 | thiscall | void CPhysicsPart::RestoreSurfaces() |
| CopyMaterial | 0x0050E100 | 0x0E100 | thiscall | int CPhysicsPart::CopyMaterial() |
| CopySurfaces | 0x0050E170 | 0x0E170 | thiscall | int CPhysicsPart::CopySurfaces() |
| UsePalette | 0x0050E9A0 | 0x0E9A0 | thiscall | int CPhysicsPart::UsePalette(Palette*) |
| DetermineBasePal | 0x0050E750 | 0x0E750 | thiscall | void CPhysicsPart::DetermineBasePal() |
| GetOriginalPaletteID | 0x0050E070 | 0x0E070 | thiscall | IDClass* CPhysicsPart::GetOriginalPaletteID(IDClass* result) |
| CurSettingsAreDefault | 0x0050E4B0 | 0x0E4B0 | thiscall | bool CPhysicsPart::CurSettingsAreDefault() |
| InitObjDescChanges | 0x0050EE80 | 0x0EE80 | thiscall | int CPhysicsPart::InitObjDescChanges() |
| MorphToExistingObject | 0x0050E640 | 0x0E640 | thiscall | bool CPhysicsPart::MorphToExistingObject(CPhysicsPart*) |
| find_obj_collisions | 0x0050E3A0 | 0x0E3A0 | thiscall | TransitionState CPhysicsPart::find_obj_collisions(CTransition*) |
| get_physobj_id | 0x0050DF60 | 0x0DF60 | thiscall | uint CPhysicsPart::get_physobj_id() |
| IsPartOfPlayerObj | 0x0050DF80 | 0x0DF80 | thiscall | bool CPhysicsPart::IsPartOfPlayerObj() |
| Always2D | 0x0050E370 | 0x0E370 | thiscall | int CPhysicsPart::Always2D() |

---

## Palette

| # | field | C# type | notes |
|---|---|---|---|
| 0 | serializeUsingPackDBObj | SerializeUsingPackDBObj | vtable/DB base |
| 1 | num_colors | UInt32 | |
| 2 | min_lighting | Single | |
| 3 | ARGB | UInt32* | color table |

---

## LIGHTLIST

| # | field | C# type | notes |
|---|---|---|---|
| 0 | num_lights | UInt32 | |
| 1 | lightobj | LIGHTOBJ* | |

---

## PhysicsScriptTable

| # | field | C# type | notes |
|---|---|---|---|
| 0 | serializeUsingPackDBObj | SerializeUsingPackDBObj | vtable/DB base |
| 1 | script_table | HashTable\<UInt32,PhysicsScriptTableData\> | maps PScriptType -> script data |

---

## PhysicsScriptTableData

| # | field | C# type | notes |
|---|---|---|---|
| 0 | script_array | AC1Legacy.SmartArray\<ScriptAndModData*\> | |

---

## PhysicsScript

| # | field | C# type | notes |
|---|---|---|---|
| 0 | serializeUsingPackDBObj | SerializeUsingPackDBObj | vtable/DB base |
| 1 | script_data | OldSmartArray\<PhysicsScriptData\> | sorted by start_time |
| 2 | length | Double | total duration |

---

## PhysicsScriptData

| # | field | C# type | notes |
|---|---|---|---|
| 0 | start_time | Double | |
| 1 | hook | CAnimHook* | |

---

## SetPositionStruct

| # | field | C# type | notes |
|---|---|---|---|
| 0 | pos | Position | target position |
| 1 | flags | UInt32 | SetPositionFlags bitfield |
| 2 | line | AC1Legacy.Vector3 | scatter line direction |
| 3 | xrad | Single | |
| 4 | yrad | Single | |
| 5 | num_tries | UInt32 | |

### SetPositionStruct Functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| SetFlags | 0x0051BB40 | 0x11BB40 | thiscall | void SetPositionStruct::SetFlags(uint) |
| __Ctor | 0x0051BB50 | 0x11BB50 | thiscall | void SetPositionStruct::SetPositionStruct() |
| SetPosition | 0x0051BBA0 | 0x11BBA0 | thiscall | void SetPositionStruct::SetPosition(Position*) |

---

## CTransition

| # | field | C# type | notes |
|---|---|---|---|
| 0 | object_info | OBJECTINFO | inline |
| 1 | sphere_path | SPHEREPATH | inline |
| 2 | collision_info | COLLISIONINFO | inline |
| 3 | cell_array | CELLARRAY | inline |
| 4 | new_cell_ptr | CObjCell* | output: new cell after transition |

### CTransition Globals

| name | VA | RVA | type |
|---|---|---|---|
| transition_level | 0x00841C5C | 0x441C5C | int* |

### CTransition Functions (key)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| makeTransition (static) | 0x0050B150 | 0x0B150 | cdecl | CTransition* CTransition::makeTransition() |
| cleanupTransition (static) | 0x00509DC0 | 0x09DC0 | cdecl | void CTransition::cleanupTransition(CTransition*) |
| __Ctor | 0x0050A980 | 0x0A980 | thiscall | void CTransition::CTransition() |
| init | 0x00509DD0 | 0x09DD0 | thiscall | void CTransition::init() |
| init_object | 0x00509E40 | 0x09E40 | thiscall | void CTransition::init_object(CPhysicsObj*, int object_state) |
| init_sphere | 0x00509E50 | 0x09E50 | thiscall | void CTransition::init_sphere(uint num, CSphere*, float scale) |
| init_path | 0x00509E60 | 0x09E60 | thiscall | void CTransition::init_path(CObjCell*, Position* begin, Position* end) |
| init_contact_plane | 0x0050E850 | 0x0E850 | thiscall | void CTransition::init_contact_plane(uint cell_id, Plane*, int is_water) |
| init_last_known_contact_plane | 0x0050E8E0 | 0x0E8E0 | thiscall | void CTransition::init_last_known_contact_plane(uint, Plane*, int) |
| init_sliding_normal | 0x0050FF20 | 0x0FF20 | thiscall | void CTransition::init_sliding_normal(Vector3*) |
| build_cell_array | 0x00509EE0 | 0x09EE0 | thiscall | void CTransition::build_cell_array(CObjCell**) |
| insert_into_cell | 0x00509E70 | 0x09E70 | thiscall | TransitionState CTransition::insert_into_cell(CObjCell*, int num_attempts) |
| transitional_insert | 0x0050B6F0 | 0x0B6F0 | thiscall | TransitionState CTransition::transitional_insert(int num_attempts) |
| placement_insert | 0x0050B1D0 | 0x0B1D0 | thiscall | TransitionState CTransition::placement_insert() |
| validate_transition | 0x0050AA70 | 0x0AA70 | thiscall | TransitionState CTransition::validate_transition(TransitionState, int* redo) |
| validate_placement | 0x0050B210 | 0x0B210 | thiscall | TransitionState CTransition::validate_placement(TransitionState, int adjust) |
| validate_placement_transition | 0x0050ADC0 | 0x0ADC0 | thiscall | TransitionState CTransition::validate_placement_transition(TransitionState, int* redo) |
| check_collisions | 0x0050AA00 | 0x0AA00 | thiscall | int CTransition::check_collisions(CPhysicsObj*) |
| check_other_cells | 0x0050AE50 | 0x0AE50 | thiscall | TransitionState CTransition::check_other_cells(CObjCell*) |
| check_walkable | 0x0050AFF0 | 0x0AFF0 | thiscall | int CTransition::check_walkable(float z_chk) |
| find_placement_pos | 0x0050BA50 | 0x0BA50 | thiscall | int CTransition::find_placement_pos() |
| find_valid_position | 0x0050C310 | 0x0C310 | thiscall | int CTransition::find_valid_position() |
| find_placement_position | 0x0050C170 | 0x0C170 | thiscall | int CTransition::find_placement_position() |
| find_transitional_position | 0x0050BDF0 | 0x0BDF0 | thiscall | int CTransition::find_transitional_position() |
| step_down | 0x0050B2A0 | 0x0B2A0 | thiscall | int CTransition::step_down(float step_down_ht, float z_val) |
| step_up | 0x0050B610 | 0x0B610 | thiscall | int CTransition::step_up(Vector3* collision_normal) |
| edge_slide | 0x0050B3D0 | 0x0B3D0 | thiscall | int CTransition::edge_slide(TransitionState*, float step_down_ht, float z_val) |
| cliff_slide | 0x0050A6D0 | 0x0A6D0 | thiscall | TransitionState CTransition::cliff_slide(Plane*) |
| calc_num_steps | 0x0050A0B0 | 0x0A0B0 | thiscall | void CTransition::calc_num_steps(Vector3* offset, Vector3* per_step, uint* num_steps) |
| adjust_offset | 0x0050A370 | 0x0A370 | thiscall | Vector3* CTransition::adjust_offset(Vector3* result, Vector3* offset) |

---

## AttackCone

| # | field | C# type | notes |
|---|---|---|---|
| 0 | part_index | int | |
| 1 | left | Vec2D | |
| 2 | right | Vec2D | |
| 3 | radius | Single | |
| 4 | height | Single | |

---

## ObjCollisionProfile

| # | field | C# type | notes |
|---|---|---|---|
| 0 | id | UInt32 | object id |
| 1 | velocity | AC1Legacy.Vector3 | |
| 2 | wcid | UInt32 | weenie class id |
| 3 | itemType | ITEM_TYPE | enum |
| 4 | _bitfield | UInt32 | packed flags |

---

## EnvCollisionProfile

| # | field | C# type | notes |
|---|---|---|---|
| 0 | velocity | AC1Legacy.Vector3 | |
| 1 | _bitfield | UInt32 | packed flags |

---

## RestrictionDB

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | PackObj | base |
| 1 | _bitmask | UInt32 | |
| 2 | _monarch_iid | UInt32 | |
| 3 | _table | PHashTable\<UInt32,UInt32\> | |

---

## Notes / Gotchas

- **Global pointer table**: there are two copies of the `obj_maint` global. `CObjectMaint::s_pcInstance` is at RVA `0x442ADC` (VA `0x00842ADC`). `CPhysicsObj::obj_maint` (a second static, same meaning) is at RVA `0x444D64` (VA `0x00844D64`). Use `s_pcInstance` for the canonical entry point; the bridge already uses RVA `0x442ADC` indirectly via the SmartBox path. Confirm which is actually stable if ever reading directly.
- **setup_id chain**: `CPhysicsObj.part_array -> CPartArray.setup -> CSetup`. `CSetup.parts[]` is an array of gfxobj DID values (IDClass\<_tagDataID,32,0\>), not pointers. `CPhysicsObj::GetSetupID()` at RVA `0x0F430` returns the DID from CPartArray.
- **Player physics object**: two globals both hold the local player's CPhysicsObj pointer: `CPhysicsObj::player_object` (RVA `0x444D68`) and `CPhysics::player` (field 2 of the CPhysics struct at SmartBox+8). Our camera code uses `CPlayerSystem+0x488` (MEMORY.md); those are the same logical object reached two ways.
- **CPhysicsObj::CollisionRecord** uses `Double touched_time` as its first field (8 bytes), so that nested struct does not have simple 4-byte-aligned offsets.
- **update_times[9]** is a `fixed int[9]` (36 bytes) at the end of CPhysicsObj -- the trailing fixed array means the compiler lays it out without padding, but its presence following `int colliding_with_environment` is straightforward.
- **ClientObjMaintSystem::AddRef** has two bindings -- the primary verified address is `0x0056B950`; the `0xDEADBEEF` variants (W7 calling convention thunks) are unverified virtual thunks and should not be called directly.
- **CPartArray.parts** is a `CPhysicsPart**` (pointer-to-pointer array), not an inline array. `num_parts` gives the count.
- **CSetup.connection_poInt32s** -- the field name has a typo in the source (Int32 instead of Points); the C++ name is `connection_points`.
