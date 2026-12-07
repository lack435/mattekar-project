// world_name_query.cpp -- the v115 world-name query (world tooltip WT-2, #2199).
//
// UE's world tooltip names the object under the pointer. The radar, inventory and selection carry
// names for only some objects, so UE asks for the rest here, one iid at a time. The answer is the
// client's own name, the one retail's tooltip shows:
//
//   ACCWeenieObject::GetObjectName  RVA 0x18F510  thiscall char*(NameType, int)
//
// called with (NAME_APPROPRIATE = 2, 0) on the weenie looked up in CObjectMaint's weenie table
// (AcBridge_ReadWeenieName). The bridge already calls it with (0, 0) for the selection and the
// inventory; NameType 2 was live-proven by re/tools/frida/world_name_probe.js for a corpse, a
// ground item, a ground stack, a chest, a door, an NPC and the player. Before the first call the
// function's prologue is compared with the probe's bytes; a mismatch turns the query off
// (UNAVAILABLE), and so does any fault (FAULTED, then UNAVAILABLE), so a wrong address is never
// called twice.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>

#include "object_walk.h"
#include "world_name_channel.h"
#include "world_name_query.h"

static const uint32_t WORLD_NAME_GET_OBJECT_NAME_RVA = 0x18F510; // ACCWeenieObject::GetObjectName
static const uint32_t WORLD_NAME_PLAYER_OBJ_RVA = 0x444D68;      // CPhysicsObj* player (null out of world)

namespace {
    enum WorldNameAvailability { WORLD_NAME_UNCHECKED, WORLD_NAME_ON, WORLD_NAME_OFF };
}

static WorldNameChannel g_worldNameChannel;
static WorldNameAvailability g_worldNameAvailability = WORLD_NAME_UNCHECKED;

static bool WorldNamePlayerInWorld(uintptr_t base) {
    __try { return *reinterpret_cast<void**>(base + WORLD_NAME_PLAYER_OBJ_RVA) != nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static bool WorldNamePrologueReadMatches(uintptr_t base) {
    uint8_t bytes[sizeof(AC_WORLD_NAME_PROLOGUE)] = {};
    __try {
        const uint8_t* code = reinterpret_cast<const uint8_t*>(base + WORLD_NAME_GET_OBJECT_NAME_RVA);
        for (size_t i = 0; i < sizeof(bytes); ++i) bytes[i] = code[i];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return AcBridge_WorldNamePrologueMatches(bytes, sizeof(bytes));
}

// Whether the query may call the client; the prologue is checked once, on the first request.
static bool WorldNameAvailable(uintptr_t base) {
    if (g_worldNameAvailability == WORLD_NAME_UNCHECKED) {
        g_worldNameAvailability = WorldNamePrologueReadMatches(base) ? WORLD_NAME_ON : WORLD_NAME_OFF;
    }
    return g_worldNameAvailability == WORLD_NAME_ON;
}

void AcBridge_ApplyWorldNameQuery(AcBridgeShared* shared) {
    if (!shared) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
    if (!base) return;

    const uint64_t request = static_cast<uint64_t>(_InterlockedCompareExchange64(
        reinterpret_cast<volatile __int64*>(&shared->world_name_request.iid), 0, 0));
    uint32_t seq = 0, iid = 0;
    if (!g_worldNameChannel.Consume(request, &seq, &iid)) return;

    uint32_t itemType = 0;
    char name[AC_WORLD_NAME_MAX] = {};
    const bool inWorld = WorldNamePlayerInWorld(base);
    uint32_t result = AcBridge_WorldNamePrecheck(iid, inWorld, inWorld && WorldNameAvailable(base));
    if (result == AC_WORLD_NAME_NONE) {
        const int read = AcBridge_ReadWeenieName(iid, AC_WORLD_NAME_TYPE_APPROPRIATE, &itemType,
                                                 name, AC_WORLD_NAME_MAX);
        if (read == AC_WEENIE_READ_FAULTED) {
            g_worldNameAvailability = WORLD_NAME_OFF;
            result = AC_WORLD_NAME_FAULTED;
        } else {
            result = AcBridge_WorldNameLookupResult(read == AC_WEENIE_READ_OK, name);
        }
    }
    if (result != AC_WORLD_NAME_NAMED) name[0] = 0;
    // v122 (#2290): the count beside the name, so UE can offer part of a ground stack.
    uint32_t stackSize = 0, maxStackSize = 0;
    // v152 (#3490): its icon beside it, so a drag of it off the ground shows it.
    uint32_t icon = 0, underlay = 0, overlay = 0;
    // v153 (#3516): its bitfield, so UE leaves a press on a stuck object (a portal, a chest) to the camera.
    uint32_t bitfield = 0;
    if (result == AC_WORLD_NAME_NAMED || result == AC_WORLD_NAME_UNKNOWN) {
        AcBridge_ReadWeenieStack(iid, &stackSize, &maxStackSize);
        AcBridge_ReadWeenieIcons(iid, &icon, &underlay, &overlay);
        AcBridge_ReadWeenieBitfield(iid, &bitfield);
    }

    // The icon first: once a reader sees the ack for this request, the art for it is already there.
    const uint32_t bridgeEpoch = shared->inventory_extension.header.bridge_epoch;
    AcWorldNameArt* art = &shared->world_name_art;
    AcBridge_WorldNameArtBegin(art);
    art->bridge_epoch = bridgeEpoch;
    art->request_seq = seq;
    art->iid = iid;
    art->icon_did = icon;
    art->underlay_icon_did = underlay;
    art->overlay_icon_did = overlay;
    art->weenie_bitfield = bitfield;
    AcBridge_WorldNameArtEnd(art);

    AcWorldNameAck* ack = &shared->world_name_ack;
    AcBridge_WorldNameAckBegin(ack);
    ack->bridge_epoch = bridgeEpoch;
    ack->request_seq = seq;
    ack->iid = iid;
    ack->result = result;
    ack->item_type = itemType;
    ack->stack_size = stackSize;
    ack->max_stack_size = maxStackSize;
    AcBridge_WorldNameCopy(name, ack->name, AC_WORLD_NAME_MAX);
    AcBridge_WorldNameAckEnd(ack);
}
