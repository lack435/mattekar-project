// cursor_cert.cpp -- ADR 0024 cursor-conformance journal producer (bridge side).
//
// The x86 platform shim: it reads the run token out of the acclient environment,
// OPENS the runner-created mapping (never creates it), validates the control
// record, and hands the mapping to the shared producer core in
// shared/include/ac_cursor_cert_producer.h, which owns every rule the two
// producers must agree on (seqlock control read, proven-live controller,
// per-generation rollover, coalescing). What is left here is genuinely
// platform-specific: the environment, the mapping, and the clock.
//
// Enabled only when acclient was launched with AC_CURSOR_CERT_TOKEN. Runs on the
// same Present thread as every cursor writer, so the ring stays single-writer.
// When disabled, every entry point returns before touching shared memory.

#include <windows.h>
#include <psapi.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>

#include "client_module.h"

#include "cursor_cert.h"
#include "ac_bridge_protocol.h"
#include "ac_cursor_cert_producer.h"

namespace {
    HANDLE g_mapping = nullptr;
    AcCursorCertJournal* g_journal = nullptr;
    bool g_enabled = false;
    uint32_t g_bridgeEpoch = 0u;
    int64_t g_qpcFrequency = 0;
    uintptr_t g_clientBase = 0u;
    AcCursorState g_latestCursorState = {};
    bool g_haveLatestCursorState = false;
    AcCursorCertEvent g_pendingReloadClientObservation = {};
    AcCursorState g_pendingReloadState = {};
    uint32_t g_pendingReloadEventFlags = 0u;
    bool g_reloadProducer = false;
    bool g_reloadPairCompleted = false;
    bool g_reloadPairInvalid = false;
    bool g_reloadClientRecorded = false;
    bool g_pendingReloadClient = false;
    bool g_pendingReloadBridge = false;
    AcCursorCertWriter g_producer;

    constexpr DWORD kClientImageSize = 0x56D000u;
    constexpr uint32_t kOriginalViewHoverScenarioId = 6u;
    constexpr uint32_t kBridgeReloadScenarioId = 7u;
    // SmartBox's completed found-object IID (the legacy symbol is click_object_id;
    // see re/offsets/original-view-target-cursor.md and re/chorizite/smartbox-camera.md).
    // Read-only and certification-only: it never drives picking or cursor state.
    constexpr uintptr_t kPickedObjectIidRva = 0x43DA44u;

    bool ReadJoinControl(AcCursorCertJournal* journal,
                         uint32_t tokenHash,
                         uint32_t& producer) {
        if (journal == nullptr) return false;
        AcCursorCertControl snapshot;
        if (!AcCursorCert_ReadControl(&journal->control, &snapshot) ||
            !AcCursorCert_ControlIsJoinable(&snapshot, tokenHash) ||
            snapshot.spare_active > 1u) {
            return false;
        }
        producer = snapshot.spare_active != 0u
            ? AC_CURSOR_CERT_PRODUCER_BRIDGE_SPARE
            : AC_CURSOR_CERT_PRODUCER_BRIDGE;
        if (snapshot.spare_active != 0u &&
            snapshot.scenario_id != kBridgeReloadScenarioId) {
            return false;
        }
        // The ABI has one initial bridge slot and one reload spare. Neither may
        // be reclaimed: Attach resets a ring, so accepting stale claim/evidence
        // here would erase the only record that lets the evaluator distinguish
        // the supported first reload from an unsupported second reinjection.
        const AcCursorCertRing& ring = journal->rings[producer];
        if (!AcCursorCert_RingIsPristineForClaim(
                &ring, producer, snapshot.scenario_generation)) {
            return false;
        }
        return true;
    }

