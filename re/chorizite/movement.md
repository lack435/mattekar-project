# Movement -- ACCmdInterp, MotionTableManager, MovementManager, and motion structs

Scope: ACCmdInterp (SetMotion, DoJump, all Send* events), MotionTableManager, MovementManager, MoveToManager, CMotionInterp, and all motion-state structs. Primary reference for input write-back (Phase 6).

Source: `Chorizite.NativeClientBootstrapper/AcClient/Movement.cs`

---

## Enums

### MovementTypes.Type (UInt32)
```
Invalid                = 0x0
RawCommand             = 0x1
InterpretedCommand     = 0x2
StopRawCommand         = 0x3
StopInterpretedCommand = 0x4
StopCompletely         = 0x5
MoveToObject           = 0x6
MoveToPosition         = 0x7
TurnToObject           = 0x8
TurnToHeading          = 0x9
FORCE_Type_32_BIT      = 0x7FFFFFFF
```

---

## Structs

### MovementManager

| # | field | C# type | notes |
|---|---|---|---|
| 0 | motion_interpreter | CMotionInterp* | |
| 1 | moveto_manager | MoveToManager* | |
| 2 | physics_obj | CPhysicsObj* | |
| 3 | weenie_obj | CWeenieObject* | |

#### MovementManager functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| IsMovingTo | 0x00524260 | 0x124260 | thiscall | `int MovementManager::IsMovingTo()` |
| HitGround | 0x00524300 | 0x124300 | thiscall | `void MovementManager::HitGround()` |
| LeaveGround | 0x00524320 | 0x124320 | thiscall | `void MovementManager::LeaveGround()` |
| HandleEnterWorld | 0x00524340 | 0x124340 | thiscall | `void MovementManager::HandleEnterWorld()` |
| HandleExitWorld | 0x00524350 | 0x124350 | thiscall | `void MovementManager::HandleExitWorld()` |
| Destroy | 0x005243F0 | 0x1243F0 | thiscall | `void MovementManager::Destroy()` |
| SetWeenieObject | 0x00524020 | 0x124020 | thiscall | `void MovementManager::SetWeenieObject(CWeenieObject*)` |
| Create | 0x00524050 | 0x124050 | cdecl | `MovementManager* MovementManager::Create(CPhysicsObj*, CWeenieObject*)` |
| HandleUpdateTarget | 0x00524790 | 0x124790 | thiscall | `void MovementManager::HandleUpdateTarget(TargetInfo)` |
| get_minterp | 0x005242A0 | 0x1242A0 | thiscall | `CMotionInterp* MovementManager::get_minterp()` |
| MotionDone | 0x005242D0 | 0x1242D0 | thiscall | `void MovementManager::MotionDone(unsigned int motion, int success)` |
| ReportExhaustion | 0x00524360 | 0x124360 | thiscall | `void MovementManager::ReportExhaustion()` |
| PerformMovement | 0x005240D0 | 0x1240D0 | thiscall | `unsigned int MovementManager::PerformMovement(MovementStruct*)` |
| move_to_interpreted_state | 0x00524170 | 0x124170 | thiscall | `void MovementManager::move_to_interpreted_state(InterpretedMotionState*)` |
| unpack_movement | 0x00524440 | 0x124440 | thiscall | `int MovementManager::unpack_movement(void**, unsigned int size)` |
| CancelMoveTo | 0x005241B0 | 0x1241B0 | thiscall | `void MovementManager::CancelMoveTo(unsigned int err)` |
| motions_pending | 0x00524280 | 0x124280 | thiscall | `int MovementManager::motions_pending()` |
| InqRawMotionState | 0x00524200 | 0x124200 | thiscall | `RawMotionState* MovementManager::InqRawMotionState()` |
| InqInterpretedMotionState | 0x00524230 | 0x124230 | thiscall | `InterpretedMotionState* MovementManager::InqInterpretedMotionState()` |
| UseTime | 0x005242F0 | 0x1242F0 | thiscall | `void MovementManager::UseTime()` |
| MakeMoveToManager | 0x00524000 | 0x124000 | thiscall | `void MovementManager::MakeMoveToManager()` |
| EnterDefaultState | 0x005241C0 | 0x1241C0 | thiscall | `void MovementManager::EnterDefaultState()` |

---

### PositionManager

| # | field | C# type | notes |
|---|---|---|---|
| 0 | interpolation_manager | InterpolationManager* | |
| 1 | sticky_manager | StickyManager* | |
| 2 | constraint_manager | ConstraintManager* | |
| 3 | physics_obj | CPhysicsObj* | |

