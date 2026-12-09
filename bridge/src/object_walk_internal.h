// object_walk_internal.h -- what the object_walk*.cpp units share: the live-verified
// client layout (RVAs and struct offsets), the raw game-memory read helpers, and the
// gather/publish entry points AcBridge_PublishFrame calls in each unit. Internal to the
// object walk; the public surface is object_walk.h.
#pragma once
#include <windows.h>
#include <stdint.h>
#include "ac_bridge_protocol.h"

namespace ObjectWalkPrivate {
    // re/offsets/globals.md
    const uint32_t COBJECTMAINT_RVA = 0x442adc; // global holding CObjectMaint*
    // re/offsets/housing.md -- ACCWeenieObject::IsStorage(void)
    const uint32_t ACCWEENIE_IS_STORAGE_RVA = 0x18DA10;
    // re/offsets/housing.md -- ACCWeenieObject::IsHook(void)
    const uint32_t ACCWEENIE_IS_HOOK_RVA = 0x18D490;
    // Client-authored weather (re/offsets/weather.md): current CRegionDesc*, its
    // SkyDesc*, selected day group, and the SmartBox weather-effects gate byte.
    const uint32_t REGION_DESC_RVA = 0x44247c;
    const uint32_t WEATHER_GATE_RVA = 0x41dbf9;
    const uint32_t REGION_SKY = 0x50;
    const uint32_t SKY_PRESENT_DAY_GROUP = 0x00;
    const uint32_t SKY_DAY_GROUP_COUNT = 0x20;
    // re/offsets/bridge-hot-path.md
    const uint32_t OBJMAINT_TABLE = 132;        // CObjectMaint.object_table (HashBase)
    const uint32_t HB_MASK = 4, HB_BUCKETS = 12, HB_SIZE = 16;
    const uint32_t N_NEXT = 4, N_ID = 8;        // HashBaseData
    const uint32_t P_CELL = 76, P_QUAT = 80, P_ORIGIN = 132, P_SCALE = 276; // CPhysicsObj
    const uint32_t P_CELL_LINK = 144;           // CPhysicsObj.cell, re/offsets/struct-layouts.md
    const uint32_t P_STATE = 168;               // CPhysicsObj.state (PhysicsState bitmask)
    // re/chorizite/enums.md PhysicsState. EDGE_SLIDE marks a MOVER (creature / player /
    // projectile -- it slides along walls while moving); STATIC world fixtures never have it.
    // ETHEREAL = pass-through. Verified live: Lifestone 0x410 and BSP walls 0x10008 lack
    // EDGE_SLIDE; player 0x400408 and creatures 0x600418 (incl. landblock-placed NPCs) have it.
    const uint32_t PS_EDGE_SLIDE = 0x400000, PS_ETHEREAL = 0x4;
    // Draw suppression: the object-level PhysicsState bits live in draw_suppression.h
    // (AcIsDrawSuppressed). The per-part draw_state sits at CPhysicsPart+28
    // (re/offsets/objdesc-character-customization.md); PartDrawState NODRAW_DS = 1
    // (re/chorizite/physics-objects.md). See AC_OBJ_NODRAW.
    const uint32_t PART_DRAW_STATE = 28, PART_NODRAW_DS = 1;
    // CPhysicsPart+204 curTranslucency (same live-confirmed layout): the value a
    // TransparentPart hook ramps before the part is parked at NODRAW_DS. See
    // AcTranslucencyFrame.
    const uint32_t PART_CUR_TRANSLUCENCY = 204;
    // CPhysicsObj+184 translucencyOriginal (re/offsets/struct-layouts.md): the weenie's steady
    // translucency, which the near-camera self-fade does not touch. Live-verified 2026-10-24
    // (issue #3462): a wielded Hollow Bow reads 0.5 here, at +180 (translucency) and on every
    // part's curTranslucency; the player and an opaque sword read 0.
    const uint32_t P_TRANSLUCENCY_ORIGINAL = 184;
    // Door detection (static-verified 2026-07-06 by on-disk decode, same method as
    // re/offsets/object-selection-use.md): ACCWeenieObject::InqCollisionProfile (RVA
    // 0x18D910) passes bit 12 of the weenie bitfield @ +0x100 to ObjCollisionProfile::
    // SetDoor (0x11C4B0) -- so the client itself defines "door" as ObjectDescriptionFlag
    // DOOR (0x1000) on the WeenieDesc bitfield. Same field: Openable=0x1 (SetOpenable
    // 0x18CAD0), Stuck=0x4 (SetStuck 0x18CB00), Attackable=0x10 (fed to SetAttackable).
    // Chain: CPhysicsObj+300 -> weenie_obj (ACCWeenieObject*, cvdump struct-layouts.md).
    // Live-probed 2026-07-06 (frida GetObjectA + GetWeenieObject agree with +300):
    // Holtburg doors read 0x1014 (DOOR|ATTACKABLE|STUCK), a chest 0x15, the player 0x1C.
    // (weenie+0xA4, the value InqCollisionProfile stores as the profile id, is the
    // weenie CLASS id -- doors 0x19C=412 -- NOT the instance iid; don't gate on it.)
    const uint32_t P_WEENIE = 300;
    // Child attachments (v95, issue #1504). CPhysicsObj.parent @ +64 and .children @ +68
    // (re/offsets/struct-layouts.md). CHILDLIST (36 bytes, PDB-derived, see the same note):
    //   +0  uint16 num_objects
    //   +4  SArray<CPhysicsObj*> objects      {data @+4,  sizeOf @+8}
    //   +12 SArray<Frame>        frames       {data @+12, sizeOf @+16}
    //   +20 SArray<uint32>       part_numbers {data @+20}
    //   +28 SArray<uint32>       location_ids {data @+28}
    // Frame (64 bytes): qw,qx,qy,qz @+0..+12, m_fl2gv[9] @+16, m_fOrigin @+52.
    // CPhysicsObj::UpdateChild (0x513850) composes parts[part].pos.frame * frames[i] (the
    // object frame when part >= num_parts), with no scale term.
    const uint32_t P_PARENT = 64, P_CHILDREN = 68;
    const uint32_t CL_NUM_OBJECTS = 0, CL_OBJECTS = 4, CL_FRAMES = 12, CL_PART_NUMBERS = 20, CL_LOCATION_IDS = 28;
    const uint32_t FRAME_SIZE = 64, FRAME_QW = 0, FRAME_QX = 4, FRAME_QY = 8, FRAME_QZ = 12, FRAME_ORIGIN = 52;
    const uint32_t MAX_CHILDREN_PER_OBJ = 32; // sanity bound (a creature wields a handful)
    const uint32_t WEENIE_BITFIELD = 0x100;
    const uint32_t PWD_DOOR = 0x1000;
    // v168 landmarks (ADR 0058): BF_STUCK, BF_BOOK and BF_LIFESTONE from the same bitfield (ac_enums.h BF_*),
    // ITEM_TYPE TYPE_PORTAL / TYPE_CONTAINER, and USEABLE_REMOTE in _useability's low (source) word.
    const uint32_t PWD_STUCK = 0x4, PWD_BOOK = 0x100, PWD_LIFESTONE = 0x4000;
    // v171: BF_VENDOR, the world map's seen vendors.
    const uint32_t PWD_VENDOR = 0x200;
    const uint32_t ITEM_TYPE_PORTAL = 0x10000, ITEM_TYPE_CONTAINER = 0x200;
    const uint32_t USEABLE_REMOTE = 0x20;
    // Model id chain: CPhysicsObj.part_array -> CPartArray.setup -> CSetup(DBObj).m_DID
    // (offsets from acclient.pdb via cvdump; verified live, see re/offsets/).
    const uint32_t P_PARTARRAY = 16, PA_SETUP = 84, PA_LIGHTS = 112, SETUP_DID = 40;
    const uint32_t P_UPDATE_TIME = 0xD8; // See re/wire/object-update.md for the object clock.
    const uint32_t P_TARGET_MANAGER = 0x124, TARGET_LAST_CHECK_TIME = 0x10; // re/wire/physics-shadow-observations.md
    // Part (mesh) swaps from the applied ObjDesc (equipped armor + chargen body
    // variants). Live-confirmed 2026-07-02 (re/offsets/objdesc-character-customization.md):
    //   CPartArray+88 num_parts, +92 parts (CPhysicsPart**)
    //   CPhysicsPart+20 deg_level, +32 gfxobj (CGfxObj** per-degrade array)
    //   CGfxObj+40 m_DID (DBObj header); CSetup+56 num_parts, +60 parts (default DID array)
    // A slot whose applied CGfxObj DID differs from the CSetup default carries an
    // applied AnimPartChange; publish it as an AcPartSwap. Which slot of the per-degrade
    // array is the applied one is part_identity.h's (#4601): never the current degrade
    // level's, which is the client's distance LOD.
    const uint32_t PA_NUM_PARTS = 88, PA_PARTS = 92;
    const uint32_t GFXOBJ_DID = 40;
    const uint32_t SETUP_NUM_PARTS = 56, SETUP_PARTS = 60;
    const uint32_t MAX_PARTS_PER_OBJ = 128; // sanity bound (humanoids have 34)
    // Composed texture state (live-verified 2026-07-02, ac_texdiff_probe.py): the applied
    // ObjDesc TextureChanges are readable off the walk -- no hook re-fire needed, which
    // closes the pre-inject capture hole (objects in view before injection never re-call
    // SetTextureMap; their clothing/sign textures were invisible to UE).
    //   CGfxObj+52  = num_surfaces   +56 = default CSurface** (dat-loaded, per degrade obj)
    //   CPhysicsPart+196 = composed CSurface** (runtime clones when customized)
    //   CSurface+104 = current SurfaceTexture DID (0x05......)
    // A composed texture differing from the gfx default at the same index IS an applied
    // TextureChange {old = default, new = composed}; published as a synthesized
    // AcTextureOverride (old_tex = the dat OrigTextureId, exactly the key UE maps slots by).
    const uint32_t GFXOBJ_NUM_SURFACES = 52, GFXOBJ_SURFACES = 56;
    const uint32_t PART_SURFACES = 196, SURFACE_TEX_DID = 104;
    const uint32_t MAX_SURFACES_PER_PART = 64; // sanity bound (body parts have 1-4)
    // Composed palette shifts (live-confirmed 2026-07-02, ac_palette_probe.py): the applied
    // ObjDesc SubPalettes (skin/hair/dye recolors) sit on a per-character Palette CLONE:
    //   CPhysicsPart+216 = shiftPal (Palette*, null when the part is unrecolored)
    //   Palette+40 = m_DID (clone KEEPS the base 0x04 DID), +56 = num_colors, +64 = ARGB*
    // The bridge publishes each distinct clone's full composed color list (deduped by
    // pointer per frame) plus (object, part) -> palette references; the UE side uses the
    // colors directly as the LUT for palette-indexed textures.
    const uint32_t PART_SHIFTPAL = 216;
    const uint32_t PALETTE_DID = 40, PALETTE_NUM_COLORS = 56, PALETTE_COLORS = 64;
    // Current placement frame id: CPartArray.sequence (inline @ +8) . placement_frame_id (+0x40).
    // CSequence::SetPlacementFrame (0x5255B0) stores AnimFrame* @ this+0x3C and the id @ this+0x40;
    // CPartArray::SetPlacementFrame (0x519F00) passes the looked-up id (or 0 on a miss). The client
    // poses parts with THIS placement relative to the object frame (ground loot 101=Resting, wielded
    // items their wield frame), so UE must pick the mesh variant baked for it.
    const uint32_t PA_SEQ_PLACEMENT_ID = 8 + 0x40;
    // Authoritative rendered animation cursor (v39), live-verified with
    // re/tools/frida/sequence_probe.js. CPartArray embeds CSequence at +8:
    // first_cyclic@+0x0C, frame_number(double)@+0x30, curr_anim@+0x38.
    // AnimSequenceNode: animation@+0x0C, framerate@+0x10, low/high@+0x14/+0x18.
    // CAnimation (DBObj): m_DID@+0x28, num_frames@+0x48.
    const uint32_t PA_SEQUENCE = 8;
    const uint32_t SEQ_FIRST_CYCLIC = 0x0C, SEQ_FRAME_NUMBER = 0x30, SEQ_CURR_ANIM = 0x38;
    const uint32_t NODE_ANIMATION = 0x0C, NODE_FRAMERATE = 0x10;
    const uint32_t NODE_LOW_FRAME = 0x14, NODE_HIGH_FRAME = 0x18;
    const uint32_t ANIMATION_DID = 0x28, ANIMATION_NUM_FRAMES = 0x48;
    // Motion state for animation (anim_state). CPhysicsObj.movement_manager -> CMotionInterp
    // -> INTERPRETED motion state. The Chorizite MovementManager getter addresses are
    // mid-instruction in our build, so we read the embedded state DIRECTLY at offsets found
    // live (re/tools/frida/ac_motion_probe.py + motion_sample; see bridge-hot-path.md):
    //   CPhysicsObj +196 -> movement_manager;  MovementManager +0 -> motion_interpreter (no vptr)
    //   CMotionInterp: physics_obj@+8 (==this, validation),
    //   interpreted_state.current_style@+72, interpreted_state.forward_command@+76.
    // We read INTERPRETED (not raw @ +28/+32): the raw forward_command is WalkForward for BOTH
    // walking AND running (run = WalkForward + higher speed), so it can't tell them apart;
    // the interpreted command resolves walk->WalkForward, run->RunForward (verified live, real
    // client). anim_state = MotionTable cycle key (style<<16 | cmd&0xFFFFF), matching export-skel.
    const uint32_t P_MOVEMENT_MGR = 196, MM_MINTERP = 0, MI_PHYSOBJ = 8;
    const uint32_t MI_STYLE = 72, MI_FORWARD = 76, MI_FWD_SPEED = 80; // interpreted_state.forward_speed
    // interpreted_state continues past forward_speed (field order per re/chorizite/movement.md
    // InterpretedMotionState: ..., sidestep_command, sidestep_speed, turn_command, turn_speed,
    // actions LList). +84/+88/+92/+96 LIVE-VERIFIED 2026-07-03 (ac_motion_probe vs driven
    // input; evidence in re/offsets/bridge-hot-path.md) -- commands pulse 0x6500000F/0x0D
    // while active, speeds are persistent magnitudes (see the gate at the read site below).
    const uint32_t MI_SIDE_CMD = 84, MI_SIDE_SPEED = 88, MI_TURN_CMD = 92, MI_TURN_SPEED = 96;
    // Player inventory (v22). Static-decoded 2026-07-09 from the on-disk exe (same
    // no-ASLR 2015 build the bridge injects; re/offsets/inventory-wield.md carries the
    // decoded accessor bodies). Chain: player CPhysicsObj+300 -> ACCWeenieObject;
    // weenie+0x50 -> CObjectInventory (also in CObjectMaint+460 object_inventory_table,
    // intrusive LongHashData keyed by the OWNER's iid):
    //   _itemsList (IDList)     @+0x0C: head @+0x10, count @+0x1C; node {iid@0, next@+8}
    //   _containersList (IDList)@+0x24: head @+0x28, count @+0x34; same node
    //   _invPlacement           @+0x3C: head @+0x40; node {iid@+4, loc@+8, prio@+0xC, next@+0x10}
    //     (the WIELDED set: loc is the INVENTORY_LOC mask -- gmPaperDollUI's source)
    // Weenie fields (ACCWeenieObject, from InqType/IsContainer/InqCollisionProfile decode):
    //   pwd.m_itemType @+0xD0 (ITEM_TYPE mask), container/wielder iids @+0xB4/+0xB8,
    //   items/containers capacities @+0xC8/+0xCC (counts, not iids),
    //   objInventory @+0x50, LongHashData id @+8.
    // Weenie lookup: CObjectMaint+180 weenie_object_table (LongHash<CWeenieObject>):
    //   mask @table+4, shift @table+8, buckets @table+12;
    //   bucket = ((iid >> shift) ^ iid) & mask; node {next@+4, id@+8} == the weenie.
    //   (decoded from CObjectMaint::GetWeenieObject RVA 0x1088E0)
    const uint32_t WEENIE_OBJINV    = 0x50;
    const uint32_t WEENIE_WCID      = 0xA4;
    const uint32_t WEENIE_ICON      = 0xA8;
    const uint32_t WEENIE_ICON_OVERLAY = 0xAC;
    const uint32_t WEENIE_ICON_UNDERLAY = 0xB0;
    const uint32_t WEENIE_CONTAINER = 0xB4;
    const uint32_t WEENIE_WIELDER   = 0xB8;
    const uint32_t WEENIE_PRIORITY  = 0xBC;  // v140: PublicWeenieDesc._priority, just before _valid_locations (#2914)
    const uint32_t WEENIE_VALID_LOCS = 0xC0;
    const uint32_t WEENIE_LOCATION  = 0xC4;
    const uint32_t WEENIE_ITEMS_CAP = 0xC8;
    const uint32_t WEENIE_CONTAINERS_CAP = 0xCC;
    const uint32_t WEENIE_ITEMTYPE  = 0xD0;
    const uint32_t ITEM_TYPE_CREATURE = 0x10;
    const uint32_t WEENIE_VALUE     = 0xD4;
    const uint32_t WEENIE_USEABILITY = 0xD8;
    const uint32_t WEENIE_UI_EFFECTS = 0xE4;
    const uint32_t WEENIE_AMMO_TYPE = 0xE8;  // v164: PublicWeenieDesc._ammoType (1 arrows, 2 quarrels, 4 atlatl darts; #4641)
    const uint32_t WEENIE_COMBAT_USE = 0xEC; // retail toolbar HandleSelectionChanged, re/wire/ui-toolbar.md
    // PublicWeenieDesc _structure / _maxStructure (a salvage bag's units, a kit's uses left).
    const uint32_t WEENIE_STRUCTURE = 0xF0;
    const uint32_t WEENIE_MAX_STRUCTURE = 0xF4;
    const uint32_t WEENIE_COOLDOWN_ID = 0x134;  // v135: PublicWeenieDesc._cooldown_id (#2679)
    const uint32_t WEENIE_STACK_SIZE = 0xF8;
    const uint32_t WEENIE_MAX_STACK_SIZE = 0xFC;
    const uint32_t WEENIE_BURDEN    = 0x10C;
    const uint32_t WEENIE_HOUSE_OWNER_IID = 0x114;
    const uint32_t WEENIE_HOOK_TYPE = 0x120;
    const uint32_t WEENIE_HOOK_ITEM_TYPES = 0x124;
    const uint32_t WEENIE_MATERIAL  = 0x12C;
    const uint32_t WEENIE_WORKMANSHIP = 0x130;
    const uint32_t WEENIE_PET_OWNER = 0x140; // re/offsets/object-selection-use.md
    const uint32_t INV_ITEMS_HEAD   = 0x10, INV_ITEMS_COUNT = 0x1C;
    const uint32_t INV_CONT_HEAD    = 0x28, INV_CONT_COUNT  = 0x34;
    const uint32_t INV_PLACE_HEAD   = 0x40;
    const uint32_t IDNODE_ID = 0, IDNODE_NEXT = 8;
    const uint32_t PLC_IID = 4, PLC_LOC = 8, PLC_PRIORITY = 0xC, PLC_NEXT = 0x10;
    const uint32_t OBJMAINT_WEENIE_TABLE = 180;
    const uint32_t WT_MASK = 4, WT_SHIFT = 8, WT_BUCKETS = 12;
    const uint32_t INV_LIST_GUARD = 512; // per-list walk bound (packs hold ~100 items)
    const uint32_t GETOBJECTNAME_RVA_V41 = 0x18F510;
    const uint32_t WEENIE_QUALITIES = 0x14C;
    const uint32_t QUALITIES_BASE = 0x38;
    const uint32_t INQ_ATTRIBUTE_RVA = 0x192700;
    const uint32_t INQ_INT_RVA = 0x190C20;
    const uint32_t STYPE_INT_ENCUMB_VAL = 5;
    const uint32_t STYPE_INT_RARE_ID = 17;
    const uint32_t STYPE_INT_AUGMENTATION_BURDEN = 0xE6;
    const uint32_t STYPE_INT_HERITAGE_GROUP = 0xBC;      // 188, re/offsets/inventory-wield.md
    const uint32_t STYPE_INT_AETHERIA_BITFIELD = 0x142;  // 322
    const uint32_t STYPE_ATTRIBUTE_STRENGTH = 1;

