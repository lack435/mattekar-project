// legacy_frame_capture.cpp -- ADR 0022 P1 CPU final-frame producer.

#include <windows.h>
#include <d3d9.h>
#include <stdint.h>
#include <string.h>

#include "legacy_frame_capture.h"
#include "ac_legacy_frame_policy.h"
#include "client_performance.h"
#include "client_ui_hide_policy.h"
#include "diag_log.h"

namespace {
    AcBridgeShared* g_shared = nullptr;
    AcLegacyFrameShared* g_frames = nullptr;
    IDirect3DSurface9* g_staging = nullptr;
    // A new request first copies the post-toggle backbuffer into device-local
    // storage. The next active attempt performs the synchronous readback while
    // staging its successor, keeping first-frame identity without making the
    // initiating EndScene wait on the GPU readback.
    IDirect3DSurface9* g_captureTargets[2] = {nullptr, nullptr};
    UINT g_stagingW = 0;
    UINT g_stagingH = 0;
    D3DFORMAT g_stagingFormat = D3DFMT_UNKNOWN;
    AcLegacyCapturePipelineState g_pipeline = {};
    uint32_t g_bridgeEpoch = 0;
    uint32_t g_frameSequence = 0;
    uint32_t g_prewarms = 0;
    uint32_t g_dropped = 0;
    DWORD g_lastCaptureAttempt = 0;
    uint32_t g_consecutiveFailures = 0;
    bool g_resetting = false;
    bool g_lastConsumerReady = false;

    // v155: Original View without the client's own UI (client_ui_hide_policy.h). The bridge
    // writes SceneTool.RenderUIObjects only after the one instruction that reads it matches
    // (`mov al,[0x818C0C]` in SceneTool::EndFrame, live-read 2026-10-31); otherwise it never
    // touches the byte and Original View keeps the client's UI.
    uint8_t* const CLIENT_RENDER_UI_OBJECTS = reinterpret_cast<uint8_t*>(0x00818C0Cu);
    const uint8_t* const END_FRAME_UI_TEST = reinterpret_cast<const uint8_t*>(0x0043FD3Eu);
    const uint8_t END_FRAME_UI_TEST_SIG[] = { 0xA0, 0x0C, 0x8C, 0x81, 0x00 };
    AcClientUiHideState g_clientUi = {};
    int g_clientUiUsable = -1; // -1 unchecked, 0 refused, 1 matched

    bool ClientUiUsable() {
        if (g_clientUiUsable < 0) {
            bool matched = false;
            __try {
                matched = memcmp(END_FRAME_UI_TEST, END_FRAME_UI_TEST_SIG,
                                 sizeof(END_FRAME_UI_TEST_SIG)) == 0;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                matched = false;
            }
            g_clientUiUsable = matched ? 1 : 0;
            if (!matched) {
                AcBridge_DiagLog("legacy-view: SceneTool::EndFrame UI test does not match; "
                                 "Original View keeps the client's UI");
            }
        }
        return g_clientUiUsable == 1;
    }

    // The bridge holds the byte at 0 for a request: what the descriptor acknowledges.
    bool ClientUiHidden() {
        return g_clientUi.applied && g_clientUiUsable == 1 && *CLIENT_RENDER_UI_OBJECTS == 0u;
    }

    // Returns true when this call changed the byte, so the backbuffer of the frame just drawn
    // still shows the previous state.
    bool ApplyClientUi(bool wantHidden) {
        if (!g_clientUi.applied && !wantHidden) return false;
        if (!ClientUiUsable()) return false;
        const int write = AcClientUiHide_Step(&g_clientUi, wantHidden ? 1 : 0,
                                              *CLIENT_RENDER_UI_OBJECTS);
        if (write < 0) return false;
        *CLIENT_RENDER_UI_OBJECTS = static_cast<uint8_t>(write);
        return true;
    }

    struct ControlSnapshot {
        uint32_t flags;
        uint32_t request;
        uint32_t heartbeat;
        bool valid;
    };