    uint64_t NowNs() {
        LARGE_INTEGER now;
        if (g_qpcFrequency == 0 || !QueryPerformanceCounter(&now)) return 0u;
        // Scale to nanoseconds without overflow: (ticks / freq) * 1e9.
        const int64_t whole = now.QuadPart / g_qpcFrequency;
        const int64_t rem = now.QuadPart % g_qpcFrequency;
        return static_cast<uint64_t>(whole) * 1000000000ull +
            static_cast<uint64_t>(rem * 1000000000ll / g_qpcFrequency);
    }

    uint32_t ReadPickedObjectIid() {
        if (g_clientBase == 0u) return 0u;
        __try {
            return *reinterpret_cast<volatile uint32_t*>(
                g_clientBase + kPickedObjectIidRva);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0u;
        }
    }

    bool ResolveClientImage() {
        g_clientBase = 0u;
        HMODULE client = GetModuleHandleW(nullptr);
        if (client == nullptr) return false;

        wchar_t path[MAX_PATH] = {};
        const DWORD pathLength = GetModuleFileNameW(client, path, MAX_PATH);
        if (pathLength == 0u || pathLength >= MAX_PATH) return false;
        const wchar_t* fileName = wcsrchr(path, L'\\');
        fileName = fileName != nullptr ? fileName + 1 : path;
        if (!AcIsClientFileName(fileName)) return false;  // acclient.exe or the loader copy (#3127)

        typedef BOOL(WINAPI* GetModuleInfoFn)(HANDLE, HMODULE, LPMODULEINFO, DWORD);
        GetModuleInfoFn getModuleInfo = reinterpret_cast<GetModuleInfoFn>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                           "K32GetModuleInformation"));
        MODULEINFO info = {};
        if (getModuleInfo == nullptr ||
            !getModuleInfo(GetCurrentProcess(), client, &info, sizeof(info)) ||
            info.SizeOfImage != kClientImageSize) {
            return false;
        }
        g_clientBase = reinterpret_cast<uintptr_t>(client);
        return true;
    }

    void FillBridgeObservation(AcCursorCertEvent* event,
                               const AcCursorState& state,
                               uint32_t eventFlags,
                               bool includeWorldPick) {
        event->event_flags |= eventFlags;
        event->source_did = state.source_did;
        event->hotspot_x = state.hotspot_x;
        event->hotspot_y = state.hotspot_y;
        event->role = state.role;
        event->mode = state.mode;
        event->cursor_flags = state.flags;
        event->busy_counter = state.busy_counter;
        event->classification = state.classification;
        event->application_generation = state.application_generation;
        event->input_fence = state.input_fence;
        event->commit_seq = state.commit_seq;
        if (state.input_fence != 0u) {
            event->event_flags |= AC_CURSOR_CERT_EVENT_POST_DISPATCH;
        }
        if (includeWorldPick && ReadPickedObjectIid() != 0u) {
            event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_WORLD_HOVER_TARGET;
        }
    }

    void FillClientObservation(AcCursorCertEvent* event,
                               uint32_t sourceDid,
                               int32_t hotspotX,
                               int32_t hotspotY,
                               uint32_t role,
                               uint32_t mode,
                               int32_t busyCounter,
                               uint32_t applicationGeneration,
                               uint32_t inputFence,
                               uint32_t eventFlags) {
        event->source_did = sourceDid;
        event->hotspot_x = hotspotX;
        event->hotspot_y = hotspotY;
        event->role = role;
        event->mode = mode;
        event->busy_counter = busyCounter;
        event->application_generation = applicationGeneration;
        event->input_fence = inputFence;
        event->event_flags |= eventFlags;
        if (inputFence != 0u) {
            event->event_flags |= AC_CURSOR_CERT_EVENT_POST_DISPATCH;
        }
    }

    bool PendingClientMatchesBridge(const AcCursorState& state,
                                    uint32_t eventFlags) {
        const AcCursorCertEvent& client = g_pendingReloadClientObservation;
        uint32_t normalizedFlags = eventFlags;
        if (state.input_fence != 0u) {
            normalizedFlags |= AC_CURSOR_CERT_EVENT_POST_DISPATCH;
        }
        return client.source_did == state.source_did &&
            client.hotspot_x == state.hotspot_x &&
            client.hotspot_y == state.hotspot_y &&
            client.role == state.role && client.mode == state.mode &&
            client.busy_counter == state.busy_counter &&
            client.application_generation == state.application_generation &&
            client.input_fence == state.input_fence &&
            client.event_flags == normalizedFlags;
    }

    void PublishPendingReloadEvents(uint64_t now) {
        if (!g_reloadProducer || g_reloadPairCompleted || g_reloadPairInvalid) return;
        if (g_pendingReloadClient) {
            AcCursorCertEvent* client = g_producer.Begin(
                AC_CURSOR_CERT_BOUNDARY_CLIENT, now);
            if (client == nullptr) return;
            FillClientObservation(client,
                g_pendingReloadClientObservation.source_did,
                g_pendingReloadClientObservation.hotspot_x,
                g_pendingReloadClientObservation.hotspot_y,
                g_pendingReloadClientObservation.role,
                g_pendingReloadClientObservation.mode,
                g_pendingReloadClientObservation.busy_counter,
                g_pendingReloadClientObservation.application_generation,
                g_pendingReloadClientObservation.input_fence,
                g_pendingReloadClientObservation.event_flags);
            g_producer.Commit(now);
            g_pendingReloadClient = false;
            g_reloadClientRecorded = true;
            SecureZeroMemory(&g_pendingReloadClientObservation,
                sizeof(g_pendingReloadClientObservation));
        }
        if (g_pendingReloadBridge) {
            AcCursorCertEvent* bridge = g_producer.Begin(
                AC_CURSOR_CERT_BOUNDARY_BRIDGE, now);
            if (bridge == nullptr) return;
            FillBridgeObservation(bridge, g_pendingReloadState,
                g_pendingReloadEventFlags, false);
            g_producer.Commit(now);
            g_pendingReloadBridge = false;
            g_reloadPairCompleted = g_reloadClientRecorded;
            SecureZeroMemory(&g_pendingReloadState, sizeof(g_pendingReloadState));
        }
    }
}  // namespace

