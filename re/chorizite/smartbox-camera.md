# SmartBox / CameraManager / CameraSet -- RE Reference

Scope: SmartBox (client hub), CameraManager, CameraSet -- camera/viewer data the bridge reads.
Source: `Chorizite.NativeClientBootstrapper/AcClient/SmartBox.cs`

---

## SmartBox struct

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.
`viewer` (Position) and `viewer_sought_position` (Position) are embedded value types -- sizes expand inline; bool/Int16 fields are present so offsets are NOT listed.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | SmartBox.Vtbl* | SmartBox::Vtbl* | vtable pointer |
| 1 | testMode | int | int | |
| 2 | viewer | Position | Position | inline value; this is what bridge reads for camera cell+frame |
| 3 | viewer_cell | CObjCell* | CObjCell* | pointer to cell containing viewer |
| 4 | head_index | UInt32 | unsigned int | |
| 5 | viewer_sought_position | Position | Position | inline value; target position for viewer interpolation |
| 6 | camera_manager | CameraManager* | CameraManager* | pointer to active camera manager |
| 7 | cell_manager | CellManager* | CellManager* | |
| 8 | physics | CPhysics* | CPhysics* | |
| 9 | m_pObjMaint | CObjectMaint* | CObjectMaint* | object maintenance list -- bridge walks this each frame |
| 10 | lscape | LScape* | LScape* | |
| 11 | ambient_sounds | Ambient* | Ambient* | |
| 12 | cmdinterp | CommandInterpreter* | CommandInterpreter* | |
| 13 | creature_mode | int | int | |
| 14 | m_fGameFOV | Single | float | game field-of-view in degrees |
| 15 | m_fViewDistFOV | Single | float | view-distance FOV override |
| 16 | m_bUseViewDistance | Byte | bool | |
| 17 | game_ambient_level | Single | float | |
| 18 | game_ambient_color | UInt32 | unsigned int | |
| 19 | game_degrades_disabled | int | int | |
| 20 | hidden | int | int | |
| 21 | position_update_complete | int | int | |
| 22 | waiting_for_teleport | int | int | |
| 23 | has_been_teleported | int | int | |
| 24 | in_queue | NIList\<NetBlob\>* | NIList\<NetBlob*\>* | |
| 25 | netblob_list | NIList\<NetBlob\>* | NIList\<NetBlob*\>* | |
| 26 | position_and_movement_file | _iobuf* | _iobuf* | debug log file |
| 27 | player_id | UInt32 | unsigned int | local player IID |
| 28 | player | CPhysicsObj* | CPhysicsObj* | local player physics object |
| 29 | target_object_id | UInt32 | unsigned int | currently targeted object IID |
| 30 | target_callback (static) | delegate* cdecl | void(__cdecl*)(uint,ObjectSelectStatus,tagRECT*,float) | static fn ptr |
| 31 | num_cells | UInt32 | unsigned int | |
| 32 | cells | CEnvCell** | CEnvCell** | |
| 33 | num_objects | UInt32 | unsigned int | |
| 34 | objects | CPhysicsObj** | CPhysicsObj** | |
| 35 | m_renderingCallback (static) | delegate* cdecl | void(__cdecl*)() | static fn ptr |

### SmartBox.Vtbl

| # | name | C++ signature |
|---|------|---------------|
| 0 | __vecDelDtor | void* __thiscall(SmartBox* this, unsigned int) |
| 1 | IsReadyToDispatchEvent | int __thiscall(SmartBox* this, NetBlob*) |
| 2 | DispatchSmartBoxEvent | NetBlobProcessedStatus __thiscall(SmartBox* this, NetBlob*) |

### SmartBox globals

| name | VA | RVA | C++ type |
|------|----|-----|----------|
| smartbox | 0x0083DA58 | 0x43DA58 | SmartBox* (singleton pointer -- this is what bridge reads) |
| click_object_index | 0x00819618 | 0x419618 | int |
| click_object_id (current found/picked object; legacy symbol name) | 0x0083DA44 | 0x43DA44 | unsigned int |
| m_cyWindowFindPos | 0x0083DA50 | 0x43DA50 | unsigned int |
| m_cxWindowFindPos | 0x0083DA4C | 0x43DA4C | unsigned int |
| lookingForObject | 0x0083DA48 | 0x43DA48 | bool |
| clear_screen | 0x0083DA54 | 0x43DA54 | int |
| s_fViewerLightFalloff | 0x00819610 | 0x419610 | float |
| s_fViewerLightIntensity | 0x0083DC10 | 0x43DC10 | float |

