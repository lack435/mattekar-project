// message_tap.h -- copy the client's complete game messages into the raw message ring
// (shared/include/ac_message_ring.h; ADR 0059 stage 0, #5023).
#pragma once
#include <windows.h>
#include <stdint.h>

// Create (or reopen) this instance's message-ring section, Global first then Local, and start a
// new epoch. Called from MapSharedState with the same permissive descriptor; failure is
// nonfatal (no messages are published).
bool AcBridge_MessageTapMapSection(unsigned instance, SECURITY_ATTRIBUTES* psa, DWORD writerPid);
void AcBridge_MessageTapUnmapSection();

struct AcPhysicsShadowInput;
struct AcPhysicsShadowFrameStamp;
struct AcPhysicsShadowObject;
struct AcPhysicsShadowStartupObjectV4;
bool AcBridge_PhysicsShadowEnabled();
bool AcBridge_StampPhysicsShadowFrame(AcPhysicsShadowFrameStamp& stamp);
void AcBridge_PhysicsShadowFrame(const AcPhysicsShadowFrameStamp& stamp,
                                 uint64_t frameIndex, uint32_t playerId, uint32_t flags,
                                 const AcPhysicsShadowObject* objects, uint32_t count,
                                 const AcPhysicsShadowStartupObjectV4* startup);
void AcBridge_PhysicsShadowLocalInput(const AcPhysicsShadowInput& input);

// Install / remove the raw message and physics observation detours as a group.
// A prologue that does not match patches nothing. MinHook must be initialized. Removal follows the
// render-leaf contract: it refuses while a detour is active or once one ran on a thread other
// than renderThreadId.
bool AcBridge_InstallMessageTap();
bool AcBridge_RemoveMessageTap(DWORD renderThreadId);
