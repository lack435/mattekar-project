// cursor_cert.h
//
// ADR 0024 cursor-conformance journal producer for the injected x86 bridge.
//
// The bridge writes the CLIENT (client-authoritative mode/busy) and BRIDGE (v59
// cursor_state publication) boundary events of the certification journal. It is
// enabled ONLY when the acclient process was launched with the AC_CURSOR_CERT_TOKEN
// environment variable (the runner mints it and passes it at startup); otherwise
// every entry point is a no-op and NO ring bytes are written. Diagnostic-only: it
// never selects a cursor or advances any production decision.

#pragma once

#include <stdint.h>

struct AcCursorState;

// Read AC_CURSOR_CERT_TOKEN; if present and the runner-created mapping validates,
// open it and claim the controller-selected bridge producer ring bound to this
// bridge epoch. The initial bridge uses AC_CURSOR_CERT_PRODUCER_BRIDGE; a declared
// reload promotes AC_CURSOR_CERT_PRODUCER_BRIDGE_SPARE before reinjection so the
// retired ring remains immutable evidence. Each slot may be claimed only once;
// a second reinjection finds a non-pristine selected ring and fails certification
// closed instead of overwriting evidence. A no-op if certification is not enabled
// for this process.
void AcCursorCert_Init(uint32_t bridgeEpoch);

// Release the mapping. Idempotent.
void AcCursorCert_Shutdown();

// Per-tick upkeep. Coalescing publishes an identical run on BREAK rather than
// mutating an already-published event, so the run still open when an assertion
// interval ends needs this to become visible. A no-op when disabled.
void AcCursorCert_Tick();

// True once a valid journal mapping is joined.
bool AcCursorCert_Enabled();

// CLIENT boundary: the client's authoritative cursor state at a transition -- the
// applied source DID plus the combat-system / m_cBusy mode and busy counter.
// eventFlags states the provenance class the CALL SITE knows and the peer BRIDGE
// event must carry the same: AC_CURSOR_CERT_EVENT_BUSY_COUNTER_ONLY for a
// mode/busy sample whose DID and role are retained from an earlier application,
// 0 for a real final SetCursor application.
void AcCursorCert_EmitClient(uint32_t sourceDid, int32_t hotspotX, int32_t hotspotY,
    uint32_t role, uint32_t mode, int32_t busyCounter,
    uint32_t applicationGeneration, uint32_t inputFence, uint32_t eventFlags);

// BRIDGE boundary: mirror of a completed v59 cursor_state publication.
void AcCursorCert_EmitBridge(const AcCursorState& state, uint32_t eventFlags);