`click_object_id` is the Chorizite-derived symbol name. Mattekar's live
`UpdateCursorState` probe established that the word is the current completed
found-object IID: it clears at a no-target logical point and is not the client
selection channel or a durable last-click record. See
`re/offsets/original-view-target-cursor.md` for the live correlation rules.

### SmartBox member functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| __Ctor | 0x00454640 | 0x054640 | thiscall | void SmartBox::SmartBox(SmartBox*, NIList\<NetBlob*\>*) |
| BlipPlayer | 0x004539E0 | 0x0539E0 | thiscall | void SmartBox::BlipPlayer(SmartBox*, Position*) |
| Cleanup | 0x004538E0 | 0x0538E0 | cdecl | void SmartBox::Cleanup(SmartBox*) |
| DestroyQueuedNetBlobs | 0x00453AB0 | 0x053AB0 | thiscall | void SmartBox::DestroyQueuedNetBlobs(SmartBox*) |
| DisableDegrades | 0x00451DE0 | 0x051DE0 | cdecl | void SmartBox::DisableDegrades(int) |
| DisableFogging | 0x00451DF0 | 0x051DF0 | cdecl | void SmartBox::DisableFogging(int) |
| DispatchSmartBoxEvent | 0x00451BB0 | 0x051BB0 | thiscall | NetBlobProcessedStatus SmartBox::DispatchSmartBoxEvent(SmartBox*, NetBlob*) |
| DoParentEvent | 0x004522D0 | 0x0522D0 | thiscall | void SmartBox::DoParentEvent(SmartBox*, CPhysicsObj*, CPhysicsObj*, uint, uint, uint16) |
| DoPickupEvent | 0x00452280 | 0x052280 | thiscall | void SmartBox::DoPickupEvent(SmartBox*, CPhysicsObj*, uint16) |
| DoSetState | 0x00452110 | 0x052110 | thiscall | void SmartBox::DoSetState(SmartBox*, CPhysicsObj*, uint, uint16) |
| DoVectorUpdate | 0x00452200 | 0x052200 | thiscall | void SmartBox::DoVectorUpdate(SmartBox*, CPhysicsObj*, Vector3*, Vector3*, uint16) |
| Draw | 0x00455610 | 0x055610 | thiscall | void SmartBox::Draw(SmartBox*) |
| DrawNoBlit | (unverified) | -- | thiscall | void SmartBox::DrawNoBlit(SmartBox*); candidates (unverified): 0x00454C20, 0x00454CC0 |
| EnableWeather | 0x00451E10 | 0x051E10 | thiscall | void SmartBox::EnableWeather(SmartBox*, int) |
| GetObjectBoundingBox | 0x00452E60 | 0x052E60 | thiscall | ObjectSelectStatus SmartBox::GetObjectBoundingBox(SmartBox*, uint, tagRECT*, float*) |
| GetOverrideFovDistance | 0x00451C20 | 0x051C20 | thiscall | float SmartBox::GetOverrideFovDistance(SmartBox*) |
| HandleCreateObject | 0x00454D20 | 0x054D20 | thiscall | NetBlobProcessedStatus SmartBox::HandleCreateObject(SmartBox*, NetBlob*, uint, VisualDesc*, PhysicsDesc*, WeenieDesc*, int) |
| HandleCreatePlayer | 0x004551B0 | 0x0551B0 | thiscall | NetBlobProcessedStatus SmartBox::HandleCreatePlayer(SmartBox*, NetBlob*, uint) |
| HandleDeleteObject | 0x00451EE0 | 0x051EE0 | thiscall | NetBlobProcessedStatus SmartBox::HandleDeleteObject(SmartBox*, NetBlob*, uint, uint16) |
| HandleObjDescEvent | 0x00453380 | 0x053380 | thiscall | NetBlobProcessedStatus SmartBox::HandleObjDescEvent(SmartBox*, NetBlob*, uint, VisualDesc*, PhysicsTimestampPack*) |
| HandleParentEvent | 0x00453610 | 0x053610 | thiscall | NetBlobProcessedStatus SmartBox::HandleParentEvent(SmartBox*, NetBlob*, uint, uint, uint, uint, PhysicsTimestampPack*) |
| HandlePickupEvent | 0x00453570 | 0x053570 | thiscall | NetBlobProcessedStatus SmartBox::HandlePickupEvent(SmartBox*, NetBlob*, uint, PhysicsTimestampPack*) |
| HandlePlayScriptID | 0x00452060 | 0x052060 | thiscall | NetBlobProcessedStatus SmartBox::HandlePlayScriptID(SmartBox*, NetBlob*, uint, IDClass\<_tagDataID,32,0\>) |
| HandlePlayScriptType | 0x004520B0 | 0x0520B0 | thiscall | NetBlobProcessedStatus SmartBox::HandlePlayScriptType(SmartBox*, NetBlob*, uint, int, float) |
| HandlePlayerTeleport | 0x00452190 | 0x052190 | thiscall | NetBlobProcessedStatus SmartBox::HandlePlayerTeleport(SmartBox*, NetBlob*, uint16) |
| HandleReceivedPosition | 0x00454070 | 0x054070 | thiscall | void SmartBox::HandleReceivedPosition(SmartBox*, CPhysicsObj*, Position*, uint, int, Vector3*, uint16, uint16, uint16) |
| HandleRenderOption | 0x00451E60 | 0x051E60 | thiscall | int SmartBox::HandleRenderOption(SmartBox*, int, char**, const char**, const char**) |
| HandleSetState | 0x00453420 | 0x053420 | thiscall | NetBlobProcessedStatus SmartBox::HandleSetState(SmartBox*, NetBlob*, uint, uint, PhysicsTimestampPack*) |
| HandleSoundEvent | 0x00452000 | 0x052000 | thiscall | NetBlobProcessedStatus SmartBox::HandleSoundEvent(SmartBox*, NetBlob*, uint, int, float) |
| HandleUpdateObject | 0x00455620 | 0x055620 | thiscall | NetBlobProcessedStatus SmartBox::HandleUpdateObject(SmartBox*, NetBlob*, uint, VisualDesc*, PhysicsDesc*, WeenieDesc*) |
| HandleVectorUpdate | 0x004534C0 | 0x0534C0 | thiscall | NetBlobProcessedStatus SmartBox::HandleVectorUpdate(SmartBox*, NetBlob*, uint, Vector3*, Vector3*, PhysicsTimestampPack*) |
| Hide | 0x00451D80 | 0x051D80 | thiscall | void SmartBox::Hide(SmartBox*) |
| Init | 0x00455710 | 0x055710 | cdecl | SmartBox* SmartBox::Init(NIList\<NetBlob*\>*, int) |
| InitInternal | 0x00455290 | 0x055290 | thiscall | bool SmartBox::InitInternal(SmartBox*, NIList\<NetBlob*\>*) |
| PlayerPhysicsUpdatedCallback | 0x00452DA0 | 0x052DA0 | thiscall | void SmartBox::PlayerPhysicsUpdatedCallback(SmartBox*) |
| PlayerPositionUpdated | 0x00453910 | 0x053910 | thiscall | void SmartBox::PlayerPositionUpdated(SmartBox*, int, float) |
| ProcessNetBlobs | 0x00454B10 | 0x054B10 | thiscall | void SmartBox::ProcessNetBlobs(SmartBox*) |
| ProcessObjectNetBlobs | 0x00454BC0 | 0x054BC0 | thiscall | void SmartBox::ProcessObjectNetBlobs(SmartBox*, CPhysicsObj*) |
| QueueBlobForObject | 0x00451BD0 | 0x051BD0 | thiscall | void SmartBox::QueueBlobForObject(SmartBox*, uint, NetBlob*) |
| QueueNetBlob | 0x00453A20 | 0x053A20 | thiscall | void SmartBox::QueueNetBlob(SmartBox*, NetBlob*) |
| RenderNormalMode | 0x00453B40 | 0x053B40 | thiscall | void SmartBox::RenderNormalMode(SmartBox*) |
| Reset | 0x00453C90 | 0x053C90 | thiscall | void SmartBox::Reset(SmartBox*, int) |
| ResetDetailTexturing | 0x004530B0 | 0x0530B0 | cdecl | bool SmartBox::ResetDetailTexturing() |
| SetDefaultFov | 0x00451EA0 | 0x051EA0 | thiscall | void SmartBox::SetDefaultFov(SmartBox*, float) |
| SetDetailTexturing | 0x00451E30 | 0x051E30 | thiscall | bool SmartBox::SetDetailTexturing(SmartBox*, bool, bool) |
| SetMode | 0x00451D90 | 0x051D90 | thiscall | int SmartBox::SetMode(SmartBox*, int, int, int, int) |
| SetNormalMode | 0x00453160 | 0x053160 | thiscall | int SmartBox::SetNormalMode(SmartBox*) |
| SetOverrideFovDistance | 0x00451C00 | 0x051C00 | thiscall | void SmartBox::SetOverrideFovDistance(SmartBox*, bool, float) |
| SetRegion | 0x00453230 | 0x053230 | thiscall | int SmartBox::SetRegion(SmartBox*, uint) |
| SetTargetObjectID | 0x00451D60 | 0x051D60 | thiscall | void SmartBox::SetTargetObjectID(SmartBox*, uint) |
| SetTargettingCallback | 0x00451D50 | 0x051D50 | thiscall | void SmartBox::SetTargettingCallback(SmartBox*, void(__cdecl*)(uint,ObjectSelectStatus,tagRECT*,float)) |
| SetWorldAmbientLight | 0x004530E0 | 0x0530E0 | thiscall | void SmartBox::SetWorldAmbientLight(SmartBox*, float, uint) |
| Show | 0x00451D70 | 0x051D70 | thiscall | void SmartBox::Show(SmartBox*) |
| TeleportPlayer | 0x004539B0 | 0x0539B0 | thiscall | void SmartBox::TeleportPlayer(SmartBox*, Position*) |
| UnpackPositionEvent | 0x00454360 | 0x054360 | thiscall | NetBlobProcessedStatus SmartBox::UnpackPositionEvent(SmartBox*, uint, void**, uint) |
| UpdateVisualDesc | 0x00451F80 | 0x051F80 | thiscall | int SmartBox::UpdateVisualDesc(SmartBox*, CPhysicsObj*, VisualDesc*, uint16) |
| UseTime | 0x004554B0 | 0x0554B0 | thiscall | void SmartBox::UseTime(SmartBox*) |
| convert_to_player_space | 0x00452DE0 | 0x052DE0 | thiscall | int SmartBox::convert_to_player_space(SmartBox*, CPhysicsObj*, Vector3*) |
| find_object | 0x00451CA0 | 0x051CA0 | cdecl | bool SmartBox::find_object(uint, uint) |
| get_found_object_id | 0x00451D20 | 0x051D20 | cdecl | unsigned int SmartBox::get_found_object_id() |
| get_player_visualdesc | 0x00451BC0 | 0x051BC0 | thiscall | VisualDesc* SmartBox::get_player_visualdesc(SmartBox*) |
| init_player | 0x00453D20 | 0x053D20 | thiscall | void SmartBox::init_player(SmartBox*, CPhysicsObj*, int) |
| is_player_outside | 0x00451EC0 | 0x051EC0 | thiscall | int SmartBox::is_player_outside(SmartBox*) |
| is_selected_object_in_view | 0x00451BF0 | 0x051BF0 | cdecl | bool SmartBox::is_selected_object_in_view() |
| set_found_object | 0x00451D30 | 0x051D30 | cdecl | void SmartBox::set_found_object(uint, uint) |
| set_mid_radius | 0x004531C0 | 0x0531C0 | thiscall | int SmartBox::set_mid_radius(SmartBox*, int) |
| set_selected_object_id | 0x00451BE0 | 0x051BE0 | cdecl | void SmartBox::set_selected_object_id(uint) |
| set_viewer | 0x00452C80 | 0x052C80 | thiscall | void SmartBox::set_viewer(SmartBox*, Position*, int) |
| set_viewer_home | 0x00453280 | 0x053280 | thiscall | void SmartBox::set_viewer_home(SmartBox*) |
| teleport_in_progress | 0x00451C60 | 0x051C60 | thiscall | bool SmartBox::teleport_in_progress(SmartBox*) |
| teleport_occured | 0x00451C80 | 0x051C80 | thiscall | int SmartBox::teleport_occured(SmartBox*) |
| update_viewer | 0x00453D80 | 0x053D80 | thiscall | void SmartBox::update_viewer(SmartBox*) |

