// legacy_frame_capture.h -- ADR 0022 independently versioned final-frame transport.
#pragma once

#include <d3d9.h>
#include "ac_bridge_protocol.h"

// The mappings are created by dllmain with the same namespace/security policy as
// AcBridgeShared. The capture module owns only D3D resources and publications.
void AcBridge_LegacyFrameInitialize(AcBridgeShared* shared,
                                    AcLegacyFrameShared* frames);
void AcBridge_LegacyFrameShutdown();

// Called from the final owned EndScene seam after compatible plugin drawing and
// after the real EndScene, so device-local staging is outside BeginScene/EndScene.
// Dormant after the bounded 15-read prewarm unless UE has a fresh request.
void AcBridge_LegacyFrameTick(IDirect3DDevice9* dev);

// Overlay capture asks this before redirecting Decal. A requested Original View
// must let every compatible overlay render directly into the real backbuffer.
bool AcBridge_LegacyFrameRequested();

// ADR 0044: the RAW control request (consumer ready + requested), without the prewarm
// admission above. The render-mode policy forces RENDER on this; prewarm then accumulates in
// EndScene and AcBridge_LegacyFrameRequested() keeps gating capture as before. Using the
// admission predicate for the mode would deadlock: prewarm reads only happen in EndScene.
bool AcBridge_LegacyFrameRawRequested();

// v155: the bridge holds the client's UI byte off. Rendering stays forced until the frame tick
// puts it back, so a request that clears while the policy would pick SIM_ONLY (no EndScene, no
// tick) never strands the client without its UI.
bool AcBridge_LegacyFrameClientUiHeld();

// ADR 0044: a consumer is attached, the producer is still RESETTING or PREWARMING, and the next
// dormant capture attempt is due. The render-mode policy forces RENDER on this so a hidden
// SIM_ONLY client can reach producer-ready at all: UE admits no request (and so no RAW request)
// before it. Main thread (the client is single-threaded; this is the EndScene thread too).
bool AcBridge_LegacyFrameRecoveryRenderDue();

// An EndScene ran but the tick above could not (the real EndScene failed, e.g. after a failed
// Reset). Counts as a failed attempt while recovering, so the recovery render backs off to its
// 1 s ceiling instead of forcing RENDER every iteration. No-op once the producer is ready.
void AcBridge_LegacyFrameNoteSkippedTick();

// Device Reset invalidates the staging/prewarm guarantee. The next successful
// final-frame reads rebuild it before entry is eligible again.
void AcBridge_LegacyFrameOnReset();

// Teardown releases default-pool resources while the Reset guard is still
// installed. A refused unload can safely rebuild through normal Reset recovery.
void AcBridge_LegacyFrameReleaseDeviceResources();
