#include "MattekarRendererLaunchGate.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

static FMattekarRendererLaunchGateInput SupportedLaunchGateInput()
{
	FMattekarRendererLaunchGateInput Input;
	Input.bRealRHI = true;
	Input.bCapabilityPublished = true;
	Input.RHIFeatureLevel = 2;
	Input.bPlatformSupportsDistanceFields = true;
	Input.bDistanceFieldsEnabled = true;
	Input.bPlatformSupportsLumenGI = true;
	Input.DynamicGIMode = EMattekarDynamicGIMode::Lumen;
	Input.ReflectionMode = EMattekarReflectionMode::Lumen;
	return Input;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarRendererLaunchGateTest,
	"Mattekar.Rendition.ADR0033RendererLaunchGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRendererLaunchGateTest::RunTest(const FString&)
{
	// The shipped configuration on supported hardware passes with no clause.
	{
		const FMattekarRendererLaunchGateVerdict Verdict =
			FMattekarRendererLaunchGate::Evaluate(SupportedLaunchGateInput());
		TestFalse(TEXT("supported: not skipped"), Verdict.bSkipped);
		TestTrue(TEXT("supported: bSupported"), Verdict.bSupported);
		TestFalse(TEXT("supported: no refusal"), Verdict.bRefuse);
		TestTrue(TEXT("supported: no failed clauses"), Verdict.FailedClauses.IsEmpty());
	}

	// No real RHI (-nullrhi, commandlets): nothing to decide, and never a refusal -- even
	// when every other clause reads as failed, which is what the null RHI reports.
	{
		FMattekarRendererLaunchGateInput Input;
		Input.bRealRHI = false;
		Input.bCapabilityPublished = false;
		Input.RHIFeatureLevel = 0;
		const FMattekarRendererLaunchGateVerdict Verdict = FMattekarRendererLaunchGate::Evaluate(Input);
		TestTrue(TEXT("no RHI: skipped"), Verdict.bSkipped);
		TestFalse(TEXT("no RHI: no refusal"), Verdict.bRefuse);
		TestTrue(TEXT("no RHI: no failed clauses"), Verdict.FailedClauses.IsEmpty());
	}

	// Each clause fails independently and names itself; a refusal follows from any one of them.
	struct FClauseCase
	{
		const TCHAR* Name;
		TFunction<void(FMattekarRendererLaunchGateInput&)> Break;
		const TCHAR* ExpectedFragment;
	};
	const FClauseCase Cases[] = {
		{ TEXT("unpublished snapshot"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.bCapabilityPublished = false; },
			TEXT("snapshot was not published") },
		{ TEXT("SM5 feature level"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.RHIFeatureLevel = 1; },
			TEXT("this device reports SM5") },
		{ TEXT("platform without distance fields"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.bPlatformSupportsDistanceFields = false; },
			TEXT("does not support distance fields") },
		{ TEXT("distance fields off"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.bDistanceFieldsEnabled = false; },
			TEXT("r.GenerateMeshDistanceFields is off") },
		{ TEXT("platform without Lumen"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.bPlatformSupportsLumenGI = false; },
			TEXT("does not support Lumen GI") },
		{ TEXT("raster GI method"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.DynamicGIMode = EMattekarDynamicGIMode::None; },
			TEXT("is None, not Lumen") },
		{ TEXT("screen-space GI method"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.DynamicGIMode = EMattekarDynamicGIMode::ScreenSpace; },
			TEXT("is ScreenSpace, not Lumen") },
		{ TEXT("no reflection method"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.ReflectionMode = EMattekarReflectionMode::None; },
			TEXT("r.ReflectionMethod is None, not Lumen") },
		{ TEXT("screen-space reflections"),
			[](FMattekarRendererLaunchGateInput& Input) { Input.ReflectionMode = EMattekarReflectionMode::ScreenSpace; },
			TEXT("r.ReflectionMethod is ScreenSpace, not Lumen") },
	};
	for (const FClauseCase& Case : Cases)
	{
		FMattekarRendererLaunchGateInput Input = SupportedLaunchGateInput();
		Case.Break(Input);
		const FMattekarRendererLaunchGateVerdict Verdict = FMattekarRendererLaunchGate::Evaluate(Input);
		TestFalse(FString::Printf(TEXT("%s: not supported"), Case.Name), Verdict.bSupported);
		TestTrue(FString::Printf(TEXT("%s: refused"), Case.Name), Verdict.bRefuse);
		TestEqual(FString::Printf(TEXT("%s: exactly one clause"), Case.Name), Verdict.FailedClauses.Num(), 1);
		TestTrue(FString::Printf(TEXT("%s: clause names itself"), Case.Name),
			Verdict.FailedClauses.Num() == 1 && Verdict.FailedClauses[0].Contains(Case.ExpectedFragment));
	}

	// Several clauses accumulate in ADR order; the developer override downgrades the refusal to a
	// warning without pretending the machine is supported.
	{
		FMattekarRendererLaunchGateInput Input = SupportedLaunchGateInput();
		Input.bDistanceFieldsEnabled = false;
		Input.DynamicGIMode = EMattekarDynamicGIMode::None;
		Input.ReflectionMode = EMattekarReflectionMode::None;
		FMattekarRendererLaunchGateVerdict Verdict = FMattekarRendererLaunchGate::Evaluate(Input);
		TestEqual(TEXT("raster diagnostic ini: three clauses"), Verdict.FailedClauses.Num(), 3);
		TestTrue(TEXT("raster diagnostic ini: distance fields, GI, reflections in order"),
			Verdict.FailedClauses.Num() == 3 &&
			Verdict.FailedClauses[0].Contains(TEXT("distance fields")) &&
			Verdict.FailedClauses[1].Contains(TEXT("global illumination")) &&
			Verdict.FailedClauses[2].Contains(TEXT("reflections")));
		TestTrue(TEXT("raster diagnostic ini: refused"), Verdict.bRefuse);

		Input.bOverrideRequested = true;
		Verdict = FMattekarRendererLaunchGate::Evaluate(Input);
		TestFalse(TEXT("override: still not supported"), Verdict.bSupported);
		TestFalse(TEXT("override: not refused"), Verdict.bRefuse);
		TestEqual(TEXT("override: clauses still reported"), Verdict.FailedClauses.Num(), 3);

		const FString Message = FMattekarRendererLaunchGate::BuildRefusalMessage(
			Verdict, TEXT("Test Adapter 9000")).ToString();
		TestTrue(TEXT("message names the adapter"), Message.Contains(TEXT("Test Adapter 9000")));
		TestTrue(TEXT("message states the requirement"), Message.Contains(TEXT("Shader Model 6.6")));
		bool bListsEveryClause = true;
		for (const FString& Clause : Verdict.FailedClauses)
		{
			bListsEveryClause &= Message.Contains(Clause);
		}
		TestTrue(TEXT("message lists every clause"), bListsEveryClause);
		TestTrue(TEXT("empty adapter name reads as unknown"),
			FMattekarRendererLaunchGate::BuildRefusalMessage(Verdict, FString()).ToString().Contains(TEXT("unknown")));
	}
	return true;
}

#endif
