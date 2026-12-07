#pragma once

// ADR 0024 cursor-conformance journal producer -- UE side.
//
// The x64 platform shim over shared/include/ac_cursor_cert_producer.h. It reads
// the run token out of THIS process's environment (the controller puts it there at
// editor launch, and the environment a process was created with is the only way in,
// so an editor already running can never be made to join), OPENS the
// runner-created mapping, and claims the UE producer ring.
//
// Diagnostic only: nothing here selects a cursor, takes a lease, or advances any
// presentation decision. With no token present every entry point returns before
// touching shared memory, so this is a no-op in an ordinary editor or package.
//
// Single-writer: every entry point must be called from the game thread, which is
// where the cursor subsystem resolves.

#include "CoreMinimal.h"

/** One UE-boundary resolution: what the resolver chose, and what it chose it from. */
struct FAcCursorCertResolution
{
	// The resolved catalog key.
	uint32 SourceDid = 0;
	uint32 Role = 0;
	uint32 Mode = 0;
	uint32 Dpi = 0;
	uint32 ScalePercent = 0;
	uint32 Classification = 0;
	int32 HotspotX = 0;
	int32 HotspotY = 0;

	// The presentation this resolution selected. CursorType is EMouseCursor::Type,
	// which is what ADR 0024 sec.1 asks a UE-boundary event to carry there.
	uint32 CursorType = 0;
	uint64 HandleId = 0;
	bool bVisible = false;

	// The v59 client commit this resolution was based on. This pair is the join to
	// the BRIDGE boundary: without it the evaluator could only observe that UE and
	// the bridge agree, never that UE re-resolved AFTER the publication.
	uint32 ClientBridgeEpoch = 0;
	uint32 ClientCommitSeq = 0;
};

/** One WIN32-boundary observation: the actual installed cursor at the Windows seam.
 *  The subsystem classifies by handle OWNERSHIP and passes the raw HCURSOR; the
 *  journal module does all GDI work (fingerprint + GetCursorInfo corroboration). */
struct FAcCursorCertWin32Obs
{
	// AcCursorCertWin32Kind. CUSTOM (an owned handle actually shown) and WINDOWS (a
	// foreign shown handle after a CUSTOM exists this generation) are C1b-2. NONE is
	// C1b-3: a RESOLVER-verified hidden frame (bResolverHidden), keyed on the resolver
	// deciding hidden, NOT on the OS cursor state.
	uint32 Kind = 0;
	// The raw HCURSOR actually observed (owned handle for CUSTOM, foreign for WINDOWS;
	// null for a resolver-hidden NONE). The journal fingerprints this and records
	// handle_id = (uint64)Handle.
	void* Handle = nullptr;
	void* OwnerWindow = nullptr;   // GCLP_HCURSOR owning window (owner_window)
	// True for a NONE frame emitted on the resolver's verified hidden decision. The
	// journal stamps EVENT_WIN32_RESOLVER_HIDDEN and does NOT fingerprint -- it proves
	// resolver intent, not OS-hidden state.
	bool bResolverHidden = false;
	uint32 ClientBridgeEpoch = 0;  // the (bridge_epoch, commit_seq) client join, as UE resolution
	uint32 ClientCommitSeq = 0;
	uint32 ScalePercent = 0;
	uint32 Dpi = 0;
	uint32 NativeMessage = 0;  // WM_* observation seam (0 for periodic sampling)
};

/** One OWNERSHIP-boundary observation (ADR 0024 C1b-3). The subsystem samples focus /
 *  capture / hit path / window rect on the game thread and passes the computed values;
 *  the journal change-gates + emits. Records the non-OV producer path (OV exclusivity
 *  classification is C1c). */
