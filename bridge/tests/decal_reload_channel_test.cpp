#include <assert.h>
#include <stdint.h>

#include "decal_reload_policy.h"

namespace {
    const uintptr_t kEndWrapper = 0x1000;
    const uintptr_t kResetWrapper = 0x1100;
    const uintptr_t kStretchWrapper = 0x1200;
    const uintptr_t kPluginEnd = 0x2000;
    const uintptr_t kPluginReset = 0x2100;
    const uintptr_t kEndTarget = 0x3000;
    const uintptr_t kResetTarget = 0x3100;
    const uintptr_t kStretchTarget = 0x3200;

    AcBridgeDecalReloadRoutes LiveRoutes() {
        AcBridgeDecalReloadRoutes r = {};
        r.end_scene_current = kEndWrapper;
        r.reset_current = kResetWrapper;
        r.stretch_rect_current = kStretchWrapper;
        r.end_scene_wrapper = kEndWrapper;
        r.reset_wrapper = kResetWrapper;
        r.stretch_rect_wrapper = kStretchWrapper;
        r.plugin_end_scene = kPluginEnd;
        r.plugin_reset = kPluginReset;
        r.end_scene_target = kEndTarget;
        r.reset_target = kResetTarget;
        r.stretch_rect_target = kStretchTarget;
        r.plugin_saved_end_scene = kEndTarget;
        r.plugin_saved_reset = kResetTarget;
        r.helpers_verified = true;
        return r;
    }
}

int main() {
    AcBridgeDecalReloadRoutes routes = LiveRoutes();
    assert(AcBridge_DecalReloadCanPrepare(routes));
    assert(!AcBridge_DecalReloadIsDetached(routes));
    assert(!AcBridge_DecalReloadIsResumed(routes));

    // A plugin re-hook may have retained one wrapper. It is repairable only
    // because the install-time corroborated D3D9 target remains in the contract.
    routes.plugin_saved_end_scene = kEndWrapper;
    routes.plugin_saved_reset = kResetWrapper;
    assert(AcBridge_DecalReloadCanPrepare(routes));

    routes = LiveRoutes();
    routes.helpers_verified = false;
    assert(!AcBridge_DecalReloadCanPrepare(routes));
    routes = LiveRoutes();
    routes.end_scene_current = 0xdead;
    assert(!AcBridge_DecalReloadCanPrepare(routes));
    routes = LiveRoutes();
    routes.reset_current = 0xbeef;
    assert(!AcBridge_DecalReloadCanPrepare(routes));
    routes = LiveRoutes();
    routes.stretch_rect_current = 0xcafe;
    assert(!AcBridge_DecalReloadCanPrepare(routes));
    routes = LiveRoutes();
    routes.plugin_saved_end_scene = 0xf00d;
    assert(!AcBridge_DecalReloadCanPrepare(routes));
    routes = LiveRoutes();
    routes.plugin_saved_reset = 0xbad;
    assert(!AcBridge_DecalReloadCanPrepare(routes));

    routes = LiveRoutes();
    routes.end_scene_current = kEndTarget;
    routes.reset_current = kPluginReset;
    routes.stretch_rect_current = kStretchTarget;
    assert(AcBridge_DecalReloadIsDetached(routes));
    assert(!AcBridge_DecalReloadIsResumed(routes));
    routes.helpers_verified = false;
    assert(!AcBridge_DecalReloadIsDetached(routes));

    routes.helpers_verified = true;
    routes.end_scene_current = kPluginEnd;
    routes.reset_current = kPluginReset;
    assert(!AcBridge_DecalReloadIsDetached(routes));
    assert(AcBridge_DecalReloadIsResumed(routes));
    routes.helpers_verified = false;
    assert(!AcBridge_DecalReloadIsResumed(routes));

    routes.helpers_verified = true;
    routes.plugin_saved_end_scene = kEndWrapper;
    assert(!AcBridge_DecalReloadIsResumed(routes));
    return 0;
}
