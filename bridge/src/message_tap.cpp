// message_tap.cpp -- the raw game-message tap (ADR 0059 stage 0, #5023).
//
// Two leaf detours copy each complete game message into the message ring and call through;
// nothing the client does changes.
//   * PacketController::AddReceivedBlobToQueue (VA 0x542070, RVA 0x142070): thiscall(this;
//     NetBlob*), returns int. Indicator::SendBlobToQueue hands it every inbound blob once its
//     last fragment arrived. Recorded after the call, and only when it queued the blob (a
//     queue id outside 1..11, or a missing queue, is refused and never processed by retail).
//   * PacketController::SendBlob (VA 0x5417D0, RVA 0x1417D0): thiscall(this; NetBlob*, ushort
//     recipient), returns bool. Every outbound message goes through it. Recorded before the call.
// NetBlob is 80 bytes: buf_ +0x2C, bufSize_ +0x30, queueID_ +0x3E (AddReceivedBlobToQueue's own
// `mov ax,[esi+0x3e]` reads the queue id there before it indexes netQueues_).

#include "message_tap.h"
#include "client_module.h"
#include "diag_log.h"
#include "MinHook.h"
#include "ac_bridge_protocol.h"
#include "ac_message_ring.h"
#include "ac_physics_shadow_ring.h"
#include "object_walk_internal.h"
#include <cmath>

namespace {
    // 2015 retail acclient.exe (fixed base 0x400000). Bytes read from the shipped binary.
    const uint32_t ADD_RECEIVED_RVA = 0x142070;
    const uint32_t SEND_BLOB_RVA = 0x1417D0;
    const uint8_t ADD_RECEIVED_SIG[] = { 0x56, 0x8B, 0x74, 0x24, 0x08, 0x85, 0xF6, 0x57 };
    const uint8_t SEND_BLOB_SIG[] = { 0x53, 0x56, 0x8B, 0xF1, 0x8B, 0x4E, 0x6C, 0x8B };
    const uint32_t TIMER_CUR_TIME_RVA = 0x4379A8;  // Timer::cur_time, a double
    const uint32_t LAST_PHYSICS_TIME_RVA = 0x442BB0;
    const uint32_t WORLD_PHYSICS_INTERVAL_RVA = 0x442C08;
    const uint32_t WORLD_TICK_RVA = 0x10A420;
    const uint32_t OBJECT_TICK_RVA = 0x116810;
    const uint32_t STATIC_TICK_RVA = 0x1148F0;
    const uint32_t ENTER_WORLD_RVA = 0x116C70;
    const uint32_t SET_ACTIVE_RVA = 0x110710;
    const uint8_t WORLD_TICK_SIG[] = {0x83, 0xEC, 0x08, 0xDD, 0x05, 0xA8, 0x79, 0x83, 0x00};
    const uint8_t OBJECT_TICK_SIG[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC, 0x10};
    const uint8_t STATIC_TICK_SIG[] = {0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x90, 0x00, 0x00, 0x00};
    const uint8_t ENTER_WORLD_SIG[] = {0x83, 0xEC, 0x64, 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x40};
    const uint8_t SET_ACTIVE_SIG[] = {0x8B, 0x44, 0x24, 0x04, 0x85, 0xC0, 0x74, 0x45};
    const uint32_t OBJECT_TRANSIENT_STATE = 0xAC;
    const uint32_t OBJECT_ACTIVE = 0x80;

    const uint32_t BLOB_BUF = 0x2C;
    const uint32_t BLOB_BUF_SIZE = 0x30;
    const uint32_t BLOB_QUEUE_ID = 0x3E;

    HANDLE g_mapping = nullptr;
    AcMessageRingHeader* g_ring = nullptr;
    HANDLE g_physicsMapping = nullptr;
    AcMessageRingHeader* g_physicsRing = nullptr;
    CRITICAL_SECTION g_cs;
    bool g_csInit = false;