    ControlSnapshot ReadControl() {
        ControlSnapshot out = {};
        if (!g_shared) return out;
        const AcLegacyViewControl& control = g_shared->legacy_view.control;
        const uint32_t seq0 = control.seq;
        if ((seq0 & 1u) != 0u) return out;
        _ReadBarrier();
        out.flags = control.flags;
        out.request = control.request_seq;
        out.heartbeat = control.heartbeat_ms;
        _ReadBarrier();
        if (control.seq != seq0) return ControlSnapshot{};
        const DWORD age = GetTickCount() - out.heartbeat;
        out.valid = (out.flags & AC_LEGACY_CONTROL_CONSUMER_READY) != 0u &&
                    out.heartbeat != 0u && age <= 1000u;
        return out;
    }

    bool IsRequested(const ControlSnapshot& control) {
        return control.valid &&
               (control.flags & AC_LEGACY_CONTROL_REQUESTED) != 0u &&
               control.request != 0u &&
               g_prewarms >= AC_LEGACY_FRAME_PREWARM_READS && !g_resetting;
    }

    void PublishDescriptor(uint32_t flags, uint32_t request, uint32_t width,
                           uint32_t height, uint32_t pitch, uint32_t format,
                           uint32_t slot, uint32_t failure,
                           uint32_t captureTickMs) {
        if (!g_shared) return;
        AcLegacyFrameDescriptor& d = g_shared->legacy_view.descriptor;
        AcBridge_LegacyDescriptorBegin(&d);
        d.frame_version = AC_LEGACY_FRAME_PROTOCOL_VERSION;
        d.flags = flags | (ClientUiHidden() ? AC_LEGACY_FRAME_CLIENT_UI_HIDDEN : 0u);
        d.request_seq = request;
        d.bridge_epoch = g_bridgeEpoch;
        d.frame_sequence = g_frameSequence;
        d.width = width;
        d.height = height;
        d.pitch = pitch;
        d.format = format;
        d.color_space = AC_LEGACY_COLOR_SRGB;
        d.slot_index = slot;
        d.capture_tick_ms = captureTickMs;
        d.failure = failure;
        d.prewarm_count = g_prewarms;
        d.dropped_frames = g_dropped;
        AcBridge_LegacyDescriptorEnd(&d);
    }

    void PublishStatus(uint32_t flags, uint32_t failure) {
        PublishDescriptor(flags, 0, 0, 0, 0, 0, 0, failure, GetTickCount());
    }

    void ReleaseCaptureResources() {
        if (g_staging) {
            g_staging->Release();
            g_staging = nullptr;
        }
        for (int i = 0; i < 2; ++i) {
            if (g_captureTargets[i]) {
                g_captureTargets[i]->Release();
                g_captureTargets[i] = nullptr;
            }
        }
        g_stagingW = g_stagingH = 0;
        g_stagingFormat = D3DFMT_UNKNOWN;
        g_pipeline.pending_target = -1;
        g_pipeline.pending_capture_tick_ms = 0u;
    }

    bool EnsureCaptureResources(IDirect3DDevice9* dev,
                                const D3DSURFACE_DESC& desc) {
        if (g_staging && g_captureTargets[0] && g_captureTargets[1] &&
            g_stagingW == desc.Width && g_stagingH == desc.Height &&
            g_stagingFormat == desc.Format) {
            return true;
        }
        ReleaseCaptureResources();
        if (FAILED(dev->CreateOffscreenPlainSurface(desc.Width, desc.Height,
            desc.Format, D3DPOOL_SYSTEMMEM, &g_staging, nullptr))) {
            return false;
        }
        for (int i = 0; i < 2; ++i) {
            if (FAILED(dev->CreateRenderTarget(desc.Width, desc.Height, desc.Format,
                D3DMULTISAMPLE_NONE, 0, FALSE, &g_captureTargets[i], nullptr))) {
                ReleaseCaptureResources();
                return false;
            }
        }
        g_stagingW = desc.Width;
        g_stagingH = desc.Height;
        g_stagingFormat = desc.Format;
        return true;
    }