#### PositionManager functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| UseTime | 0x00555160 | 0x155160 | thiscall | `void PositionManager::UseTime()` |
| InterpolateTo | 0x005551F0 | 0x1551F0 | thiscall | `void PositionManager::InterpolateTo(Position*, int keep_heading)` |
| StickTo | 0x00555230 | 0x155230 | thiscall | `void PositionManager::StickTo(unsigned int object_id, float radius, float height)` |
| HandleUpdateTarget | 0x005553D0 | 0x1553D0 | thiscall | `void PositionManager::HandleUpdateTarget(TargetInfo)` |
| adjust_offset | 0x00555190 | 0x155190 | thiscall | `void PositionManager::adjust_offset(Frame*, long double quantum)` |
| ConstrainTo | 0x00555280 | 0x155280 | thiscall | `void PositionManager::ConstrainTo(Position*, float start_distance, float max_distance)` |
| UnConstrain | 0x005552B0 | 0x1552B0 | thiscall | `void PositionManager::UnConstrain()` |
| Create | 0x005552D0 | 0x1552D0 | cdecl | `PositionManager* PositionManager::Create(CPhysicsObj*)` |
| Destroy | 0x00555340 | 0x155340 | thiscall | `void PositionManager::Destroy()` |
| UnStick | 0x005551E0 | 0x1551E0 | thiscall | `void PositionManager::UnStick()` |
| StopInterpolating | 0x00555220 | 0x155220 | thiscall | `void PositionManager::StopInterpolating()` |
| GetStickyObjectID | 0x00555270 | 0x155270 | thiscall | `unsigned int PositionManager::GetStickyObjectID()` |
| IsFullyConstrained | 0x005552C0 | 0x1552C0 | thiscall | `int PositionManager::IsFullyConstrained()` |
| IsInterpolating | 0x005553B0 | 0x1553B0 | thiscall | `int PositionManager::IsInterpolating()` |

---

### MovementStruct

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | type | MovementTypes.Type | enum UInt32 |
| 1 | motion | UInt32 | motion command id |
| 2 | object_id | UInt32 | |
| 3 | top_level_id | UInt32 | |
| 4 | pos | Position | embedded struct (non-pointer) |
| -- | radius | Single | after pos |
| -- | height | Single | |
| -- | _params | MovementParameters* | |

---

### MoveToManager

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | movement_type | MovementTypes.Type | |
| 1 | sought_position | Position | embedded |
| 2 | current_target_position | Position | embedded |
| 3 | starting_position | Position | embedded |
| 4 | movement_params | MovementParameters | embedded |
| -- | previous_heading | Single | |
| -- | previous_distance | Single | |
| -- | previous_distance_time | Double | 8-byte |
| -- | original_distance | Single | |
| -- | original_distance_time | Double | 8-byte |
| -- | fail_progress_count | UInt32 | |
| -- | sought_object_id | UInt32 | |
| -- | top_level_object_id | UInt32 | |
| -- | sought_object_radius | Single | |
| -- | sought_object_height | Single | |
| -- | current_command | UInt32 | |
| -- | aux_command | UInt32 | |
| -- | moving_away | int | |
| -- | initialized | int | |
| -- | pending_actions | DLList\<MovementNode\> | |
| -- | physics_obj | CPhysicsObj* | |
| -- | weenie_obj | CWeenieObject* | |

#### MoveToManager.MovementNode (nested)

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | DLListData | list link |
| 1 | type | MovementTypes.Type | |
| 2 | heading | Single | |

#### MoveToManager functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| AddTurnToHeadingNode | 0x00529530 | 0x129530 | thiscall | `void MoveToManager::AddTurnToHeadingNode(float global_heading)` |
| GetCurrentDistance | 0x005291B0 | 0x1291B0 | thiscall | `float MoveToManager::GetCurrentDistance()` |
| CleanUpAndCallWeenie | 0x00529650 | 0x129650 | thiscall | `void MoveToManager::CleanUpAndCallWeenie(unsigned int status)` |
| HitGround | 0x00529D70 | 0x129D70 | thiscall | `void MoveToManager::HitGround()` |
| HandleTurnToHeading | 0x0052A0C0 | 0x12A0C0 | thiscall | `void MoveToManager::HandleTurnToHeading()` |
| MoveToObject_Internal | 0x0052A400 | 0x12A400 | thiscall | `void MoveToManager::MoveToObject_Internal(Position* _target, Position* interpolated)` |
| TurnToObject_Internal | 0x0052A550 | 0x12A550 | thiscall | `void MoveToManager::TurnToObject_Internal(Position* _target)` |
| is_moving_to | 0x00529220 | 0x129220 | thiscall | `int MoveToManager::is_moving_to()` |
| SetWeenieObject | 0x00529230 | 0x129230 | thiscall | `void MoveToManager::SetWeenieObject(CWeenieObject*)` |
| SetPhysicsObject | 0x00529240 | 0x129240 | thiscall | `void MoveToManager::SetPhysicsObject(CPhysicsObj*)` |
| Create | 0x00529470 | 0x129470 | cdecl | `MoveToManager* MoveToManager::Create(CPhysicsObj*, CWeenieObject*)` |
| BeginTurnToHeading | 0x00529B90 | 0x129B90 | thiscall | `void MoveToManager::BeginTurnToHeading()` |
| BeginNextNode | 0x00529CB0 | 0x129CB0 | thiscall | `void MoveToManager::BeginNextNode()` |
| MoveToPosition | 0x0052A240 | 0x12A240 | thiscall | `void MoveToManager::MoveToPosition(Position*, MovementParameters*)` |
| PerformMovement | 0x0052A900 | 0x12A900 | thiscall | `unsigned int MoveToManager::PerformMovement(MovementStruct*)` |
| _DoMotion | 0x00529010 | 0x129010 | thiscall | `unsigned int MoveToManager::_DoMotion(unsigned int motion, MovementParameters*)` |
| __Ctor | 0x005293B0 | 0x1293B0 | thiscall | `MoveToManager::MoveToManager()` |
| CancelMoveTo | 0x00529930 | 0x129930 | thiscall | `void MoveToManager::CancelMoveTo(unsigned int retval)` |
| BeginMoveForward | 0x00529A00 | 0x129A00 | thiscall | `void MoveToManager::BeginMoveForward()` |
| HandleMoveToPosition | 0x00529D80 | 0x129D80 | thiscall | `void MoveToManager::HandleMoveToPosition()` |
| _StopMotion | 0x00529080 | 0x129080 | thiscall | `unsigned int MoveToManager::_StopMotion(unsigned int motion, MovementParameters*)` |
| RemovePendingActionsHead | 0x00529380 | 0x129380 | thiscall | `void MoveToManager::RemovePendingActionsHead()` |
| Destroy | 0x005294B0 | 0x1294B0 | thiscall | `void MoveToManager::Destroy()` |
| CleanUp | 0x005295C0 | 0x1295C0 | thiscall | `void MoveToManager::CleanUp()` |
| TurnToObject | 0x005297D0 | 0x1297D0 | thiscall | `void MoveToManager::TurnToObject(unsigned int object_id, unsigned int top_level_id, MovementParameters*)` |
| HandleUpdateTarget | 0x0052A7D0 | 0x12A7D0 | thiscall | `void MoveToManager::HandleUpdateTarget(TargetInfo*)` |
| MoveToObject | 0x00529680 | 0x129680 | thiscall | `void MoveToManager::MoveToObject(unsigned int object_id, unsigned int top_level_id, float radius, float height, MovementParameters*)` |
| TurnToHeading | 0x0052A630 | 0x12A630 | thiscall | `void MoveToManager::TurnToHeading(MovementParameters*)` |
| UseTime | 0x0052A780 | 0x12A780 | thiscall | `void MoveToManager::UseTime()` |
| CheckProgressMade | 0x005290F0 | 0x1290F0 | thiscall | `int MoveToManager::CheckProgressMade(float curr_distance)` |
| InitializeLocalVariables | 0x00529250 | 0x129250 | thiscall | `void MoveToManager::InitializeLocalVariables()` |
| AddMoveToPositionNode | 0x00529580 | 0x129580 | thiscall | `void MoveToManager::AddMoveToPositionNode()` |