struct FAcCursorCertOwnershipObs
{
	uint64 OwnerWindow = 0;      // foreground window HWND
	uint64 PointerWindow = 0;    // raw HWND under the pointer (::WindowFromPoint)
	int32 PointerX = 0;           // screen-space point captured with PointerWindow
	int32 PointerY = 0;
	int32 RectLeft = 0;
	int32 RectTop = 0;
	int32 RectRight = 0;
	int32 RectBottom = 0;
	uint32 SlateHitPath = 0;     // FNV-1a-32 digest of the hit path's widget type names
	uint32 CaptureOwner = 0;     // digest of the captor widget type name (0 if none)
	uint32 ViewportGeneration = 0;
	bool bOriginalView = false;  // OV active (incl. WaitingForFreshFrame transition)
	bool bOriginalViewSettled = false;  // OV settled to fully-Original (C1c-3 cert-only signal)
	bool bHiddenHit = false;     // C1c-3: a cursor-arbitrating Remastered widget beneath the OV layer
	bool bSampleValid = false;   // a coherent in-viewport foreground observation
	bool bCaptured = false;      // the game viewport holds mouse capture
	bool bNonClient = false;     // the pointer is in the non-client (title-bar) area
	bool bInventoryDragActive = false; // Slate holds an owned-backpack drag operation
	bool bExternalDragActive = false;  // Slate holds an external-container drag operation
	bool bShortcutDragActive = false;  // Slate holds an item-shortcut drag operation
	bool bViewportAttached = false;
	bool bPointerInside = false;
	bool bApplicationActive = false;
	bool bCustomInstalled = false;
	bool bStandardShapesOverridden = false;
	bool bWindowsClassOverridden = false;
	bool bSoftwareCursorCaptured = false;
	bool bControllerVisibilityCaptured = false;
	bool bSettingsShellActive = false;
	bool bDragCursorLeaseWinning = false; // the active item drag's lease wins the cursor role
	uint32 ClientBridgeEpoch = 0;
	uint32 ClientCommitSeq = 0;
};

/**
 * Join the journal if this process holds the run token. Safe to call repeatedly;
 * a no-op once joined, and a no-op forever when certification is not enabled.
 */
void AcCursorCertUe_Init();

/** Release the mapping. Idempotent. */
void AcCursorCertUe_Shutdown();

/** True once a valid journal mapping is joined and the UE ring is claimed. */
bool AcCursorCertUe_Enabled();

/**
 * Per-tick upkeep. Coalescing publishes an identical run on BREAK rather than
 * mutating an already-published event, so the run still open when an assertion
 * interval ends needs this to become visible. A no-op when disabled.
 */
void AcCursorCertUe_Tick();

/**
 * C3 package controller: consume at most one command from the runner's private
 * file inbox. The inbox is enabled only after the UE producer joined the token-
 * gated journal. A no-op for ordinary processes and editor PIE runs.
 */
void AcCursorCertUe_PollPackageControl(UWorld* World);

/** UE boundary: one resolver decision. */
void AcCursorCertUe_EmitResolution(const FAcCursorCertResolution& Resolution);

/** Declared ADR 0021 production call marker at the INPUT boundary. */
void AcCursorCertUe_EmitSettingsAction(bool bOpen, bool bAccepted);

enum class EAcCursorCertCursorSizeAction : uint8
{
	Preview,
	Apply,
	Cancel,
};

/** Declared ADR 0021 cursor-size transaction marker at the INPUT boundary. */
void AcCursorCertUe_EmitCursorSizeAction(
	EAcCursorCertCursorSizeAction Action, uint32 ScalePercent, bool bAccepted,
	uint32 ActionNonce);

/** Declared production Original View enter/exit request at the INPUT boundary. */
void AcCursorCertUe_EmitOriginalViewAction(bool bEnter, bool bAccepted, uint32 ActionNonce);

/** Declared production combat-toggle request for a stopped-pointer semantic row. */
void AcCursorCertUe_EmitSemanticAction(uint32 ExpectedMode, bool bAccepted, uint32 ActionNonce);

/** Declared controller-owned preview-window move for the dual-DPI row. */
void AcCursorCertUe_EmitDpiMonitorAction(
	uint32 ExpectedDpi, const FIntRect& TargetWorkArea, bool bAccepted, uint32 ActionNonce);

/**
 * WIN32 boundary: observe the actually-installed cursor. Change-gated (emits only
 * when the observation changes within a generation) and cheap in steady state (the
 * GDI fingerprint extraction is behind a handle-keyed cache). A no-op when disabled.
 */
void AcCursorCertUe_ObserveWin32(const FAcCursorCertWin32Obs& Observation);

/**
 * OWNERSHIP boundary: record focus/capture/hit-path/window-rect evidence. Change-gated
 * on the full observation + generation + phase (a single atomic control snapshot), so a
 * per-frame call is silent in steady state. A no-op when disabled.
 */
void AcCursorCertUe_ObserveOwnership(const FAcCursorCertOwnershipObs& Observation);
