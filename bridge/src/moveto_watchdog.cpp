// moveto_watchdog.cpp -- v151 (#3449): the local player's move-to (re/offsets/move-to.md). A use, a pick-up or a
// melee approach makes the server send a MoveToObject, and the client's MoveToManager walks the player toward the
// target in a straight line. Its progress check counts the frames that make no progress but never acts on them, and
// the server's move carries no fail distance, so a move-to blocked by a wall or a closed door ran in place until the
// player pressed a key. Between frames the bridge reads the MoveToManager, cancels a move-to that has made no
// progress for AC_PLAYER_MOVE_TO_STALL_MS while the player stood in place through CPhysicsObj::cancel_moveto (what
// a movement key reaches through CMotionInterp::DoMotion), and publishes the move-to in flight and how the last one
// ended.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "moveto_watchdog.h"
#include "moveto_watchdog_policy.h"

// VAs - 0x400000 (re/offsets/move-to.md; offsets live-verified with re/tools/frida/moveto_cancel_probe.js).
static const uint32_t PLAYER_OBJECT_RVA = 0x444D68u;   // CPhysicsObj* of the local player (null out of world)
static const uint32_t TIMER_CUR_TIME_RVA = 0x4379A8u;  // Timer::cur_time (double seconds)
static const uint32_t PHYSICS_MOVEMENT_MANAGER = 0xC4u; // CPhysicsObj.movement_manager
static const uint32_t PHYSICS_POSITION_CELL = 0x4Cu;    // CPhysicsObj.m_position.objcell_id
static const uint32_t PHYSICS_POSITION_ORIGIN = 0x84u;  // CPhysicsObj.m_position.frame origin (landblock-local x y z)
static const uint32_t MOVEMENT_MOVE_TO_MANAGER = 0x04u; // MovementManager.moveto_manager
// MoveToManager.
static const uint32_t MOVE_TO_MOVEMENT_TYPE = 0x000u;
static const uint32_t MOVE_TO_PREVIOUS_DISTANCE_TIME = 0x110u; // double
static const uint32_t MOVE_TO_FAIL_PROGRESS_COUNT = 0x128u;
static const uint32_t MOVE_TO_SOUGHT_OBJECT = 0x12Cu;
static const uint32_t MOVE_TO_PENDING_HEAD = 0x14Cu;     // DLList<MovementNode> head: {next, prev, type, heading}
static const uint32_t MOVE_TO_PHYSICS_OBJECT = 0x154u;   // == the player (the layout check)
static const uint32_t PENDING_NODE_TYPE = 0x08u;
// CPhysicsObj::cancel_moveto(): thiscall, no arguments; MovementManager::CancelMoveTo(0x36) when it has one.
static const uint32_t CANCEL_MOVE_TO_RVA = 0x110CC0u;
static const uint8_t CANCEL_MOVE_TO_PROLOGUE[] = { 0x8B, 0x89, 0xC4, 0x00, 0x00, 0x00, 0x85, 0xC9, 0x74, 0x07,
                                                   0x6A, 0x36 };

using CancelMoveToFn = void (__thiscall*)(void* physicsObject);

static AcBridgeShared* g_shared = nullptr;
static uintptr_t g_base = 0u;
static bool g_cancel_ok = false;
static AcPlayerMoveTo g_last{};
static bool g_published = false;
static AcMoveToStill g_still{};

static uint32_t BridgeEpoch() {
    return g_shared ? g_shared->inventory_extension.header.bridge_epoch : 0u;
}