---

### MovementParameters

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | PackObj | base/embedded |
| -- | bitfield | UInt32 | see bit layout below |
| -- | distance_to_object | Single | |
| -- | min_distance | Single | |
| -- | desired_heading | Single | |
| -- | speed | Single | |
| -- | fail_distance | Single | |
| -- | walk_run_threshhold | Single | |
| -- | context_id | UInt32 | |
| -- | hold_key_to_apply | HoldKey | enum |
| -- | action_stamp | UInt32 | |

**bitfield layout** (bit 0 = LSB):
```
 0: can_walk
 1: can_run
 2: can_sidestep
 3: can_walk_backwards
 4: can_Charge
 5: fail_walk
 6: use_final_heading
 7: sticky
 8: move_away
 9: move_towards
10: use_spheres
11: set_hold_key
12: autonomous
13: modify_raw_state
14: modify_interpreted_state
15: cancel_moveto
16: stop_completely
17: disable_jump_during_link
```

#### MovementParameters functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00524380 | 0x124380 | thiscall | `MovementParameters::MovementParameters()` |
| towards_and_away | 0x0052A9A0 | 0x12A9A0 | thiscall | `void MovementParameters::towards_and_away(float curr_dist, float curr_heading, unsigned int* command, int* moving_away)` |
| get_command | 0x0052AA00 | 0x12AA00 | thiscall | `void MovementParameters::get_command(float curr_dist, float curr_heading, unsigned int* command, HoldKey* key, int* moving_away)` |
| get_desired_heading | 0x0052AAD0 | 0x12AAD0 | thiscall | `float MovementParameters::get_desired_heading(unsigned int command, int moving_away)` |
| Pack | 0x0052AB20 | 0x12AB20 | thiscall | `unsigned int MovementParameters::Pack(void**, unsigned int size)` |
| UnPack | 0x0052ABC0 | 0x12ABC0 | thiscall | `int MovementParameters::UnPack(void**, unsigned int size)` |
| UnPackNet | 0x0052AC50 | 0x12AC50 | thiscall | `int MovementParameters::UnPackNet(MovementTypes::Type, void**, unsigned int size)` |

---

### RawMotionState

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | PackObj | base |
| -- | actions | LList\<ActionNode\> | |
| -- | current_holdkey | HoldKey | |
| -- | current_style | UInt32 | |
| -- | forward_command | UInt32 | motion id |
| -- | forward_holdkey | HoldKey | |
| -- | forward_speed | Single | |
| -- | sidestep_command | UInt32 | |
| -- | sidestep_holdkey | HoldKey | |
| -- | sidestep_speed | Single | |
| -- | turn_command | UInt32 | |
| -- | turn_holdkey | HoldKey | |
| -- | turn_speed | Single | |

**PackBitfield** (pack presence flags, 16-bit fields): current_holdkey:1, current_style:1, forward_command:1, forward_holdkey:1, forward_speed:1, sidestep_command:1, sidestep_holdkey:1, sidestep_speed:1, turn_command:1, turn_holdkey:1, turn_speed:1, num_actions:5.