    enum class CaptureResult {
        Failed,
        Staged,
        Published,
    };

    bool StageBackbuffer(IDirect3DDevice9* dev, IDirect3DSurface9* backbuffer,
                         int targetIndex) {
        if (!dev || !backbuffer || targetIndex < 0 || targetIndex >= 2 ||
            !g_captureTargets[targetIndex]) {
            return false;
        }
        if (FAILED(dev->StretchRect(backbuffer, nullptr,
            g_captureTargets[targetIndex], nullptr, D3DTEXF_NONE))) {
            return false;
        }
        g_pipeline.pending_target = targetIndex;
        g_pipeline.pending_capture_tick_ms = GetTickCount();
        return true;
    }

    CaptureResult Capture(IDirect3DDevice9* dev, uint32_t request,
                          bool publishPresent) {
        if (!dev || !g_frames) return CaptureResult::Failed;
        IDirect3DSurface9* backbuffer = nullptr;
        if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer)) ||
            !backbuffer) {
            return CaptureResult::Failed;
        }
        D3DSURFACE_DESC desc = {};
        const bool supported = SUCCEEDED(backbuffer->GetDesc(&desc)) &&
            desc.Width > 0 && desc.Height > 0 &&
            desc.Width <= AC_LEGACY_FRAME_MAX_W &&
            desc.Height <= AC_LEGACY_FRAME_MAX_H &&
            (desc.Format == D3DFMT_A8R8G8B8 || desc.Format == D3DFMT_X8R8G8B8);
        if (!supported) {
            backbuffer->Release();
            ++g_dropped;
            PublishStatus(AC_LEGACY_FRAME_FAILED,
                (desc.Width > AC_LEGACY_FRAME_MAX_W || desc.Height > AC_LEGACY_FRAME_MAX_H)
                    ? AC_LEGACY_FAILURE_UNSUPPORTED_SIZE
                    : AC_LEGACY_FAILURE_UNSUPPORTED_FORMAT);
            return CaptureResult::Failed;
        }
        if (!EnsureCaptureResources(dev, desc)) {
            backbuffer->Release();
            ++g_dropped;
            return CaptureResult::Failed;
        }
        if (g_pipeline.pending_target < 0) {
            const bool staged = StageBackbuffer(dev, backbuffer, 0);
            backbuffer->Release();
            if (!staged) {
                ++g_dropped;
                return CaptureResult::Failed;
            }
            return CaptureResult::Staged;
        }

        const int readTarget = g_pipeline.pending_target;
        const uint32_t readCaptureTickMs = g_pipeline.pending_capture_tick_ms;
        if (FAILED(dev->GetRenderTargetData(g_captureTargets[readTarget], g_staging))) {
            backbuffer->Release();
            ++g_dropped;
            // A D3D9 readback can miss transiently during focus, portal, or
            // device activity. Retain the last good descriptor; the bounded
            // retry cadence and consumer stale policy own recovery/fallback.
            return CaptureResult::Failed;
        }
        g_pipeline.pending_target = -1;
        g_pipeline.pending_capture_tick_ms = 0u;
        const bool stagedNext = StageBackbuffer(dev, backbuffer, 1 - readTarget);
        backbuffer->Release();
        if (!stagedNext) ++g_dropped;

        D3DLOCKED_RECT locked = {};
        const HRESULT lockResult = g_staging->LockRect(&locked, nullptr, D3DLOCK_READONLY);
        if (FAILED(lockResult)) {
            ++g_dropped;
            return CaptureResult::Failed;
        }
        if (!locked.pBits || locked.Pitch < static_cast<INT>(desc.Width * 4u)) {
            g_staging->UnlockRect();
            ++g_dropped;
            return CaptureResult::Failed;
        }
        const uint32_t pitch = desc.Width * 4u;
        const uint32_t nextSequence = g_frameSequence + 1u == 0u ? 1u : g_frameSequence + 1u;
        const uint32_t slotIndex = nextSequence % AC_LEGACY_FRAME_SLOT_COUNT;
        AcLegacyFrameSlot& slot = g_frames->slots[slotIndex];
        AcBridge_LegacySlotBegin(&slot);
        slot.request_seq = request;
        slot.bridge_epoch = g_bridgeEpoch;
        slot.frame_sequence = nextSequence;
        slot.width = desc.Width;
        slot.height = desc.Height;
        slot.pitch = pitch;
        slot.format = static_cast<uint32_t>(desc.Format);
        const uint8_t* src = static_cast<const uint8_t*>(locked.pBits);
        for (uint32_t y = 0; y < desc.Height; ++y) {
            memcpy(slot.pixels + y * pitch,
                   src + y * static_cast<uint32_t>(locked.Pitch), pitch);
        }
        AcBridge_LegacySlotEnd(&slot);
        g_staging->UnlockRect();

        g_frameSequence = nextSequence;
        if (!publishPresent && g_prewarms < AC_LEGACY_FRAME_PREWARM_READS) ++g_prewarms;
        const uint32_t ready = g_prewarms >= AC_LEGACY_FRAME_PREWARM_READS
            ? AC_LEGACY_FRAME_PRODUCER_READY : AC_LEGACY_FRAME_PREWARMING;
        PublishDescriptor(ready | (publishPresent ? AC_LEGACY_FRAME_PRESENT : 0u),
            publishPresent ? request : 0u, desc.Width, desc.Height, pitch,
            static_cast<uint32_t>(desc.Format), slotIndex, AC_LEGACY_FAILURE_NONE,
            readCaptureTickMs);
        return CaptureResult::Published;
    }

    bool CaptureWhenDue(IDirect3DDevice9* dev, uint32_t request,
                        bool publishPresent, bool force) {
        const DWORD now = GetTickCount();
        if (!AcLegacy_CaptureAttemptDueForMode(now, g_lastCaptureAttempt,
                                               g_consecutiveFailures,
                                               force ? 1 : 0,
                                               publishPresent ? 1 : 0)) {
            return false;
        }
        // Record before either the device-local stage or synchronous readback.
        // Every path, including prewarm and Reset recovery, is then bounded.
        g_lastCaptureAttempt = now;
        const CaptureResult result = Capture(dev, request, publishPresent);
        if (result != CaptureResult::Failed) {
            g_consecutiveFailures = 0;
            return result == CaptureResult::Published;
        }
        if (g_consecutiveFailures != UINT32_MAX) ++g_consecutiveFailures;
        return false;
    }
}

