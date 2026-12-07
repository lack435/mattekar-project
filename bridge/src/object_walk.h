// object_walk.h -- read the client's world object table and publish it to shared
// memory. Called once per frame from the EndScene hook.
#pragma once
#include "ac_bridge_protocol.h"

// Walk CObjectMaint's object table and read the camera from SmartBox.viewer, then
// double-buffer publish the frame (objects + camera) into the shared region. Safe to
// call from the render thread; guarded against transient bad reads.
void AcBridge_PublishFrame(AcBridgeShared* shared);

// The client frame counter (AcFrameHeader::frame_index) as of the last PublishFrame.
// ADR 0025 P2: the sound context hooks read this at context-push time so each
// published sound event names the animation snapshot it belongs to. The sound path
// and PublishFrame both run on the render thread, so this is a same-thread read.
uint64_t AcBridge_CurrentFrameIndex();

// v129 (#2409): the objects the last PublishFrame gathered (id, flags, cell, origin, ...), for a hook
// that needs where things stood a frame ago (spell_hit_target.cpp). Client main thread only: the next
// walk overwrites them. Null with *outCount 0 before the first walk and after a faulted one.
const AcObject* AcBridge_LastGatheredObjects(uint32_t* outCount);

// v129: one object's live cell and cell-local origin, read from CObjectMaint's table now (not the
// last walk), for an object created since. False when it is not in the table or the read faults.
// Client main thread.
bool AcBridge_ReadObjectPosition(uint32_t iid, uint32_t* outCell, AcVec3* outOrigin);

// Resolve one live ACCWeenieObject by iid and copy its identity fields. Used by the
// appraisal hook to make each event self-contained even if selection changes before a
// reader consumes it. Returns false when the iid is not in CObjectMaint's weenie table.
// Any output pointer may be null; name is always NUL-terminated when name_cap > 0.
bool AcBridge_ReadWeenieIdentity(uint32_t iid, uint32_t* item_type,
                                 char* name, uint32_t name_cap);

// AcBridge_ReadWeenieName's outcome.
enum AcWeenieRead {
    AC_WEENIE_READ_OK = 0,        // the weenie exists; outputs filled (name may be empty)
    AC_WEENIE_READ_NO_WEENIE = 1, // the iid is not in CObjectMaint's weenie table
    AC_WEENIE_READ_FAULTED = 2,   // the lookup or the getter faulted (caught); outputs cleared
};

// Like AcBridge_ReadWeenieIdentity, with the GetObjectName NameType chosen by the caller (0 the
// singular, 1 the plural, 2 NAME_APPROPRIATE; re/offsets/ui-semantic-events.md) and a fault told
// apart from a missing weenie. Client main thread.
int AcBridge_ReadWeenieName(uint32_t iid, uint32_t name_type, uint32_t* item_type,
                            char* name, uint32_t name_cap);

// v122 (#2290): the weenie's stack count and its class's largest stack (PublicWeenieDesc
// _stackSize / _maxStackSize). False, with both 0, when the iid has no weenie or the read faults.
bool AcBridge_ReadWeenieStack(uint32_t iid, uint32_t* stack_size, uint32_t* max_stack_size);

// v152 (#3490): the weenie's icon, underlay and overlay DIDs. False, with all 0, when the iid has no
// weenie or the read faults.
bool AcBridge_ReadWeenieIcons(uint32_t iid, uint32_t* icon, uint32_t* underlay, uint32_t* overlay);

// v153 (#3516): the weenie's PublicWeenieDesc._bitfield. False, with 0, when the iid has no weenie or the
// read faults.
bool AcBridge_ReadWeenieBitfield(uint32_t iid, uint32_t* bitfield);

// v157 (#3832): the weenie's item and container capacity (PublicWeenieDesc _itemsCapacity /
// _containersCapacity), as retail's examine panel reads them for "Can hold up to ...". False, with
// both 0, when the iid has no weenie or the read faults.
bool AcBridge_ReadWeenieCapacity(uint32_t iid, int32_t* items, int32_t* containers);

// v164 (#4641): the weenie's valid locations and ammunition type (PublicWeenieDesc _valid_locations / _ammoType), as
// retail's examine panel reads them for its shield, range and ammunition lines. False, with both 0, when the iid has
// no weenie or the read faults.
bool AcBridge_ReadWeenieEquip(uint32_t iid, uint32_t* validLocations, int32_t* ammoType);

// #4641: ACCWeenieObject::IsHook, read as its predicate (a hook type and hook item types, re/offsets/housing.md).
// False when the iid has no weenie; a read that faults answers false and sets *faulted.
bool AcBridge_ReadWeenieIsHook(uint32_t iid, bool* faulted);