#### RawMotionState functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x0051E7F0 | 0x11E7F0 | thiscall | `RawMotionState::RawMotionState()` |
| Destroy | 0x0051EB20 | 0x11EB20 | thiscall | `void RawMotionState::Destroy()` |
| ApplyMotion | 0x0051EB60 | 0x11EB60 | thiscall | `void RawMotionState::ApplyMotion(unsigned int motion, MovementParameters*)` |
| AddAction | 0x0051E840 | 0x11E840 | thiscall | `void RawMotionState::AddAction(unsigned int action, float speed, unsigned int stamp, int autonomous)` |
| RemoveAction | 0x0051E8A0 | 0x11E8A0 | thiscall | `unsigned int RawMotionState::RemoveAction()` |
| RemoveMotion | 0x0051E6E0 | 0x11E6E0 | thiscall | `void RawMotionState::RemoveMotion(unsigned int motion)` |
| Pack | 0x0051ED10 | 0x11ED10 | thiscall | `unsigned int RawMotionState::Pack(void**, unsigned int size)` |
| UnPack | 0x0051EFC0 | 0x11EFC0 | thiscall | `int RawMotionState::UnPack(void**, unsigned int size)` |
| operator= | 0x0051EC60 | 0x11EC60 | thiscall | `RawMotionState& RawMotionState::operator=(RawMotionState const&)` |

---

### InterpretedMotionState

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | PackObj | base |
| -- | current_style | UInt32 | |
| -- | forward_command | UInt32 | |
| -- | forward_speed | Single | |
| -- | sidestep_command | UInt32 | |
| -- | sidestep_speed | Single | |
| -- | turn_command | UInt32 | |
| -- | turn_speed | Single | |
| -- | actions | LList\<ActionNode\> | |

**PackBitfield**: current_style:1, forward_command:1, forward_speed:1, sidestep_command:1, sidestep_speed:1, turn_command:1, turn_speed:1, num_actions:5.

#### InterpretedMotionState functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor (default) | 0x0051E8D0 | 0x11E8D0 | thiscall | `InterpretedMotionState::InterpretedMotionState()` |
| __Ctor (copy) | 0x0051F180 | 0x11F180 | thiscall | `InterpretedMotionState::InterpretedMotionState(InterpretedMotionState const&)` |
| Destroy | 0x0051E910 | 0x11E910 | thiscall | `void InterpretedMotionState::Destroy()` |
| ApplyMotion | 0x0051EA40 | 0x11EA40 | thiscall | `void InterpretedMotionState::ApplyMotion(unsigned int motion, MovementParameters*)` |
| AddAction | 0x0051E9E0 | 0x11E9E0 | thiscall | `void InterpretedMotionState::AddAction(unsigned int action, float speed, unsigned int stamp, int autonomous)` |
| RemoveAction | 0x0051EAD0 | 0x11EAD0 | thiscall | `unsigned int InterpretedMotionState::RemoveAction()` |
| GetNumActions | 0x0051EB00 | 0x11EB00 | thiscall | `unsigned int InterpretedMotionState::GetNumActions()` |
| RemoveMotion | 0x0051E790 | 0x11E790 | thiscall | `void InterpretedMotionState::RemoveMotion(unsigned int motion)` |
| copy_movement_from | 0x0051E750 | 0x11E750 | thiscall | `void InterpretedMotionState::copy_movement_from(InterpretedMotionState const&)` |
| Pack | 0x0051F1D0 | 0x11F1D0 | thiscall | `unsigned int InterpretedMotionState::Pack(void**, unsigned int size)` |
| UnPack | 0x0051F400 | 0x11F400 | thiscall | `int InterpretedMotionState::UnPack(void**, unsigned int size)` |
| operator= | 0x0051E950 | 0x11E950 | thiscall | `InterpretedMotionState& InterpretedMotionState::operator=(InterpretedMotionState const&)` |

---

### CMotionInterp

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | initted | int | |
| 1 | weenie_obj | CWeenieObject* | |
| 2 | physics_obj | CPhysicsObj* | |
| 3 | raw_state | RawMotionState | embedded |
| -- | interpreted_state | InterpretedMotionState | embedded |
| -- | current_speed_factor | Single | |
| -- | standing_longjump | int | |
| -- | jump_extent | Single | |
| -- | server_action_stamp | UInt32 | |
| -- | my_run_rate | Single | |
| -- | pending_motions | LList\<MotionNode\> | |

#### CMotionInterp.MotionNode (nested)

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | LListData | list link |
| 1 | context_id | UInt32 | |
| 2 | motion | UInt32 | |
| 3 | jump_error_code | UInt32 | |

