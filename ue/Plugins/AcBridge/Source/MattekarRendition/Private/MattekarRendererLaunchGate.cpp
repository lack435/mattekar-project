#include "MattekarRendererLaunchGate.h"

#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RenderUtils.h"

#define LOCTEXT_NAMESPACE "MattekarRendererLaunchGate"

const TCHAR* FMattekarRendererLaunchGate::GetOverrideSwitch()
{
	return TEXT("MattekarAllowUnsupportedRenderer");
}

FMattekarRendererLaunchGateInput FMattekarRendererLaunchGate::SampleLiveInput(
	const FMattekarRendererCapabilityV1& Capability, const bool bCapabilityPublished)
{
	FMattekarRendererLaunchGateInput Input;
	Input.bRealRHI = GIsRHIInitialized && !GUsingNullRHI && !IsRunningCommandlet();
	Input.bCapabilityPublished = bCapabilityPublished;
	Input.RHIFeatureLevel = Capability.RHIFeatureLevel;
	Input.bPlatformSupportsDistanceFields = Capability.bPlatformSupportsDistanceFields;
	Input.bDistanceFieldsEnabled = Capability.bDistanceFieldsEnabled;
	// The snapshot proves the GI METHOD is Lumen; whether the shader platform can run Lumen at
	// all is a separate engine predicate (the renderer silently draws no GI when it is false).
	Input.bPlatformSupportsLumenGI =
		Input.bRealRHI && DoesPlatformSupportLumenGI(GMaxRHIShaderPlatform);
	Input.DynamicGIMode = Capability.DynamicGIMode;
	Input.ReflectionMode = Capability.ReflectionMode;
	Input.bOverrideRequested = FParse::Param(FCommandLine::Get(), GetOverrideSwitch());
	return Input;
}

static const TCHAR* DescribeFeatureLevel(const uint8 RHIFeatureLevel)
{
	switch (RHIFeatureLevel)
	{
	case 2: return TEXT("SM6");
	case 1: return TEXT("SM5");
	default: return TEXT("below SM5");
	}
}

static const TCHAR* DescribeDynamicGIMode(const EMattekarDynamicGIMode Mode)
{
	switch (Mode)
	{
	case EMattekarDynamicGIMode::Lumen: return TEXT("Lumen");
	case EMattekarDynamicGIMode::ScreenSpace: return TEXT("ScreenSpace");
	default: return TEXT("None");
	}
}

static const TCHAR* DescribeReflectionMode(const EMattekarReflectionMode Mode)
{
	switch (Mode)
	{
	case EMattekarReflectionMode::Lumen: return TEXT("Lumen");
	case EMattekarReflectionMode::ScreenSpace: return TEXT("ScreenSpace");
	default: return TEXT("None");
	}
}

FMattekarRendererLaunchGateVerdict FMattekarRendererLaunchGate::Evaluate(
	const FMattekarRendererLaunchGateInput& Input)
{
	FMattekarRendererLaunchGateVerdict Verdict;
	if (!Input.bRealRHI)
	{
		Verdict.bSkipped = true;
		return Verdict;
	}
	if (!Input.bCapabilityPublished)
	{
		// The snapshot is rejected when a renderer cvar is missing or the values are outside
		// the closed vocabulary; nothing below can be trusted, so that alone fails the gate.
		Verdict.FailedClauses.Add(
			TEXT("renderer capability snapshot was not published (renderer settings unavailable or inconsistent)"));
	}
	// Clause order mirrors ADR 0033: the shader-model floor, mesh distance fields, Lumen GI,
	// Lumen reflections.
	if (Input.RHIFeatureLevel < 2)
	{
		Verdict.FailedClauses.Add(FString::Printf(
			TEXT("shader model floor: RHI feature level SM6 is required (D3D12 feature level 12_0, ")
			TEXT("Shader Model 6.6, wave operations, 64-bit atomics, resource binding tier 2); this device reports %s"),
			DescribeFeatureLevel(Input.RHIFeatureLevel)));
	}
	if (!Input.bPlatformSupportsDistanceFields)
	{
		Verdict.FailedClauses.Add(
			TEXT("mesh distance fields: the shader platform does not support distance fields"));
	}
	if (!Input.bDistanceFieldsEnabled)
	{
		Verdict.FailedClauses.Add(
			TEXT("mesh distance fields: r.GenerateMeshDistanceFields is off (the shipped DefaultEngine.ini sets True)"));
	}
	if (!Input.bPlatformSupportsLumenGI)
	{
		Verdict.FailedClauses.Add(
			TEXT("Lumen global illumination: the shader platform does not support Lumen GI"));
	}
	if (Input.DynamicGIMode != EMattekarDynamicGIMode::Lumen)
	{
		Verdict.FailedClauses.Add(FString::Printf(
			TEXT("Lumen global illumination: r.DynamicGlobalIlluminationMethod is %s, not Lumen (the shipped DefaultEngine.ini sets 1)"),
			DescribeDynamicGIMode(Input.DynamicGIMode)));
	}
	// The remaster is tuned for Lumen reflections; screen-space or no reflections would not fail
	// anything visibly, it would just ship a different look, so it is a clause like GI.
	if (Input.ReflectionMode != EMattekarReflectionMode::Lumen)
	{
		Verdict.FailedClauses.Add(FString::Printf(
			TEXT("Lumen reflections: r.ReflectionMethod is %s, not Lumen (the shipped DefaultEngine.ini sets 1)"),
			DescribeReflectionMode(Input.ReflectionMode)));
	}
	Verdict.bSupported = Verdict.FailedClauses.IsEmpty();
	Verdict.bRefuse = !Verdict.bSupported && !Input.bOverrideRequested;
	return Verdict;
}

FText FMattekarRendererLaunchGate::BuildRefusalMessage(
	const FMattekarRendererLaunchGateVerdict& Verdict, const FString& AdapterName)
{
	FString Clauses;
	for (const FString& Clause : Verdict.FailedClauses)
	{
		Clauses += TEXT("\n  - ");
		Clauses += Clause;
	}
	return FText::Format(
		LOCTEXT("UnsupportedRendererBody",
			"Mattekar cannot run on this graphics hardware.\n\n"
			"It requires a DirectX 12 graphics card with Shader Model 6.6 support on Windows 10 "
			"version 1909 or newer, running Unreal Engine's Lumen global illumination and "
			"reflections with mesh distance fields. There is no lower-quality renderer to fall "
			"back to.\n\n"
			"Graphics adapter: {0}\n"
			"This machine failed:{1}"),
		FText::FromString(AdapterName.IsEmpty() ? FString(TEXT("unknown")) : AdapterName),
		FText::FromString(Clauses));
}

FText FMattekarRendererLaunchGate::GetRefusalTitle()
{
	return LOCTEXT("UnsupportedRendererTitle", "Mattekar: unsupported graphics hardware");
}

#undef LOCTEXT_NAMESPACE
