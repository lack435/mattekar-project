// overlay_capture.cpp -- see overlay_capture.h. ADR 0008 B1a.
//
// Coexistence: the bridge MinHooks the real d3d9!EndScene (world publish); THIS module
// vtable-swaps the device's EndScene *slot* (Decal's detour). Call order per frame:
//   client -> OverlayEndScene (ours) -> Decal detour (draws overlay -> our RT) ->
//   EndSceneO -> bridge MinHook (publishes world) -> real EndScene.
// So both fire; we capture the overlay, the bridge captures the world.

#include <windows.h>
#include <d3d9.h>
#include <stdint.h>
#include <string.h>
#include "overlay_capture.h"
#include "unload_diag.h"
#include "present_hook.h"
#include "decal_reload_policy.h"
#include "legacy_frame_capture.h"
#include "overlay_publish_policy.h"
#include "overlay_capture_policy.h"
#include "diag_log.h"
#include "render_bypass.h"

namespace {
    // COM method signatures (STDMETHODCALLTYPE == __stdcall on x86).
    typedef HRESULT(STDMETHODCALLTYPE* EndSceneFn)(IDirect3DDevice9*);
    typedef HRESULT(STDMETHODCALLTYPE* StretchRectFn)(IDirect3DDevice9*, IDirect3DSurface9*,
        const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE);
    typedef HRESULT(STDMETHODCALLTYPE* ResetFn)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
    typedef void* (__cdecl* HookVTableFn)(void*, unsigned int, void**, void*);
    typedef void* (__cdecl* UnhookVTableFn)(void*, unsigned int, void*, void*);

    HRESULT STDMETHODCALLTYPE OverlayEndScene(IDirect3DDevice9* dev);
    HRESULT STDMETHODCALLTYPE OverlayStretchRect(IDirect3DDevice9* dev,
        IDirect3DSurface9* src, const RECT* srcR, IDirect3DSurface9* dst,
        const RECT* dstR, D3DTEXTUREFILTERTYPE filter);
    HRESULT STDMETHODCALLTYPE OverlayReset(IDirect3DDevice9* dev,
        D3DPRESENT_PARAMETERS* pp);

    const int V_ENDSCENE = 42, V_STRETCHRECT = 34, V_RESET = 16;

    bool  g_installed = false;
    void** g_vtbl = nullptr;             // the real device's vtable
    void* g_origEndScene = nullptr;      // saved slot 42 (Decal's detour)
    void* g_origStretchRect = nullptr;   // saved slot 34
    void* g_origReset = nullptr;         // saved slot 16 (device Reset)
    IDirect3DDevice9*  g_dev = nullptr;
    IDirect3DTexture9* g_myTex = nullptr;     // capture target as a TEXTURE (sampleable for blit-back)
    IDirect3DSurface9* g_myRT = nullptr;      // g_myTex level-0 surface (transparent A8R8G8B8) we redirect onto
    IDirect3DSurface9* g_staging = nullptr;   // SYSTEMMEM readback surface
    IDirect3DSurface9* g_bbSurf = nullptr;    // backbuffer pointer (UNOWNED -- compare only)
    AcOverlay* g_overlay = nullptr;
    UINT g_w = 0, g_h = 0;
    // Dev-only "blit-back": composite the captured overlay back onto the client's own backbuffer
    // so the (normally hidden) acclient window shows Decal live too, for A/B against the UE mirror.
    // Gated on the window being VISIBLE, so production (SW_HIDE) pays nothing. See AcBridge_OverlayBlitBack.
    HWND g_deviceHwnd = nullptr;              // client render window; null => blit gate fails safe (skip)
    IDirect3DStateBlock9* g_blitSB = nullptr; // save/restore all device state around the blit draw
    bool g_sepAlphaBlend = false;             // device supports D3DPMISCCAPS_SEPARATEALPHABLEND
                                              // (queried once at install). Only when true do we
                                              // force "over" alpha + publish AC_OVERLAY_PREMULTIPLIED;
                                              // otherwise the alpha channel would be wrong and the
                                              // reader falls back to a legacy color-key.
    volatile bool g_capturing = false;        // set only across the wrapped detour call
    DWORD g_lastCap = 0;
    bool g_hasCaptured = false;               // false forces the next pass to capture at once
    volatile DWORD g_lastActivity = 0;        // last changed readback or overlay input (#2856)
    volatile LONG g_inFlight = 0;            // OverlayEndScene calls executing (teardown wait)
    volatile LONG g_wrapperEntrySerial = 0;   // every EndScene/StretchRect/Reset wrapper entry
    volatile LONG g_removeFencePending = 0;
    volatile LONG g_removeFenceSerial = 0;
    volatile LONG g_fullProbeArmed = 0;
    volatile DWORD g_fullProbeUntil = 0;       // bounded ADR 0022 P0 suspension lease
    volatile LONG g_fullProbeSuspended = 0;
    volatile LONG g_fullProbeRedirects = 0;
    volatile LONG g_fullProbeReadbacks = 0;
    volatile LONG g_fullProbeBlitBacks = 0;
    bool g_legacyViewActive = false;
    // Serializes vtable-slot writes between the render thread (Reassert, via the EndScene
    // MinHook) and the eject thread (Remove). Without it, a Reassert past its g_installed
    // gate could re-arm the slot AFTER teardown restored it -> a wrapper with a null orig
    // stalls Present. Uncontended enter is cheap (once/frame).
    CRITICAL_SECTION g_slotLock;
    bool g_lockInit = false;

    struct DecalReloadContract {
        HMODULE module;
        HookVTableFn hookVTable;
        UnhookVTableFn unhookVTable;
        void** savedEndScene;
        void** savedReset;
        void* pluginEndScene;
        void* pluginReset;
        void* endSceneTarget;
        void* resetTarget;
        void* stretchRectTarget;
        bool ready;
    };
    DecalReloadContract g_decalReload = {};

    bool AddressInImage(HMODULE module, const void* address) {
        if (!module || !address) return false;
        const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
            reinterpret_cast<const uint8_t*>(module) + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        const uintptr_t value = reinterpret_cast<uintptr_t>(address);
        return value >= base && value < base + nt->OptionalHeader.SizeOfImage;
    }