#### CMotionInterp functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Create | 0x00528C00 | 0x128C00 | cdecl | `CMotionInterp* CMotionInterp::Create(CPhysicsObj*, CWeenieObject*)` |
| Destroy | 0x00527B40 | 0x127B40 | thiscall | `void CMotionInterp::Destroy()` |
| DoMotion | 0x00528D20 | 0x128D20 | thiscall | `unsigned int CMotionInterp::DoMotion(unsigned int motion, MovementParameters*)` |
| DoInterpretedMotion | 0x00528360 | 0x128360 | thiscall | `unsigned int CMotionInterp::DoInterpretedMotion(unsigned int motion, MovementParameters*)` |
| StopMotion | 0x00528530 | 0x128530 | thiscall | `unsigned int CMotionInterp::StopMotion(unsigned int motion, MovementParameters*)` |
| StopInterpretedMotion | 0x00528470 | 0x128470 | thiscall | `unsigned int CMotionInterp::StopInterpretedMotion(unsigned int motion, MovementParameters*)` |
| StopCompletely | 0x00527E40 | 0x127E40 | thiscall | `unsigned int CMotionInterp::StopCompletely()` |
| PerformMovement | 0x00528E80 | 0x128E80 | thiscall | `unsigned int CMotionInterp::PerformMovement(MovementStruct*)` |
| jump | 0x00528780 | 0x128780 | thiscall | `unsigned int CMotionInterp::jump(float extent, int* stamina_adjustment)` |
| charge_jump | 0x005281C0 | 0x1281C0 | thiscall | `unsigned int CMotionInterp::charge_jump()` |
| jump_is_allowed | 0x005282B0 | 0x1282B0 | thiscall | `unsigned int CMotionInterp::jump_is_allowed(float extent, int* stamina_cost)` |
| jump_charge_is_allowed | 0x00527A50 | 0x127A50 | thiscall | `unsigned int CMotionInterp::jump_charge_is_allowed()` |
| motion_allows_jump | 0x005279E0 | 0x1279E0 | thiscall | `unsigned int CMotionInterp::motion_allows_jump(unsigned int substate)` |
| get_jump_v_z | 0x00527AA0 | 0x127AA0 | thiscall | `float CMotionInterp::get_jump_v_z()` |
| get_leave_ground_velocity | 0x005280C0 | 0x1280C0 | thiscall | `void CMotionInterp::get_leave_ground_velocity(AC1Legacy::Vector3*)` |
| apply_current_movement | 0x00528870 | 0x128870 | thiscall | `void CMotionInterp::apply_current_movement(int cancel_moveto, int disallow_jump)` |
| apply_raw_movement | 0x005287E0 | 0x1287E0 | thiscall | `void CMotionInterp::apply_raw_movement(int cancel_moveto, int disallow_jump)` |
| apply_interpreted_movement | 0x00528600 | 0x128600 | thiscall | `void CMotionInterp::apply_interpreted_movement(int cancel_moveto, int disallow_jump)` |
| apply_run_to_command | 0x00527BE0 | 0x127BE0 | thiscall | `void CMotionInterp::apply_run_to_command(unsigned int* motion, float* speed)` |
| adjust_motion | 0x00528010 | 0x128010 | thiscall | `void CMotionInterp::adjust_motion(unsigned int* motion, float* speed, HoldKey key)` |
| move_to_interpreted_state | 0x005289C0 | 0x1289C0 | thiscall | `int CMotionInterp::move_to_interpreted_state(InterpretedMotionState*)` |
| enter_default_state | 0x00528C80 | 0x128C80 | thiscall | `void CMotionInterp::enter_default_state()` |
| InqStyle | 0x00527B10 | 0x127B10 | thiscall | `unsigned int CMotionInterp::InqStyle()` |
| is_standing_still | 0x00527FA0 | 0x127FA0 | thiscall | `int CMotionInterp::is_standing_still()` |
| motions_pending | 0x00527FE0 | 0x127FE0 | thiscall | `int CMotionInterp::motions_pending()` |
| get_max_speed | 0x00527CB0 | 0x127CB0 | thiscall | `float CMotionInterp::get_max_speed()` |
| get_adjusted_max_speed | 0x00527D00 | 0x127D00 | thiscall | `float CMotionInterp::get_adjusted_max_speed()` |
| get_state_velocity | 0x00527D50 | 0x127D50 | thiscall | `void CMotionInterp::get_state_velocity(AC1Legacy::Vector3*)` |
| contact_allows_move | 0x00528240 | 0x128240 | thiscall | `int CMotionInterp::contact_allows_move(unsigned int motion)` |
| SetHoldKey | 0x00528BB0 | 0x128BB0 | thiscall | `void CMotionInterp::SetHoldKey(HoldKey key, int cancel_moveto)` |
| set_hold_run | 0x00528B70 | 0x128B70 | thiscall | `void CMotionInterp::set_hold_run(int val, int cancel_moveto)` |
| SetWeenieObject | 0x00528920 | 0x128920 | thiscall | `void CMotionInterp::SetWeenieObject(CWeenieObject*)` |
| SetPhysicsObject | 0x00528970 | 0x128970 | thiscall | `void CMotionInterp::SetPhysicsObject(CPhysicsObj*)` |
| HitGround | 0x00528AC0 | 0x128AC0 | thiscall | `void CMotionInterp::HitGround()` |
| LeaveGround | 0x00528B00 | 0x128B00 | thiscall | `void CMotionInterp::LeaveGround()` |
| HandleExitWorld | 0x00527F30 | 0x127F30 | thiscall | `void CMotionInterp::HandleExitWorld()` |
| MotionDone | 0x00528AD0 | 0x128AD0 | thiscall | `void CMotionInterp::MotionDone(int success)` |
| ReportExhaustion | 0x005288D0 | 0x1288D0 | thiscall | `void CMotionInterp::ReportExhaustion()` |
| add_to_queue | 0x00527B80 | 0x127B80 | thiscall | `void CMotionInterp::add_to_queue(unsigned int context_id, unsigned int motion, unsigned int jump_error_code)` |

