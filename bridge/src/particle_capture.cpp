#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <cmath>
#include <string.h>
#include "MinHook.h"
#include "particle_capture.h"
#include "particle_capture_state.h"
#include "particle_policy.h"
#include "particle_visual_state.h"
#include "present_hook.h"

namespace {
    typedef AcParticleCaptureState::Registry<32768, 8192> Registry;
    Registry g_registry;
    AcParticleCaptureState::Ring<AC_BRIDGE_MAX_PARTICLE_EVENTS> g_ring;
    CRITICAL_SECTION g_cs;
    bool g_csInit = false;
    uint32_t g_epoch = 0;
    uint32_t g_faults = 0;
    uint32_t g_overflow = 0;
    uint32_t g_censusTag = 0;
    uintptr_t g_base = 0;
    volatile LONG g_ready = 0;
    volatile LONG g_activeDepth = 0;
    volatile LONG g_lastThread = 0;
    volatile LONG g_firstThread = 0;
    volatile LONG g_threadMismatch = 0;
    const uint32_t MaxParts = 128;
    const uint32_t MaxParticleSlots = AC_BRIDGE_MAX_PARTICLE_SLOTS;
    const uint32_t MaxBuckets = 65536;
    const uint32_t MaxNodes = AC_BRIDGE_MAX_PARTICLE_EMITTERS;
    // The script ScriptManager::UpdateScripts is running hooks for (#4742 S2): its physics object, and the
    // PhysicsScript of the hook ScriptManager::NextHook last handed out. A CreateParticleHook executes right
    // after NextHook returns it, on the same object, so a Create on that object is that script's. Simulation
    // thread only, as the other detours (EnterDetour flags a mismatch); saved and restored round each run.
    uintptr_t g_scriptOwner = 0;
    uint32_t g_scriptId = 0;

