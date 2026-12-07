#pragma once

// Definitions shared across the UAcTeleportGate translation units. The class is declared once in the
// public header (AcTeleportGate.h) and implemented across AcTeleportGate.cpp (gate lifecycle, tick,
// teleport audio edges, fades) and AcTeleportGatePortalVisual.cpp (portal actor spawn, per-frame
// visual update, and dissolve/despawn). Pure code motion split out of AcTeleportGate.cpp -- behavior
// is unchanged.
//
// The two file-local helpers below are used by both TUs, so they have a single definition (in
// AcTeleportGate.cpp) and are referenced elsewhere by declaration. The module uses unity builds, so
// callers qualify these explicitly with AcTeleportGatePrivate:: rather than a file-scope
// using-directive (a shared anonymous-namespace copy would not resolve across TUs under a
// non-unity / monolithic link).

#include "CoreMinimal.h"

class UWorld;
class APlayerCameraManager;

namespace AcTeleportGatePrivate
{
	// The Win32 GetTickCount clock, sampled so the UE portal-trace edges line up with the bridge's
	// portal_trace.log (ADR 0012 P2; FPlatformTime is QPC-based and would not align). Defined in
	// AcTeleportGate.cpp.
	unsigned long AcTraceTick();

	// The active player camera manager for World (index 0), or null. Defined in AcTeleportGate.cpp.
	APlayerCameraManager* CameraManager(UWorld* World);
}