    // Local player: CPlayerSystem+488 -> playerID (the LOCAL player's object id).
    // re/offsets/globals.md, bridge-hot-path.md. The 0x5xxxxxxx GUID range is *all*
    // players, so we must resolve the local id rather than guess "last in range".
    const uint32_t CPLAYERSYSTEM_RVA = 0x47119c, PLAYERSYS_PLAYERID = 488;
    // Retail gmMapUI::Update truth seam (ADR 0026 P0/P3). IsOutside decides
    // marker validity; InqPlayerCoords supplies the exact values shown by retail.
    const uint32_t IS_OUTSIDE_RVA = 0x15e5c0;
    const uint32_t INQ_PLAYER_COORDS_RVA = 0x160e00;

    // External-container approach intent (ADR 0017 P4a). Committed-open state
    // comes from the gmExternalContainerUI::RecvNotice_SetGroundObject hook.
    const uint32_t CLIENTUISYSTEM_RVA = 0x471354;
    const uint32_t CLIENTUI_APPROACH_GROUND_OBJECT = 0x18;
    const uint32_t CLIENTUI_REQUESTED_GROUND_OBJECT = 0x1C;

    // SmartBox (the client hub) -- camera read source. Global pointer @ RVA 0x43DA58.
    // Layout (re/offsets/client-functions.md): viewer(Position)@+8 -> cell@+12,
    // quat(w,x,y,z)@+16, origin@+68; m_fGameFOV(horizontal rad)@+192; validation
    // anchors m_pObjMaint@+172 and player@+248.
    const uint32_t SMARTBOX_RVA      = 0x43da58;
    const uint32_t PLAYER_OBJECT_RVA = 0x444d68;
    const uint32_t SB_VIEWER_CELL = 12, SB_VIEWER_QUAT = 16, SB_VIEWER_ORIGIN = 68;
    const uint32_t SB_OBJMAINT = 172, SB_FOV = 192, SB_PLAYER = 248;