void AcBridge_LegacyFrameInitialize(AcBridgeShared* shared,
                                    AcLegacyFrameShared* frames) {
    g_shared = shared;
    g_frames = frames;
    g_bridgeEpoch = shared ? shared->inventory_extension.header.bridge_epoch : 0u;
    g_frameSequence = 0;
    g_prewarms = 0;
    g_dropped = 0;
    AcLegacy_CapturePipelineReset(&g_pipeline);
    g_lastCaptureAttempt = 0;
    g_consecutiveFailures = 0;
    g_resetting = false;
    g_lastConsumerReady = false;
    if (!g_frames) {
        PublishStatus(AC_LEGACY_FRAME_FAILED, AC_LEGACY_FAILURE_MAPPING_UNAVAILABLE);
    } else {
        PublishStatus(AC_LEGACY_FRAME_NONE, AC_LEGACY_FAILURE_NONE);
    }
}

void AcBridge_LegacyFrameShutdown() {
    ApplyClientUi(false);
    ReleaseCaptureResources();
    if (g_shared) PublishStatus(AC_LEGACY_FRAME_NONE, AC_LEGACY_FAILURE_NONE);
    g_frames = nullptr;
    g_shared = nullptr;
}

bool AcBridge_LegacyFrameRequested() {
    return IsRequested(ReadControl());
}

bool AcBridge_LegacyFrameRawRequested() {
    const ControlSnapshot control = ReadControl();
    return control.valid &&
           (control.flags & AC_LEGACY_CONTROL_REQUESTED) != 0u &&
           control.request != 0u;
}