// POD reads only; the caller guards them.
static uintptr_t ReadPlayer(AcMoveToObservation& outObservation) {
    const uintptr_t player = *reinterpret_cast<const uint32_t*>(g_base + PLAYER_OBJECT_RVA);
    if (!player) {
        outObservation.bPlayerAbsent = true;
        return 0u;
    }
    const uintptr_t movement = *reinterpret_cast<const uint32_t*>(player + PHYSICS_MOVEMENT_MANAGER);
    const uintptr_t moveTo = movement ? *reinterpret_cast<const uint32_t*>(movement + MOVEMENT_MOVE_TO_MANAGER) : 0u;
    if (!moveTo || *reinterpret_cast<const uint32_t*>(moveTo + MOVE_TO_PHYSICS_OBJECT) != player) {
        return 0u;
    }
    outObservation.bValid = true;
    outObservation.MovementType = *reinterpret_cast<const uint32_t*>(moveTo + MOVE_TO_MOVEMENT_TYPE);
    if (outObservation.MovementType == 0u) {
        return player;
    }
    outObservation.ObjectId = *reinterpret_cast<const uint32_t*>(moveTo + MOVE_TO_SOUGHT_OBJECT);
    outObservation.FailProgressCount = *reinterpret_cast<const uint32_t*>(moveTo + MOVE_TO_FAIL_PROGRESS_COUNT);
    const uintptr_t head = *reinterpret_cast<const uint32_t*>(moveTo + MOVE_TO_PENDING_HEAD);
    outObservation.NodeType = head ? *reinterpret_cast<const uint32_t*>(head + PENDING_NODE_TYPE) : 0u;
    const double now = *reinterpret_cast<const double*>(g_base + TIMER_CUR_TIME_RVA);
    outObservation.StalledSeconds = now - *reinterpret_cast<const double*>(moveTo + MOVE_TO_PREVIOUS_DISTANCE_TIME);
    float origin[3] = {};
    memcpy(origin, reinterpret_cast<const void*>(player + PHYSICS_POSITION_ORIGIN), sizeof(origin));
    outObservation.StillSeconds = AcMoveTo_UpdateStill(
        g_still, true, *reinterpret_cast<const uint32_t*>(player + PHYSICS_POSITION_CELL), origin, now);
    return player;
}

static void Publish(const AcPlayerMoveTo& value) {
    AcPlayerMoveTo& channel = g_shared->player_move_to;
    if (g_published && memcmp(reinterpret_cast<const uint8_t*>(&value) + 4,
                              reinterpret_cast<const uint8_t*>(&g_last) + 4, sizeof(value) - 4) == 0) {
        return;
    }
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&channel.seq));
    _ReadWriteBarrier();
    memcpy(reinterpret_cast<uint8_t*>(&channel) + 4, reinterpret_cast<const uint8_t*>(&value) + 4,
           sizeof(channel) - 4);
    _ReadWriteBarrier();
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&channel.seq));
    g_last = value;
    g_published = true;
}

void AcBridge_MoveToInitialize(AcBridgeShared* shared) {
    g_shared = shared;
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    g_last = AcPlayerMoveTo{};
    g_published = false;
    g_still = AcMoveToStill{};
    g_cancel_ok = false;
    if (g_base) {
        __try {
            g_cancel_ok = memcmp(reinterpret_cast<const void*>(g_base + CANCEL_MOVE_TO_RVA), CANCEL_MOVE_TO_PROLOGUE,
                                 sizeof(CANCEL_MOVE_TO_PROLOGUE)) == 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_cancel_ok = false;
        }
    }
}

void AcBridge_MoveToShutdown() {
    g_shared = nullptr;
}

void AcBridge_TickMoveTo(AcBridgeShared* shared) {
    if (!shared || shared != g_shared || !g_base) {
        return;
    }
    AcMoveToObservation observation{};
    bool bCancelled = false;
    __try {
        const uintptr_t player = ReadPlayer(observation);
        if (player && g_cancel_ok && AcMoveTo_ShouldCancel(observation)) {
            reinterpret_cast<CancelMoveToFn>(g_base + CANCEL_MOVE_TO_RVA)(reinterpret_cast<void*>(player));
            bCancelled = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        observation = AcMoveToObservation{};
    }
    if (!observation.bValid || observation.MovementType == 0u || bCancelled) {
        g_still.bAnchored = false;  // the next move-to measures its own stillness from its start
    }
    AcPlayerMoveTo value = AcMoveTo_Advance(g_last, observation, bCancelled);
    value.schema = AC_PLAYER_MOVE_TO_SCHEMA;
    value.bridge_epoch = BridgeEpoch();
    Publish(value);
}
