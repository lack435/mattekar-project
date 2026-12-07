// playscript_hook.h -- capture the client's scripted-effect plays (spell cast
// flashes, projectile trails, impact bursts, torch flickers) so UE can replay
// each PhysicsScript's particle emitters on the mirrored actor (protocol v20).
#pragma once
#include "ac_bridge_protocol.h"

// Install / remove the inline hook on CPhysicsObj::play_script_internal. These
// assume MinHook is ALREADY initialized (the present hook owns MH_Initialize/
// Uninitialize), so call them between AcBridge_InstallPresentHook and
// AcBridge_RemovePresentHook. Failure is non-fatal (no script events published).
bool AcBridge_InstallPlayScriptHook();
// renderThreadId is the directly-observed EndScene thread. Removal is intended
// to run while that thread is parked at the outermost EndScene tail and refuses
// if this leaf has ever been observed on another thread or is still active.
bool AcBridge_RemovePlayScriptHook(uint32_t renderThreadId);

// Drain captured (object_id, script_id) plays into the shared script-event ring,
// appending each and publishing it by bumping ring->seq. Called from the publish
// tick (render thread). Safe against the capture side (takes the capture lock).
void AcBridge_PublishScriptEvents(AcScriptEvents* ring);