---

### ActionNode

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | LListData | list link |
| 1 | action | UInt32 | |
| 2 | speed | Single | |
| 3 | stamp | UInt32 | |
| 4 | autonomous | int | |

---

### JumpPack

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | PackObj | base |
| -- | extent | Single | 0.0-1.0 charge fraction |
| -- | velocity | AC1Legacy::Vector3 | embedded |
| -- | position | Position | embedded |
| -- | instance_timestamp | UInt16 | |
| -- | server_control_timestamp | UInt16 | |
| -- | teleport_timestamp | UInt16 | |
| -- | force_position_ts | UInt16 | |

#### JumpPack functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00516C70 | 0x116C70 | thiscall | `JumpPack::JumpPack(float extent, AC1Legacy::Vector3*, Position*, uint16 instance_ts, uint16 server_ctrl_ts, uint16 teleport_ts, uint16 force_pos_ts)` |
| Pack | 0x00516D10 | 0x116D10 | thiscall | `unsigned int JumpPack::Pack(void**, unsigned int size)` |
| UnPack | 0x00516DF0 | 0x116DF0 | thiscall | `int JumpPack::UnPack(void**, unsigned int size)` |

---

### MoveToStatePack

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | PackObj | PackObj | base |
| -- | raw_motion_state | RawMotionState | embedded |
| -- | position | Position | embedded |
| -- | contact | Int32 | |
| -- | longjump_mode | Int32 | |
| -- | instance_timestamp | UInt16 | |
| -- | server_control_timestamp | UInt16 | |
| -- | teleport_timestamp | UInt16 | |
| -- | force_position_ts | UInt16 | |

#### MoveToStatePack functions (all stored as static function pointers in C# binding)

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __vecDelDtor | 0x00517AC0 | 0x117AC0 | thiscall | `void* MoveToStatePack::\`vector deleting destructor'(unsigned int)` |
| __Ctor | 0x00517AF0 | 0x117AF0 | thiscall | `MoveToStatePack::MoveToStatePack(RawMotionState*, Position*, int contact, int longjump, uint16 x4)` |
| pack_size | 0x005173A0 | 0x1173A0 | thiscall | `unsigned int MoveToStatePack::pack_size()` |
| Pack | 0x005173F0 | 0x1173F0 | thiscall | `unsigned int MoveToStatePack::Pack(void**, unsigned int size)` |
| UnPack | 0x005174B0 | 0x1174B0 | thiscall | `int MoveToStatePack::UnPack(void**, unsigned int size)` |

---

### TurnToEventPack

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | PackObj | base |
| 1 | absolute_degrees | Single | |
| 2 | run | int | |

---

### AutonomousPositionPack

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | PackObj | base |
| -- | position | Position | embedded |
| -- | contact | int | |
| -- | instance_timestamp | UInt16 | |
| -- | server_control_timestamp | UInt16 | |
| -- | teleport_timestamp | UInt16 | |
| -- | force_position_ts | UInt16 | |

#### AutonomousPositionPack functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00516A70 | 0x116A70 | thiscall | `AutonomousPositionPack::AutonomousPositionPack(Position*, int contact, uint16 x4)` |
| Pack | 0x00516AF0 | 0x116AF0 | thiscall | `unsigned int AutonomousPositionPack::Pack(void**, unsigned int size)` |
| UnPack | 0x00516BA0 | 0x116BA0 | thiscall | `int AutonomousPositionPack::UnPack(void**, unsigned int size)` |

---

### MotionTableManager

| # | field | C# type | notes |
|---|---|---|---|
| 0 | physics_obj | CPhysicsObj* | |
| 1 | table | CMotionTable* | |
| 2 | state | MotionState | embedded |
| 3 | animation_counter | int | |
| 4 | pending_animations | DLList\<PTR\<AnimNode\>\> | |

#### MotionTableManager.AnimNode (nested)

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | DLListData | list link |
| 1 | motion | UInt32 | |
| 2 | num_anims | UInt32 | |

#### MotionTableManager functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Create | 0x0051C780 | 0x11C780 | cdecl | `MotionTableManager* MotionTableManager::Create(IDClass<_tagDataID,32,0> mtable_id)` |
| Destroy | 0x0051C990 | 0x11C990 | thiscall | `void MotionTableManager::Destroy()` |
| GetMotionTableID | 0x0051C740 | 0x11C740 | thiscall | `IDClass* MotionTableManager::GetMotionTableID(IDClass* result)` |
| SetMotionTableID | 0x0051C700 | 0x11C700 | thiscall | `int MotionTableManager::SetMotionTableID(IDClass mtable_id)` |
| HandleEnterWorld | (unverified) | -- | thiscall | `void MotionTableManager::HandleEnterWorld(CSequence*)` -- candidates: .text:0051BDD0 (unverified) |
| HandleExitWorld | 0x0051C8D0 | 0x11C8D0 | thiscall | `void MotionTableManager::HandleExitWorld(CSequence*)` |
| CheckForCompletedMotions | 0x0051C900 | 0x11C900 | thiscall | `void MotionTableManager::CheckForCompletedMotions()` |
| AnimationDone | 0x0051C810 | 0x11C810 | thiscall | `void MotionTableManager::AnimationDone(int success)` |
| initialize_state | 0x0051CB60 | 0x11CB60 | thiscall | `void MotionTableManager::initialize_state(CSequence*)` |
| PerformMovement | 0x0051CBE0 | 0x11CBE0 | thiscall | `unsigned int MotionTableManager::PerformMovement(MovementStruct*, CSequence*)` |
| add_to_queue | 0x0051CB10 | 0x11CB10 | thiscall | `void MotionTableManager::add_to_queue(unsigned int motion, unsigned int num_anims, CSequence*)` |
| remove_redundant_links | 0x0051CA20 | 0x11CA20 | thiscall | `void MotionTableManager::remove_redundant_links(CSequence*)` |
| truncate_animation_list | 0x0051C7D0 | 0x11C7D0 | thiscall | `void MotionTableManager::truncate_animation_list(AnimNode*, CSequence*)` |