    typedef int(__fastcall* AddReceivedFn)(void* self, void* edx, void* blob);
    typedef bool(__fastcall* SendBlobFn)(void* self, void* edx, void* blob, uint16_t recipient);
    AddReceivedFn g_origAddReceived = nullptr;
    SendBlobFn g_origSendBlob = nullptr;
    using TickFn = void(__fastcall*)(void*, void*);
    using ObjectStateFn = int(__fastcall*)(void*, void*, int);
    TickFn g_origWorldTick = nullptr;
    TickFn g_origObjectTick = nullptr;
    TickFn g_origStaticTick = nullptr;
    ObjectStateFn g_origEnterWorld = nullptr;
    ObjectStateFn g_origSetActive = nullptr;
    // The retail simulation calls these on the same thread as publication.
    uint64_t g_worldTick = 0;
    uint32_t g_lastStartupRequest = 0;
    bool g_recordingTick = false;
    uintptr_t g_updateObject = 0;
    double* g_updateStart = nullptr;

    double ReadDouble(uintptr_t address) {
        return *reinterpret_cast<const double*>(address);
    }

    volatile LONG g_activeDepth = 0;
    volatile LONG g_lastThreadId = 0;
    volatile LONG g_foreignThreadSeen = 0;
    volatile LONG g_firstThreadId = 0;