    bool VerifiedDecalVTableHelpers(HMODULE plugin, HookVTableFn hook, UnhookVTableFn unhook) {
        if (!plugin || !hook || !unhook) return false;
        const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(plugin);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
            reinterpret_cast<const uint8_t*>(plugin) + dos->e_lfanew);
        // The saved Reset target is the pointer immediately before the exported
        // EndSceneO only in the live-verified 2.9.8.3 layout. Pair that layout
        // check with exact helper prologues; any other build remains
        // restart-only.
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.SizeOfImage != 0x6b000u) {
            return false;
        }
        static const uint8_t kHookPrefix[] = {0x8b, 0x44, 0x24, 0x04, 0x53, 0x55, 0x8b, 0x6c,
                                              0x24, 0x18, 0x8b, 0x08, 0x8b, 0x44, 0x24, 0x10,
                                              0x39, 0x2c, 0x81, 0x8d, 0x1c, 0x81, 0x74};
        static const uint8_t kUnhookPrefix[] = {0x8b, 0x44, 0x24, 0x04, 0x53, 0x57, 0x8b, 0x08,
                                                0x8b, 0x44, 0x24, 0x10, 0x8b, 0x1c, 0x81, 0x8d,
                                                0x3c, 0x81, 0x3b, 0x5c, 0x24, 0x18, 0x75};
        const uint8_t* hookCode = reinterpret_cast<const uint8_t*>(hook);
        const uint8_t* unhookCode = reinterpret_cast<const uint8_t*>(unhook);
        return AddressInImage(plugin, hookCode) && AddressInImage(plugin, unhookCode) &&
               AddressInImage(plugin, hookCode + 0x63) &&
               AddressInImage(plugin, unhookCode + 0x51) &&
               memcmp(hookCode, kHookPrefix, sizeof(kHookPrefix)) == 0 &&
               memcmp(unhookCode, kUnhookPrefix, sizeof(kUnhookPrefix)) == 0 &&
               hookCode[0x5a] == 0xc3 && hookCode[0x63] == 0xc3 &&
               unhookCode[0x51] == 0xc3; // every return is plain RET: helpers are __cdecl
    }

    AcBridgeDecalReloadRoutes CurrentDecalRoutes() {
        AcBridgeDecalReloadRoutes routes = {};
        if (!g_vtbl || !g_decalReload.ready) return routes;
        routes.end_scene_current = reinterpret_cast<uintptr_t>(g_vtbl[V_ENDSCENE]);
        routes.reset_current = reinterpret_cast<uintptr_t>(g_vtbl[V_RESET]);
        routes.stretch_rect_current = reinterpret_cast<uintptr_t>(g_vtbl[V_STRETCHRECT]);
        routes.end_scene_wrapper = reinterpret_cast<uintptr_t>(&OverlayEndScene);
        routes.reset_wrapper = reinterpret_cast<uintptr_t>(&OverlayReset);
        routes.stretch_rect_wrapper = reinterpret_cast<uintptr_t>(&OverlayStretchRect);
        routes.plugin_end_scene = reinterpret_cast<uintptr_t>(g_decalReload.pluginEndScene);
        routes.plugin_reset = reinterpret_cast<uintptr_t>(g_decalReload.pluginReset);
        routes.end_scene_target = reinterpret_cast<uintptr_t>(g_decalReload.endSceneTarget);
        routes.reset_target = reinterpret_cast<uintptr_t>(g_decalReload.resetTarget);
        routes.stretch_rect_target = reinterpret_cast<uintptr_t>(g_decalReload.stretchRectTarget);
        routes.plugin_saved_end_scene =
            reinterpret_cast<uintptr_t>(g_decalReload.savedEndScene ? *g_decalReload.savedEndScene : nullptr);
        routes.plugin_saved_reset =
            reinterpret_cast<uintptr_t>(g_decalReload.savedReset ? *g_decalReload.savedReset : nullptr);
        routes.helpers_verified = VerifiedDecalVTableHelpers(g_decalReload.module, g_decalReload.hookVTable,
                                                             g_decalReload.unhookVTable);
        return routes;
    }

    bool ResolveDecalReloadContract() {
        g_decalReload = {};
        HMODULE plugin = GetModuleHandleA("Inject.dll");
        HMODULE d3d9 = GetModuleHandleA("d3d9.dll");
        if (!plugin || !d3d9 || !g_dev || !g_vtbl) return false;

        HookVTableFn hook = reinterpret_cast<HookVTableFn>(GetProcAddress(plugin, "HookVTable"));
        UnhookVTableFn unhook = reinterpret_cast<UnhookVTableFn>(GetProcAddress(plugin, "UnhookVTable"));
        void** savedEndScene = reinterpret_cast<void**>(GetProcAddress(plugin, "EndSceneO"));
        if (!VerifiedDecalVTableHelpers(plugin, hook, unhook) || !savedEndScene ||
            !AddressInImage(plugin, savedEndScene)) {
            return false;
        }
        void** savedReset = savedEndScene - 1;
        if (!AddressInImage(plugin, savedReset)) return false;

        void* endTarget = *savedEndScene;
        void* resetTarget = *savedReset;
        void* presentTarget = AcBridge_GetPresentTarget();
        if (!AddressInImage(plugin, g_origEndScene) || !AddressInImage(plugin, g_origReset) ||
            !AddressInImage(d3d9, endTarget) || endTarget != presentTarget ||
            !AddressInImage(d3d9, resetTarget) || !AddressInImage(d3d9, g_origStretchRect)) {
            return false;
        }

        g_decalReload.module = plugin;
        g_decalReload.hookVTable = hook;
        g_decalReload.unhookVTable = unhook;
        g_decalReload.savedEndScene = savedEndScene;
        g_decalReload.savedReset = savedReset;
        g_decalReload.pluginEndScene = g_origEndScene;
        g_decalReload.pluginReset = g_origReset;
        g_decalReload.endSceneTarget = endTarget;
        g_decalReload.resetTarget = resetTarget;
        g_decalReload.stretchRectTarget = g_origStretchRect;
        g_decalReload.ready = true;
        return true;
    }

    bool RepairOwnedDecalSavedTarget(void** saved, void* target, void* wrapper) {
        if (!saved || !target || !wrapper) return false;
        void* previous = InterlockedCompareExchangePointer(saved, target, wrapper);
        return previous == target || previous == wrapper;
    }

    bool RepairOwnedDecalSavedTargets() {
        if (!g_decalReload.ready) return false;
        const bool endReady = RepairOwnedDecalSavedTarget(
            g_decalReload.savedEndScene, g_decalReload.endSceneTarget,
            reinterpret_cast<void*>(&OverlayEndScene));
        const bool resetReady = RepairOwnedDecalSavedTarget(
            g_decalReload.savedReset, g_decalReload.resetTarget,
            reinterpret_cast<void*>(&OverlayReset));
        return endReady && resetReady;
    }

    bool ResumeDecalRoutes() {
        if (!g_decalReload.ready) return false;
        AcBridgeDecalReloadRoutes routes = CurrentDecalRoutes();
        if (!AcBridge_DecalReloadContractValid(routes)) return false;
        if (!RepairOwnedDecalSavedTargets()) return false;
        routes = CurrentDecalRoutes();
        if (routes.reset_current != routes.plugin_reset ||
            routes.stretch_rect_current != routes.stretch_rect_target) {
            return false;
        }
        if (routes.end_scene_current == routes.end_scene_target) {
            g_decalReload.hookVTable(g_dev, V_ENDSCENE, g_decalReload.savedEndScene,
                                     g_decalReload.pluginEndScene);
        } else if (routes.end_scene_current != routes.plugin_end_scene) {
            return false;
        }
        if (!RepairOwnedDecalSavedTargets()) return false;
        return AcBridge_DecalReloadIsResumed(CurrentDecalRoutes());
    }

    bool SuspendDecalRoutes() {
        if (!g_decalReload.ready) return false;
        AcBridgeDecalReloadRoutes routes = CurrentDecalRoutes();
        if (!AcBridge_DecalReloadCanPrepare(routes)) return false;
        if (!RepairOwnedDecalSavedTargets()) return false;
        routes = CurrentDecalRoutes();
        if (routes.end_scene_current != routes.plugin_end_scene ||
            routes.reset_current != routes.plugin_reset ||
            routes.stretch_rect_current != routes.stretch_rect_target) {
            return false;
        }
        g_decalReload.unhookVTable(g_dev, V_ENDSCENE, g_decalReload.endSceneTarget,
                                   g_decalReload.pluginEndScene);
        if (!RepairOwnedDecalSavedTargets()) return false;
        if (AcBridge_DecalReloadIsDetached(CurrentDecalRoutes())) return true;
        ResumeDecalRoutes();
        return false;
    }

    // Overwrite one vtable pointer, restoring page protection after.
    void PatchSlot(void** vtbl, int idx, void* fn, void** savedOrig) {
        if (savedOrig) *savedOrig = vtbl[idx];
        DWORD old = 0;
        if (VirtualProtect(&vtbl[idx], sizeof(void*), PAGE_READWRITE, &old)) {
            vtbl[idx] = fn;
            VirtualProtect(&vtbl[idx], sizeof(void*), old, &old);
        }
    }

    bool RestoreDecalPluginOnly() {
        if (!g_vtbl || !g_decalReload.ready) return false;
        RepairOwnedDecalSavedTargets(); // repairs only our wrappers; preserves foreign chains
        const AcBridgeDecalReloadRoutes routes = CurrentDecalRoutes();
        const bool knownEnd = routes.end_scene_current == routes.end_scene_wrapper ||
                              routes.end_scene_current == routes.plugin_end_scene ||
                              routes.end_scene_current == routes.end_scene_target;
        const bool knownReset = routes.reset_current == routes.reset_wrapper ||
                                routes.reset_current == routes.plugin_reset;
        const bool knownStretch = routes.stretch_rect_current == routes.stretch_rect_wrapper ||
                                  routes.stretch_rect_current == routes.stretch_rect_target;
        if (!knownEnd || !knownReset || !knownStretch) return false;
        EnterCriticalSection(&g_slotLock);
        PatchSlot(g_vtbl, V_ENDSCENE, g_decalReload.pluginEndScene, nullptr);
        PatchSlot(g_vtbl, V_RESET, g_decalReload.pluginReset, nullptr);
        PatchSlot(g_vtbl, V_STRETCHRECT, g_decalReload.stretchRectTarget, nullptr);
        g_installed = false;
        LeaveCriticalSection(&g_slotLock);
        AcBridge_DiagLog("overlay rollback restored plugin-only routes; capture disabled until client restart");
        return true;
    }

    bool RearmOverlayAfterRefusal() {
        if (!g_vtbl) return true;
        if (GetModuleHandleA("Inject.dll")) {
            if (!g_decalReload.ready || !RepairOwnedDecalSavedTargets()) {
                return RestoreDecalPluginOnly();
            }
            const AcBridgeDecalReloadRoutes routes = CurrentDecalRoutes();
            if (!AcBridge_DecalRouteIs(routes.end_scene_current,
                                       routes.end_scene_wrapper, routes.plugin_end_scene) ||
                !AcBridge_DecalRouteIs(routes.reset_current,
                                       routes.reset_wrapper, routes.plugin_reset) ||
                !AcBridge_DecalRouteIs(routes.stretch_rect_current,
                                       routes.stretch_rect_wrapper, routes.stretch_rect_target)) {
                return RestoreDecalPluginOnly();
            }
        }
        EnterCriticalSection(&g_slotLock);
        PatchSlot(g_vtbl, V_ENDSCENE, reinterpret_cast<void*>(&OverlayEndScene), nullptr);
        PatchSlot(g_vtbl, V_STRETCHRECT, reinterpret_cast<void*>(&OverlayStretchRect), nullptr);
        PatchSlot(g_vtbl, V_RESET, reinterpret_cast<void*>(&OverlayReset), nullptr);
        g_installed = true;
        LeaveCriticalSection(&g_slotLock);
        return true;
    }

    // Create the capture target as a render-target TEXTURE (so it can be both a render target
    // for the redirect/readback AND sampled by the blit-back). g_myRT is its level-0 surface.
    bool CreateCaptureTarget(IDirect3DDevice9* dev) {
        if (FAILED(dev->CreateTexture(g_w, g_h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
            D3DPOOL_DEFAULT, &g_myTex, nullptr))) { g_myTex = nullptr; g_myRT = nullptr; return false; }
        if (FAILED(g_myTex->GetSurfaceLevel(0, &g_myRT))) {
            g_myTex->Release(); g_myTex = nullptr; g_myRT = nullptr; return false;
        }
        return true;
    }
    void ReleaseCaptureTarget() {
        if (g_myRT) { g_myRT->Release(); g_myRT = nullptr; }
        if (g_myTex) { g_myTex->Release(); g_myTex = nullptr; }
    }

    // Re-validate the backbuffer pointer + our RT size before a capture. Handles a device
    // Reset (resolution change / lost device): the backbuffer is recreated at a possibly
    // different address/size, so refresh the (unowned) compare pointer and rebuild our RT
    // + staging if the size changed. Called on the render thread on each capture frame.
    void RefreshTargets(IDirect3DDevice9* dev) {
        IDirect3DSurface9* bb = nullptr;
        if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
        D3DSURFACE_DESC d;
        if (SUCCEEDED(bb->GetDesc(&d))) {
            // Detect a device Reset (Alt-Tab / mode change), NOT just a resolution change: a
            // same-size Reset keeps the dimensions but recreates the swapchain backbuffer (new
            // pointer), destroys all D3DPOOL_DEFAULT resources (our capture texture/RT + staging),
            // AND invalidates state blocks. So rebuild on a changed backbuffer POINTER or size.
            const bool reset = (bb != g_bbSurf) || (d.Width != g_w) || (d.Height != g_h);
            g_bbSurf = bb; // refresh the unowned compare pointer (bb outlives our ref)
            if (reset) {
                ReleaseCaptureTarget();
                if (g_staging) { g_staging->Release(); g_staging = nullptr; }
                if (g_blitSB) { g_blitSB->Release(); g_blitSB = nullptr; } // invalid across Reset -> lazily rebuilt
                if (d.Width && d.Width <= AC_OVERLAY_MAX_W && d.Height <= AC_OVERLAY_MAX_H) {
                    g_w = d.Width; g_h = d.Height;
                    if (!CreateCaptureTarget(dev)) g_w = g_h = 0;
                } else { g_w = g_h = 0; } // too large -> skip capture until a valid size
            }
        }
        bb->Release();
    }

    // Read g_myRT back into the shmem overlay channel (throttled caller). Copies rows
    // TIGHTLY (dest pitch = width*4) so pitch*height can never exceed AC_OVERLAY_MAX_BYTES
    // even when the driver pads the staging pitch (which would otherwise drop max-res frames).
    // True when the readback changed the published frame.
    bool CaptureToShmem() {
        if (!g_overlay || !g_myRT || !g_dev || g_w == 0 || g_h == 0) return false;
        if (!g_staging) {
            if (FAILED(g_dev->CreateOffscreenPlainSurface(g_w, g_h, D3DFMT_A8R8G8B8,
                D3DPOOL_SYSTEMMEM, &g_staging, nullptr))) { g_staging = nullptr; return false; }
        }
        if (FAILED(g_dev->GetRenderTargetData(g_myRT, g_staging))) return false;
        if (g_fullProbeArmed) _InterlockedIncrement(&g_fullProbeReadbacks);
        D3DLOCKED_RECT lr;
        if (FAILED(g_staging->LockRect(&lr, nullptr, D3DLOCK_READONLY))) return false;
        const uint32_t dstPitch = g_w * 4;           // tight rows: dstPitch*h <= MAX always
        const uint32_t need = dstPitch * g_h;
        // Premultiplied color is only guaranteed when we forced separate "over" alpha
        // blending (needs the device cap). If unsupported, the alpha channel is not true
        // coverage, so don't claim premultiplied -- the reader color-keys instead.
        const uint32_t flags = AC_OVERLAY_PRESENT | (g_sepAlphaBlend ? AC_OVERLAY_PREMULTIPLIED : 0u);
        const uint8_t* src = static_cast<const uint8_t*>(lr.pBits);
        // An unchanged frame keeps its sequence, so UE does no per-frame copy or upload while
        // Decal's UI is still (overlay_publish_policy.h).
        bool published = false;
        if (lr.pBits && need <= AC_OVERLAY_MAX_BYTES &&
            !AcOverlay_PublishedFrameMatches(g_overlay, g_w, g_h, D3DFMT_A8R8G8B8, flags,
                                             src, (uint32_t)lr.Pitch)) {
            AcBridge_OverlayBegin(g_overlay);
            for (uint32_t y = 0; y < g_h; ++y)
                memcpy(g_overlay->pixels + y * dstPitch, src + y * (uint32_t)lr.Pitch, dstPitch);
            g_overlay->width = g_w; g_overlay->height = g_h; g_overlay->pitch = dstPitch;
            g_overlay->format = D3DFMT_A8R8G8B8;
            g_overlay->flags = flags;
            AcBridge_OverlayEnd(g_overlay);
            published = true;
        }
        g_staging->UnlockRect();
        return published;
    }

    // Full rate while the overlay is active, the idle rate otherwise (overlay_capture_policy.h).
    bool ShouldCapture() {
        const DWORD now = GetTickCount();
        if (!AcOverlayCaptureDue(AcBridge_RenderBypassWorldSkip(), g_hasCaptured,
                                 now - g_lastCap, now - g_lastActivity)) {
            return false;
        }
        g_lastCap = now;
        g_hasCaptured = true;
        return true;
    }

    bool FullProbeActive() {
        for (;;) {
            if (!g_fullProbeArmed) return false;
            const DWORD until = g_fullProbeUntil;
            if (until != 0 && static_cast<LONG>(until - GetTickCount()) > 0)
                return true;
            if (_InterlockedCompareExchange(
                    reinterpret_cast<volatile LONG*>(&g_fullProbeUntil),
                    0, static_cast<LONG>(until)) == static_cast<LONG>(until)) {
                _InterlockedExchange(&g_fullProbeArmed, 0);
                return false;
            }
            // A concurrent renewal changed the deadline; retry against it.
        }
    }

    // vtbl[34]: while capturing, redirect a backbuffer-dst blit onto our RT so Decal's
    // StretchRect-composited elements (e.g. the top bar) land on our surface too.
    HRESULT STDMETHODCALLTYPE OverlayStretchRect(IDirect3DDevice9* dev, IDirect3DSurface9* src,
        const RECT* srcR, IDirect3DSurface9* dst, const RECT* dstR, D3DTEXTUREFILTERTYPE filter) {
        _InterlockedIncrement(&g_inFlight);
        _InterlockedIncrement(&g_wrapperEntrySerial);
        if (g_capturing && dst == g_bbSurf && g_myRT) dst = g_myRT;
        const HRESULT result = ((StretchRectFn)g_origStretchRect)(dev, src, srcR, dst, dstR, filter);
        _InterlockedDecrement(&g_inFlight);
        return result;
    }

    // vtbl[42]: bracket Decal's overlay pass; on a throttled frame redirect it onto our
    // cleared transparent RT and read it back. Guarded so a mid-teardown call is inert.
    HRESULT STDMETHODCALLTYPE OverlayEndScene(IDirect3DDevice9* dev) {
        _InterlockedIncrement(&g_inFlight);              // teardown waits for this to drain
        _InterlockedIncrement(&g_wrapperEntrySerial);
        void* orig = g_origEndScene;                     // snapshot (reassert may change it)
        HRESULT rc = D3D_OK;
        if (!g_installed || !orig) {
            if (orig) rc = ((EndSceneFn)orig)(dev);      // passthrough (mid-teardown)
            _InterlockedDecrement(&g_inFlight);
            return rc;
        }

        const bool legacyView = AcBridge_LegacyFrameRequested();
        if (legacyView != g_legacyViewActive) {
            g_legacyViewActive = legacyView;
            g_hasCaptured = false; // on return, republish at once rather than at the idle rate
            // Retire the independent alpha channel on entry. On return the next
            // real redirect publishes a newer overlay sequence, so UE cannot
            // flash the pre-Original composite.
            if (legacyView && g_overlay) {
                AcBridge_OverlayBegin(g_overlay);
                g_overlay->width = 0;
                g_overlay->height = 0;
                g_overlay->pitch = 0;
                g_overlay->format = 0;
                g_overlay->flags = AC_OVERLAY_NONE;
                AcBridge_OverlayEnd(g_overlay);
            }
        }
        const bool fullProbe = FullProbeActive();
        if (fullProbe) _InterlockedIncrement(&g_fullProbeSuspended);
        bool cap = !legacyView && !fullProbe && ShouldCapture();
        if (cap) RefreshTargets(dev);                    // handle a device Reset before capturing
        IDirect3DSurface9* oldRT = nullptr;
        // Seed with the D3D9 render-state DEFAULTS so that even if GetRenderState below fails
        // (leaving a var unwritten), the restore still writes a VALID enum -- D3DBLEND and
        // D3DBLENDOP have no 0 member, so restoring 0 would corrupt the device's blend state.
        DWORD sSepAlpha = FALSE, sSrcA = D3DBLEND_ONE, sDstA = D3DBLEND_ZERO, sOpA = D3DBLENDOP_ADD;
        if (cap && g_myRT) {
            if (SUCCEEDED(dev->GetRenderTarget(0, &oldRT))) {
                dev->SetRenderTarget(0, g_myRT);
                dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0x00000000, 1.0f, 0); // transparent
                // B1b: force SEPARATE alpha blending so the alpha channel accumulates true
                // "over" coverage (A_out = As + Ad*(1-As)) independent of Decal's COLOR blend.
                // Decal draws onto our 0-cleared RT with SRCALPHA/INVSRCALPHA color blend, so
                // color lands PREMULTIPLIED (C*A); the reader un-premultiplies. Without this the
                // alpha channel would use the color blend factors (As*As) and come out wrong.
                // Only when the device supports it (else the states are ignored and alpha stays
                // wrong -- we then don't stamp PREMULTIPLIED). Setting these ONCE before Decal's
                // pass is sufficient in practice: verified live that Decal's overlay renderer does
                // not reset the separate-alpha states per draw (the captured alpha is true
                // coverage -- translucent Virindi HUD backgrounds show the world through them).
                if (g_sepAlphaBlend) {
                    dev->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &sSepAlpha);
                    dev->GetRenderState(D3DRS_SRCBLENDALPHA, &sSrcA);
                    dev->GetRenderState(D3DRS_DESTBLENDALPHA, &sDstA);
                    dev->GetRenderState(D3DRS_BLENDOPALPHA, &sOpA);
                    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
                    dev->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ONE);
                    dev->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_INVSRCALPHA);
                    dev->SetRenderState(D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD);
                }
                g_capturing = true;
                if (g_fullProbeArmed) _InterlockedIncrement(&g_fullProbeRedirects);
            } else { cap = false; }
        } else { cap = false; }
        rc = ((EndSceneFn)orig)(dev);                    // Decal composites + EndSceneO(bridge)
        if (cap) {
            g_capturing = false;
            if (g_sepAlphaBlend) {
                dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, sSepAlpha); // restore Decal's states
                dev->SetRenderState(D3DRS_SRCBLENDALPHA, sSrcA);
                dev->SetRenderState(D3DRS_DESTBLENDALPHA, sDstA);
                dev->SetRenderState(D3DRS_BLENDOPALPHA, sOpA);
            }
            dev->SetRenderTarget(0, oldRT);
            if (oldRT) oldRT->Release();
            if (CaptureToShmem()) g_lastActivity = GetTickCount();
        }
        _InterlockedDecrement(&g_inFlight);
        return rc;
    }

    // vtbl[16]: the client Resets its device on logout-to-character-select (and on
    // Alt-Tab / mode change). Reset is REFUSED with D3DERR_INVALIDCALL while any
    // D3DPOOL_DEFAULT resource or state block is still outstanding -- and our capture
    // texture (g_myTex/g_myRT) is default-pool, so without this the client's Reset
    // fails, it retries, and it finally raises a fatal "Could not initialize Direct3D"
    // error and crashes. Release our default-pool resources BEFORE chaining to the real
    // Reset; RefreshTargets rebuilds them on the next capture frame (g_bbSurf=null forces
    // it to treat the next frame as a reset).
    //
    // Threading: this does NOT race capture (EndScene<->Reset are serialized on the one
    // render thread), but it DOES race teardown on the eject thread -- which frees the
    // very resources we release here. So bracket with g_inFlight exactly like
    // OverlayEndScene: teardown (AcBridge_RemoveOverlayCapture) clears g_installed under
    // the slot lock, then waits for g_inFlight to drain before freeing, so once we observe
    // g_installed we own the resources for the duration of this call. Mid-teardown we must
    // NOT touch them (teardown owns them) -- and we still chain to the real Reset so the
    // client's Reset never fails (a failed Reset is the crash we are fixing).
    HRESULT STDMETHODCALLTYPE OverlayReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
        _InterlockedIncrement(&g_inFlight);          // teardown waits for this to drain before freeing
        _InterlockedIncrement(&g_wrapperEntrySerial);
        void* orig = g_origReset;                    // snapshot (reassert may change it)
        if (!g_installed || !orig) {                 // mid-teardown: leave resources to the eject thread
            HRESULT rc = orig ? ((ResetFn)orig)(dev, pp) : D3DERR_INVALIDCALL;
            _InterlockedDecrement(&g_inFlight);
            return rc;
        }
        AcBridge_LegacyFrameOnReset();
        ReleaseCaptureTarget();                      // g_myTex/g_myRT (D3DPOOL_DEFAULT) -- must go before Reset
        if (g_staging) { g_staging->Release(); g_staging = nullptr; }   // systemmem (not required) but rebuilt at new size
        if (g_blitSB)  { g_blitSB->Release();  g_blitSB = nullptr; }    // state block also blocks Reset
        g_bbSurf = nullptr;                          // force RefreshTargets to rebuild against the post-Reset backbuffer
        g_hasCaptured = false;                       // ...on the next pass, not at the idle rate (#2856)
        HRESULT rc = ((ResetFn)orig)(dev, pp);
        _InterlockedDecrement(&g_inFlight);
        return rc;
    }
}