---

## CameraManager struct

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.
Contains `bool` and `Double` (8-byte) fields, so offsets are NOT listed.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | cInputHandler | CInputHandler | CInputHandler | embedded base -- expands inline |
| 1 | iInputActionCallback | IInputActionCallback | IInputActionCallback | embedded interface -- expands inline |
| 2 | t_stiffness | Single | float | translational stiffness |
| 3 | r_stiffness | Single | float | rotational stiffness |
| 4 | pivot_object_id | UInt32 | unsigned int | |
| 5 | pivot_part_index | Int32 | int | |
| 6 | pivot_offset | Vector3 | AC1Legacy::Vector3 | inline |
| 7 | target_object_id | UInt32 | unsigned int | |
| 8 | target_part_index | Int32 | int | |
| 9 | target_offset | Vector3 | AC1Legacy::Vector3 | inline |
| 10 | direction | Vector3 | AC1Legacy::Vector3 | inline |
| 11 | target_status | CameraTarget | CameraTarget | enum |
| 12 | viewer_offset | Vector3 | AC1Legacy::Vector3 | inline |
| 13 | m_bAlignCameraToSlope | bool | bool | |
| 14 | m_rCameraStiffness | Single | float | |
| 15 | m_rCameraAdjustmentSpeed | Single | float | |
| 16 | m_dwPivotOffsetMovement | UInt32 | unsigned int | |
| 17 | m_dwCameraOffsetMovement | UInt32 | unsigned int | |
| 18 | m_rMovementSpeed | Single | float | |
| 19 | scale | Single | float | |
| 20 | last_update_time | Double | double | 8-byte; breaks simple 4-byte offset sequence |
| 21 | old_velocities_0 | Vector3 | AC1Legacy::Vector3 | ring buffer of 5 |
| 22 | old_velocities_1 | Vector3 | AC1Legacy::Vector3 | |
| 23 | old_velocities_2 | Vector3 | AC1Legacy::Vector3 | |
| 24 | old_velocities_3 | Vector3 | AC1Legacy::Vector3 | |
| 25 | old_velocities_4 | Vector3 | AC1Legacy::Vector3 | |
| 26 | old_velocity_num | Int32 | int | ring buffer index |
| 27 | m_bEnabled | bool | bool | |
| 28 | m_pCurrentCameraSet | CameraSet* | CameraSet* | pointer to active camera set |