bool AcBridge_LegacyFrameClientUiHeld() {
    return g_clientUi.applied != 0u;
}

bool AcBridge_LegacyFrameRecoveryRenderDue() {
    if (!g_shared || !g_frames) return false;
    return AcLegacy_RecoveryRenderDue(ReadControl().valid ? 1 : 0, g_resetting ? 1 : 0,
                                      g_prewarms, GetTickCount(), g_lastCaptureAttempt,
                                      g_consecutiveFailures) != 0;
}

void AcBridge_LegacyFrameNoteSkippedTick() {
    if (!g_shared || !g_frames) return;
    if (!g_resetting && g_prewarms >= AC_LEGACY_FRAME_PREWARM_READS) return;
    g_lastCaptureAttempt = GetTickCount();
    if (g_consecutiveFailures != UINT32_MAX) ++g_consecutiveFailures;
}

void AcBridge_LegacyFrameOnReset() {
    ReleaseCaptureResources();
    g_prewarms = 0;
    AcLegacy_CapturePipelineReset(&g_pipeline);
    g_lastCaptureAttempt = 0;
    g_consecutiveFailures = 0;
    g_resetting = true;
    PublishStatus(AC_LEGACY_FRAME_RESETTING, AC_LEGACY_FAILURE_NONE);
}

void AcBridge_LegacyFrameReleaseDeviceResources() {
    AcBridge_LegacyFrameOnReset();
}

void AcBridge_LegacyFrameTick(IDirect3DDevice9* dev) {
    if (!g_shared || !g_frames || !dev) return;
    const ControlSnapshot control = ReadControl();
    const bool clientUiChanged = ApplyClientUi(
        control.valid && (control.flags & AC_LEGACY_CONTROL_REQUESTED) != 0u &&
        control.request != 0u && (control.flags & AC_LEGACY_CONTROL_HIDE_CLIENT_UI) != 0u);
    if (!control.valid) {
        if (g_lastConsumerReady) {
            g_lastConsumerReady = false;
            g_prewarms = 0;
            AcLegacy_CapturePipelineReset(&g_pipeline);
            g_lastCaptureAttempt = 0;
            g_consecutiveFailures = 0;
            ReleaseCaptureResources();
            PublishStatus(AC_LEGACY_FRAME_FAILED, AC_LEGACY_FAILURE_CONSUMER_STALE);
        }
        return;
    }
    if (!g_lastConsumerReady) {
        g_lastConsumerReady = true;
        g_prewarms = 0;
        AcLegacy_CapturePipelineReset(&g_pipeline);
        g_lastCaptureAttempt = 0;
        g_consecutiveFailures = 0;
        ReleaseCaptureResources();
        PublishStatus(AC_LEGACY_FRAME_PREWARMING, AC_LEGACY_FAILURE_NONE);
    }

    // Reset recovery is complete only after a real post-Reset readback succeeds.
    if (g_resetting) {
        if (CaptureWhenDue(dev, 0u, false, false)) g_resetting = false;
        return;
    }

    // Hidden-client landscape reduction is restored between frames. Do not
    // publish the first low-radius frame merely because the UE request arrived
    // one EndScene before HookedFrameSleep could service that transition.
    const bool requested = IsRequested(control) &&
        AcBridge_ClientPerformanceOriginalReady();
    if (requested) {
        // The frame just drawn still has the UI it had before the switch; take the next one.
        if (clientUiChanged) return;
        const bool newRequest = AcLegacy_CaptureObserveRequest(
            &g_pipeline, control.request) != 0;
        CaptureWhenDue(dev, control.request, true, newRequest);
        return;
    }

    if (g_pipeline.request_seq != 0u) {
        AcLegacy_CaptureObserveRequest(&g_pipeline, 0u);
        PublishStatus(AC_LEGACY_FRAME_PRODUCER_READY, AC_LEGACY_FAILURE_NONE);
    }
    if (g_prewarms < AC_LEGACY_FRAME_PREWARM_READS) {
        CaptureWhenDue(dev, 0u, false, false);
    }
}
