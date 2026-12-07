#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "MattekarRepresentationPlanning.h"

// ADR 0033 renderer launch gate (ADR 0033 section 4; ADR 0041 section 7 item 3).
// The Lumen remaster is the only shipped renderer profile, so the capability predicate the
// rendition subsystem publishes after RHI init no longer selects between two profiles: a
// machine that fails any clause is refused at startup
// with an unsupported-hardware message instead of being handed a silently different renderer
// (the raster lighting rig plus cooked fallbacks, which a cookless install does not even have).
//
// The rule is a pure function of a sampled input so it is unit-testable; the subsystem samples
// the live input, evaluates, and enforces (player builds only -- the editor is never exited).

/** Everything the gate decides on, sampled once after RHI initialization. */
struct MATTEKARRENDITION_API FMattekarRendererLaunchGateInput
{
	/**
	 * A real RHI is up: GIsRHIInitialized, not GUsingNullRHI, not a commandlet. The null RHI
	 * initializes like any other (GIsRHIInitialized is true under -nullrhi), so it is excluded
	 * by name: nothing renders there and the packaged -nullrhi smoke test must keep booting.
	 */
	bool bRealRHI = false;
	/** The ADR 0033 capability snapshot was published (sampled and validated). */
	bool bCapabilityPublished = false;
	/** FMattekarRendererCapabilityV1::RHIFeatureLevel: 2 = SM6, 1 = SM5, 0 = below SM5. */
	uint8 RHIFeatureLevel = 0;
	bool bPlatformSupportsDistanceFields = false;
	/** r.GenerateMeshDistanceFields (DoesProjectSupportDistanceFields). */
	bool bDistanceFieldsEnabled = false;
	/** DoesPlatformSupportLumenGI(GMaxRHIShaderPlatform). */
	bool bPlatformSupportsLumenGI = false;
	/** r.DynamicGlobalIlluminationMethod as the snapshot mapped it. */
	EMattekarDynamicGIMode DynamicGIMode = EMattekarDynamicGIMode::None;
	/** r.ReflectionMethod as the snapshot mapped it. */
	EMattekarReflectionMode ReflectionMode = EMattekarReflectionMode::None;
	/** -MattekarAllowUnsupportedRenderer on the command line (developer diagnostic). */
	bool bOverrideRequested = false;
};

struct MATTEKARRENDITION_API FMattekarRendererLaunchGateVerdict
{
	/** No RHI: the gate did not evaluate and must not refuse. */
	bool bSkipped = false;
	/** Every clause passed. */
	bool bSupported = false;
	/** Refuse the launch: not supported and no override. */
	bool bRefuse = false;
	/** One ASCII line per failed clause, in a stable order. Empty when supported or skipped. */
	TArray<FString> FailedClauses;
};

class MATTEKARRENDITION_API FMattekarRendererLaunchGate final
{
public:
	/** The command-line switch that turns a refusal into a warning (developer diagnostic only). */
	static const TCHAR* GetOverrideSwitch();

	/** Fill the live input from the published capability snapshot plus the RHI globals. */
	static FMattekarRendererLaunchGateInput SampleLiveInput(
		const FMattekarRendererCapabilityV1& Capability, bool bCapabilityPublished);

	/** The pure rule. */
	static FMattekarRendererLaunchGateVerdict Evaluate(const FMattekarRendererLaunchGateInput& Input);

	/** The player-facing refusal text: the requirements, what this machine failed, the adapter. */
	static FText BuildRefusalMessage(
		const FMattekarRendererLaunchGateVerdict& Verdict, const FString& AdapterName);

	/** The refusal dialog title. */
	static FText GetRefusalTitle();
};