Note: `UseTime` address is missing from the binding (ERR comment at .text:0051CB00).

---

### CMotionTable

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | SerializeUsingPackDBObj | base |
| -- | style_defaults | LongNIValHash\<UInt32\> | |
| -- | cycles | LongHash\<MotionData\> | |
| -- | modifiers | LongHash\<MotionData\> | |
| -- | links | LongNIValHash\<PTR\<LongHash\<MotionData\>\>\> | |
| -- | default_style | UInt32 | |

#### CMotionTable functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| is_allowed | 0x00523260 | 0x123260 | thiscall | `int CMotionTable::is_allowed(unsigned int motion, MotionData*, MotionState*)` |
| get_link | 0x005232B0 | 0x1232B0 | thiscall | `MotionData* CMotionTable::get_link(unsigned int style, unsigned int substate, float substate_speed, unsigned int motion, float speed)` |
| GetObjectSequence | 0x00523400 | 0x123400 | thiscall | `int CMotionTable::GetObjectSequence(unsigned int motion, MotionState*, CSequence*, float speed_mod, unsigned int* num_anims, int stop_modifiers)` |
| StopSequenceMotion | 0x00523B60 | 0x123B60 | thiscall | `int CMotionTable::StopSequenceMotion(unsigned int motion, float speed, MotionState*, CSequence*, unsigned int* num_anims)` |
| StopObjectCompletely | 0x00524AD0 | 0x124AD0 | thiscall | `int CMotionTable::StopObjectCompletely(MotionState*, CSequence*, unsigned int* num_anims)` |
| DoObjectMotion | 0x00524A90 | 0x124A90 | thiscall | `int CMotionTable::DoObjectMotion(unsigned int motion, MotionState*, CSequence*, float speed_mod, unsigned int* num_anims)` |
| SetDefaultState | 0x00523C40 | 0x123C40 | thiscall | `int CMotionTable::SetDefaultState(MotionState*, CSequence*, unsigned int* num_anims)` |
| re_modify | 0x00522E30 | 0x122E30 | thiscall | `void CMotionTable::re_modify(CSequence*, MotionState*)` |
| Pack | 0x00523D20 | 0x123D20 | thiscall | `unsigned int CMotionTable::Pack(void**, unsigned int size)` |
| UnPack | 0x00524460 | 0x124460 | thiscall | `int CMotionTable::UnPack(void**, unsigned int size)` |
| Destroy | 0x00524970 | 0x124970 | thiscall | `void CMotionTable::Destroy()` |
| __Ctor | (unverified) | -- | thiscall | `CMotionTable::CMotionTable()` -- candidates: .text:004F94E0 (unverified) |
| Allocator | (unverified) | -- | thiscall | `DBObj* CMotionTable::Allocator()` -- candidates: .text:004F96E0 (unverified) |
| StopObjectMotion | (unverified) | -- | thiscall | `int CMotionTable::StopObjectMotion(unsigned int, float, MotionState&, CSequence&, unsigned int&)` -- candidates: .text:00524AC0 (unverified) |

---

### MotionState

| # | field | C# type | notes |
|---|---|---|---|
| 0 | style | UInt32 | |
| 1 | substate | UInt32 | |
| 2 | substate_mod | Single | |
| 3 | modifier_head | MotionList* | |
| 4 | action_head | MotionList* | |
| 5 | action_tail | MotionList* | |

#### MotionState functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor (default) | 0x00526BD0 | 0x126BD0 | thiscall | `MotionState::MotionState()` |
| __Ctor (copy) | 0x00527390 | 0x127390 | thiscall | `MotionState::MotionState(MotionState const&)` |
| Destroy | 0x00526EE0 | 0x126EE0 | thiscall | `void MotionState::Destroy()` |
| copy | 0x00526DD0 | 0x126DD0 | thiscall | `void MotionState::copy(MotionState const&)` |
| add_modifier | 0x00526F40 | 0x126F40 | thiscall | `int MotionState::add_modifier(unsigned int modifier, float speed_mod)` |
| add_modifier_no_check | 0x00526BF0 | 0x126BF0 | thiscall | `void MotionState::add_modifier_no_check(unsigned int modifier, float speed_mod)` |
| remove_modifier | 0x00526C40 | 0x126C40 | thiscall | `void MotionState::remove_modifier(MotionList* curr, MotionList* prev)` |
| clear_modifiers | 0x00526C70 | 0x126C70 | thiscall | `void MotionState::clear_modifiers()` |
| add_action | 0x00526CA0 | 0x126CA0 | thiscall | `void MotionState::add_action(unsigned int action, float speed_mod)` |
| clear_actions | 0x00526CF0 | 0x126CF0 | thiscall | `void MotionState::clear_actions()` |
| remove_action_head | 0x00526D20 | 0x126D20 | thiscall | `unsigned int MotionState::remove_action_head()` |