---

## CameraSet struct

Two declarations exist: `CameraSet` (data only) and `CameraSet_` (data + function pointers). They are identical in field layout; `CameraSet_` is the annotated version. ALL function pointers in `CameraSet_` are `0xDEADBEEF` (unverified).

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.
Contains `Int16`, `Double`, and embedded structs -- offsets NOT listed.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | _ref | Turbine_RefCount | Turbine_RefCount | embedded ref-count base |
| 1 | cm | CameraManager* | CameraManager* | owning camera manager |
| 2 | sbox | SmartBox* | SmartBox* | owning SmartBox |
| 3 | looking_down | Int32 | int | first-person look-down flag |
| 4 | in_map_mode | Int32 | int | |
| 5 | mouselook_active | Int32 | int | |
| 6 | camera_movement_active | Int32 | int | |
| 7 | targeting | Int32 | int | |
| 8 | rot_left | Int32 | int | continuous rotate left active |
| 9 | rot_right | Int32 | int | continuous rotate right active |
| 10 | lower | Int32 | int | continuous lower active |
| 11 | raise | Int32 | int | continuous raise active |
| 12 | farther | Int32 | int | continuous zoom out active |
| 13 | closer | Int32 | int | continuous zoom in active |
| 14 | current_stiffness | Single | float | |
| 15 | mouselook_x_extent | Int16 | short | 2-byte; breaks 4-byte stride |
| 16 | mouselook_y_extent | Int16 | short | |
| 17 | lookdown_saved_offset | Vector3 | AC1Legacy::Vector3 | saved camera offset before look-down |
| 18 | lookdown_saved_target_dir | Vector3 | AC1Legacy::Vector3 | |
| 19 | m_ttLastRotate | Double | double | 8-byte timestamp |
| 20 | m_ttLastRaiseOrLower | Double | double | |
| 21 | m_ttLastZoom | Double | double | |
| 22 | m_LastServerMessage | Double | double | |
| 23 | m_LastMouseMovement | Double | double | |

