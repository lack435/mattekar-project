#include <assert.h>
#include <stdint.h>
#include "../src/particle_capture_state.h"

int main() {
    AcParticleCaptureState::Registry<8, 16> registry = {};
    registry.Reset();
    auto* owner = registry.EnsureOwner(0x1000, 0x50000001);
    assert(owner && owner->serial != 0);
    const uint32_t firstOwner = owner->serial;
    auto* emitter = registry.ObserveEmitter(*owner, 7, 0x2000, 10.0, true);
    assert(emitter && emitter->serial != 0);
    const uint32_t firstEmitter = emitter->serial;
    // A repeated census preserves identity; a real successful Create never does.
    assert(registry.ObserveEmitter(*owner, 7, 0x2000, 10.0, false)->serial == firstEmitter);
    assert(registry.ObserveEmitter(*owner, 7, 0x2000, 10.0, true)->serial != firstEmitter);
    const uint32_t replacement = registry.FindEmitter(*owner, 7)->serial;
    // Stop and failed blocking-create retain the namespace entry, including while draining.
    assert(registry.FindEmitter(*owner, 7)->serial == replacement);
    // Native auto-retirement can leave a stale row before successful Blocking
    // Create. A failed post-create read must not cause a second identity on census.
    emitter = registry.ObserveEmitter(*owner, 7, 0, 0, true);
    assert(emitter && emitter->serial != replacement && emitter->pointer == 0);
    const uint32_t unreadReplacement = emitter->serial;
    assert(registry.ObserveEmitter(*owner, 7, 0x2100, 10.5, false)->serial == unreadReplacement);
    // Ordinary explicit-ID Create destroys the predecessor even if initialization fails.
    registry.RemoveEmitter(*owner, 7);
    assert(registry.FindEmitter(*owner, 7) == nullptr);
    emitter = registry.ObserveEmitter(*owner, 7, 0x2000, 10.0, true);
    assert(emitter && emitter->serial != replacement);
    // Incomplete census does not prune; only a complete walk supplies a new seen marker.
    emitter->seen = 1;
    assert(registry.FindEmitter(*owner, 7));
    registry.PruneEmitters(*owner, 2);
    assert(registry.FindEmitter(*owner, 7) == nullptr);
    registry.ObserveEmitter(*owner, 8, 0x3000, 11.0, true);
    registry.ClearEmitters(*owner); // manager reset, NOT owner retirement
    assert(owner->serial == firstOwner && registry.FindEmitter(*owner, 8) == nullptr);
    registry.RetireOwner(*owner);
    assert(registry.FindOwner(0x1000) == nullptr);
    owner = registry.EnsureOwner(0x1000, 0x50000001); // identical pointer AND object ID
    assert(owner && owner->serial != firstOwner);
    assert(registry.EnsureOwner(0x4000, 0) == nullptr); // internal particle physobj
    // Tombstones must not terminate a colliding lookup or prevent later reuse.
    for (uintptr_t pointer = 0x2000; pointer <= 0x8000; pointer += 0x1000)
        assert(registry.EnsureOwner(pointer, static_cast<uint32_t>(pointer)));
    assert(registry.EnsureOwner(0x9000, 9) == nullptr);
    registry.RetireOwner(*registry.FindOwner(0x4000));
    assert(registry.EnsureOwner(0x9000, 9));

    AcParticleCaptureState::Ring<2> ring = {};
    ring.Reset();
    AcParticleEvent event = {};
    event.operation = AC_PARTICLE_CREATE;
    ring.Append(event);
    event.operation = AC_PARTICLE_STOP;
    ring.Append(event);
    event.operation = AC_PARTICLE_DESTROY;
    ring.Append(event);
    assert(ring.dropped == 1 && ring.nextSequence == 3 && ring.count == 2);
    assert(ring.Pop(&event) && event.sequence == 1 && event.operation == AC_PARTICLE_STOP);
    assert(ring.Pop(&event) && event.sequence == 2 && event.operation == AC_PARTICLE_DESTROY);
    assert(!ring.Pop(&event));
    // Operation sequence wraps normally, unlike never-recycled owner/instance serials.
    ring.nextSequence = UINT32_MAX;
    ring.Append(event);
    assert(ring.nextSequence == 0 && ring.Pop(&event) && event.sequence == UINT32_MAX);
    registry.nextEmitterSerial = UINT32_MAX;
    emitter = registry.ObserveEmitter(*owner, 10, 0x5000, 12, true);
    assert(emitter && emitter->serial == UINT32_MAX);
    assert(registry.ObserveEmitter(*owner, 10, 0x5000, 12, true) == nullptr);
    return 0;
}
