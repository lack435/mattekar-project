#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Containers/Ticker.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"

// State and entry points shared by the runtime content package proof
// (AcRuntimeContentPackageProof.cpp) and its ADR 0033 route proofs (AcRuntimeContentRouteProof.cpp).
namespace AcRuntimeContentPackageProofPrivate
{
#if WITH_EDITORONLY_DATA
	constexpr int32 RuntimeContentHasEditorData = 1;
#else
	constexpr int32 RuntimeContentHasEditorData = 0;
#endif

	// Defined in AcRuntimeContentPackageProof.cpp: the one proof ticker and the tick it drives.
	extern FTSTicker::FDelegateHandle RuntimeContentProofTicker;
	bool TickRuntimeContentProof(float);

	/** Tick the active route proof; unset when no route proof is running. */
	TOptional<bool> TickRouteProofs();

	/** Start a route proof its command line requests; true when StartupIfRequested must return. */
	bool StartRouteProofIfRequested();
}
#endif