void AcCursorCert_Init(uint32_t bridgeEpoch) {
    if (bridgeEpoch == 0u) return;  // wait until the bridge epoch is established
    if (g_enabled && bridgeEpoch == g_bridgeEpoch) return;

    char token[128];
    const DWORD length = GetEnvironmentVariableA(
        AC_CURSOR_CERT_TOKEN_ENV, token, sizeof(token));
    if (length == 0u || length >= sizeof(token)) return;  // no token: not a cert run

    // A changed epoch must not retain this writer view. The pristine-slot guard
    // below then rejects an unsupported attempt to reclaim either fixed ring.
    if (g_journal != nullptr) AcCursorCert_Shutdown();

    char name[256];
    const uint32_t hash = AcCursorCert_TokenHash(token);
    wsprintfA(name, "%s%08x", AC_CURSOR_CERT_SHMEM_PREFIX, hash);
    SecureZeroMemory(token, sizeof(token));  // do not retain the raw token

    HANDLE mapping = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name);
    if (mapping == nullptr) return;  // runner has not created the journal
    void* view = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0,
                               sizeof(AcCursorCertJournal));
    if (view == nullptr) { CloseHandle(mapping); return; }

    AcCursorCertJournal* journal = static_cast<AcCursorCertJournal*>(view);
    uint32_t producer = AC_CURSOR_CERT_PRODUCER_COUNT;
    if (!ReadJoinControl(journal, hash, producer)) {
        UnmapViewOfFile(view);
        CloseHandle(mapping);
        return;
    }

    LARGE_INTEGER frequency;
    g_qpcFrequency = QueryPerformanceFrequency(&frequency) ? frequency.QuadPart : 0;

    g_producer.Attach(journal, producer, bridgeEpoch, NowNs());
    if (!g_producer.Attached()) {
        UnmapViewOfFile(view);
        CloseHandle(mapping);
        g_qpcFrequency = 0;
        return;
    }
    g_mapping = mapping;
    g_journal = journal;
    g_bridgeEpoch = bridgeEpoch;
    // A wrong retail image makes the fixed-RVA fixture observer unavailable,
    // which fails the scenario's target guard closed as status 2.
    ResolveClientImage();
    g_reloadProducer = producer == AC_CURSOR_CERT_PRODUCER_BRIDGE_SPARE;
    g_reloadPairCompleted = false;
    g_reloadPairInvalid = false;
    g_reloadClientRecorded = false;
    g_pendingReloadClient = false;
    g_pendingReloadBridge = false;
    g_enabled = true;
}