    bool PrologueMatches(const uint8_t* at, const uint8_t* sig, size_t n) {
        __try {
            for (size_t i = 0; i < n; ++i) if (at[i] != sig[i]) return false;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    void EnterDetour() {
        InterlockedIncrement(&g_activeDepth);
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        InterlockedExchange(&g_lastThreadId, tid);
        const LONG first = InterlockedCompareExchange(&g_firstThreadId, tid, 0);
        if (first != 0 && first != tid) InterlockedExchange(&g_foreignThreadSeen, 1);
    }

    void LeaveDetour() { InterlockedDecrement(&g_activeDepth); }

    double ClientTime() {
        __try {
            return *reinterpret_cast<const double*>(
                reinterpret_cast<uintptr_t>(AcClientModule()) + TIMER_CUR_TIME_RVA);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return 0.0; }
    }

    // This client's creation time (FILETIME), the identity UE checks against the bridge writer it
    // mirrors (QueryWriterStartToken in AcBridgeSubsystem.cpp reads the same value).
    uint64_t ProcessStartToken() {
        FILETIME creation = {}, exitTime = {}, kernel = {}, user = {};
        if (!GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user)) return 0;
        return (static_cast<uint64_t>(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
    }

    bool MapRing(unsigned instance, SECURITY_ATTRIBUTES* security, DWORD writerPid,
                 const char* globalBase, const char* localBase, HANDLE& mapping,
                 AcMessageRingHeader*& header) {
        if (!header) {
            const char* bases[] = {globalBase, localBase};
            for (const char* base : bases) {
                char name[64];
                if (!AcBridge_InstanceName(name, sizeof(name), base, instance)) {
                    return false;
                }
                HANDLE candidate = CreateFileMappingA(INVALID_HANDLE_VALUE, security, PAGE_READWRITE,
                                                       0, AC_MESSAGE_RING_SECTION_BYTES, name);
                if (!candidate) {
                    continue;
                }
                void* view = MapViewOfFile(candidate, FILE_MAP_ALL_ACCESS, 0, 0, AC_MESSAGE_RING_SECTION_BYTES);
                if (!view) {
                    CloseHandle(candidate);
                    continue;
                }
                header = static_cast<AcMessageRingHeader*>(view);
                mapping = candidate;
                break;
            }
        }
        if (!header) {
            return false;
        }
        InterlockedExchange(reinterpret_cast<volatile LONG*>(&header->reserved[AC_PHYSICS_SHADOW_LEASE_WORD]), 0);
        InterlockedExchange(reinterpret_cast<volatile LONG*>(
            &header->reserved[AC_PHYSICS_SHADOW_STARTUP_REQUEST_WORD]), 0);
        g_lastStartupRequest = 0;
        AcMessageRing_WriterInit(header, writerPid, ProcessStartToken());
        return true;
    }

    bool HasPhysicsShadowLease() {
        if (!g_physicsRing || !g_ring) {
            return false;
        }
        const auto* lease = reinterpret_cast<const volatile uint32_t*>(
            &g_physicsRing->reserved[AC_PHYSICS_SHADOW_LEASE_WORD]);
        const uint32_t heartbeat = *lease;
        return heartbeat != 0 && GetTickCount() - heartbeat < AC_PHYSICS_SHADOW_LEASE_MS;
    }

    template <typename PayloadType>
    static void RecordTiming(uint8_t direction, double now, PayloadType& payload,
                             AcPhysicsShadowTimingStamp& stamp) {
        EnterCriticalSection(&g_cs);
        if (HasPhysicsShadowLease()) {
            stamp = {g_worldTick, g_ring->epoch, g_ring->records_committed};
            AcMessageRing_Write(g_physicsRing, reinterpret_cast<uint8_t*>(g_physicsRing + 1),
                                direction, 0, now, &payload, sizeof(payload));
        }
        LeaveCriticalSection(&g_cs);
    }

    static void RecordActivation(uintptr_t object, uint32_t flags) {
        using namespace ObjectWalkPrivate;
        AcPhysicsShadowActivation payload{};
        payload.object_id = U32(object + N_ID);
        payload.activation_flags = flags;
        if (!payload.object_id) {
            return;
        }
        payload.update_time = ReadDouble(object + P_UPDATE_TIME);
        const uintptr_t parts = U32(object + P_PARTARRAY);
        if (parts) {
            const uintptr_t sequence = parts + PA_SEQUENCE;
            const uintptr_t clip = U32(sequence + SEQ_CURR_ANIM);
            const uintptr_t animation = clip ? U32(clip + NODE_ANIMATION) : 0;
            if (animation) {
                const uint32_t id = U32(animation + ANIMATION_DID);
                const uint32_t frameCount = U32(animation + ANIMATION_NUM_FRAMES);
                const int32_t low = static_cast<int32_t>(U32(clip + NODE_LOW_FRAME));
                const int32_t high = static_cast<int32_t>(U32(clip + NODE_HIGH_FRAME));
                const double frame = ReadDouble(sequence + SEQ_FRAME_NUMBER);
                const float rate = F32(clip + NODE_FRAMERATE);
                if ((id >> 24) == 3 && low >= 0 && high >= low &&
                    static_cast<uint32_t>(high) < frameCount &&
                    std::isfinite(rate) && std::isfinite(frame) && frame >= low && frame < high + 1.0) {
                    payload.playback_frame = frame;
                    payload.playback_animation_id = id;
                    payload.playback_framerate = rate;
                    payload.playback_low_frame = low;
                    payload.playback_high_frame = high;
                    payload.playback_flags = AC_PLAYBACK_VALID;
                    if (U32(sequence + SEQ_FIRST_CYCLIC) == clip) {
                        payload.playback_flags |= AC_PLAYBACK_CYCLIC;
                    }
                }
            }
        }
        RecordTiming(AC_PHYSICS_SHADOW_ACTIVATION_RECORD, ClientTime(), payload, payload.stamp);
    }

    static void MarkTimingLoss() {
        EnterCriticalSection(&g_cs);
        if (HasPhysicsShadowLease()) {
            InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_physicsRing->records_dropped));
        }
        LeaveCriticalSection(&g_cs);
    }

    static void TryRecordActivation(uintptr_t object, uint32_t flags) {
        __try {
            RecordActivation(object, flags);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            MarkTimingLoss();
        }
    }

    static void __fastcall HookedWorldTick(void* self, void* edx) {
        EnterDetour();
        __try {
            // The simulation and publication run on the same writer thread,
            // which is parked before the mapping can be removed.
            const bool recording = HasPhysicsShadowLease();
            const auto base = reinterpret_cast<uintptr_t>(AcClientModule());
            double previous = 0.0;
            if (recording) {
                const double now = ClientTime();
                previous = ReadDouble(base + LAST_PHYSICS_TIME_RVA);
                const double delta = now - previous;
                g_recordingTick = delta >= ReadDouble(base + WORLD_PHYSICS_INTERVAL_RVA);
                if (g_recordingTick) {
                    ++g_worldTick;
                    AcPhysicsShadowTimingStamp stamp{};
                    RecordTiming(AC_PHYSICS_SHADOW_WORLD_TICK_RECORD, now, stamp, stamp);
                }
            }
            g_origWorldTick(self, edx);
            if (recording && g_recordingTick != (ReadDouble(base + LAST_PHYSICS_TIME_RVA) > previous)) {
                MarkTimingLoss();
            }
        } __finally {
            g_recordingTick = false;
            LeaveDetour();
        }
    }

    static void RecordObjectTick(TickFn original, void* self, void* edx, uint32_t flags) {
        using namespace ObjectWalkPrivate;
        EnterDetour();
        const uintptr_t object = reinterpret_cast<uintptr_t>(self);
        const uintptr_t previousObject = g_updateObject;
        double* const previousStart = g_updateStart;
        __try {
            if (!g_recordingTick) {
                original(self, edx);
                return;
            }
            AcPhysicsShadowObjectTick payload{};
            payload.object_id = U32(object + N_ID);
            payload.flags = flags;
            payload.previous_update_time = ReadDouble(object + P_UPDATE_TIME);
            const double now = ClientTime();
            g_updateObject = object;
            g_updateStart = &payload.previous_update_time;
            original(self, edx);
            if (payload.object_id) {
                RecordTiming(AC_PHYSICS_SHADOW_OBJECT_TICK_RECORD, now, payload, payload.stamp);
            }
        } __finally {
            g_updateObject = previousObject;
            g_updateStart = previousStart;
            LeaveDetour();
        }
    }

    static void __fastcall HookedObjectTick(void* self, void* edx) {
        RecordObjectTick(g_origObjectTick, self, edx, 0);
    }

    static void __fastcall HookedStaticTick(void* self, void* edx) {
        RecordObjectTick(g_origStaticTick, self, edx, AC_PHYSICS_SHADOW_TICK_STATIC);
    }

    static int __fastcall HookedEnterWorld(void* self, void* edx, int slide) {
        EnterDetour();
        int result = 0;
        __try {
            result = g_origEnterWorld(self, edx, slide);
            if (result && HasPhysicsShadowLease()) {
                TryRecordActivation(reinterpret_cast<uintptr_t>(self), AC_PHYSICS_SHADOW_ENTERED_WORLD);
            }
        } __finally {
            LeaveDetour();
        }
        return result;
    }

    static int __fastcall HookedSetActive(void* self, void* edx, int active) {
        EnterDetour();
        int result = 0;
        __try {
            const uintptr_t object = reinterpret_cast<uintptr_t>(self);
            const bool edge = active && HasPhysicsShadowLease() &&
                !(ObjectWalkPrivate::U32(object + OBJECT_TRANSIENT_STATE) & OBJECT_ACTIVE);
            result = g_origSetActive(self, edx, active);
            if (result && edge) {
                if (object == g_updateObject) {
                *g_updateStart = ReadDouble(object + ObjectWalkPrivate::P_UPDATE_TIME);
                }
                TryRecordActivation(object, 0);
            }
        } __finally {
            LeaveDetour();
        }
        return result;
    }

    // Copy the blob's bytes into the ring. A blob that faults to read is skipped.
    void Record(void* blob, uint8_t direction) {
        if (!blob || !g_csInit || !g_ring) return;
        const uint8_t* buf = nullptr;
        uint32_t size = 0;
        uint16_t queue = 0;
        __try {
            const uintptr_t base = reinterpret_cast<uintptr_t>(blob);
            buf = *reinterpret_cast<const uint8_t* const*>(base + BLOB_BUF);
            size = *reinterpret_cast<const uint32_t*>(base + BLOB_BUF_SIZE);
            queue = *reinterpret_cast<const uint16_t*>(base + BLOB_QUEUE_ID);
            if (AcMessageRing_IsRejectedPhysicsRecord(direction, queue, buf, size)) return;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
        if (size && !buf) return;
        const double now = ClientTime();
        // The ring pointer is read under the lock: the unmap clears it under the same lock.
        EnterCriticalSection(&g_cs);
        AcMessageRingHeader* ring = g_ring;
        __try {
            if (ring) {
                AcMessageRing_Write(ring, reinterpret_cast<uint8_t*>(ring + 1), direction, queue,
                                    now, buf, size);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // The blob's buffer faulted mid-copy. The record is half written below
            // commit_cursor's next value, which was never published, so readers never see it.
        }
        LeaveCriticalSection(&g_cs);
    }

    int __fastcall HookedAddReceived(void* self, void* edx, void* blob) {
        int result = 0;
        EnterDetour();
        __try {
            AddReceivedFn original = g_origAddReceived;
            if (original) result = original(self, edx, blob);
            if (result) Record(blob, static_cast<uint8_t>(AC_MESSAGE_DIR_INBOUND));
        } __finally {
            LeaveDetour();
        }
        return result;
    }

    bool __fastcall HookedSendBlob(void* self, void* edx, void* blob, uint16_t recipient) {
        bool result = false;
        EnterDetour();
        __try {
            Record(blob, static_cast<uint8_t>(AC_MESSAGE_DIR_OUTBOUND));
            SendBlobFn original = g_origSendBlob;
            if (original) result = original(self, edx, blob, recipient);
        } __finally {
            LeaveDetour();
        }
        return result;
    }

    struct TapHook {
        uint32_t rva;
        const uint8_t* signature;
        size_t signatureBytes;
        void* detour;
        void** original;
    };

    TapHook g_hooks[] = {
        {ADD_RECEIVED_RVA, ADD_RECEIVED_SIG, sizeof(ADD_RECEIVED_SIG),
            reinterpret_cast<void*>(&HookedAddReceived), reinterpret_cast<void**>(&g_origAddReceived)},
        {SEND_BLOB_RVA, SEND_BLOB_SIG, sizeof(SEND_BLOB_SIG),
            reinterpret_cast<void*>(&HookedSendBlob), reinterpret_cast<void**>(&g_origSendBlob)},
        {WORLD_TICK_RVA, WORLD_TICK_SIG, sizeof(WORLD_TICK_SIG),
            reinterpret_cast<void*>(&HookedWorldTick), reinterpret_cast<void**>(&g_origWorldTick)},
        {OBJECT_TICK_RVA, OBJECT_TICK_SIG, sizeof(OBJECT_TICK_SIG),
            reinterpret_cast<void*>(&HookedObjectTick), reinterpret_cast<void**>(&g_origObjectTick)},
        {STATIC_TICK_RVA, STATIC_TICK_SIG, sizeof(STATIC_TICK_SIG),
            reinterpret_cast<void*>(&HookedStaticTick), reinterpret_cast<void**>(&g_origStaticTick)},
        {ENTER_WORLD_RVA, ENTER_WORLD_SIG, sizeof(ENTER_WORLD_SIG),
            reinterpret_cast<void*>(&HookedEnterWorld), reinterpret_cast<void**>(&g_origEnterWorld)},
        {SET_ACTIVE_RVA, SET_ACTIVE_SIG, sizeof(SET_ACTIVE_SIG),
            reinterpret_cast<void*>(&HookedSetActive), reinterpret_cast<void**>(&g_origSetActive)},
    };
    uint8_t* g_hookBase = nullptr;
}

bool AcBridge_MessageTapMapSection(unsigned instance, SECURITY_ATTRIBUTES* psa, DWORD writerPid) {
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    EnterCriticalSection(&g_cs);
    const bool bMappedMessages = MapRing(instance, psa, writerPid, AC_MESSAGE_RING_SHMEM_NAME,
                                       AC_MESSAGE_RING_SHMEM_NAME_LOCAL, g_mapping, g_ring);
    const bool bMappedPhysics = MapRing(instance, psa, writerPid, AC_PHYSICS_SHADOW_SHMEM_NAME,
                                       AC_PHYSICS_SHADOW_SHMEM_NAME_LOCAL, g_physicsMapping, g_physicsRing);
    LeaveCriticalSection(&g_cs);
    if (!bMappedMessages) {
        AcBridge_DiagLog("message ring mapping unavailable; the raw message tap publishes nothing");
    }
    if (!bMappedPhysics) {
        AcBridge_DiagLog("physics shadow ring mapping unavailable");
    }
    return bMappedMessages;
}

void AcBridge_MessageTapUnmapSection() {
    if (g_csInit) EnterCriticalSection(&g_cs);
    AcMessageRingHeader* ring = g_ring;
    AcMessageRingHeader* physicsRing = g_physicsRing;
    g_ring = nullptr;
    g_physicsRing = nullptr;
    if (g_csInit) LeaveCriticalSection(&g_cs);
    if (ring) UnmapViewOfFile(ring);
    if (physicsRing) UnmapViewOfFile(physicsRing);
    if (g_mapping) { CloseHandle(g_mapping); g_mapping = nullptr; }
    if (g_physicsMapping) { CloseHandle(g_physicsMapping); g_physicsMapping = nullptr; }
}

bool AcBridge_PhysicsShadowEnabled() {
    if (!g_csInit) {
        return false;
    }
    EnterCriticalSection(&g_cs);
    const bool bEnabled = HasPhysicsShadowLease();
    LeaveCriticalSection(&g_cs);
    return bEnabled;
}

bool AcBridge_StampPhysicsShadowFrame(AcPhysicsShadowFrameStamp& stamp) {
    if (!g_csInit) {
        return false;
    }
    EnterCriticalSection(&g_cs);
    const bool bEnabled = HasPhysicsShadowLease();
    if (bEnabled) {
        const auto* request = reinterpret_cast<const volatile uint32_t*>(
            &g_physicsRing->reserved[AC_PHYSICS_SHADOW_STARTUP_REQUEST_WORD]);
        const uint32_t token = *request;
        stamp = {ClientTime(), g_ring->epoch, g_ring->records_committed, g_ring->records_dropped,
                 token != g_lastStartupRequest ? token : 0u, g_worldTick};
    }
    LeaveCriticalSection(&g_cs);
    return bEnabled;
}

void AcBridge_PhysicsShadowFrame(const AcPhysicsShadowFrameStamp& stamp,
                                 uint64_t frameIndex, uint32_t playerId, uint32_t flags,
                                 const AcPhysicsShadowObject* objects, uint32_t count,
                                 const AcPhysicsShadowStartupObjectV4* startup) {
    constexpr uint32_t Capacity = 1024;
    static uint8_t payload[sizeof(AcPhysicsShadowStartupBatch) + Capacity * sizeof(AcPhysicsShadowStartupObjectV4)];
    static_assert(sizeof(payload) <= AC_MESSAGE_RING_MAX_PAYLOAD, "physics shadow batch fits the ring");
    EnterCriticalSection(&g_cs);
    if (HasPhysicsShadowLease() && g_ring->epoch == stamp.message_epoch) {
        const auto* request = reinterpret_cast<const volatile uint32_t*>(
            &g_physicsRing->reserved[AC_PHYSICS_SHADOW_STARTUP_REQUEST_WORD]);
        const bool bStartup = startup && *request == stamp.startup_request;
        const uint8_t direction = bStartup ? AC_PHYSICS_SHADOW_STARTUP_RECORD : AC_PHYSICS_SHADOW_FRAME_RECORD;
        const uint32_t headerBytes = bStartup ? sizeof(AcPhysicsShadowStartupBatch) : sizeof(AcPhysicsShadowFrameBatch);
        const uint32_t rowBytes = bStartup ? sizeof(*startup) : sizeof(*objects);
        const auto* rows = bStartup ? reinterpret_cast<const uint8_t*>(startup) :
            reinterpret_cast<const uint8_t*>(objects);
        AcPhysicsShadowStartupBatch batch{{frameIndex, playerId, flags, stamp.message_epoch,
            stamp.message_sequence, stamp.message_drops, count, 0, 0}, stamp.world_tick};
        do {
            const uint32_t remaining = count - batch.frame.first_row;
            batch.frame.row_count = remaining < Capacity ? remaining : Capacity;
            const uint32_t bytes = batch.frame.row_count * rowBytes;
            memcpy(payload, &batch, headerBytes);
            memcpy(payload + headerBytes, rows + batch.frame.first_row * rowBytes, bytes);
            AcMessageRing_Write(g_physicsRing, reinterpret_cast<uint8_t*>(g_physicsRing + 1),
                                direction, 0, stamp.client_time, payload, headerBytes + bytes);
            batch.frame.first_row += batch.frame.row_count;
        } while (batch.frame.first_row < count);
        if (bStartup) {
            g_lastStartupRequest = stamp.startup_request;
        }
    }
    LeaveCriticalSection(&g_cs);
}

void AcBridge_PhysicsShadowLocalInput(const AcPhysicsShadowInput& input) {
    if (!g_csInit || !input.player_id) {
        return;
    }
    EnterCriticalSection(&g_cs);
    if (HasPhysicsShadowLease()) {
        AcPhysicsShadowInput observed = input;
        observed.message_epoch = g_ring->epoch;
        observed.message_sequence = g_ring->records_committed;
        AcMessageRing_Write(g_physicsRing, reinterpret_cast<uint8_t*>(g_physicsRing + 1),
                            AC_PHYSICS_SHADOW_INPUT_RECORD, 0, ClientTime(), &observed, sizeof(observed));
    }
    LeaveCriticalSection(&g_cs);
}

bool AcBridge_InstallMessageTap() {
    if (g_hookBase) return true;
    auto* base = reinterpret_cast<uint8_t*>(AcClientModule());
    if (!base) return false;
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    for (const TapHook& hook : g_hooks) {
        if (!PrologueMatches(base + hook.rva, hook.signature, hook.signatureBytes)) {
            AcBridge_DiagLogf("message and physics tap signature mismatch at RVA 0x%x", hook.rva);
            return false;
        }
    }
    size_t created = 0;
    for (const TapHook& hook : g_hooks) {
        if (MH_CreateHook(base + hook.rva, hook.detour, hook.original) != MH_OK) {
            break;
        }
        ++created;
        if (MH_QueueEnableHook(base + hook.rva) != MH_OK) {
            break;
        }
        if (created == _countof(g_hooks) && MH_ApplyQueued() == MH_OK) {
            g_hookBase = base;
            return true;
        }
    }
    AcBridge_DiagLogf("could not install message and physics taps (%u created)", static_cast<unsigned>(created));
    for (size_t index = 0; index < created; ++index) {
        const TapHook& hook = g_hooks[index];
        MH_RemoveHook(base + hook.rva);
        *hook.original = nullptr;
    }
    return false;
}

bool AcBridge_RemoveMessageTap(DWORD renderThreadId) {
    if (!g_hookBase) return true;
    const LONG lastTid = InterlockedCompareExchange(&g_lastThreadId, 0, 0);
    if (renderThreadId == 0u ||
        InterlockedCompareExchange(&g_activeDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_foreignThreadSeen, 0, 0) != 0 ||
        (lastTid != 0 && lastTid != static_cast<LONG>(renderThreadId))) {
        return false;
    }
    bool ok = true;
    for (const TapHook& hook : g_hooks) {
        void* target = g_hookBase + hook.rva;
        const MH_STATUS disabled = MH_DisableHook(target);
        if (disabled == MH_ERROR_NOT_CREATED) continue;
        if (disabled != MH_OK && disabled != MH_ERROR_DISABLED) { ok = false; continue; }
        const MH_STATUS removed = MH_RemoveHook(target);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) ok = false;
        else *hook.original = nullptr;
    }
    if (!ok) return false;
    g_hookBase = nullptr;
    return true;
}
