#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

// Reset before installing hooks. Only this module writes the particle event ring.
void AcBridge_ResetParticleCapture(AcParticleEvents* events, uint32_t epoch);
bool AcBridge_InstallParticleCaptureHooks();
bool AcBridge_ParticleCaptureHooksPresent();
bool AcBridge_ParticleCaptureReady();
// Called under the existing EndScene park; a refused removal leaves hooks live.
bool AcBridge_RemoveParticleCaptureHooks(uint32_t renderThreadId);

// Called outside object_walk's SEH gather, before its balanced frame publication.
// Object pointers correspond exactly to objects[0..count). Copies a census and
// copies current occupied slots and drains completed operations under one capture
// lock; both snapshots have the same exclusive event_sequence. No native pointers escape.
void AcBridge_GatherParticleFrame(uintptr_t base, const uintptr_t* objectPointers,
    const AcObject* objects, uint32_t count, bool inWorld,
    AcParticleFrame* out, AcParticleVisualFrame* visuals, AcParticleEvents* events);

// GameSky visits anonymous roots outside the world-object census. Observe their
// drawn particle children in traversal order, on the same render thread.
bool AcBridge_AppendOriginalViewSkyParticles(uintptr_t root, AcOriginalViewSkyParticleFrame& out);
