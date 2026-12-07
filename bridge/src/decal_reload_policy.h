// decal_reload_policy.h -- pure fail-closed policy for the Decal vtable handoff.
#pragma once

#include <stdint.h>

struct AcBridgeDecalReloadRoutes {
    uintptr_t end_scene_current;
    uintptr_t reset_current;
    uintptr_t stretch_rect_current;
    uintptr_t end_scene_wrapper;
    uintptr_t reset_wrapper;
    uintptr_t stretch_rect_wrapper;
    uintptr_t plugin_end_scene;
    uintptr_t plugin_reset;
    uintptr_t end_scene_target;
    uintptr_t reset_target;
    uintptr_t stretch_rect_target;
    uintptr_t plugin_saved_end_scene;
    uintptr_t plugin_saved_reset;
    bool helpers_verified;
};

inline bool AcBridge_DecalRouteIs(uintptr_t value, uintptr_t a, uintptr_t b) {
    return value == a || value == b;
}

inline bool AcBridge_DecalReloadContractValid(const AcBridgeDecalReloadRoutes& r) {
    if (!r.helpers_verified || !r.end_scene_current || !r.reset_current ||
            !r.stretch_rect_current || !r.end_scene_wrapper || !r.reset_wrapper ||
            !r.stretch_rect_wrapper || !r.plugin_end_scene || !r.plugin_reset ||
            !r.end_scene_target || !r.reset_target || !r.stretch_rect_target) {
        return false;
    }
    if (r.plugin_end_scene == r.end_scene_target || r.plugin_reset == r.reset_target) {
        return false;
    }
    return true;
}

// Before teardown, each overlapped route must be owned by exactly one known
// participant. The plugin's saved originals may temporarily contain a bridge
// wrapper if its re-hook raced our per-frame reassert; compare-and-swap repairs
// only that wrapper to the install-time corroborated D3D9 target.
inline bool AcBridge_DecalReloadCanPrepare(const AcBridgeDecalReloadRoutes& r) {
    if (!AcBridge_DecalReloadContractValid(r)) return false;
    return AcBridge_DecalRouteIs(
               r.end_scene_current, r.end_scene_wrapper, r.plugin_end_scene) &&
           AcBridge_DecalRouteIs(
               r.reset_current, r.reset_wrapper, r.plugin_reset) &&
           AcBridge_DecalRouteIs(
               r.stretch_rect_current, r.stretch_rect_wrapper, r.stretch_rect_target) &&
           AcBridge_DecalRouteIs(
               r.plugin_saved_end_scene, r.end_scene_target, r.end_scene_wrapper) &&
           AcBridge_DecalRouteIs(
               r.plugin_saved_reset, r.reset_target, r.reset_wrapper);
}

inline bool AcBridge_DecalReloadIsDetached(const AcBridgeDecalReloadRoutes& r) {
    return AcBridge_DecalReloadContractValid(r) &&
           r.end_scene_current == r.end_scene_target &&
           r.reset_current == r.plugin_reset &&
           r.stretch_rect_current == r.stretch_rect_target &&
           r.plugin_saved_end_scene == r.end_scene_target &&
           r.plugin_saved_reset == r.reset_target;
}

inline bool AcBridge_DecalReloadIsResumed(const AcBridgeDecalReloadRoutes& r) {
    return AcBridge_DecalReloadContractValid(r) &&
           r.end_scene_current == r.plugin_end_scene &&
           r.reset_current == r.plugin_reset &&
           r.stretch_rect_current == r.stretch_rect_target &&
           r.plugin_saved_end_scene == r.end_scene_target &&
           r.plugin_saved_reset == r.reset_target;
}