void AcBridge_InstallOverlayCapture(IDirect3DDevice9* dev, AcOverlay* overlay) {
    if (g_installed || !dev || !overlay) return;
    g_legacyViewActive = false;
    g_hasCaptured = false;
    if (!g_lockInit) { InitializeCriticalSection(&g_slotLock); g_lockInit = true; }

    // Backbuffer size + pointer (UNOWNED: get desc, keep the raw pointer for dst
    // comparison only, then release our ref so we never block a device Reset).
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    D3DSURFACE_DESC d;
    if (FAILED(bb->GetDesc(&d)) || d.Width > AC_OVERLAY_MAX_W || d.Height > AC_OVERLAY_MAX_H) {
        bb->Release(); return; // capture too large for the channel -- skip
    }
    g_w = d.Width; g_h = d.Height; g_bbSurf = bb;
    bb->Release();  // drop our ref; g_bbSurf is now unowned, compared by pointer only

    if (!CreateCaptureTarget(dev)) { g_bbSurf = nullptr; return; }

    // Query once whether the device can do separate alpha blending; drives whether we force
    // "over" alpha + advertise premultiplied color (see g_sepAlphaBlend). Baseline on era HW.
    D3DCAPS9 caps;
    g_sepAlphaBlend = SUCCEEDED(dev->GetDeviceCaps(&caps)) &&
        (caps.PrimitiveMiscCaps & D3DPMISCCAPS_SEPARATEALPHABLEND) != 0;

    // The render window (for the blit-back visibility gate). Prefer the swapchain's device
    // window; fall back to the device creation params' focus window. If BOTH are null the gate
    // fails SAFE (skips the blit) so production never pays for it -- see AcBridge_OverlayBlitBack.
    IDirect3DSwapChain9* sc = nullptr;
    if (SUCCEEDED(dev->GetSwapChain(0, &sc)) && sc) {
        D3DPRESENT_PARAMETERS pp;
        if (SUCCEEDED(sc->GetPresentParameters(&pp))) g_deviceHwnd = pp.hDeviceWindow;
        sc->Release();
    }
    if (!g_deviceHwnd) {
        D3DDEVICE_CREATION_PARAMETERS cp;
        if (SUCCEEDED(dev->GetCreationParameters(&cp))) g_deviceHwnd = cp.hFocusWindow;
    }

    g_dev = dev;
    g_overlay = overlay;
    g_vtbl = *reinterpret_cast<void***>(dev);
    PatchSlot(g_vtbl, V_ENDSCENE, (void*)&OverlayEndScene, &g_origEndScene);
    PatchSlot(g_vtbl, V_STRETCHRECT, (void*)&OverlayStretchRect, &g_origStretchRect);
    PatchSlot(g_vtbl, V_RESET, (void*)&OverlayReset, &g_origReset);
    if (GetModuleHandleA("Inject.dll") && !ResolveDecalReloadContract()) {
        AcBridge_DiagLog("Decal overlay active but live-reload contract unsupported; restart-only");
    }
    g_installed = true;
}