    // ACCWeenieObject::GetObjectName (the selection channel's display name and
    // AcBridge_ReadWeenieName; re/offsets/ui-semantic-events.md).
    const uint32_t GETOBJECTNAME_RVA = 0x18F510;
    typedef char*(__thiscall* GetObjNameFn)(void* self, uint32_t nameType, int i);

    inline uint32_t U32(uintptr_t a) { return *reinterpret_cast<uint32_t*>(a); }
    inline uint8_t  U8(uintptr_t a)  { return *reinterpret_cast<uint8_t*>(a); }
    inline uint16_t U16(uintptr_t a) { return *reinterpret_cast<uint16_t*>(a); }
    inline float    F32(uintptr_t a) { return *reinterpret_cast<float*>(a); }

    // object_walk_environment.cpp
    bool GatherCamera(uintptr_t base, AcCamera* out);
    uint32_t GatherObjectTextureDetail(uintptr_t base);
    void GatherLighting(uintptr_t base, AcLighting* out);
    AcOriginalViewEntityFog GatherOriginalViewEntityFog(uintptr_t base);
    void GatherWeather(uintptr_t base, AcWeather* out);
    void GatherSky(uintptr_t base, AcSky* out, AcOriginalViewSky& background,
        AcOriginalViewSkyParticleFrame& particles);