### CameraSet_ functions (all UNVERIFIED -- 0xDEADBEEF)

Candidates listed are from the trailing `.text:` comments (different analysis database, may be shifted).

| function | VA | RVA | conv | C++ signature | candidates (unverified) |
|----------|----|-----|------|---------------|-------------------------|
| Closer | (unverified) | -- | thiscall | void CameraSet::Closer(CameraSet*, Int32 keep_going, Single i_fChangeModOverride) | 0x004586D0 |
| Farther | (unverified) | -- | thiscall | void CameraSet::Farther(CameraSet*, Int32 keep_going, Single i_fChangeModOverride) | 0x00458890 |
| FilterMouseInput | (unverified) | -- | thiscall | void CameraSet::FilterMouseInput(CameraSet*, Single DeltaX, Single DeltaY, Single MouseSmoothingAmount, Single* o_FilteredX, Single* o_FilteredY) | 0x00457530 |
| InHead (no-arg) | (unverified) | -- | thiscall | Int32 CameraSet::InHead(CameraSet*) | 0x00457680 |
| InHead (offset) | (unverified) | -- | thiscall | Int32 CameraSet::InHead(CameraSet*, AC1Legacy::Vector3 camera_off) | 0x00457450 |
| LookDown | (unverified) | -- | thiscall | void CameraSet::LookDown(CameraSet*, Int32 look_down) | 0x00457FF0 |
| Lower | (unverified) | -- | thiscall | void CameraSet::Lower(CameraSet*, Int32 keep_going, Single i_fChangeModOverride) | 0x00457CF0 |
| MouseLookHandler | (unverified) | -- | thiscall | void CameraSet::MouseLookHandler(CameraSet*, Int32 i_nXMove, Int32 i_nYMove) | 0x00458D80 |
| Raise | (unverified) | -- | thiscall | void CameraSet::Raise(CameraSet*, Int32 keep_going, Single i_fChangeModOverride) | 0x00457980 |
| Rotate | (unverified) | -- | thiscall | void CameraSet::Rotate(CameraSet*, Int32 clockwise_dir, Int32 keep_going, Single i_fChangeModOverride, Int32 camera_keys) | 0x00458310 |
| SetDefaultOffsets | (unverified) | -- | thiscall | void CameraSet::SetDefaultOffsets(CameraSet*, Int32 move_camera) | 0x00458F80 |
| SetInHead | (unverified) | -- | thiscall | void CameraSet::SetInHead(CameraSet*) | 0x00458CE0 |
| SetMapMode | (unverified) | -- | thiscall | void CameraSet::SetMapMode(CameraSet*, Int32 map_mode) | 0x004581D0 |
| SetScale | (unverified) | -- | thiscall | void CameraSet::SetScale(CameraSet*, Single _scale) | 0x00457840 |
| SetStiffness | (unverified) | -- | thiscall | void CameraSet::SetStiffness(CameraSet*, Single _stiffness) | 0x004577F0 |
| SetTargetForOffset | (unverified) | -- | thiscall | void CameraSet::SetTargetForOffset(CameraSet*, AC1Legacy::Vector3 camera_off) | 0x004576E0 |
| StopCloser | (unverified) | -- | thiscall | void CameraSet::StopCloser(CameraSet*) | 0x00457430 |
| StopFarther | (unverified) | -- | thiscall | void CameraSet::StopFarther(CameraSet*) | 0x00457440 |
| StopLowering | (unverified) | -- | thiscall | void CameraSet::StopLowering(CameraSet*) | 0x00457420 |
| StopRaising | (unverified) | -- | thiscall | void CameraSet::StopRaising(CameraSet*) | 0x00457410 |
| StopRotating | (unverified) | -- | thiscall | void CameraSet::StopRotating(CameraSet*, Int32) | 0x004573F0 |
| ToggleLookDown | (unverified) | -- | thiscall | void CameraSet::ToggleLookDown(CameraSet*) | 0x00455E40 |
| ToggleMapMode | (unverified) | -- | thiscall | void CameraSet::ToggleMapMode(CameraSet*) | 0x00455E60 |
| ToggleMouseLook | (unverified) | -- | thiscall | void CameraSet::ToggleMouseLook(CameraSet*, Int32 mouse_on) | 0x00457490 |
| TrackTarget | (unverified) | -- | thiscall | void CameraSet::TrackTarget(CameraSet*, UInt32 _gid) | 0x00458280 |
| UpdateCamera | (unverified) | -- | thiscall | void CameraSet::UpdateCamera(CameraSet*) | 0x00458AE0 |
| __Ctor | (unverified) | -- | thiscall | void CameraSet::CameraSet(CameraSet*, SmartBox* _sbox) | 0x004590C0 |
| __vecDelDtor | (unverified) | -- | thiscall | void* CameraSet::`vector deleting destructor'(CameraSet*, UInt32) | 0x00459150 |

---

## Notes / gotchas

- **`SmartBox::smartbox` singleton** at VA `0x0083DA58` / RVA `0x43DA58` -- the bridge already reads from this address to get the live SmartBox pointer. Confirmed authoritative per `camera-d3d-view-matrix.md`.
- **`viewer` field** (field #2 in SmartBox) is an inline `Position` value type -- it holds the current camera cell ID + frame. The bridge reads `SmartBox->viewer` directly; no pointer dereference into CameraManager is required for the camera position.
- **CameraSet_ vs CameraSet**: the source defines both. `CameraSet` (lines 353-378) is a clean data layout; `CameraSet_` (lines 380-465) duplicates the layout and adds unverified function pointer statics. They must be the same C++ class -- the `_` suffix is a Chorizite binding artifact to avoid a C# naming collision. Use the `CameraSet` layout for struct size/offset work.
- **All 28 CameraSet_ control functions are 0xDEADBEEF** (unverified). The `.text:` comment candidates are from a different analysis database and may be shifted -- probe with Frida before trusting any candidate address for input write-back.
- **`CameraManager.m_pCurrentCameraSet`** (last field) -- if input write-back is needed, the live CameraSet can be reached via `SmartBox->camera_manager->m_pCurrentCameraSet`. Verify `CInputHandler` and `IInputActionCallback` embedded sizes before computing `m_pCurrentCameraSet` offset.
- **`CameraManager.last_update_time`** is a `Double` (8-byte) -- natural alignment on x86 puts it on an 8-byte boundary; this perturbs all subsequent field offsets and must be accounted for when computing `old_velocities_*` or `m_pCurrentCameraSet` offsets by hand.
- **`PhysicsDesc`** contains `fixed UInt16 timestamps[9]` (18 bytes) -- offsets after that field are non-trivial and are not listed above.
- **`update_viewer` is draw-owned (#1440).** `SmartBox::update_viewer` (RVA `0x53D80`) resolves `viewer` from the CameraManager smoothing each frame but is called only from inside `SmartBox::Draw`. Live counters: ~385/s in `RENDER`, 0/s in `SIM_ONLY` (ADR 0044). So under the sim-only render bypass `viewer` freezes and lerps on the `RENDER` resume; the bridge's `sim_view_substitute` now calls it each tick. Verified `void __thiscall(SmartBox*)`, no stack args; it null-checks `player` (`SmartBox+0xF8`) and returns early pre-login.
