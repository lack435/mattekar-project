#pragma once

// Two pure file-local helpers extracted from AcLegacyViewDomain.cpp: the P95
// percentile over a performance-sample buffer, and the portable-descriptor
// rebuild from the process-owned copy (so the shared policy helpers grade the
// exact same bytes the consumer would act on). They live in namespace
// AcLegacyViewPrivate; the module uses unity builds, so callers qualify these
// explicitly rather than a file-scope using-directive. Bodies live in
// AcLegacyViewUtilities.cpp.

#include "CoreMinimal.h"

// One shared log category for the legacy-view domain, split across AcLegacyViewDomain.cpp and
// AcLegacyViewInput.cpp. Declared here and defined once (DEFINE_LOG_CATEGORY in AcLegacyViewDomain.cpp)
// so the two translation units do not each DEFINE_LOG_CATEGORY_STATIC -- that redefines the category
// symbols if a unity batch merges the two files.
DECLARE_LOG_CATEGORY_EXTERN(LogAcLegacyView, Log, All);

// ac.OriginalView.Emulation's values: the retail client's frame, the emulated renderer, the native UI alone.
static constexpr int32 OriginalViewRetailFrame = 0;
static constexpr int32 OriginalViewEmulation = 1;
static constexpr int32 OriginalViewUiOnly = 2;

struct AcLegacyFrameDescriptor;
struct FAcLegacyFrameDescriptorState;

namespace AcLegacyViewPrivate
{
	float Percentile95(const TArray<float>& Samples);
	AcLegacyFrameDescriptor MakeRawDescriptor(const FAcLegacyFrameDescriptorState& S);

	// The committed input-action name that toggles Original View. Shared by the input path
	// (AcLegacyViewInput.cpp) and TickDomain (AcLegacyViewDomain.cpp), so it is defined once here
	// rather than as a per-file constant that could drift.
	extern const FName OriginalViewToggleAction;
}
