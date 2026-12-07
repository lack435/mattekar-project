#pragma once

#include <stdint.h>
#include <string.h>
#include "ac_bridge_protocol.h"

// Bounded bridge-owned bookkeeping, independent of Win32/retail memory reads.
// The caller serializes access. No allocation or source pointers cross IPC.
namespace AcParticleCaptureState {

template<uint32_t OwnerCapacity, uint32_t EmitterCapacity>
struct Registry {
    static_assert((OwnerCapacity & (OwnerCapacity - 1)) == 0, "power of two owner table");
    static_assert((EmitterCapacity & (EmitterCapacity - 1)) == 0, "power of two emitter table");
    static const uint32_t None = UINT32_MAX;
    struct Owner {
        uintptr_t pointer;
        uint32_t serial;
        uint32_t objectId;
        uint32_t firstEmitter;
        uint32_t state; // 0 empty, 1 occupied, 2 tombstone
        AcParticlePose lastPose;
    };
    struct Emitter {
        uint32_t ownerSerial;
        uint32_t id;
        uint32_t serial;
        uint32_t next;
        uint32_t state;
        uint32_t seen;
        uintptr_t pointer;
        double creationTime;
        uint32_t partIndex;
    };
    Owner owners[OwnerCapacity];
    Emitter emitters[EmitterCapacity];
    uint32_t nextOwnerSerial;
    uint32_t nextEmitterSerial;

    void Reset() {
        memset(this, 0, sizeof(*this));
        nextOwnerSerial = nextEmitterSerial = 1;
    }
    static uint32_t Hash(uintptr_t key) {
        uint32_t value = static_cast<uint32_t>(key);
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        return value;
    }
    Owner* FindOwner(uintptr_t pointer) {
        const uint32_t start = Hash(pointer) & (OwnerCapacity - 1);
        for (uint32_t n = 0; n < OwnerCapacity; ++n) {
            Owner& row = owners[(start + n) & (OwnerCapacity - 1)];
            if (!row.state) return nullptr;
            if (row.state == 1 && row.pointer == pointer) return &row;
        }
        return nullptr;
    }
    Owner* EnsureOwner(uintptr_t pointer, uint32_t objectId) {
        if (!pointer || !objectId) return nullptr;
        Owner* current = FindOwner(pointer);
        if (current) return current;
        if (!nextOwnerSerial) return nullptr; // never recycle a serial after wrap
        const uint32_t start = Hash(pointer) & (OwnerCapacity - 1);
        uint32_t available = None;
        for (uint32_t n = 0; n < OwnerCapacity; ++n) {
            const uint32_t index = (start + n) & (OwnerCapacity - 1);
            if (owners[index].state != 1 && available == None) available = index;
            if (!owners[index].state) break;
        }
        if (available == None) return nullptr;
        Owner& row = owners[available];
        row = {};
        row.pointer = pointer;
        row.objectId = objectId;
        row.serial = nextOwnerSerial++;
        row.firstEmitter = None;
        row.state = 1;
        return &row;
    }
    Emitter* FindEmitter(const Owner& owner, uint32_t id) {
        const uint32_t start = Hash(owner.serial ^ Hash(id)) & (EmitterCapacity - 1);
        for (uint32_t n = 0; n < EmitterCapacity; ++n) {
            Emitter& row = emitters[(start + n) & (EmitterCapacity - 1)];
            if (!row.state) return nullptr;
            if (row.state == 1 && row.ownerSerial == owner.serial && row.id == id) return &row;
        }
        return nullptr;
    }
    Emitter* ObserveEmitter(Owner& owner, uint32_t id, uintptr_t pointer,
                            double creationTime, bool forceNew) {
        if (!id) return nullptr;
        Emitter* current = FindEmitter(owner, id);
        if (current) {
            // A census fingerprint is not a historical birth identifier: an
            // unobserved same-tick replacement can reuse both pointer and time.
            // Observed Create always forces a new serial; consumers rebaseline
            // on paired capture loss/unavailability rather than trusting history.
            const bool changed = forceNew ||
                (pointer && current->pointer && (pointer != current->pointer ||
                                                creationTime != current->creationTime));
            if (changed) {
                if (!nextEmitterSerial) return nullptr;
                current->serial = nextEmitterSerial++;
                // A real Create is a new lifetime even when its post-call read
                // failed. Never compare the next census against the old object.
                current->pointer = 0;
                current->creationTime = 0;
                current->partIndex = UINT32_MAX;
            }
            if (pointer) {
                current->pointer = pointer;
                current->creationTime = creationTime;
            }
            return current;
        }
        if (!nextEmitterSerial) return nullptr;
        const uint32_t start = Hash(owner.serial ^ Hash(id)) & (EmitterCapacity - 1);
        uint32_t available = None;
        for (uint32_t n = 0; n < EmitterCapacity; ++n) {
            const uint32_t index = (start + n) & (EmitterCapacity - 1);
            if (emitters[index].state != 1 && available == None) available = index;
            if (!emitters[index].state) break;
        }
        if (available == None) return nullptr;
        Emitter& row = emitters[available];
        row = {};
        row.ownerSerial = owner.serial;
        row.id = id;
        row.serial = nextEmitterSerial++;
        row.pointer = pointer;
        row.creationTime = creationTime;
        row.partIndex = UINT32_MAX;
        row.next = owner.firstEmitter;
        row.state = 1;
        owner.firstEmitter = available;
        return &row;
    }
    void RemoveEmitter(Owner& owner, uint32_t id) {
        uint32_t* link = &owner.firstEmitter;
        while (*link != None) {
            Emitter& row = emitters[*link];
            if (row.id == id) {
                *link = row.next;
                row.state = 2;
                return;
            }
            link = &row.next;
        }
    }
    void ClearEmitters(Owner& owner) {
        uint32_t index = owner.firstEmitter;
        while (index != None) {
            Emitter& row = emitters[index];
            index = row.next;
            row.state = 2;
        }
        owner.firstEmitter = None;
    }
    void RetireOwner(Owner& owner) {
        ClearEmitters(owner);
        owner.state = 2;
    }
    void PruneEmitters(Owner& owner, uint32_t seen) {
        uint32_t* link = &owner.firstEmitter;
        while (*link != None) {
            Emitter& row = emitters[*link];
            if (row.seen != seen) {
                *link = row.next;
                row.state = 2;
            } else link = &row.next;
        }
    }
};

template<uint32_t Capacity>
struct Ring {
    AcParticleEvent events[Capacity];
    uint32_t head;
    uint32_t count;
    uint32_t nextSequence;
    uint32_t dropped;
    void Reset() { memset(this, 0, sizeof(*this)); }
    void Append(AcParticleEvent event) {
        event.sequence = nextSequence++;
        events[(head + count) % Capacity] = event;
        if (count < Capacity) ++count;
        else { head = (head + 1) % Capacity; ++dropped; }
    }
    bool Pop(AcParticleEvent* out) {
        if (!count) return false;
        *out = events[head];
        head = (head + 1) % Capacity;
        --count;
        return true;
    }
};

} // namespace AcParticleCaptureState