void AcCursorCert_Shutdown() {
    g_enabled = false;
    g_producer.Detach();
    if (g_journal != nullptr) { UnmapViewOfFile(g_journal); g_journal = nullptr; }
    if (g_mapping != nullptr) { CloseHandle(g_mapping); g_mapping = nullptr; }
    g_bridgeEpoch = 0u;
    g_clientBase = 0u;
    g_haveLatestCursorState = false;
    g_reloadProducer = false;
    g_reloadPairCompleted = false;
    g_reloadPairInvalid = false;
    g_reloadClientRecorded = false;
    g_pendingReloadClient = false;
    g_pendingReloadBridge = false;
    g_pendingReloadEventFlags = 0u;
    SecureZeroMemory(&g_latestCursorState, sizeof(g_latestCursorState));
    SecureZeroMemory(&g_pendingReloadClientObservation,
        sizeof(g_pendingReloadClientObservation));
    SecureZeroMemory(&g_pendingReloadState, sizeof(g_pendingReloadState));
}

bool AcCursorCert_Enabled() { return g_enabled; }

void AcCursorCert_Tick() {
    // Coalescing publishes on BREAK rather than mutating an already-published
    // event, so the run that is still open when an interval ends needs a periodic
    // flush to become visible. Cheap: a no-op unless a run is open and its window
    // has closed.
    if (!g_enabled) return;
    const uint64_t start = NowNs();
    PublishPendingReloadEvents(start);
    // Cert-only per-frame mirror of the latest published cursor plus the current
    // client world pick. This makes target presence contemporaneous with DWELL,
    // rather than relying on a stale pre-ARM selection proof. The shared writer
    // coalesces identical observations, so the normal full-rate path stays bounded.
    uint32_t scenarioId = 0u;
    if (g_haveLatestCursorState && g_clientBase != 0u &&
        g_producer.CurrentScenario(scenarioId) &&
        scenarioId == kOriginalViewHoverScenarioId) {
        AcCursorCertEvent* event = g_producer.Begin(
            AC_CURSOR_CERT_BOUNDARY_BRIDGE, start);
        if (event != nullptr) {
            FillBridgeObservation(event, g_latestCursorState,
                AC_CURSOR_CERT_EVENT_FIXTURE_OBSERVATION, true);
            g_producer.Commit(start);
        }
    }
    g_producer.Flush(start);
    const uint64_t end = NowNs();
    g_producer.AddFrameCost(end >= start ? end - start : 0u);
    // Tick is the once-per-frame upkeep call, so it is the frame boundary for cost telemetry:
    // fold this frame's accumulated journal cost (the prior frame's emits plus this Flush) into
    // the per-generation cost stats. (ADR 0024 C1d-A.)
    g_producer.CommitFrameCost();
}