void AcBridge_OverlayNoteInput(uint32_t message) {
    if (AcOverlayInputMessage(message)) g_lastActivity = GetTickCount();
}

void AcBridge_OverlayBlitBack(IDirect3DDevice9* dev) {
    // Dev-only: composite the just-captured overlay back onto the client's OWN backbuffer so the
    // dev-visible acclient window shows Decal live too (for A/B against the UE mirror). Called
    // from the bridge's EndScene MinHook -- AFTER Decal drew the overlay onto g_myRT, BEFORE the
    // real EndScene, scene still active, with RT0 == g_myRT. Otherwise the acclient window misses
    // the overlay on capture frames (we redirected it to g_myRT), which reads as a blink/absence.
    // No-op unless we redirected this frame (g_capturing) and premultiplied capture is in effect
    // (so premultiplied-over is the correct composite), and the window is visible (hidden in
    // production -> pay nothing).
    if (!g_installed || !g_capturing || !g_sepAlphaBlend) return;
    if (!g_myTex || !g_bbSurf || g_w == 0 || g_h == 0 || !dev) return;
    // Fail SAFE: skip when the window is hidden (production SW_HIDE) OR its handle is unknown, so
    // production never pays for the blit; only a visible (dev) client gets it.
    if (!g_deviceHwnd || !IsWindowVisible(g_deviceHwnd)) return;
    if (g_fullProbeArmed) _InterlockedIncrement(&g_fullProbeBlitBacks);

    // Save/restore ALL device state around our draw (render/sampler/stage states, textures,
    // shaders, FVF, stream sources). Render targets are NOT part of a state block, so they are
    // saved/restored manually below. Create the block once; if it can't be made, skip the blit.
    if (!g_blitSB) {
        if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &g_blitSB)) || !g_blitSB) { g_blitSB = nullptr; return; }
    }
    IDirect3DSurface9* prevRT = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &prevRT)) || !prevRT) return; // == g_myRT
    if (FAILED(g_blitSB->Capture())) { prevRT->Release(); return; }

    dev->SetRenderTarget(0, g_bbSurf);          // draw onto the client's real backbuffer
    dev->SetPixelShader(nullptr);
    dev->SetVertexShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    dev->SetTexture(0, g_myTex);
    // Premultiplied "over": dst = src + dst*(1 - srcA). Our capture is premultiplied.
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

    const float W = static_cast<float>(g_w), H = static_cast<float>(g_h);
    struct V { float x, y, z, rhw, u, v; };
    const V quad[4] = {                          // pretransformed fullscreen; -0.5 texel offset
        { -0.5f,     -0.5f,     0.f, 1.f, 0.f, 0.f },
        { W - 0.5f,  -0.5f,     0.f, 1.f, 1.f, 0.f },
        { -0.5f,     H - 0.5f,  0.f, 1.f, 0.f, 1.f },
        { W - 0.5f,  H - 0.5f,  0.f, 1.f, 1.f, 1.f },
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(V));

    g_blitSB->Apply();                 // restore all captured state
    dev->SetRenderTarget(0, prevRT);   // RT not covered by the state block -> restore manually
    prevRT->Release();
}

extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_SetFullBackbufferProbe(DWORD durationMs) {
    if (durationMs == 0) {
        g_fullProbeUntil = 0;
        _InterlockedExchange(&g_fullProbeArmed, 0);
        return 1;
    }
    if (!g_installed) return 0;
    if (durationMs > 120000) durationMs = 120000;
    _InterlockedExchange(&g_fullProbeSuspended, 0);
    _InterlockedExchange(&g_fullProbeRedirects, 0);
    _InterlockedExchange(&g_fullProbeReadbacks, 0);
    _InterlockedExchange(&g_fullProbeBlitBacks, 0);
    g_fullProbeUntil = GetTickCount() + durationMs;
    _InterlockedExchange(&g_fullProbeArmed, 1);
    return 1;
}

extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_GetFullBackbufferProbeStat(DWORD selector) {
    switch (selector) {
    case 0: return static_cast<DWORD>(g_fullProbeSuspended);
    case 1: return static_cast<DWORD>(g_fullProbeRedirects);
    case 2: return static_cast<DWORD>(g_fullProbeReadbacks);
    case 3: return static_cast<DWORD>(g_fullProbeBlitBacks);
    default: return 0xffffffffu;
    }
}

bool AcBridge_OverlayUnloadReady() {
    HMODULE plugin = GetModuleHandleA("Inject.dll");
    if (!plugin || !g_vtbl) return true;
    if (!g_decalReload.ready || plugin != g_decalReload.module) return false;

    EnterCriticalSection(&g_slotLock);
    const AcBridgeDecalReloadRoutes routes = CurrentDecalRoutes();
    const bool ready = AcBridge_DecalReloadCanPrepare(routes) ||
                       AcBridge_DecalReloadIsDetached(routes) ||
                       AcBridge_DecalReloadIsResumed(routes);
    LeaveCriticalSection(&g_slotLock);
    return ready;
}