---

### MotionList

| # | field | C# type | notes |
|---|---|---|---|
| 0 | motion | UInt32 | |
| 1 | speed_mod | Single | |
| 2 | next | MotionList* | singly-linked |

---

### ACCmdInterp

| # | field | C# type | notes |
|---|---|---|---|
| 0 | a0 | CommandInterpreter | base (embedded) |
| -- | a1 | gmNoticeHandler | embedded |
| -- | m_hashEmoteInputActionsToCommands | HashTable\<UInt32,UInt32\> | |

#### ACCmdInterp functions

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x0058C960 | 0x18C960 | thiscall | `ACCmdInterp::ACCmdInterp()` |
| SetMotion | 0x0058C140 | 0x18C140 | thiscall | `void ACCmdInterp::SetMotion(unsigned int motion, bool fOn)` |
| DoJump | 0x0058BFF0 | 0x18BFF0 | thiscall | `void ACCmdInterp::DoJump(bool autonomous)` |
| CommenceJump | 0x0058BFD0 | 0x18BFD0 | thiscall | `void ACCmdInterp::CommenceJump()` |
| FinishJump | 0x0058C000 | 0x18C000 | thiscall | `void ACCmdInterp::FinishJump()` |
| HandleNewForwardMovement | 0x0058C020 | 0x18C020 | thiscall | `void ACCmdInterp::HandleNewForwardMovement()` |
| OnAction | 0x0058C1A0 | 0x18C1A0 | thiscall | `bool ACCmdInterp::OnAction(InputEvent*)` |
| SendDoMovementEvent | 0x0058C060 | 0x18C060 | thiscall | `int ACCmdInterp::SendDoMovementEvent(unsigned int motion, float speed, HoldKey hold_key)` |
| SendStopMovementEvent | 0x0058C080 | 0x18C080 | thiscall | `int ACCmdInterp::SendStopMovementEvent(unsigned int motion, HoldKey hold_key)` |
| SendMoveToStateEvent | 0x0058C0A0 | 0x18C0A0 | thiscall | `int ACCmdInterp::SendMoveToStateEvent(MoveToStatePack*)` |
| SendAutonomousPositionEvent | 0x0058C0C0 | 0x18C0C0 | thiscall | `int ACCmdInterp::SendAutonomousPositionEvent(AutonomousPositionPack*)` |
| SendTurnToEvent | 0x0058C0E0 | 0x18C0E0 | thiscall | `int ACCmdInterp::SendTurnToEvent(TurnToEventPack*)` |
| RecvNotice_PlayerOptionChanged | 0x0058C100 | 0x18C100 | thiscall | `void ACCmdInterp::RecvNotice_PlayerOptionChanged(PlayerOption)` |
| SendAutonomyLevelEvent | 0x0058C040 | 0x18C040 | thiscall | `int ACCmdInterp::SendAutonomyLevelEvent(unsigned int level)` |
| TakeControlFromServer | 0x0058BF90 | 0x18BF90 | thiscall | `void ACCmdInterp::TakeControlFromServer()` |
| UITogglesRun | 0x0058BFB0 | 0x18BFB0 | thiscall | `int ACCmdInterp::UITogglesRun()` |
| InitializeEmoteInputActionHash | 0x0058C340 | 0x18C340 | thiscall | `void ACCmdInterp::InitializeEmoteInputActionHash()` |

---

## Notes / gotchas

- **SetMotion RVA 0x18C140** is the canonical write-back entry point. Call with `motion` = a MotionCommand value and `fOn = true/false` to start/stop a locomotion or action.
- **DoJump path**: `CommenceJump` (charge) -> `DoJump(autonomous)` -> `FinishJump`. `CMotionInterp::jump(extent, stamina_adj)` is the physics-layer call; `jump_is_allowed` and `jump_charge_is_allowed` should be checked first.
- **Send* events on ACCmdInterp** are the network-side events; they take pre-packed structs (`MoveToStatePack`, `AutonomousPositionPack`, `JumpPack`, `TurnToEventPack`). For input write-back, `SendDoMovementEvent` and `SendStopMovementEvent` are the most direct -- they take raw motion id + speed + HoldKey without needing to construct a pack struct.
- **MotionTableManager::UseTime** address is missing (ERR in binding at .text:0051CB00) -- do not call without verification.
- **CMotionTable::__Ctor**, **Allocator**, and **StopObjectMotion** are all marked DEADBEEF/ERR -- addresses unverified; candidate .text addresses noted above but come from a different analysis database and may be shifted.
- **MoveToStatePack** constructor and all methods are stored as static function-pointer fields in the C# binding (not instance methods), but are still thiscall; call them with the struct pointer as the implicit first argument.
- **CMotionInterp::MotionDone** -- the delegate address (0x00528AD0) and the comment address (0x00527EC0) differ, which is unusual (most functions have matching addresses). The delegate VA 0x00528AD0 is the operative address.
