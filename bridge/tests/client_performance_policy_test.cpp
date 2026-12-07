#include <cassert>
#include <cstdint>

#include "client_performance_policy.h"

int main() {
    // Match retail's non-linear quality shift and the encoded terrain LOD.
    assert(AcClientPerformance_TextureExtent(1024u, 8u, 0u, 0x40048c69u) == 256u);
    assert(AcClientPerformance_TextureExtent(1024u, 8u, 1u, 0x40048c69u) == 128u);
    assert(AcClientPerformance_TextureExtent(1024u, 8u, 2u, 0x40048c69u) == 64u);
    assert(AcClientPerformance_TextureExtent(1024u, 8u, 3u, 0x40048c69u) == 16u);
    assert(AcClientPerformance_TextureExtent(1024u, 8u, 3u, 0xf0048c69u) == 8u);
    assert(AcClientPerformance_TextureExtent(1024u, 8u, 4u, 0x40048c69u) == 0u);
    assert(AcClientPerformance_TextureExtent(1024u, 8u, 0u, 0x00048c69u) == 0u);
    assert(AcClientPerformance_TextureExtent(0u, 8u, 0u, 0x40048c69u) == 0u);
    assert(AcClientPerformance_TextureExtent(1024u, 0u, 0u, 0x40048c69u) == 0u);
    assert(AcClientPerformance_ShouldUpgradeTexture(16u, 16u, 256u));
    assert(AcClientPerformance_ShouldUpgradeTexture(256u, 16u, 256u));
    assert(!AcClientPerformance_ShouldUpgradeTexture(256u, 256u, 256u));
    assert(!AcClientPerformance_ShouldUpgradeTexture(256u, 256u, 16u));
    assert(!AcClientPerformance_ShouldUpgradeTexture(0u, 0u, 0u));
    // One scan always progresses; time, build count, and scan count all bound a tick.
    assert(AcClientPerformance_CanAdvanceTextureRefresh(0u, 0u, 10.0, 0));
    assert(AcClientPerformance_CanAdvanceTextureRefresh(1u, 1u, 1.9, 0));
    assert(!AcClientPerformance_CanAdvanceTextureRefresh(1u, 1u, 2.0, 0));
    assert(!AcClientPerformance_CanAdvanceTextureRefresh(4u, 4u, 0.0, 0));
    assert(!AcClientPerformance_CanAdvanceTextureRefresh(512u, 0u, 0.0, 0));
    assert(AcClientPerformance_CanAdvanceTextureRefresh(4u, 4u, 2.0, 1));
    assert(!AcClientPerformance_CanAdvanceTextureRefresh(32u, 32u, 0.0, 1));
    assert(!AcClientPerformance_CanAdvanceTextureRefresh(1u, 1u, 8.0, 1));

    assert(AcClientPerformance_IsValidTexturePreference(0u));
    assert(AcClientPerformance_IsValidTexturePreference(4u));
    assert(!AcClientPerformance_IsValidTexturePreference(5u));
    assert(!AcClientPerformance_IsValidTexturePreference(UINT32_MAX));
    assert(AcClientPerformance_PlayerTextureQuality(0u) == 0u);
    assert(AcClientPerformance_PlayerTextureQuality(1u) == 0u);
    assert(AcClientPerformance_PlayerTextureQuality(2u) == 1u);
    assert(AcClientPerformance_PlayerTextureQuality(3u) == 2u);
    assert(AcClientPerformance_PlayerTextureQuality(4u) ==
        AC_CLIENT_PERFORMANCE_VERY_LOW_TEXTURE_QUALITY);
    assert(AcClientPerformance_ShouldReduceTextures(1, 0, 0));
    assert(!AcClientPerformance_ShouldReduceTextures(0, 0, 0));
    assert(!AcClientPerformance_ShouldReduceTextures(1, 1, 0));
    assert(!AcClientPerformance_ShouldReduceTextures(1, 0, 1));

    assert(AcClientPerformance_IsValidRadius(3u));
    assert(AcClientPerformance_IsValidRadius(25u));
    assert(!AcClientPerformance_IsValidRadius(0u));
    assert(!AcClientPerformance_IsValidRadius(26u));

    // The intercept remains armed before/through world transitions; in_world
    // only controls whether the policy initiates its own radius change.
    assert(AcClientPerformance_ShouldIntercept(1, 0, 0));
    assert(!AcClientPerformance_ShouldIntercept(0, 0, 0));
    assert(!AcClientPerformance_ShouldIntercept(1, 1, 0));
    assert(!AcClientPerformance_ShouldIntercept(1, 0, 1));

    assert(AcClientPerformance_ShouldClamp(1, 1, 0, 0));
    assert(!AcClientPerformance_ShouldClamp(0, 1, 0, 0));
    assert(!AcClientPerformance_ShouldClamp(1, 0, 0, 0));
    assert(!AcClientPerformance_ShouldClamp(1, 1, 1, 0));
    assert(!AcClientPerformance_ShouldClamp(1, 1, 0, 1));

    // An installed controller owns restore acknowledgement even if the eject
    // thread observes low_applied == 0 while a slow clamp is still in flight.
    assert(!AcClientPerformance_RequestThreadMayAckRestore(1, 1));
    assert(AcClientPerformance_RequestThreadMayAckRestore(0, 1));
    assert(AcClientPerformance_RequestThreadMayAckRestore(1, 0));

    // #1414: the eject ack depends on the state that outlives the DLL (generation
    // quality + radius), never on the progressive cosmetic refresh finishing.
    assert(AcClientPerformance_UnloadRestoreComplete(1, 0, 1));
    assert(AcClientPerformance_UnloadRestoreComplete(1, 0, 0));
    assert(!AcClientPerformance_UnloadRestoreComplete(0, 0, 0));
    assert(!AcClientPerformance_UnloadRestoreComplete(1, 1, 0));

    assert(AcClientPerformance_LandscapeShapeSettled(25u, 51u, 1u, 0, 25u, 0));
    assert(!AcClientPerformance_LandscapeShapeSettled(3u, 51u, 1u, 0, 25u, 0));
    assert(!AcClientPerformance_LandscapeShapeSettled(25u, 50u, 1u, 0, 25u, 0));
    assert(!AcClientPerformance_LandscapeShapeSettled(25u, 51u, 0u, 0, 25u, 0));
    assert(!AcClientPerformance_LandscapeShapeSettled(25u, 51u, 1u, 1, 25u, 0));
    // A dungeon never allocates land blocks (live: radius 3, width 7, blocks null), so an
    // interior viewer settles on shape alone; radius, width and blocking still apply there.
    assert(AcClientPerformance_LandscapeShapeSettled(3u, 7u, 0u, 0, 3u, 1));
    assert(!AcClientPerformance_LandscapeShapeSettled(25u, 51u, 0u, 0, 3u, 1));
    assert(!AcClientPerformance_LandscapeShapeSettled(3u, 7u, 0u, 1, 3u, 1));
    assert(AcClientPerformance_IsEnvCell(0x01250126u));
    assert(AcClientPerformance_IsEnvCell(0xA9B40100u));
    assert(!AcClientPerformance_IsEnvCell(0xA9B40019u));
    assert(!AcClientPerformance_IsEnvCell(0u));

    assert(AcClientPerformance_CaptureReady(0, 1, 0));
    assert(AcClientPerformance_CaptureReady(1, 0, 0));
    assert(!AcClientPerformance_CaptureReady(1, 1, 0));
    assert(AcClientPerformance_CaptureReady(1, 1, 1));
    return 0;
}