void AcBridge_ReassertOverlayHook() {
    if (!g_installed || !g_vtbl) return;           // cheap unlocked fast-path
    EnterCriticalSection(&g_slotLock);
    // Re-check UNDER the lock: teardown may have set g_installed=false + restored the slot
    // between the fast-path check and here; if so, do NOT re-arm (would strand a null orig).
    if (g_installed && g_vtbl) {
        // Decal re-installs its EndScene vtable hook periodically, evicting our swap. Re-write
        // OUR wrapper back into the slot; do NOT re-adopt the current value as our passthrough
        // (g_origEndScene stays the install-time original, which chains to the real EndScene)
        // so a Decal re-hook that recorded our wrapper can't form a cycle.
        if (g_vtbl[V_ENDSCENE] != reinterpret_cast<void*>(&OverlayEndScene))
            PatchSlot(g_vtbl, V_ENDSCENE, reinterpret_cast<void*>(&OverlayEndScene), nullptr);
        if (g_vtbl[V_STRETCHRECT] != reinterpret_cast<void*>(&OverlayStretchRect))
            PatchSlot(g_vtbl, V_STRETCHRECT, reinterpret_cast<void*>(&OverlayStretchRect), nullptr);
        if (g_vtbl[V_RESET] != reinterpret_cast<void*>(&OverlayReset))
            PatchSlot(g_vtbl, V_RESET, reinterpret_cast<void*>(&OverlayReset), nullptr);
    }
    LeaveCriticalSection(&g_slotLock);
}