void AcCursorCert_EmitClient(uint32_t sourceDid, int32_t hotspotX, int32_t hotspotY,
    uint32_t role, uint32_t mode, int32_t busyCounter,
    uint32_t applicationGeneration, uint32_t inputFence, uint32_t eventFlags) {
    if (!g_enabled) return;
    const uint64_t now = NowNs();
    if (g_reloadProducer && g_reloadPairInvalid) {
        const uint64_t end = NowNs();
        g_producer.AddFrameCost(end >= now ? end - now : 0u);
        return;
    }
    const bool captureReloadPair = g_reloadProducer && !g_reloadPairCompleted;
    if (captureReloadPair) {
        // Only the first production CLIENT/BRIDGE pair on the promoted spare is
        // the reload epoch-restamp. A later same-frame pair supersedes a pending
        // one; never splice a CLIENT from one application to a BRIDGE from another.
        g_pendingReloadClient = false;
        g_pendingReloadBridge = false;
        g_reloadClientRecorded = false;
        SecureZeroMemory(&g_pendingReloadClientObservation,
            sizeof(g_pendingReloadClientObservation));
        SecureZeroMemory(&g_pendingReloadState, sizeof(g_pendingReloadState));
    }
    AcCursorCertEvent* event = g_producer.Begin(AC_CURSOR_CERT_BOUNDARY_CLIENT, now);
    if (event != nullptr) {
        FillClientObservation(event, sourceDid, hotspotX, hotspotY, role,
            mode, busyCounter, applicationGeneration, inputFence, eventFlags);
        g_producer.Commit(now);
        if (captureReloadPair) g_reloadClientRecorded = true;
    } else if (captureReloadPair) {
        FillClientObservation(&g_pendingReloadClientObservation,
            sourceDid, hotspotX, hotspotY, role, mode, busyCounter,
            applicationGeneration, inputFence, eventFlags);
        g_pendingReloadClient = true;
    }
    // Count this emit's journal cost toward the frame even when Begin declined (a dropped
    // Begin still cost a control read); folded at the next Tick. (C1d-A.)
    const uint64_t end = NowNs();
    g_producer.AddFrameCost(end >= now ? end - now : 0u);
}

void AcCursorCert_EmitBridge(const AcCursorState& state, uint32_t eventFlags) {
    if (!g_enabled) return;
    const uint64_t now = NowNs();
    if (g_reloadProducer && g_reloadPairInvalid) {
        const uint64_t end = NowNs();
        g_producer.AddFrameCost(end >= now ? end - now : 0u);
        return;
    }
    g_latestCursorState = state;
    g_haveLatestCursorState = true;
    const bool captureReloadPair = g_reloadProducer && !g_reloadPairCompleted;
    AcCursorCertEvent* event = nullptr;
    bool emitted = false;
    bool retryAborted = false;
    if (captureReloadPair && g_pendingReloadClient) {
        // The immediately preceding CLIENT observation could not publish. Do not
        // publish BRIDGE ahead of it; retain the matching state and retry in order
        // once the post-claim heartbeat proves this writer live.
        if (PendingClientMatchesBridge(state, eventFlags)) {
            g_pendingReloadState = state;
            g_pendingReloadEventFlags = eventFlags;
            g_pendingReloadBridge = true;
        } else {
            // A mismatched call pair is an instrumentation failure. Drop the retry
            // state so the required CLIENT/BRIDGE evidence stays absent/status 2.
            g_reloadPairInvalid = true;
            g_pendingReloadClient = false;
            retryAborted = true;
            SecureZeroMemory(&g_pendingReloadClientObservation,
                sizeof(g_pendingReloadClientObservation));
        }
    } else {
        event = g_producer.Begin(AC_CURSOR_CERT_BOUNDARY_BRIDGE, now);
        if (event != nullptr) {
            FillBridgeObservation(event, state, eventFlags, false);
            g_producer.Commit(now);
            emitted = true;
        }
    }
    if (captureReloadPair && !retryAborted && !g_pendingReloadClient) {
        if (!emitted) {
            g_pendingReloadState = state;
            g_pendingReloadEventFlags = eventFlags;
            g_pendingReloadBridge = true;
        } else if (g_reloadClientRecorded) {
            g_reloadPairCompleted = true;
        }
    }
    const uint64_t end = NowNs();
    g_producer.AddFrameCost(end >= now ? end - now : 0u);
}
