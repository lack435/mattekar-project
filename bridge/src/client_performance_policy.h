// client_performance_policy.h -- pure hidden-client landscape policy.
#pragma once

#include <stdint.h>

#define AC_CLIENT_PERFORMANCE_VERY_LOW_RADIUS 3u
#define AC_CLIENT_PERFORMANCE_MAX_RADIUS 25u
#define AC_CLIENT_PERFORMANCE_SETTLE_FRAMES 2u
#define AC_CLIENT_PERFORMANCE_VERY_LOW_TEXTURE_QUALITY 3u
#define AC_CLIENT_PERFORMANCE_TEXTURE_SCAN_LIMIT 512u

// The retail TexMerge table uses shifts {0, 1, 2, 4}, not the UI enum values.
static inline uint32_t AcClientPerformance_TextureExtent(
    uint32_t BaseSize, uint32_t MinimumSize, uint32_t Quality, uint32_t SurfaceCode)
{
    const uint32_t Divisor = SurfaceCode >> 28;
    if (Quality > 3u || Divisor == 0u || BaseSize == 0u || MinimumSize == 0u) {
        return 0u;
    }
    const uint32_t Shift = Quality == 3u ? 4u : Quality;
    const uint32_t Extent = (BaseSize >> Shift) / Divisor;
    return Extent < MinimumSize ? MinimumSize : Extent;
}

static inline int AcClientPerformance_ShouldUpgradeTexture(
    uint32_t Width, uint32_t Height, uint32_t DesiredExtent)
{
    // Retain sharper cached surfaces, including on the return to Mattekar.
    return DesiredExtent != 0u && (Width < DesiredExtent || Height < DesiredExtent);
}

static inline int AcClientPerformance_CanAdvanceTextureRefresh(
    uint32_t Inspected, uint32_t Rebuilt, double ElapsedMs, int FinishingUnload)
{
    const uint32_t BuildLimit = FinishingUnload ? 32u : 4u;
    const double BudgetMs = FinishingUnload ? 8.0 : 2.0;
    return Inspected < AC_CLIENT_PERFORMANCE_TEXTURE_SCAN_LIMIT && Rebuilt < BuildLimit &&
        (Inspected == 0u || ElapsedMs < BudgetMs);
}

// UI values: Very High=0, High=1, Medium=2, Low=3, Very Low=4.
// The renderer combines Very High/High at quality 0; the high-res source
// selection stays a preference and must never be overwritten by this policy.
static inline int AcClientPerformance_IsValidTexturePreference(uint32_t Preference)
{
    return Preference <= 4u;
}

static inline uint32_t AcClientPerformance_PlayerTextureQuality(uint32_t Preference)
{
    return Preference == 0u ? 0u : Preference - 1u;
}

static inline int AcClientPerformance_ShouldReduceTextures(
    int InWorld, int OriginalViewRequested, int RestoreForUnload)
{
    // Unlike the residency-radius optimization, this also covers the visible
    // development client backing an editor session.
    return InWorld && !OriginalViewRequested && !RestoreForUnload;
}

static inline int AcClientPerformance_IsValidRadius(uint32_t radius)
{
    return radius > 0u && radius <= AC_CLIENT_PERFORMANCE_MAX_RADIUS;
}

static inline int AcClientPerformance_ShouldIntercept(
    int window_hide_active,
    int original_view_requested,
    int restore_for_unload)
{
    return window_hide_active && !original_view_requested && !restore_for_unload;
}

static inline int AcClientPerformance_ShouldClamp(
    int window_hide_active,
    int in_world,
    int original_view_requested,
    int restore_for_unload)
{
    return in_world && AcClientPerformance_ShouldIntercept(
        window_hide_active, original_view_requested, restore_for_unload);
}

static inline int AcClientPerformance_RequestThreadMayAckRestore(
    int controller_available,
    int controller_tick_hook_enabled)
{
    // When the controller exists, only its FrameSleep tick may acknowledge.
    // Sampling low_applied on the eject thread races a clamp already in progress.
    // A controller without its tick hook cannot ever service the rendezvous.
    return !controller_available || !controller_tick_hook_enabled;
}

// Unload (eject) restore rendezvous. The eject thread may proceed once the state
// that OUTLIVES this DLL is retail again: the derived terrain generation quality
// (new cache entries build at the player's preference) and the landscape radius.
// The progressive re-sharpening of already-cached low-resolution terrain surfaces
// is cosmetic and its total duration scales with the cached surface count, so it
// must never gate the ack: a fixed eject wait behind it refused every hot-swap on
// a populated landscape (#1414). Pending refresh work is abandoned on unload.
static inline int AcClientPerformance_UnloadRestoreComplete(
    int generation_restored, int low_radius_applied, int refresh_pending)
{
    (void)refresh_pending;
    return generation_restored && !low_radius_applied;
}

// Interior (EnvCell) ids use cell indices 0x100 and up; outdoor land cells are 0x01-0x40.
static inline int AcClientPerformance_IsEnvCell(uint32_t cell_id)
{
    return (cell_id & 0xFFFFu) >= 0x100u;
}

static inline int AcClientPerformance_LandscapeShapeSettled(
    uint32_t radius,
    uint32_t width,
    uintptr_t land_blocks,
    int blocking_for_cells,
    uint32_t expected_radius,
    int viewer_in_envcell)
{
    // A dungeon has no terrain: LScape keeps the requested radius/width but never
    // allocates land blocks (live: radius 3, width 7, blocks null in 0x01250126), so
    // requiring blocks there left the restore unsettled forever and Original View
    // never admitted capture. Outdoors the blocks remain the "landscape is loaded" proof.
    return radius == expected_radius &&
           width == expected_radius * 2u + 1u &&
           (land_blocks != 0u || viewer_in_envcell) && !blocking_for_cells;
}

static inline int AcClientPerformance_CaptureReady(
    int controller_available,
    int window_hide_active,
    int original_radius_ready)
{
    // Fail open when the target build or main-thread hook is unavailable: the
    // optimization did not change retail state, so Original View needs no wait.
    return !controller_available || !window_hide_active || original_radius_ready;
}