bool AcBridge_OverlayResetGuardInstalled() {
    return g_installed && g_vtbl && g_origReset && g_dev && *reinterpret_cast<void***>(g_dev) == g_vtbl;
}

void AcBridge_OverlayOnDeviceReplaced(IDirect3DDevice9* dev) {
    AcBridge_LegacyFrameOnReset();
    _InterlockedIncrement(&g_inFlight);          // teardown waits for this to drain before freeing
    if (g_installed && dev) {
        ReleaseCaptureTarget();
        if (g_staging) { g_staging->Release(); g_staging = nullptr; }
        if (g_blitSB)  { g_blitSB->Release();  g_blitSB = nullptr; }
        g_bbSurf = nullptr;                      // RefreshTargets rebuilds against the new backbuffer
        g_hasCaptured = false;
        g_dev = dev;
        // Each device carries its own vtable, so the wrappers move to the new one: the old
        // vtable gets its own slots back (its device is still alive here), the new one is patched.
        void** const Fresh = *reinterpret_cast<void***>(dev);
        EnterCriticalSection(&g_slotLock);
        if (Fresh != g_vtbl && g_vtbl) {
            if (GetModuleHandleA("Inject.dll")) {
                AcBridge_DiagLog("overlay capture: Decal's routes stay on the old device; the Reset guard, "
                                 "legacy capture and the Decal overlay stay off after the device rebuild");
            } else {
                PatchSlot(g_vtbl, V_ENDSCENE, g_origEndScene, nullptr);
                PatchSlot(g_vtbl, V_STRETCHRECT, g_origStretchRect, nullptr);
                PatchSlot(g_vtbl, V_RESET, g_origReset, nullptr);
                g_vtbl = Fresh;
                PatchSlot(g_vtbl, V_ENDSCENE, (void*)&OverlayEndScene, &g_origEndScene);
                PatchSlot(g_vtbl, V_STRETCHRECT, (void*)&OverlayStretchRect, &g_origStretchRect);
                PatchSlot(g_vtbl, V_RESET, (void*)&OverlayReset, &g_origReset);
            }
        }
        LeaveCriticalSection(&g_slotLock);
    }
    _InterlockedDecrement(&g_inFlight);
}

