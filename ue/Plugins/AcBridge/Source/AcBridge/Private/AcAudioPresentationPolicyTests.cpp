#include "AcAudioPresentationPolicy.h"
#include "AcAudioDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioPostDeinitializeBridgeLossTest,
	"Mattekar.Audio.OriginalView.PostDeinitializeBridgeLossIgnored",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioPostDeinitializeBridgeLossTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TStrongObjectPtr<UAcAudioDomain> Domain(NewObject<UAcAudioDomain>());
	Domain->ForcePresentationEndpointForTesting(EAcAudioPresentation::OriginalView);
	Domain->OnBridgeLost();
	TestEqual(TEXT("late bridge loss leaves deinitialized presentation state untouched"),
		Domain->GetPresentationTarget(), EAcAudioPresentation::OriginalView);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioPresentationPolicyTest,
	"Mattekar.Audio.OriginalView.GenerationTaggedCrossfade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioPresentationPolicyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcAudioPresentationPolicy Policy;
	TestEqual(TEXT("initial target"), Policy.GetTarget(), EAcAudioPresentation::Remastered);
	TestEqual(TEXT("initial remastered gain"), Policy.GetRemasteredGain(), 1.0f);
	TestEqual(TEXT("initial original gain"), Policy.GetOriginalViewGain(), 0.0f);
	TestTrue(TEXT("temporary preparation"),
		Policy.Prepare(EAcAudioPresentation::OriginalView, 5u));
	TestTrue(TEXT("matching preparation can be cancelled"), Policy.CancelPrepared(5u));
	TestFalse(TEXT("cancelled preparation cannot commit"), Policy.CommitPrepared(5u));

	TestTrue(TEXT("prepare generation 10"),
		Policy.Prepare(EAcAudioPresentation::OriginalView, 10u));
	TestEqual(TEXT("prepare does not change destination"),
		Policy.GetTarget(), EAcAudioPresentation::Remastered);
	TestTrue(TEXT("matching prepared generation"), Policy.IsPrepared(10u));
	TestFalse(TEXT("wrong generation cannot commit"), Policy.CommitPrepared(9u));
	TestTrue(TEXT("matching generation commits"), Policy.CommitPrepared(10u));
	TestEqual(TEXT("destination changes at commit"),
		Policy.GetTarget(), EAcAudioPresentation::OriginalView);

	Policy.Advance(FAcAudioPresentationPolicy::CrossfadeSeconds * 0.5f);
	TestTrue(TEXT("half fade is equal power"),
		FMath::IsNearlyEqual(Policy.GetRemasteredGain(), UE_INV_SQRT_2, KINDA_SMALL_NUMBER) &&
		FMath::IsNearlyEqual(Policy.GetOriginalViewGain(), UE_INV_SQRT_2, KINDA_SMALL_NUMBER));
	TestTrue(TEXT("gain power stays unity"), FMath::IsNearlyEqual(
		FMath::Square(Policy.GetRemasteredGain()) + FMath::Square(Policy.GetOriginalViewGain()),
		1.0f, KINDA_SMALL_NUMBER));

	TestTrue(TEXT("newer reversal is accepted"),
		Policy.Commit(EAcAudioPresentation::Remastered, 11u));
	TestFalse(TEXT("stale target is rejected"),
		Policy.Commit(EAcAudioPresentation::OriginalView, 10u));
	TestFalse(TEXT("far stale target is rejected"),
		Policy.Commit(EAcAudioPresentation::OriginalView, 2u));
	Policy.Advance(FAcAudioPresentationPolicy::CrossfadeSeconds * 0.25f);
	TestTrue(TEXT("reversal continues from current blend"),
		FMath::IsNearlyEqual(Policy.GetBlend(), 0.25f, KINDA_SMALL_NUMBER));
	Policy.Advance(FAcAudioPresentationPolicy::CrossfadeSeconds);
	TestFalse(TEXT("reversal finishes"), Policy.IsTransitioning());
	TestEqual(TEXT("remastered endpoint is exact"), Policy.GetRemasteredGain(), 1.0f);
	TestEqual(TEXT("original endpoint is exact"), Policy.GetOriginalViewGain(), 0.0f);

	FAcAudioPresentationPolicy Wrapped;
	TestTrue(TEXT("near-wrap generation commits"),
		Wrapped.Commit(EAcAudioPresentation::OriginalView, MAX_uint32));
	TestTrue(TEXT("generation one is newer after wrap"),
		Wrapped.Commit(EAcAudioPresentation::Remastered, 1u));
	TestFalse(TEXT("zero generation is reserved"),
		Wrapped.Commit(EAcAudioPresentation::OriginalView, 0u));
	Wrapped.ForceEndpoint(EAcAudioPresentation::Remastered);
	TestEqual(TEXT("loss fail-safe target"), Wrapped.GetTarget(), EAcAudioPresentation::Remastered);
	TestEqual(TEXT("loss fail-safe endpoint"), Wrapped.GetRemasteredGain(), 1.0f);
	TestEqual(TEXT("loss fail-safe preserves generation"), Wrapped.GetCommittedGeneration(), 1u);

	FAcAudioReadinessGracePolicy Readiness;
	TestFalse(TEXT("first readiness dip is tolerated"), Readiness.ShouldExit(false, 10.0));
	TestFalse(TEXT("short readiness dip is tolerated"), Readiness.ShouldExit(false, 10.1));
	TestFalse(TEXT("ready tick clears the dip"), Readiness.ShouldExit(true, 10.2));
	TestFalse(TEXT("new dip starts a new window"), Readiness.ShouldExit(false, 20.0));
	TestTrue(TEXT("sustained readiness loss exits"), Readiness.ShouldExit(false, 20.25));

	TestTrue(TEXT("same-epoch pre-cut event is boundary dropped"),
		FAcAudioBoundaryPolicy::ShouldDrop(99u, 101u, 7u, 7u, 100u, 3u, 3u));
	TestFalse(TEXT("event on the cut is retained"),
		FAcAudioBoundaryPolicy::ShouldDrop(100u, 101u, 7u, 7u, 100u, 3u, 3u));
	TestFalse(TEXT("voice from the prior generation keeps its route"),
		FAcAudioBoundaryPolicy::ShouldDrop(99u, 101u, 6u, 7u, 100u, 3u, 3u));
	TestFalse(TEXT("epoch reload invalidates the cut"),
		FAcAudioBoundaryPolicy::ShouldDrop(99u, 101u, 7u, 7u, 100u, 3u, 4u));
	TestFalse(TEXT("backward client clock invalidates the cut"),
		FAcAudioBoundaryPolicy::ShouldDrop(1u, 2u, 7u, 7u, 100u, 3u, 3u));

	// P5 boundary matrix: ambient/interface decisions have exactly one destination under rapid
	// generation reversals. Remastered discards client mode-scoped events (native owners render);
	// Original View retains them. A pre-cut event stamped with the new generation is dropped once,
	// while an already-started prior-generation voice keeps its original route and is never re-voiced.
	TestTrue(TEXT("Remastered discards one ambient event"),
		FAcAudioBoundaryPolicy::ShouldDiscardModeScoped(true, false));
	TestTrue(TEXT("Remastered discards one interface event"),
		FAcAudioBoundaryPolicy::ShouldDiscardModeScoped(true, false));
	TestFalse(TEXT("Original View retains one ambient event"),
		FAcAudioBoundaryPolicy::ShouldDiscardModeScoped(true, true));
	TestFalse(TEXT("Original View retains one interface event"),
		FAcAudioBoundaryPolicy::ShouldDiscardModeScoped(true, true));
	TestFalse(TEXT("world events remain eligible in Remastered"),
		FAcAudioBoundaryPolicy::ShouldDiscardModeScoped(false, false));
	TestTrue(TEXT("rapid reversal drops the new-generation pre-cut interface event once"),
		FAcAudioBoundaryPolicy::ShouldDrop(199u, 202u, 12u, 12u, 200u, 9u, 9u));
	TestFalse(TEXT("rapid reversal never re-voices a prior-generation ambient event"),
		FAcAudioBoundaryPolicy::ShouldDrop(199u, 202u, 11u, 12u, 200u, 9u, 9u));
	int32 RenderedDestinations = 0;
	int32 ScopedDiscards = 0;
	int32 BoundaryDiscards = 0;
	auto CountBoundary = [&](EAcAudioBoundaryDisposition Disposition)
	{
		if (Disposition == EAcAudioBoundaryDisposition::Render) ++RenderedDestinations;
		else if (Disposition == EAcAudioBoundaryDisposition::ModeScopedDiscard) ++ScopedDiscards;
		else if (Disposition == EAcAudioBoundaryDisposition::BoundaryDrop) ++BoundaryDiscards;
	};
	CountBoundary(FAcAudioBoundaryPolicy::Classify(
		true, false, 198u, 202u, 11u, 12u, 200u, 9u, 9u)); // Remastered ambient
	CountBoundary(FAcAudioBoundaryPolicy::Classify(
		true, true, 201u, 202u, 12u, 12u, 200u, 9u, 9u)); // Original interface
	CountBoundary(FAcAudioBoundaryPolicy::Classify(
		true, true, 199u, 202u, 12u, 12u, 200u, 9u, 9u)); // late at the cut
	CountBoundary(FAcAudioBoundaryPolicy::Classify(
		false, false, 201u, 202u, 12u, 12u, 200u, 9u, 9u)); // Remastered world
	TestEqual(TEXT("boundary matrix assigns exactly two rendered destinations"),
		RenderedDestinations, 2);
	TestEqual(TEXT("boundary matrix records one mode-scoped discard"), ScopedDiscards, 1);
	TestEqual(TEXT("boundary matrix records one late boundary discard"), BoundaryDiscards, 1);

	uint32 NextModeGeneration = 0u;
	TestTrue(TEXT("mode generation advances the newer request"),
		FAcAudioModeGenerationPolicy::TryAllocate(9u, 7u, NextModeGeneration));
	TestEqual(TEXT("mode generation request high-water"), NextModeGeneration, 10u);
	TestTrue(TEXT("mode generation advances the newer ack"),
		FAcAudioModeGenerationPolicy::TryAllocate(7u, 9u, NextModeGeneration));
	TestEqual(TEXT("mode generation ack high-water"), NextModeGeneration, 10u);
	TestTrue(TEXT("wrapped request is newer than max ack"),
		FAcAudioModeGenerationPolicy::TryAllocate(1u, MAX_uint32, NextModeGeneration));
	TestEqual(TEXT("wrapped request high-water advances to two"), NextModeGeneration, 2u);
	TestTrue(TEXT("wrapped ack is newer than max request"),
		FAcAudioModeGenerationPolicy::TryAllocate(MAX_uint32, 1u, NextModeGeneration));
	TestEqual(TEXT("wrapped ack high-water advances to two"), NextModeGeneration, 2u);
	TestTrue(TEXT("mode generation skips zero on wrap"),
		FAcAudioModeGenerationPolicy::TryAllocate(MAX_uint32, MAX_uint32, NextModeGeneration));
	TestEqual(TEXT("wrapped mode generation is one"), NextModeGeneration, 1u);
	TestFalse(TEXT("half-range mode generation is rejected"),
		FAcAudioModeGenerationPolicy::TryAllocate(1u, 0x80000001u, NextModeGeneration));
	return true;
}

#endif