    // object_walk_inventory.cpp (the weenie lookup and node metadata are shared with
    // the external-container and vendor read models, and the API reads).
    struct InventoryContainerTodo {
        uint32_t iid;
        uintptr_t weenie;
        uint32_t depth;
    };
    extern AcInventorySnapshot g_inventoryV41Scratch;
    uintptr_t WeenieLookup(uintptr_t objMaint, uint32_t iid);
    void InventoryCopyMetadata(uintptr_t base, uintptr_t weenie, AcInventoryNode* out);
    uint32_t UpdateInventoryPlayerEpoch(uint32_t playerIid);
    int GatherInventory(uintptr_t base, uint32_t playerIid, uint32_t* outFlags);
    void PublishInventory(AcBridgeShared* shared, uint32_t playerIid,
                          uint32_t count, uint32_t flags);
    int GatherInventoryV41(uintptr_t base, uint32_t playerIid, uint32_t playerEpoch,
                           uint64_t observedFrame);
    void PublishInventoryV41(AcBridgeShared* shared);

    // object_walk_map_player.cpp
    void GatherMapPlayer(AcBridgeShared* shared, uintptr_t base, uint32_t playerIid,
                         uint32_t playerEpoch, uint64_t observedFrame,
                         AcMapPlayerSnapshot* out);
    void PublishMapPlayer(AcBridgeShared* shared, const AcMapPlayerSnapshot* snapshot);

    // object_walk_external.cpp
    int GatherExternalV43(uintptr_t base, uint32_t playerIid, uint32_t playerEpoch,
                          uint64_t observedFrame);
    void PublishExternalV43(AcBridgeShared* shared);

    // object_walk_vendor.cpp
    int GatherVendorV44(uintptr_t base, uint32_t playerIid,
                        uint32_t playerEpoch, uint64_t observedFrame,
                        bool inventoryCoherent);
    void PublishVendorV44(AcBridgeShared* shared);

    // object_walk_vitals.cpp
    int GatherVitals(uintptr_t base, uint32_t playerIid, AcVitals* out);
    void PublishVitals(AcBridgeShared* shared, const AcVitals* v);

    // object_walk_selection.cpp
    int GatherSelection(uintptr_t base, uint32_t playerIid, AcSelection* out, AcSelectionUse& use,
                        AcSelectionMana& mana);
    void PublishSelection(AcBridgeShared* shared, const AcSelection* s, const AcSelectionUse& use,
                          const AcSelectionMana& mana);
}