bool AcBridge_RemoveOverlayCapture() {
    const bool decalPresent = GetModuleHandleA("Inject.dll") != nullptr;
    bool decalSuspended = false;
    auto refuse = [&decalSuspended, decalPresent](const char* reason) -> bool {
        AcBridge_NoteUnloadRefusal(reason);
        if (decalPresent && decalSuspended) {
            bool resumed = false;
            for (int i = 0; i < 3 && !resumed; ++i) {
                resumed = ResumeDecalRoutes();
                if (!resumed) Sleep(1);
            }
            if (!resumed) {
                AcBridge_DiagLog("overlay unload rollback could not resume Decal EndScene");
            } else {
                decalSuspended = false;
            }
        }
        if (!RearmOverlayAfterRefusal()) {
            AcBridge_DiagLog("overlay unload rollback FAILED; bridge remains loaded");
        }
        return false;
    };

    // Restore the slots + stop reassert atomically w.r.t. the render thread's Reassert, so no
    // Reassert can re-arm the slot after this point (it re-checks g_installed under the lock).
    if (g_installed) {
        EnterCriticalSection(&g_slotLock);
        g_installed = false;
        if (g_vtbl) {
            if (g_origEndScene)    PatchSlot(g_vtbl, V_ENDSCENE, g_origEndScene, nullptr);
            if (g_origStretchRect) PatchSlot(g_vtbl, V_STRETCHRECT, g_origStretchRect, nullptr);
            if (g_origReset)       PatchSlot(g_vtbl, V_RESET, g_origReset, nullptr);
        }
        LeaveCriticalSection(&g_slotLock);
        // AC uses one render thread. A thread may have loaded our old vtable
        // pointer just before the slot restore without entering the wrapper (and
        // incrementing g_inFlight) yet. Record the main EndScene serial after
        // restoring, then require that render thread to cross a later EndScene.
        // Any stale wrapper call must cross that same hook before it can return.
        InterlockedExchange(&g_removeFenceSerial, AcBridge_GetPresentSerial());
        InterlockedExchange(&g_removeFencePending, 1);
    }

    // Briefly remove only Decal's EndScene route through its signature-verified
    // helper. Reset stays plugin-owned throughout: bypassing that handler during
    // an Alt-Tab, mode change, or logout can make D3D9 Reset fail. The render
    // fences below then prove no plugin callback still holds this DLL's EndScene
    // wrapper. Unknown plugin builds never reach this mutation.
    if (decalPresent && g_vtbl) {
        if (!g_decalReload.ready || !SuspendDecalRoutes()) {
            return refuse("[acbridge] overlay unload refused: Decal EndScene detach failed\n");
        }
        decalSuspended = true;
    }

    if (g_removeFencePending) {
        const LONG fence = InterlockedCompareExchange(&g_removeFenceSerial, 0, 0);
        for (int i = 0; i < 1000 && AcBridge_GetPresentSerial() == fence; ++i) Sleep(5);
        if (AcBridge_GetPresentSerial() == fence) {
            return refuse("[acbridge] overlay unload refused: render fence stalled\n");
        }
        InterlockedExchange(&g_removeFencePending, 0);
    }
    // Wait for any in-flight OverlayEndScene to finish before freeing its surfaces -- a
    // timeout is only an unload refusal, never permission to free live resources or code.
    // Wait OUTSIDE the lock so a concurrent (now no-op) Reassert is not blocked here.
    for (int i = 0; i < 1000 && g_inFlight != 0; ++i) Sleep(5); // up to ~5s
    if (g_inFlight != 0) {
        return refuse("[acbridge] overlay unload refused: wrapper call did not drain\n");
    }
    // The route can be clean while a caller still holds a wrapper pointer that
    // it loaded before the restore. Require three later main EndScene crossings
    // with no new wrapper entry. Any late EndScene/StretchRect/Reset entry resets
    // the stability window; a stalled renderer refuses unload after five seconds.
    LONG stableEntry = InterlockedCompareExchange(&g_wrapperEntrySerial, 0, 0);
    LONG lastPresent = AcBridge_GetPresentSerial();
    int stablePresents = 0;
    int detachRepairs = 0;
    for (int i = 0; i < 1000 && stablePresents < 3; ++i) {
        Sleep(5);
        const LONG entry = InterlockedCompareExchange(&g_wrapperEntrySerial, 0, 0);
        const LONG present = AcBridge_GetPresentSerial();
        if (decalSuspended && !AcBridge_DecalReloadIsDetached(CurrentDecalRoutes())) {
            if (++detachRepairs > 3 || !SuspendDecalRoutes()) {
                return refuse("[acbridge] overlay unload refused: Decal reattached during fence\n");
            }
            stableEntry = InterlockedCompareExchange(&g_wrapperEntrySerial, 0, 0);
            lastPresent = AcBridge_GetPresentSerial();
            stablePresents = 0;
        } else if (entry != stableEntry || g_inFlight != 0) {
            stableEntry = entry;
            stablePresents = 0;
        } else if (present != lastPresent) {
            ++stablePresents;
        }
        lastPresent = present;
    }
    if (stablePresents < 3 || g_inFlight != 0) {
        return refuse("[acbridge] overlay unload refused: stable wrapper fence timed out\n");
    }
    // A periodic plugin re-hook can race the first repair after the fence. Do a
    // final route audit before freeing anything. If it retained/reinstalled one
    // of our wrappers, repair it and require a fresh render fence on the next
    // preparation attempt; the injector leaves this DLL loaded meanwhile.
    bool repairedLateRoute = false;
    if (g_vtbl) {
        EnterCriticalSection(&g_slotLock);
        if (g_vtbl[V_ENDSCENE] == reinterpret_cast<void*>(&OverlayEndScene)) {
            PatchSlot(g_vtbl, V_ENDSCENE,
                      decalSuspended ? g_decalReload.endSceneTarget : g_origEndScene, nullptr);
            repairedLateRoute = true;
        }
        if (g_vtbl[V_STRETCHRECT] == reinterpret_cast<void*>(&OverlayStretchRect)) {
            PatchSlot(g_vtbl, V_STRETCHRECT, g_origStretchRect, nullptr);
            repairedLateRoute = true;
        }
        if (g_vtbl[V_RESET] == reinterpret_cast<void*>(&OverlayReset)) {
            PatchSlot(g_vtbl, V_RESET, g_origReset, nullptr);
            repairedLateRoute = true;
        }
        LeaveCriticalSection(&g_slotLock);
    }
    if (decalSuspended) {
        void* previousEnd = InterlockedCompareExchangePointer(
            g_decalReload.savedEndScene, g_decalReload.endSceneTarget,
            reinterpret_cast<void*>(&OverlayEndScene));
        if (previousEnd == reinterpret_cast<void*>(&OverlayEndScene)) {
            repairedLateRoute = true;
        } else if (previousEnd != g_decalReload.endSceneTarget) {
            return refuse("[acbridge] overlay unload refused: foreign EndScene owner observed\n");
        }
        void* previousReset = InterlockedCompareExchangePointer(
            g_decalReload.savedReset, g_decalReload.resetTarget,
            reinterpret_cast<void*>(&OverlayReset));
        if (previousReset == reinterpret_cast<void*>(&OverlayReset)) {
            repairedLateRoute = true;
        } else if (previousReset != g_decalReload.resetTarget) {
            return refuse("[acbridge] overlay unload refused: foreign Reset owner observed\n");
        }
    }
    if (repairedLateRoute) {
        InterlockedExchange(&g_removeFenceSerial, AcBridge_GetPresentSerial());
        InterlockedExchange(&g_removeFencePending, 1);
        return refuse("[acbridge] overlay unload refused: late wrapper route repaired; retry required\n");
    }

    if (decalSuspended) {
        const AcBridgeDecalReloadRoutes routes = CurrentDecalRoutes();
        if (!AcBridge_DecalReloadIsDetached(routes)) {
            return refuse("[acbridge] overlay unload refused: detached route audit failed\n");
        }
        const LONG resumeFence = AcBridge_GetPresentSerial();
        const LONG resumeEntry = InterlockedCompareExchange(&g_wrapperEntrySerial, 0, 0);
        bool resumed = false;
        for (int i = 0; i < 3 && !resumed; ++i) {
            resumed = ResumeDecalRoutes();
            if (!resumed) Sleep(1);
        }
        if (!resumed) {
            return refuse("[acbridge] overlay unload refused: Decal EndScene resume failed\n");
        }
        decalSuspended = false;
        // One later plugin -> saved EndScene -> bridge crossing proves that the
        // restored plugin route is live before any bridge code is freed.
        for (int i = 0; i < 1000 && AcBridge_GetPresentSerial() == resumeFence; ++i) Sleep(5);
        if (AcBridge_GetPresentSerial() == resumeFence ||
            InterlockedCompareExchange(&g_wrapperEntrySerial, 0, 0) != resumeEntry ||
            g_inFlight != 0 || !AcBridge_DecalReloadIsResumed(CurrentDecalRoutes())) {
            return refuse("[acbridge] overlay unload refused: post-resume proof failed\n");
        }
    }

    ReleaseCaptureTarget();
    if (g_staging) { g_staging->Release(); g_staging = nullptr; }
    if (g_blitSB) { g_blitSB->Release(); g_blitSB = nullptr; }
    g_dev = nullptr; g_overlay = nullptr; g_bbSurf = nullptr; g_deviceHwnd = nullptr;
    g_vtbl = nullptr; g_origEndScene = nullptr; g_origStretchRect = nullptr; g_origReset = nullptr;
    g_legacyViewActive = false;
    g_decalReload = {};
    return true;
}