    uint32_t U32(uintptr_t address) { return *reinterpret_cast<const uint32_t*>(address); }
    float F32(uintptr_t address) { return *reinterpret_cast<const float*>(address); }
    double F64(uintptr_t address) { return *reinterpret_cast<const double*>(address); }
    bool Finite(const AcVec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }
    bool ValidRotation(const AcQuat& q) {
        const float norm = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
        return std::isfinite(norm) && norm > 0.5f && norm < 1.5f;
    }
    bool ReadFrame(uintptr_t frame, AcQuat* rotation, AcVec3* origin) {
        *rotation = {};
        *origin = {};
        if (!frame) return false;
        __try {
            rotation->w = F32(frame);
            rotation->x = F32(frame + 4);
            rotation->y = F32(frame + 8);
            rotation->z = F32(frame + 12);
            origin->x = F32(frame + 0x34);
            origin->y = F32(frame + 0x38);
            origin->z = F32(frame + 0x3c);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return ValidRotation(*rotation) && Finite(*origin);
    }
    bool ReadClocks(double* timer, double* physics) {
        *timer = *physics = 0;
        if (!g_base) return false;
        __try {
            *timer = F64(g_base + 0x4379a8);
            *physics = F64(g_base + 0x4eee70);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return std::isfinite(*timer) && std::isfinite(*physics);
    }
    bool ReadPose(uintptr_t owner, uint32_t partIndex, AcParticlePose* pose) {
        *pose = {};
        if (!owner) return false;
        __try {
            pose->object_id = U32(owner + 8);
            pose->cell_id = U32(owner + 0x4c);
            pose->scale = F32(owner + 0x114);
            // leave_cell clears the actual cell pointer, not the cached cell ID.
            if (U32(owner + 0x90)) pose->flags |= AC_PARTICLE_POSE_CELL_PRESENT;
            if (ReadFrame(owner + 0x50, &pose->rotation, &pose->origin) &&
                std::isfinite(pose->scale) && pose->scale > 0)
                pose->flags |= AC_PARTICLE_POSE_ROOT_VALID;
            const uintptr_t parts = U32(owner + 0x10);
            if (parts) {
                const uintptr_t setup = U32(parts + 0x54);
                if (setup) pose->setup_id = U32(setup + 0x28);
            }
            if (partIndex == UINT32_MAX) {
                pose->part_origin = pose->origin;
                pose->part_rotation = pose->rotation;
                if (pose->flags & AC_PARTICLE_POSE_ROOT_VALID)
                    pose->flags |= AC_PARTICLE_POSE_PART_VALID;
            } else if (parts && U32(parts + 0x58) <= MaxParts && partIndex < U32(parts + 0x58)) {
                const uintptr_t array = U32(parts + 0x5c);
                const uintptr_t part = array ? U32(array + partIndex * 4u) : 0;
                if (part && ReadFrame(part + 0x38, &pose->part_rotation, &pose->part_origin))
                    pose->flags |= AC_PARTICLE_POSE_PART_VALID;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return (pose->flags & AC_PARTICLE_POSE_ROOT_VALID) != 0;
    }
    void RememberPose(Registry::Owner& owner, AcParticlePose* pose) {
        const uint32_t valid = AC_PARTICLE_POSE_ROOT_VALID | AC_PARTICLE_POSE_CELL_PRESENT;
        if ((pose->flags & valid) == valid) {
            owner.lastPose = *pose;
            // A root fallback cannot claim a previously observed different part.
            owner.lastPose.flags &= ~AC_PARTICLE_POSE_PART_VALID;
            owner.lastPose.part_origin = {};
            owner.lastPose.part_rotation = {};
        } else if ((owner.lastPose.flags & valid) == valid) {
            *pose = owner.lastPose;
            pose->flags |= AC_PARTICLE_POSE_LAST_KNOWN;
        }
    }
    Registry::Owner* OwnerFor(uintptr_t pointer, const AcParticlePose& pose, bool lookupOnly) {
        Registry::Owner* owner = g_registry.FindOwner(pointer);
        if (lookupOnly) return owner;
        if (owner && pose.object_id && owner->objectId != pose.object_id) {
            // An unexpected in-place identity change must not alias the old owner.
            ++g_faults;
            g_registry.RetireOwner(*owner);
            owner = nullptr;
        }
        if (!owner && pose.object_id && (pose.flags & AC_PARTICLE_POSE_ROOT_VALID)) {
            owner = g_registry.EnsureOwner(pointer, pose.object_id);
            if (!owner) ++g_overflow;
        }
        return owner;
    }
    bool LookupEmitter(uintptr_t owner, uint32_t id, uintptr_t* emitter) {
        *emitter = 0;
        if (!id) return true;
        __try {
            const uintptr_t manager = U32(owner + 0x128);
            if (!manager) return true;
            const uint32_t count = U32(manager + 8);
            const uintptr_t buckets = U32(manager + 4);
            if (!count || count > MaxBuckets || !buckets) return false;
            const uint32_t bucket = (id ^ (id >> 16)) % count;
            uintptr_t node = U32(buckets + bucket * 4u);
            for (uint32_t n = 0; node && n < MaxNodes; ++n) {
                if (U32(node + 8) == id) {
                    *emitter = U32(node + 4);
                    return true;
                }
                node = U32(node);
            }
            return node == 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    bool ReadEligibility(uintptr_t child, float maxDistance, bool* eligible) {
        *eligible = false;
        if (!child) return false;
        __try {
            // ShouldDrawParticles: examination bypass precedes all gates.
            if (*reinterpret_cast<const uint8_t*>(child + 0x2c)) {
                *eligible = true;
                return true;
            }
            const float distance = F32(child + 0x24);
            if (!std::isfinite(distance) || !std::isfinite(maxDistance)) return false;
            if (distance > maxDistance) return true;
            const uintptr_t cell = U32(child + 0x90);
            if (!cell) return true;
            const uintptr_t vtable = U32(cell);
            if (!vtable) return false;
            const uintptr_t visible = U32(vtable + 0x68);
            if (visible == g_base + 0x1275f0) *eligible = true;
            else if (visible == g_base + 0x1339f0) *eligible = U32(cell + 0x104) != 0;
            else return false;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return true;
    }
    bool ReadParticlePart(uintptr_t part, uint32_t slot,
        uint32_t maximumSlots, AcParticleVisualState* state, uintptr_t storage = 0) {
        *state = {};
        if (!part) return false;
        __try {
            if (storage && !AcParticleVisualCapture::IsValidAssociation(part, U32(storage + slot * 4u)))
                return false;
            state->slot_index = slot;
            state->flags = U32(part + 0x1c) & AC_PARTICLE_VISUAL_NODRAW;
            state->scale = { F32(part + 0x24), F32(part + 0x28), F32(part + 0x2c) };
            state->cell_id = U32(part + 0x34);
            if (!ReadFrame(part + 0x38, &state->rotation, &state->origin)) return false;
            // Root geometry identity/center, never the cached viewer-selected degrade mesh.
            const uintptr_t gfxArray = U32(part + 0x20);
            if (!gfxArray) return false;
            const uintptr_t rootGfx = U32(gfxArray);
            if (!rootGfx) return false;
            state->base_gfx_id = U32(rootGfx + 0x28);
            state->root_sort_center = { F32(rootGfx + 0x7c), F32(rootGfx + 0x80), F32(rootGfx + 0x84) };
            const uintptr_t material = U32(part + 0xc0);
            state->material_alpha = material ? F32(material + 0x18) : 1.0f;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return AcParticleVisualCapture::IsValidState(*state, maximumSlots);
    }
    bool ReadParticleChildPosition(uintptr_t child, AcParticleVisualRange* range) {
        if (!child) return false;
        __try {
            range->child_cell_id = U32(child + 0x4c);
            range->child_origin = { F32(child + 0x84), F32(child + 0x88), F32(child + 0x8c) };
            if (U32(child + 0x90)) range->flags |= AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return AcParticleVisualCapture::IsFinite(range->child_origin);
    }
    bool ReadEmitter(uintptr_t owner, uintptr_t emitter, uint32_t id, AcParticleEmitterState* state,
        AcParticleVisualRange* range = nullptr, AcParticleVisualState* visuals = nullptr) {
        *state = {};
        if (!emitter) return false;
        uintptr_t child = 0;
        __try {
            if (U32(emitter) != id || U32(emitter + 4) != owner) return false;
            const uintptr_t info = U32(emitter + 0x50);
            if (!info) return false;
            state->info_id = U32(info + 0x28);
            if ((state->info_id >> 24) != 0x32) return false;
            state->emitter_id = id;
            state->part_index = U32(emitter + 8);
            state->max_particles = U32(info + 0x58);
            if (!state->max_particles || state->max_particles > MaxParticleSlots) return false;
            state->admitted_count = static_cast<int32_t>(U32(emitter + 0x70));
            state->total_emitted = static_cast<int32_t>(U32(emitter + 0x74));
            state->creation_time = F64(emitter + 0x68);
            state->last_update_time = F64(emitter + 0x90);
            state->last_emit_time = F64(emitter + 0x78);
            state->last_emit_origin = { F32(emitter + 0x80), F32(emitter + 0x84), F32(emitter + 0x88) };
            state->max_emit_distance_m = F32(emitter + 0x64);
            if (U32(emitter + 0x8c)) state->flags |= AC_PARTICLE_EMITTER_STOPPED;
            if (U32(emitter + 0x60)) state->flags |= AC_PARTICLE_EMITTER_DEGRADED_OUT;
            if (U32(info + 0x60) == 0 && F64(info + 0x68) == 0)
                state->flags |= AC_PARTICLE_EMITTER_PERSISTENT;
            const uintptr_t parts = U32(emitter + 0x5c);
            if (!parts) return false;
            child = U32(emitter + 0x4c);
            const uintptr_t storage = range ? U32(emitter + 0x58) : 0;
            if (range && !ReadParticleChildPosition(child, range))
                AcParticleVisualCapture::FailRange(*range, AC_PARTICLE_VISUAL_RANGE_FAULT);
            // Deliberately count occupied slots, not the admission counter.
            // The census bounds this work to 2048 emitters * 4096 slot reads;
            // keeping it on the guarded render-thread observation avoids native
            // pointer races. Do not move this scan to an asynchronous worker.
            for (uint32_t n = 0; n < state->max_particles; ++n) {
                const uintptr_t part = U32(parts + n * 4u);
                if (!part) continue;
                ++state->occupied_count;
                if (!range || (range->flags & (AC_PARTICLE_VISUAL_RANGE_FAULT |
                    AC_PARTICLE_VISUAL_RANGE_TRUNCATED))) continue;
                if (!AcParticleVisualCapture::CanAppend(*range, AC_BRIDGE_MAX_PARTICLE_VISUALS)) {
                    AcParticleVisualCapture::FailRange(*range, AC_PARTICLE_VISUAL_RANGE_TRUNCATED);
                    continue;
                }
                if (!visuals || !storage || !ReadParticlePart(part, n, state->max_particles,
                    &visuals[range->first + range->count], storage)) {
                    AcParticleVisualCapture::FailRange(*range, AC_PARTICLE_VISUAL_RANGE_FAULT);
                    continue;
                }
                ++range->count;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        if (!std::isfinite(state->creation_time) || !std::isfinite(state->last_update_time) ||
            !std::isfinite(state->last_emit_time) || !Finite(state->last_emit_origin) ||
            !std::isfinite(state->max_emit_distance_m) ||
            !ReadFrame(emitter + 0x0c, &state->hook_rotation, &state->hook_origin) ||
            !ReadPose(owner, state->part_index, &state->pose)) return false;
        bool eligible = false;
        if (ReadEligibility(child, state->max_emit_distance_m, &eligible)) {
            state->flags |= AC_PARTICLE_EMITTER_ELIGIBILITY_VALID;
            if (eligible) state->flags |= AC_PARTICLE_EMITTER_ELIGIBLE;
        }
        state->flags |= AC_PARTICLE_EMITTER_VALID;
        if (range) AcParticleVisualCapture::CompleteRange(*range, state->occupied_count);
        return true;
    }
    Registry::Emitter* ObserveNative(Registry::Owner& owner, uint32_t id, bool forceNew) {
        uintptr_t pointer = 0;
        AcParticleEmitterState state = {};
        const bool valid = LookupEmitter(owner.pointer, id, &pointer) && pointer &&
            ReadEmitter(owner.pointer, pointer, id, &state);
        if (!valid) ++g_faults;
        Registry::Emitter* row = g_registry.ObserveEmitter(owner, id,
            valid ? pointer : 0, valid ? state.creation_time : 0, forceNew);
        if (!row) ++g_overflow;
        else if (valid) row->partIndex = state.part_index;
        return row;
    }
    void EnterDetour() {
        InterlockedIncrement(&g_activeDepth);
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        InterlockedExchange(&g_lastThread, tid);
        const LONG first = InterlockedCompareExchange(&g_firstThread, tid, 0);
        const DWORD render = AcBridge_GetRenderThreadId();
        if ((first && first != tid) || (render && render != static_cast<DWORD>(tid)))
            InterlockedExchange(&g_threadMismatch, 1);
    }
    void LeaveDetour() { InterlockedDecrement(&g_activeDepth); }
    bool PrepareEvent(uintptr_t pointer, uint32_t operation, uint32_t id,
        uint32_t info, uint32_t part, uintptr_t frame, AcParticleEvent* event) {
        *event = {};
        if (!g_ready || !g_csInit) return false;
        EnterCriticalSection(&g_cs);
        bool captured = false;
        __try {
            const bool retiring = operation == AC_PARTICLE_OWNER_RETIRE;
            if (retiring && !g_registry.FindOwner(pointer)) __leave;
            event->operation = operation;
            event->emitter_id = id;
            event->info_id = info;
            event->part_index = part;
            if (ReadClocks(&event->timer_time, &event->physics_time))
                event->flags |= AC_PARTICLE_EVENT_CLOCK_VALID;
            else ++g_faults;
            if (!ReadPose(pointer, part, &event->pose)) ++g_faults;
            Registry::Owner* owner = OwnerFor(pointer, event->pose, retiring);
            if (!owner) __leave;
            event->owner_serial = owner->serial;
            if (id) {
                Registry::Emitter* existing = g_registry.FindEmitter(*owner, id);
                if (!existing && operation != AC_PARTICLE_CREATE && operation != AC_PARTICLE_CREATE_BLOCKING) {
                    uintptr_t native = 0;
                    if (LookupEmitter(pointer, id, &native) && native)
                        existing = ObserveNative(*owner, id, false);
                }
                if (existing) {
                    event->instance_serial = existing->serial;
                    if (operation == AC_PARTICLE_STOP || operation == AC_PARTICLE_DESTROY) {
                        event->part_index = existing->partIndex;
                        if (!ReadPose(pointer, existing->partIndex, &event->pose)) ++g_faults;
                    }
                }
            }
            RememberPose(*owner, &event->pose);
            if (frame) {
                if (ReadFrame(frame, &event->hook_rotation, &event->hook_origin))
                    event->flags |= AC_PARTICLE_EVENT_HOOK_VALID;
                else ++g_faults;
            }
            if (retiring) {
                g_ring.Append(*event); // retain pose before Destroy clears cell/part array
                g_registry.RetireOwner(*owner);
            }
            captured = true;
        } __finally { LeaveCriticalSection(&g_cs); }
        return captured;
    }
    void CompleteEvent(uintptr_t pointer, AcParticleEvent* event, uint32_t result) {
        EnterCriticalSection(&g_cs);
        event->result = result;
        Registry::Owner* owner = g_registry.FindOwner(pointer);
        if (owner && owner->serial == event->owner_serial) {
            if (event->operation == AC_PARTICLE_CREATE && event->emitter_id)
                g_registry.RemoveEmitter(*owner, event->emitter_id); // also on failed replacement
            if ((event->operation == AC_PARTICLE_CREATE || event->operation == AC_PARTICLE_CREATE_BLOCKING) && result) {
                Registry::Emitter* row = ObserveNative(*owner, result, true);
                event->instance_serial = row ? row->serial : 0;
            } else if (event->operation == AC_PARTICLE_DESTROY && result) {
                g_registry.RemoveEmitter(*owner, event->emitter_id);
            } else if (event->operation == AC_PARTICLE_MANAGER_RESET) {
                g_registry.ClearEmitters(*owner);
            }
        } else ++g_faults;
        g_ring.Append(*event);
        LeaveCriticalSection(&g_cs);
    }

    uint32_t __fastcall HookCreate(void*, void*, uint32_t, uint32_t, void*, uint32_t);
    uint32_t __fastcall HookBlocking(void*, void*, uint32_t, uint32_t, void*, uint32_t);
    int __fastcall HookDestroy(void*, void*, uint32_t);
    int __fastcall HookStop(void*, void*, uint32_t);
    void __fastcall HookManagerReset(void*, void*);
    void __fastcall HookOwnerRetire(void*, void*);
    void __fastcall HookUpdateScripts(void*, void*);
    void* __fastcall HookNextHook(void*, void*);
    struct Hook {
        uint32_t rva;
        uint8_t signature[12];
        void* detour;
        void* target;
        void* original;
        bool created;
    };
    Hook g_hooks[] = {
        {0x10fe30, {0x56,0x8b,0xf1,0x8b,0x86,0x28,0x01,0,0,0x85,0xc0,0x75}, reinterpret_cast<void*>(&HookCreate)},
        {0x10fe80, {0x56,0x8b,0xf1,0x8b,0x86,0x28,0x01,0,0,0x85,0xc0,0x75}, reinterpret_cast<void*>(&HookBlocking)},
        {0x10fed0, {0x8b,0x89,0x28,0x01,0,0,0x85,0xc9,0x74,0x05,0xe9,0xc1}, reinterpret_cast<void*>(&HookDestroy)},
        {0x10fef0, {0x8b,0x89,0x28,0x01,0,0,0x85,0xc9,0x74,0x05,0xe9,0xe1}, reinterpret_cast<void*>(&HookStop)},
        {0x111820, {0x56,0x57,0x8b,0xf9,0x8b,0xb7,0x28,0x01,0,0,0x85,0xf6}, reinterpret_cast<void*>(&HookManagerReset)},
        {0x114830, {0x56,0x8b,0xf1,0xc7,0x06,0xec,0x78,0x7c,0,0xe8,0x92,0xfd}, reinterpret_cast<void*>(&HookOwnerRetire)},
        // ScriptManager::UpdateScripts and ScriptManager::NextHook (re/offsets/particles.md "Script attribution").
        {0x11bfb0, {0x53,0x56,0x8b,0xf1,0x8b,0x46,0x04,0x33,0xdb,0x3b,0xc3,0x74}, reinterpret_cast<void*>(&HookUpdateScripts)},
        {0x11bf20, {0x8b,0x41,0x0c,0x40,0x89,0x41,0x0c,0x8b,0xd0,0x8b,0x41,0x04}, reinterpret_cast<void*>(&HookNextHook)}
    };
    typedef uint32_t(__thiscall* CreateFn)(void*, uint32_t, uint32_t, void*, uint32_t);
    typedef int(__thiscall* IdFn)(void*, uint32_t);
    typedef void(__thiscall* OwnerFn)(void*);
    typedef void*(__thiscall* NextHookFn)(void*);

    uint32_t InvokeCreate(uint32_t index, void* self, uint32_t info, uint32_t part, void* frame, uint32_t id) {
        AcParticleEvent event = {};
        uint32_t result = 0;
        EnterDetour();
        __try {
            const bool capture = PrepareEvent(reinterpret_cast<uintptr_t>(self),
                index == 0 ? AC_PARTICLE_CREATE : AC_PARTICLE_CREATE_BLOCKING,
                id, info, part, reinterpret_cast<uintptr_t>(frame), &event);
            // A Create inside a script run on this same object is that script's hook.
            if (capture && g_scriptOwner && g_scriptOwner == reinterpret_cast<uintptr_t>(self))
                event.script_id = g_scriptId;
            result = reinterpret_cast<CreateFn>(g_hooks[index].original)(self, info, part, frame, id);
            if (capture) CompleteEvent(reinterpret_cast<uintptr_t>(self), &event, result);
        } __finally { LeaveDetour(); }
        return result;
    }
    uint32_t __fastcall HookCreate(void* self, void*, uint32_t info, uint32_t part, void* frame, uint32_t id) {
        return InvokeCreate(0, self, info, part, frame, id);
    }
    uint32_t __fastcall HookBlocking(void* self, void*, uint32_t info, uint32_t part, void* frame, uint32_t id) {
        return InvokeCreate(1, self, info, part, frame, id);
    }
    int InvokeId(uint32_t index, void* self, uint32_t id) {
        AcParticleEvent event = {};
        int result = 0;
        EnterDetour();
        __try {
            const bool capture = PrepareEvent(reinterpret_cast<uintptr_t>(self),
                index == 2 ? AC_PARTICLE_DESTROY : AC_PARTICLE_STOP, id, 0, UINT32_MAX, 0, &event);
            result = reinterpret_cast<IdFn>(g_hooks[index].original)(self, id);
            if (capture) CompleteEvent(reinterpret_cast<uintptr_t>(self), &event, static_cast<uint32_t>(result));
        } __finally { LeaveDetour(); }
        return result;
    }
    int __fastcall HookDestroy(void* self, void*, uint32_t id) { return InvokeId(2, self, id); }
    int __fastcall HookStop(void* self, void*, uint32_t id) { return InvokeId(3, self, id); }
    void InvokeOwner(uint32_t index, void* self) {
        AcParticleEvent event = {};
        EnterDetour();
        __try {
            const bool capture = PrepareEvent(reinterpret_cast<uintptr_t>(self),
                index == 4 ? AC_PARTICLE_MANAGER_RESET : AC_PARTICLE_OWNER_RETIRE,
                0, 0, UINT32_MAX, 0, &event);
            reinterpret_cast<OwnerFn>(g_hooks[index].original)(self);
            if (capture && index == 4) CompleteEvent(reinterpret_cast<uintptr_t>(self), &event, 0);
        } __finally { LeaveDetour(); }
    }
    void __fastcall HookManagerReset(void* self, void*) { InvokeOwner(4, self); }
    void __fastcall HookOwnerRetire(void* self, void*) { InvokeOwner(5, self); }
    void __fastcall HookUpdateScripts(void* self, void*) {
        // ScriptManager +0 is its physics object. Nested runs (a hook updating another object) restore the outer one.
        const uintptr_t previousOwner = g_scriptOwner;
        const uint32_t previousId = g_scriptId;
        EnterDetour();
        __try {
            uintptr_t owner = 0;
            __try { owner = U32(reinterpret_cast<uintptr_t>(self)); }
            __except (EXCEPTION_EXECUTE_HANDLER) { owner = 0; }
            g_scriptOwner = owner;
            g_scriptId = 0;
            reinterpret_cast<OwnerFn>(g_hooks[6].original)(self);
        } __finally {
            g_scriptOwner = previousOwner;
            g_scriptId = previousId;
            LeaveDetour();
        }
    }
    void* __fastcall HookNextHook(void* self, void*) {
        // The hook comes from curr_data (ScriptManager +4); its ScriptData +8 is the PhysicsScript, whose DID is
        // at DBObj +0x28. Live-verified: town torches re-fire 0x330006DA through here.
        void* hook = nullptr;
        EnterDetour();
        __try {
            hook = reinterpret_cast<NextHookFn>(g_hooks[7].original)(self);
            uint32_t script = 0;
            if (hook) {
                __try {
                    const uintptr_t data = U32(reinterpret_cast<uintptr_t>(self) + 4);
                    const uintptr_t object = data ? U32(data + 8) : 0;
                    script = object ? U32(object + 0x28) : 0;
                } __except (EXCEPTION_EXECUTE_HANDLER) { script = 0; }
            }
            g_scriptId = (script >> 24) == 0x33 ? script : 0;
        } __finally { LeaveDetour(); }
        return hook;
    }

    bool Validate(const Hook& hook) {
        __try { return memcmp(hook.target, hook.signature, sizeof(hook.signature)) == 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    bool EnableAll() {
        bool ok = true;
        for (Hook& hook : g_hooks) {
            if (!hook.created) { ok = false; continue; }
            const MH_STATUS status = MH_QueueEnableHook(hook.target);
            if (status != MH_OK && status != MH_ERROR_ENABLED) ok = false;
        }
        if (ok && MH_ApplyQueued() != MH_OK) ok = false;
        InterlockedExchange(&g_ready, ok ? 1 : 0);
        return ok;
    }
    void PublishLocked(AcParticleEvents* events, bool ready) {
        if (!events) return;
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&events->guard));
        MemoryBarrier();
        AcParticleEvent event = {};
        while (g_ring.Pop(&event)) events->events[event.sequence % AC_BRIDGE_MAX_PARTICLE_EVENTS] = event;
        events->epoch = g_epoch;
        events->flags = ready ? AC_PARTICLE_EVENTS_READY : 0;
        events->next_sequence = g_ring.nextSequence;
        events->dropped = g_ring.dropped;
        events->faults = g_faults;
        events->registry_overflow = g_overflow;
        events->thread_mismatch = static_cast<uint32_t>(InterlockedCompareExchange(&g_threadMismatch, 0, 0));
        MemoryBarrier();
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&events->guard));
    }
    struct NativeNode { uintptr_t pointer; uint32_t id; };
    NativeNode g_nodes[MaxNodes];
    // One bounded raw read, no allocator or native client calls. Cycle/duplicates
    // become incomplete rather than a fabricated empty or truncated success.
    uint32_t GatherNodes(uintptr_t owner, uint32_t* count) {
        *count = 0;
        __try {
            const uintptr_t manager = U32(owner + 0x128);
            if (!manager) return AC_PARTICLE_OWNER_CENSUS_COMPLETE;
            const uint32_t size = U32(manager + 8);
            const uintptr_t buckets = U32(manager + 4);
            if (!size || size > MaxBuckets || !buckets) return AC_PARTICLE_OWNER_CENSUS_FAULT;
            for (uint32_t bucket = 0; bucket < size; ++bucket) {
                uintptr_t node = U32(buckets + bucket * 4u);
                while (node) {
                    if (*count == MaxNodes) return AC_PARTICLE_OWNER_CENSUS_TRUNCATED;
                    const uintptr_t emitter = U32(node + 4);
                    const uint32_t id = U32(node + 8);
                    if (!emitter || !id) return AC_PARTICLE_OWNER_CENSUS_FAULT;
                    for (uint32_t n = 0; n < *count; ++n)
                        if (g_nodes[n].pointer == emitter || g_nodes[n].id == id)
                            return AC_PARTICLE_OWNER_CENSUS_FAULT;
                    g_nodes[*count] = { emitter, id };
                    ++*count;
                    node = U32(node);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { return AC_PARTICLE_OWNER_CENSUS_FAULT; }
        return AC_PARTICLE_OWNER_CENSUS_COMPLETE;
    }
} // namespace

void AcBridge_ResetParticleCapture(AcParticleEvents* events, uint32_t epoch) {
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    EnterCriticalSection(&g_cs);
    g_epoch = epoch ? epoch : 1;
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    g_registry.Reset();
    g_ring.Reset();
    g_faults = g_overflow = g_censusTag = 0;
    InterlockedExchange(&g_ready, 0);
    InterlockedExchange(&g_threadMismatch, 0);
    InterlockedExchange(&g_firstThread, 0);
    InterlockedExchange(&g_lastThread, 0);
    PublishLocked(events, false);
    LeaveCriticalSection(&g_cs);
}

bool AcBridge_ParticleCaptureHooksPresent() {
    for (const Hook& hook : g_hooks) if (hook.created) return true;
    return false;
}
bool AcBridge_ParticleCaptureReady() {
    return g_ready != 0 && g_threadMismatch == 0;
}
bool AcBridge_InstallParticleCaptureHooks() {
    if (!g_csInit || !g_base) return false;
    for (Hook& hook : g_hooks) {
        hook.target = reinterpret_cast<void*>(g_base + hook.rva);
        if (!hook.created && !Validate(hook)) return false;
    }
    bool ok = true;
    for (Hook& hook : g_hooks) {
        if (!hook.created) {
            if (MH_CreateHook(hook.target, hook.detour, &hook.original) != MH_OK) { ok = false; break; }
            hook.created = true;
        }
    }
    if (ok && EnableAll()) return true;
    InterlockedExchange(&g_ready, 0);
    // Keep every created trampoline until the normal parked teardown. An enable
    // failure may have partially applied; removing here on the install worker
    // would race a detour entry. READY remains false and all entries just forward.
    // Present checks HooksPresent(), not this return, before allowing DLL unload.
    return false;
}
bool AcBridge_RemoveParticleCaptureHooks(uint32_t renderThreadId) {
    if (!AcBridge_ParticleCaptureHooksPresent()) return true;
    const LONG first = InterlockedCompareExchange(&g_firstThread, 0, 0);
    const LONG last = InterlockedCompareExchange(&g_lastThread, 0, 0);
    if (!renderThreadId || g_activeDepth || g_threadMismatch ||
        (first && first != static_cast<LONG>(renderThreadId)) ||
        (last && last != static_cast<LONG>(renderThreadId))) return false;
    InterlockedExchange(&g_ready, 0);
    for (Hook& hook : g_hooks) {
        if (!hook.created) continue;
        const MH_STATUS disabled = MH_DisableHook(hook.target);
        if (disabled != MH_OK && disabled != MH_ERROR_DISABLED) { EnableAll(); return false; }
    }
    for (Hook& hook : g_hooks) {
        if (!hook.created) continue;
        const MH_STATUS removed = MH_RemoveHook(hook.target);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) {
            AcBridge_InstallParticleCaptureHooks(); // re-arm removed siblings under the same park
            return false;
        }
        hook.created = false;
        hook.original = nullptr;
    }
    return true;
}

void AcBridge_GatherParticleFrame(uintptr_t base, const uintptr_t* objectPointers,
    const AcObject* objects, uint32_t count, bool inWorld,
    AcParticleFrame* out, AcParticleVisualFrame* visuals, AcParticleEvents* events) {
    if (!out || !visuals) return;
    memset(out, 0, sizeof(*out));
    memset(visuals, 0, sizeof(*visuals));
    if (objects && count <= AC_BRIDGE_MAX_OBJECTS)
        for (uint32_t n = 0; n < count; ++n) out->owners[n].object_id = objects[n].object_id;
    AcBridge_GatherParticleRenderPolicy(base, inWorld, &out->render_policy);
    if (!g_csInit) return;
    EnterCriticalSection(&g_cs);
    __try {
        out->epoch = g_epoch;
        if (ReadClocks(&out->timer_time, &out->physics_time)) out->flags |= AC_PARTICLE_FRAME_CLOCK_VALID;
        else ++g_faults;
        const DWORD tid = GetCurrentThreadId();
        const LONG first = InterlockedCompareExchange(&g_firstThread, 0, 0);
        if ((first && first != static_cast<LONG>(tid)) || tid != AcBridge_GetRenderThreadId())
            InterlockedExchange(&g_threadMismatch, 1);
        const bool canGather = AcBridge_ParticleCaptureReady() && g_activeDepth == 0 &&
            objectPointers && objects && count <= AC_BRIDGE_MAX_OBJECTS;
        if (canGather) {
            if (++g_censusTag == 0) {
                for (Registry::Emitter& row : g_registry.emitters) row.seen = 0;
                g_censusTag = 1;
            }
            for (uint32_t n = 0; n < count; ++n) {
                AcParticleOwnerState& ownerState = out->owners[n];
                ownerState.object_id = objects[n].object_id;
                ownerState.first_emitter = out->emitter_count;
                AcParticlePose pose = {};
                if (!ReadPose(objectPointers[n], UINT32_MAX, &pose) || pose.object_id != objects[n].object_id) {
                    ownerState.flags = AC_PARTICLE_OWNER_CENSUS_FAULT;
                    ++g_faults;
                    continue;
                }
                Registry::Owner* owner = OwnerFor(objectPointers[n], pose, false);
                if (!owner) {
                    ownerState.flags = AC_PARTICLE_OWNER_CENSUS_TRUNCATED;
                    out->flags |= AC_PARTICLE_FRAME_TRUNCATED;
                    continue;
                }
                ownerState.owner_serial = owner->serial;
                RememberPose(*owner, &pose);
                uint32_t nativeCount = 0;
                ownerState.flags = GatherNodes(owner->pointer, &nativeCount);
                for (uint32_t i = 0; i < nativeCount; ++i) {
                    if (out->emitter_count == AC_BRIDGE_MAX_PARTICLE_EMITTERS) {
                        ownerState.flags &= ~AC_PARTICLE_OWNER_CENSUS_COMPLETE;
                        ownerState.flags |= AC_PARTICLE_OWNER_CENSUS_TRUNCATED;
                        break;
                    }
                    AcParticleEmitterState& state = out->emitters[out->emitter_count];
                    AcParticleVisualRange& range = visuals->ranges[out->emitter_count];
                    range = {};
                    range.first = visuals->state_count;
                    if (!ReadEmitter(owner->pointer, g_nodes[i].pointer, g_nodes[i].id, &state,
                        &range, visuals->states) ||
                        state.pose.object_id != ownerState.object_id) {
                        ownerState.flags &= ~AC_PARTICLE_OWNER_CENSUS_COMPLETE;
                        ownerState.flags |= AC_PARTICLE_OWNER_CENSUS_FAULT;
                        continue;
                    }
                    Registry::Emitter* row = g_registry.ObserveEmitter(*owner, state.emitter_id,
                        g_nodes[i].pointer, state.creation_time, false);
                    if (!row) {
                        ++g_overflow;
                        ownerState.flags &= ~AC_PARTICLE_OWNER_CENSUS_COMPLETE;
                        ownerState.flags |= AC_PARTICLE_OWNER_CENSUS_TRUNCATED;
                        continue;
                    }
                    row->partIndex = state.part_index;
                    row->seen = g_censusTag;
                    state.owner_serial = owner->serial;
                    state.instance_serial = row->serial;
                    RememberPose(*owner, &state.pose);
                    // Commit a range only with its retained emitter identity. A fault leaves
                    // count zero but never COMPLETE, so consumers retain the previous geometry.
                    visuals->state_count += range.count;
                    if (range.flags & AC_PARTICLE_VISUAL_RANGE_FAULT) {
                        visuals->flags |= AC_PARTICLE_VISUAL_FRAME_FAULT;
                        ++g_faults;
                    }
                    if (range.flags & AC_PARTICLE_VISUAL_RANGE_TRUNCATED)
                        visuals->flags |= AC_PARTICLE_VISUAL_FRAME_TRUNCATED;
                    ++out->emitter_count;
                    ++ownerState.emitter_count;
                }
                if (ownerState.flags & AC_PARTICLE_OWNER_CENSUS_COMPLETE)
                    g_registry.PruneEmitters(*owner, g_censusTag);
                if (ownerState.flags & AC_PARTICLE_OWNER_CENSUS_FAULT) ++g_faults;
                if (ownerState.flags & AC_PARTICLE_OWNER_CENSUS_TRUNCATED)
                    out->flags |= AC_PARTICLE_FRAME_TRUNCATED;
            }
        }
        // A foreign detour can report its thread before blocking on g_cs. Do not
        // certify the census if it arrived while the native-memory walk ran.
        const bool ready = canGather && AcBridge_ParticleCaptureReady() && g_activeDepth == 0;
        if (ready) out->flags |= AC_PARTICLE_FRAME_READY;
        out->event_sequence = g_ring.nextSequence;
        visuals->epoch = out->epoch;
        visuals->event_sequence = out->event_sequence;
        visuals->emitter_count = out->emitter_count;
        if (ready) visuals->flags |= AC_PARTICLE_VISUAL_FRAME_READY;
        out->dropped = g_ring.dropped;
        out->faults = g_faults;
        out->registry_overflow = g_overflow;
        out->thread_mismatch = static_cast<uint32_t>(InterlockedCompareExchange(&g_threadMismatch, 0, 0));
        PublishLocked(events, ready);
    } __finally { LeaveCriticalSection(&g_cs); }
}

bool AcBridge_AppendOriginalViewSkyParticles(uintptr_t root, AcOriginalViewSkyParticleFrame& out) {
    __try {
        const uintptr_t children = U32(root + 0x44);
        if (!children) return true;
        const uint32_t count = *reinterpret_cast<const uint16_t*>(children);
        const uint32_t capacity = *reinterpret_cast<const uint16_t*>(children + 8);
        const uintptr_t array = U32(children + 4);
        if (count > capacity || count > MaxParts || (count && !array)) return false;
        for (uint32_t index = 0; index < count; ++index) {
            const uintptr_t child = U32(array + index * 4u);
            // makeParticleObject marks the anonymous child as a particle emitter.
            if (!child || (U32(child + 0xa8) & 0x1000u) == 0) continue;
            const uintptr_t parts = U32(child + 0x10);
            if (!parts) continue;
            const uint32_t partCount = U32(parts + 0x58);
            const uintptr_t partArray = U32(parts + 0x5c);
            if (partCount > MaxParticleSlots || (partCount && !partArray)) return false;
            AcParticleVisualRange position = {};
            if (!ReadParticleChildPosition(child, &position)) return false;
            for (uint32_t slot = 0; slot < partCount; ++slot) {
                const uintptr_t part = U32(partArray + slot * 4u);
                if (!part || (U32(part + 0x1c) & AC_PARTICLE_VISUAL_NODRAW) != 0) continue;
                if (out.count >= AC_ORIGINAL_VIEW_MAX_SKY_PARTICLES) return false;
                AcOriginalViewSkyParticle& row = out.parts[out.count];
                if (!ReadParticlePart(part, slot, partCount, &row.part)) return false;
                row.child_origin = position.child_origin;
                row.child_cell_id = position.child_cell_id;
                ++out.count;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
