// Automation tests for UAcAssetLibrary's rendition policy, participants, and animation source
// maps. Extracted verbatim from AcAssetLibrary.cpp; the file-local helpers they exercise now
// live in namespace AcAssetLibraryPrivate and are qualified at each call site.

#include "AcAssetLibrary.h"
#include "AcAssetManifestLoaders.h"
#include "AcSurfaceWeatherManifestLoader.h"
#include "Util/AcManifest.h"
#include "AcSetupMeshResolver.h"
#include "AcContextualMeshResolver.h"
#include "AcAssetLibraryTypes.h"
#include "AcAssetLibraryUtilities.h"
#include "AcAssetLibraryRenditionParticipants.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcTestScratch.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarRepresentationPlanning.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2DArray.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcStaticMeshRenditionOwnerPolicyTest,
	"Mattekar.Rendition.P2.StaticMeshOwnerPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStaticMeshRenditionOwnerPolicyTest::RunTest(const FString&)
{
	// The extracted setup-mesh state lives on UAcSetupMeshResolver; the bare NewObject'd libraries below
	// never run Initialize, so wire a resolver onto each domain that exercises that state (mirrors what
	// UAcAssetLibrary::Initialize does). A null rendition subsystem matches the pre-extraction fixtures.
	auto AttachSetupMeshResolver = [](UAcAssetLibrary* Library)
	{
		UAcSetupMeshResolver* Resolver = NewObject<UAcSetupMeshResolver>(Library);
		Resolver->Initialize(*Library, nullptr, nullptr, false);
		Library->SetupMeshResolver = Resolver;
	};
	// The extracted contextual-mesh state lives on UAcContextualMeshResolver; wire one onto each domain
	// that exercises it (mirrors UAcAssetLibrary::Initialize; the bare NewObject'd libraries never run it).
	auto AttachContextualMeshResolver = [](UAcAssetLibrary* Library)
	{
		UAcContextualMeshResolver* Resolver = NewObject<UAcContextualMeshResolver>(Library);
		Resolver->Initialize(*Library);
		Library->ContextualMeshResolver = Resolver;
	};
	TestTrue(TEXT("matching candidate and epoch is current"),
		AcAssetLibraryPrivate::IsCurrentSetupMeshPlan(TEXT("candidate-a"), 7, TEXT("candidate-a"), 7));
	TestFalse(TEXT("catalog epoch invalidates a cached Setup mesh"),
		AcAssetLibraryPrivate::IsCurrentSetupMeshPlan(TEXT("candidate-a"), 7, TEXT("candidate-a"), 8));
	TestFalse(TEXT("candidate identity invalidates a cached Setup mesh"),
		AcAssetLibraryPrivate::IsCurrentSetupMeshPlan(TEXT("candidate-a"), 7, TEXT("candidate-b"), 7));
	TestTrue(TEXT("failed catalog Setup mesh retries with the next plan"),
		AcAssetLibraryPrivate::ShouldRetrySetupMesh(
			false, 0, EAcSetupMeshPlanSource::CatalogCandidate));
	TestFalse(TEXT("a failure with no plan source does not loop"),
		AcAssetLibraryPrivate::ShouldRetrySetupMesh(
			false, 0, EAcSetupMeshPlanSource::None));
	TestFalse(TEXT("the terminal attempt does not retry"),
		AcAssetLibraryPrivate::ShouldRetrySetupMesh(
			false, 2, EAcSetupMeshPlanSource::CatalogCandidate));

	constexpr uint32 SetupDid = 0x02001034;
	constexpr uint32 Placement = 101;
	const uint64 ResidentKey = AcAssetLibraryPrivate::SetupMeshResidentKey(SetupDid, Placement);
	uint32 DecodedSetupDid = 0;
	TOptional<uint32> DecodedPlacement;
	TestTrue(TEXT("placement resident key decodes"),
		AcAssetLibraryPrivate::DecodeSetupMeshResidentKey(ResidentKey, DecodedSetupDid, DecodedPlacement));
	TestEqual(TEXT("resident key preserves Setup DID"), DecodedSetupDid, SetupDid);
	TestTrue(TEXT("resident key preserves placement variant"),
		DecodedPlacement.IsSet() && DecodedPlacement.GetValue() == Placement);

	TStrongObjectPtr<UAcAssetLibrary> CacheDomain(NewObject<UAcAssetLibrary>());
	AttachSetupMeshResolver(CacheDomain.Get());
	AttachContextualMeshResolver(CacheDomain.Get());
	const int32 NegativeLimit = static_cast<int32>(
		FMattekarRenditionCacheBudget().NegativeEntries);
	const FString SetupNegativeKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupDid, Placement);
	for (int32 Index = 0; Index <= NegativeLimit; ++Index)
	{
		CacheDomain->SetupMeshResolver->RecordFailedSetupMeshCatalogCandidate(
			SetupNegativeKey, FString::Printf(TEXT("setup-candidate-%d"), Index), 17);
	}
	TestEqual(TEXT("Setup negatives count candidate identities rather than semantic keys"),
		CacheDomain->SetupMeshResolver->FailedSetupMeshCache.CountCandidateIdentities(),
		static_cast<uint64>(NegativeLimit));
	const TSet<FString>* NegativeCandidates =
		CacheDomain->SetupMeshResolver->FailedSetupMeshCache.FindCandidateIdentities(SetupNegativeKey);
	TestTrue(TEXT("Setup negative pressure preserves the newly failed candidate"),
		NegativeCandidates && NegativeCandidates->Contains(
			FString::Printf(TEXT("setup-candidate-%d"), NegativeLimit)));
	TStrongObjectPtr<UAcAssetLibrary> RuntimeNegativeDomain(NewObject<UAcAssetLibrary>());
	AttachSetupMeshResolver(RuntimeNegativeDomain.Get());
	for (int32 Index = 0; Index <= NegativeLimit; ++Index)
	{
		RuntimeNegativeDomain->SetupMeshResolver->RecordFailedSetupMeshRuntimeRoute(
			FString::Printf(TEXT("runtime-target-%d"), Index),
			FString::Printf(TEXT("runtime-route-%d"), Index),
			EMattekarRepresentationFallbackReason::RuntimeBudgetPressure, 17);
	}
	TestEqual(TEXT("runtime route negatives share the bounded Setup failure budget"),
		RuntimeNegativeDomain->SetupMeshResolver->CountFailedSetupMeshRepresentations(),
		static_cast<uint64>(NegativeLimit));
	TestEqual(TEXT("runtime failure reasons remain paired with retained route negatives"),
		RuntimeNegativeDomain->SetupMeshResolver->FailedSetupMeshCache.RuntimeReasonCount(),
		RuntimeNegativeDomain->SetupMeshResolver->FailedSetupMeshCache.RuntimeRouteKeyCount());
	RuntimeNegativeDomain->TickDomain(FAcFrameContextV2(), 0.0f);
	TestTrue(TEXT("catalog epoch repair clears runtime route negatives"),
		RuntimeNegativeDomain->SetupMeshResolver->FailedSetupMeshCache.RuntimeRouteKeyCount() == 0);
	TestTrue(TEXT("catalog epoch repair clears runtime failure reasons"),
		RuntimeNegativeDomain->SetupMeshResolver->FailedSetupMeshCache.RuntimeReasonCount() == 0);
	constexpr uint64 ContextNegativeKey = 91;
	for (int32 Index = 0; Index <= NegativeLimit; ++Index)
	{
		CacheDomain->ContextualMeshResolver->RecordFailedContextualMeshCandidate(
			ContextNegativeKey, FString::Printf(TEXT("context-candidate-%d"), Index), 17);
	}
	TestEqual(TEXT("contextual negatives count candidate identities rather than resident keys"),
		AcAssetLibraryPrivate::CountFailedCandidateIdentities(
			CacheDomain->ContextualMeshResolver->FailedContextualMeshCandidateIdentities),
		static_cast<uint64>(NegativeLimit));
	TestTrue(TEXT("contextual negative pressure preserves the newly failed candidate"),
		CacheDomain->ContextualMeshResolver->FailedContextualMeshCandidateIdentities.FindChecked(
			ContextNegativeKey).Contains(
				FString::Printf(TEXT("context-candidate-%d"), NegativeLimit)));

	TStrongObjectPtr<UAcAssetLibrary> Domain(NewObject<UAcAssetLibrary>());
	AttachSetupMeshResolver(Domain.Get());
	AttachContextualMeshResolver(Domain.Get());
	FAcRenditionStaticMeshPendingLoad StaleSetupLoad;
	StaleSetupLoad.CatalogEpoch = 0;
	Domain->SetupMeshResolver->MirroredSetupMeshPending.Add(TEXT("stale-setup"), MoveTemp(StaleSetupLoad));
	FAcRenditionStaticMeshPendingLoad StaleContextLoad;
	StaleContextLoad.CatalogEpoch = 0;
	Domain->ContextualMeshResolver->ContextualMeshPending.Add(99, MoveTemp(StaleContextLoad));
	Domain->TickDomain(FAcFrameContextV2(), 0.0f);
	TestTrue(TEXT("catalog repair releases unrequested stale Setup loads"),
		Domain->SetupMeshResolver->MirroredSetupMeshPending.IsEmpty());
	TestTrue(TEXT("catalog repair releases unrequested stale contextual loads"),
		Domain->ContextualMeshResolver->ContextualMeshPending.IsEmpty());
	const FString ActiveKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupDid, Placement);
	// Cookless world-art policy: with no rendition subsystem there is neither a catalog candidate nor
	// a runtime corpus route, and there is no imported Classic mesh to fall back to for any session
	// kind. The resolver still repairs the failed-representation cache on the epoch change, then
	// refuses the plan and logs the missing-world-art diagnostic once per semantic key per resolver.
	// This test drives two resolvers (this one and ResolveDomain below) through that refusal for the
	// same key, so expect exactly two warnings.
	AddExpectedMessage(TEXT("COOKLESS_CLASSIC_WORLD_ART_MISSING key=") + ActiveKey,
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2, false);
	// Seed stale caller outputs so the assertions prove the refusal clears them rather than
	// observing default-constructed empties.
	const FSoftObjectPath StaleSentinelPath(TEXT("/MattekarRenditionTests/Stale.Stale"));
	const FString StaleSentinelIdentity(TEXT("stale-identity"));
	FSoftObjectPath PlannedPath = StaleSentinelPath;
	FString PlannedIdentity = StaleSentinelIdentity;
	uint64 PlannedEpoch = 0;
	EAcSetupMeshPlanSource PlanSource = EAcSetupMeshPlanSource::CatalogCandidate;
	TestFalse(TEXT("cookless policy refuses a Setup with no catalog or runtime route"),
		Domain->SetupMeshResolver->BuildSetupMeshPlan(
			SetupDid, Placement,
			static_cast<uint8>(EMattekarRenditionChoiceV1::Classic), 0,
			PlannedPath, PlannedIdentity, PlannedEpoch, PlanSource));
	TestTrue(TEXT("refused plan clears the caller's object path"), PlannedPath.IsNull());
	TestTrue(TEXT("refused plan clears the caller's candidate identity"), PlannedIdentity.IsEmpty());
	TestEqual(TEXT("refused plan reports no plan source"),
		static_cast<uint8>(PlanSource), static_cast<uint8>(EAcSetupMeshPlanSource::None));
	TestTrue(TEXT("refused plan records its diagnostic key"),
		Domain->SetupMeshResolver->ReportedMissingWorldArtKeys.Contains(ActiveKey));
	PlannedPath = StaleSentinelPath;
	PlannedIdentity = StaleSentinelIdentity;
	TestFalse(TEXT("repeated refusal of the same key stays refused"),
		Domain->SetupMeshResolver->BuildSetupMeshPlan(
			SetupDid, Placement,
			static_cast<uint8>(EMattekarRenditionChoiceV1::Classic), 0,
			PlannedPath, PlannedIdentity, PlannedEpoch, PlanSource));
	TestTrue(TEXT("repeated refusal clears the caller's object path"), PlannedPath.IsNull());
	TestTrue(TEXT("repeated refusal clears the caller's candidate identity"), PlannedIdentity.IsEmpty());
	TestEqual(TEXT("repeated refusal does not duplicate the diagnostic key"),
		Domain->SetupMeshResolver->ReportedMissingWorldArtKeys.Num(), 1);

	// Residency: a mirrored object touches the canonical Setup key (placement variants were part of
	// the imported Classic bake and no longer exist).
	const FString CanonicalKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupDid, {});
	const uint64 CanonicalResidentKey = AcAssetLibraryPrivate::SetupMeshResidentKey(SetupDid, {});
	const FString InactiveKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupDid + 1, {});
	Domain->SetupMeshResolver->MirroredSetupMeshCache.Add(CanonicalKey, nullptr);
	Domain->SetupMeshResolver->MirroredSetupMeshCache.Add(InactiveKey, nullptr);
	Domain->SetupMeshResolver->MirroredSetupMeshChargeBytes.Add(CanonicalKey, 100);
	Domain->SetupMeshResolver->MirroredSetupMeshChargeBytes.Add(InactiveKey, 200);
	const FMattekarRenditionCacheUsage ReplacementUsage =
		Domain->SetupMeshResolver->GetSetupMeshCacheUsageExcluding(CanonicalKey);
	TestEqual(TEXT("replacement excludes its old cache entry"), ReplacementUsage.Entries, 1ull);
	TestEqual(TEXT("replacement excludes its old memory charge"),
		ReplacementUsage.StrongReferenceBytes, 200ull);
	Domain->BeginMirroredSetupMeshResidencyFrame();
	Domain->TouchMirroredSetupMeshResidency(SetupDid);
	Domain->EndMirroredSetupMeshResidencyFrame();
	TestTrue(TEXT("a mirrored touch keeps the canonical Setup resident"),
		Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Contains(CanonicalResidentKey));
	TestTrue(TEXT("active Setup cache entry survives residency pruning"),
		Domain->SetupMeshResolver->MirroredSetupMeshCache.Contains(CanonicalKey));
	TestFalse(TEXT("inactive Setup cache entry is evicted"),
		Domain->SetupMeshResolver->MirroredSetupMeshCache.Contains(InactiveKey));
	TestFalse(TEXT("inactive Setup memory charge is evicted"),
		Domain->SetupMeshResolver->MirroredSetupMeshChargeBytes.Contains(InactiveKey));
	TestEqual(TEXT("active Setup retains its admission charge"),
		Domain->SetupMeshResolver->GetSetupMeshCacheUsageExcluding(TEXT("")).StrongReferenceBytes, 100ull);
	TestEqual(TEXT("resident snapshot contains only active semantic targets"),
		Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Num(), 1);
	Domain->BeginStreamedSetupMeshResidencyFrame();
	Domain->TouchStreamedSetupMeshResidency(SetupDid + 1);
	Domain->EndStreamedSetupMeshResidencyFrame();
	TestEqual(TEXT("mirror and streamer residency sources are unioned"),
		Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Num(), 2);
	const uint32 ProofSetupDid = SetupDid + 2;
	const FString ProofKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(ProofSetupDid, {});
	Domain->SetSetupMeshProofResidency(ProofSetupDid, true);
	FAcRenditionStaticMeshPendingLoad ProofPending;
	ProofPending.CandidateIdentity = TEXT("runtime-proof-pending");
	Domain->SetupMeshResolver->MirroredSetupMeshPending.Add(ProofKey, MoveTemp(ProofPending));
	Domain->SetupMeshResolver->MirroredSetupMeshCache.Add(ProofKey, nullptr);
	Domain->SetupMeshResolver->MirroredSetupMeshChargeBytes.Add(ProofKey, 300);
	// Packed (SourceId << 32 | Variant), matching production; canonical proof entry has variant 0.
	Domain->SetupMeshResolver->RuntimeSetupMeshPins.Add(
		ProofKey, static_cast<uint64>(ProofSetupDid) << 32);
	Domain->ClearStreamedSetupMeshResidency();
	TestTrue(TEXT("clearing streamer residency preserves the mirrored key"),
		Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Contains(CanonicalResidentKey));
	Domain->ClearMirroredSetupMeshResidency();
	TestFalse(TEXT("bridge-loss cleanup clears production residency"),
		Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Contains(CanonicalResidentKey));
	TestTrue(TEXT("bridge-loss cleanup preserves independent proof residency"),
		Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Contains(
			AcAssetLibraryPrivate::SetupMeshResidentKey(ProofSetupDid, {})));
	TestTrue(TEXT("bridge-loss cleanup preserves the proof pending load"),
		Domain->SetupMeshResolver->MirroredSetupMeshPending.Contains(ProofKey));
	TestTrue(TEXT("bridge-loss cleanup preserves the proof cache entry"),
		Domain->SetupMeshResolver->MirroredSetupMeshCache.Contains(ProofKey));
	TestTrue(TEXT("bridge-loss cleanup preserves the proof runtime pin"),
		Domain->SetupMeshResolver->RuntimeSetupMeshPins.Contains(ProofKey));
	Domain->SetSetupMeshProofResidency(ProofSetupDid, false);
	TestFalse(TEXT("clearing proof residency removes its independent key"),
		Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Contains(
			AcAssetLibraryPrivate::SetupMeshResidentKey(ProofSetupDid, {})));
	TestFalse(TEXT("clearing proof residency prunes its pending load"),
		Domain->SetupMeshResolver->MirroredSetupMeshPending.Contains(ProofKey));
	TestFalse(TEXT("clearing proof residency prunes its cache entry"),
		Domain->SetupMeshResolver->MirroredSetupMeshCache.Contains(ProofKey));
	TestTrue(TEXT("clearing all residency releases all memory charges"),
		Domain->SetupMeshResolver->MirroredSetupMeshChargeBytes.IsEmpty());
	TestFalse(TEXT("clearing proof residency releases its runtime pin"),
		Domain->SetupMeshResolver->RuntimeSetupMeshPins.Contains(ProofKey));
	TStrongObjectPtr<UAcAssetLibrary> ResolveDomain(NewObject<UAcAssetLibrary>());
	AttachSetupMeshResolver(ResolveDomain.Get());
	// A stale pending catalog load for a key whose plan is now refused. The ordinary resolve is
	// refused at planning, so it neither consumes the pending load nor records a failed candidate;
	// it reports no mesh and nothing pending.
	FAcRenditionStaticMeshPendingLoad StaleCatalogLoad;
	StaleCatalogLoad.CandidateIdentity = TEXT("stale-catalog-candidate");
	StaleCatalogLoad.CatalogEpoch = 1;
	StaleCatalogLoad.Source = EAcSetupMeshPlanSource::CatalogCandidate;
	ResolveDomain->SetupMeshResolver->MirroredSetupMeshPending.Add(ActiveKey, MoveTemp(StaleCatalogLoad));
	bool bResolvePending = true;
	TestNull(TEXT("cookless resolve of a route-less Setup yields no mesh"),
		ResolveDomain->SetupMeshResolver->ResolveMirroredSetupMesh(
			SetupDid, Placement, &bResolvePending, nullptr));
	TestFalse(TEXT("refused resolve is not pending"), bResolvePending);
	TestTrue(TEXT("refused resolve leaves the stale pending load alone"),
		ResolveDomain->SetupMeshResolver->MirroredSetupMeshPending.Contains(ActiveKey));
	TestNull(TEXT("refused resolve records no failed candidate"),
		ResolveDomain->SetupMeshResolver->FailedSetupMeshCache.FindCandidateIdentities(ActiveKey));
	TestFalse(TEXT("refused resolve caches no Setup mesh entry"),
		ResolveDomain->SetupMeshResolver->MirroredSetupMeshCache.Contains(ActiveKey));
	FSoftObjectPath FallbackPath = StaleSentinelPath;
	FString FallbackIdentity = StaleSentinelIdentity;
	uint64 FallbackEpoch = 0;
	EAcSetupMeshPlanSource FallbackSource = EAcSetupMeshPlanSource::CatalogCandidate;
	TestFalse(TEXT("cookless policy refuses the canonical fallback plan as well"),
		ResolveDomain->SetupMeshResolver->BuildSetupMeshPlan(
			SetupDid, Placement,
			static_cast<uint8>(EMattekarRenditionChoiceV1::Classic), 0,
			FallbackPath, FallbackIdentity, FallbackEpoch, FallbackSource));
	TestTrue(TEXT("refused fallback clears the caller's object path"), FallbackPath.IsNull());
	TestTrue(TEXT("refused fallback clears the caller's candidate identity"), FallbackIdentity.IsEmpty());

	constexpr uint32 Landblock = 0xA9B4;
	constexpr uint32 ShapeKey = 0x12345678;
	const uint64 LandblockKey = AcAssetLibraryPrivate::ContextualMeshResidentKey(
		EMattekarRenditionContextualMeshKind::Landblock, Landblock);
	const uint64 ShapeResidentKey = AcAssetLibraryPrivate::ContextualMeshResidentKey(
		EMattekarRenditionContextualMeshKind::EnvCellShape, ShapeKey);
	EMattekarRenditionContextualMeshKind DecodedKind;
	uint32 DecodedSource = 0;
	TestTrue(TEXT("contextual resident key decodes"),
		AcAssetLibraryPrivate::DecodeContextualMeshResidentKey(LandblockKey, DecodedKind, DecodedSource));
	TestEqual(TEXT("contextual resident key preserves kind"), DecodedKind,
		EMattekarRenditionContextualMeshKind::Landblock);
	TestEqual(TEXT("contextual resident key preserves source"), DecodedSource, Landblock);
	TestNotEqual(TEXT("landblock and EnvCell key spaces are disjoint"),
		LandblockKey, ShapeResidentKey);

	TStrongObjectPtr<UAcAssetLibrary> ContextDomain(NewObject<UAcAssetLibrary>());
	AttachContextualMeshResolver(ContextDomain.Get());
	// A contextual plan comes only from an authored catalog candidate: with no rendition subsystem
	// there is nothing to plan, and there is no imported Classic landblock/EnvCell mesh to fall back
	// to for any session kind. The refusal clears the caller's outputs.
	FSoftObjectPath ContextPrimary(TEXT("/MattekarRenditionTests/Stale.Stale"));
	TArray<FSoftObjectPath> ContextBundle;
	TArray<FString> ContextExpectedClasses;
	TArray<bool> ContextRequired;
	FString ContextIdentity(TEXT("stale-identity"));
	uint64 ContextEpoch = 0;
	bool bContextCatalog = true;
	TestFalse(TEXT("no catalog candidate means no contextual plan"),
		ContextDomain->ContextualMeshResolver->BuildContextualMeshPlan(
			static_cast<uint8>(EMattekarRenditionContextualMeshKind::Landblock),
			Landblock, static_cast<uint8>(EMattekarRenditionChoiceV1::Classic), 0,
			ContextPrimary, ContextBundle, ContextExpectedClasses, ContextRequired, ContextIdentity,
			ContextEpoch, bContextCatalog));
	TestTrue(TEXT("refused contextual plan clears the primary path"), ContextPrimary.IsNull());
	TestTrue(TEXT("refused contextual plan clears the candidate identity"), ContextIdentity.IsEmpty());
	TestFalse(TEXT("refused contextual plan is not catalog-authored"), bContextCatalog);
	TestFalse(TEXT("no landblock is stream-eligible without a catalog route"),
		ContextDomain->CanResolveLandblockMesh(Landblock));
	// Bundle validation is a pure rule over loaded objects.
	TArray<FSoftObjectPath> CubeBundle;
	CubeBundle.Add(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
	TArray<FString> CubeExpectedClasses;
	CubeExpectedClasses.Add(TEXT("/Script/Engine.StaticMesh"));
	TArray<bool> CubeRequired;
	CubeRequired.Add(true);
	CubeBundle[0].TryLoad();
	TestTrue(TEXT("required contextual object validates after load"),
		AcAssetLibraryPrivate::IsContextualBundleComplete(CubeBundle, CubeExpectedClasses, CubeRequired));
	TArray<FString> WrongExpectedClass = CubeExpectedClasses;
	WrongExpectedClass[0] = TEXT("/Script/Engine.Texture2D");
	TestFalse(TEXT("wrong-class contextual object is treated as corrupt"),
		AcAssetLibraryPrivate::IsContextualBundleComplete(CubeBundle, WrongExpectedClass, CubeRequired));
	ContextDomain->ContextualMeshResolver->ContextualMeshCache.Add(LandblockKey, nullptr);
	ContextDomain->ContextualMeshResolver->ContextualMeshCache.Add(ShapeResidentKey, nullptr);
	ContextDomain->BeginContextualMeshResidencyFrame();
	ContextDomain->TouchLandblockMeshResidency(Landblock);
	ContextDomain->EndContextualMeshResidencyFrame();
	TestTrue(TEXT("active contextual cache entry survives pruning"),
		ContextDomain->ContextualMeshResolver->ContextualMeshCache.Contains(LandblockKey));
	TestFalse(TEXT("inactive contextual cache entry is evicted"),
		ContextDomain->ContextualMeshResolver->ContextualMeshCache.Contains(ShapeResidentKey));
	// A stale pending load for a shape whose plan is now refused: the resolve is refused at planning,
	// so it neither consumes the pending load nor caches anything, and reports nothing pending.
	constexpr uint32 MissingShape = 0x12345679;
	const uint64 MissingShapeKey = AcAssetLibraryPrivate::ContextualMeshResidentKey(
		EMattekarRenditionContextualMeshKind::EnvCellShape, MissingShape);
	FAcRenditionStaticMeshPendingLoad StalePending;
	StalePending.CandidateIdentity = TEXT("stale-catalog-candidate");
	StalePending.CatalogEpoch = 1;
	StalePending.PrimaryPath = FSoftObjectPath(TEXT("/MattekarRenditionTests/MissingContext.MissingContext"));
	StalePending.BundlePaths.Add(StalePending.PrimaryPath);
	StalePending.BundleExpectedClasses.Add(TEXT("/Script/Engine.StaticMesh"));
	StalePending.BundleRequired.Add(true);
	ContextDomain->ContextualMeshResolver->ContextualMeshPending.Add(MissingShapeKey, MoveTemp(StalePending));
	bool bMissingPending = true;
	TestNull(TEXT("route-less contextual shape resolves absent"),
		ContextDomain->ContextualMeshResolver->ResolveContextualStaticMesh(
			static_cast<uint8>(EMattekarRenditionContextualMeshKind::EnvCellShape),
			MissingShape, &bMissingPending));
	TestFalse(TEXT("refused contextual resolve is not pending"), bMissingPending);
	TestTrue(TEXT("refused contextual resolve leaves the stale pending load alone"),
		ContextDomain->ContextualMeshResolver->ContextualMeshPending.Contains(MissingShapeKey));
	TestFalse(TEXT("refused contextual resolve caches no entry"),
		ContextDomain->ContextualMeshResolver->ContextualMeshCache.Contains(MissingShapeKey));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcContextualMeshRenditionParticipantStateTest,
	"Mattekar.Rendition.P2.ContextualMeshParticipantState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcContextualMeshRenditionParticipantStateTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcAssetLibrary> Domain(NewObject<UAcAssetLibrary>());
	TSharedRef<FAcContextualMeshRenditionParticipant> Participant =
		MakeShared<FAcContextualMeshRenditionParticipant>(*Domain.Get());
	FMattekarRenditionPrepareContext Context;
	Context.TransactionToken = 71;
	TSharedPtr<const FMattekarRenditionPreparedHandle> PreparedHandle;
	bool bFailed = false;
	Participant->Prepare(
		Context,
		[&PreparedHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			PreparedHandle = MoveTemp(Handle);
		},
		[&bFailed](FName) { bFailed = true; });
	TestFalse(TEXT("empty contextual prepare does not fail"), bFailed);
	TestTrue(TEXT("empty contextual prepare returns a handle"), PreparedHandle.IsValid());
	if (PreparedHandle.IsValid()) { Participant->Commit(Context, *PreparedHandle); }
	bool bAbortAcknowledged = false;
	Context.TransactionToken = 72;
	Participant->Abort(Context, nullptr, [&bAbortAcknowledged]() { bAbortAcknowledged = true; });
	TestTrue(TEXT("contextual abort acknowledges immediately"), bAbortAcknowledged);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcStaticMeshRenditionParticipantStateTest,
	"Mattekar.Rendition.P2.StaticMeshParticipantState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStaticMeshRenditionParticipantStateTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcAssetLibrary> Domain(NewObject<UAcAssetLibrary>());
	// The setup-mesh cache/residency/participant state lives on the owned UAcSetupMeshResolver; wire one
	// onto the bare domain (Initialize is never run here) so the participant's Prepare/Commit reach it.
	UAcSetupMeshResolver* Resolver = NewObject<UAcSetupMeshResolver>(Domain.Get());
	Resolver->Initialize(*Domain, nullptr, nullptr, false);
	Domain->SetupMeshResolver = Resolver;
	TSharedRef<FAcStaticMeshRenditionParticipant> Participant =
		MakeShared<FAcStaticMeshRenditionParticipant>(*Domain.Get());

	FMattekarRenditionPrepareContext Empty;
	Empty.TransactionToken = 51;
	TSharedPtr<const FMattekarRenditionPreparedHandle> EmptyHandle;
	bool bEmptyFailed = false;
	Participant->Prepare(
		Empty,
		[&EmptyHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			EmptyHandle = MoveTemp(Handle);
		},
		[&bEmptyFailed](FName) { bEmptyFailed = true; });
	TestFalse(TEXT("empty resident prepare does not fail"), bEmptyFailed);
	TestTrue(TEXT("empty resident prepare produces a handle"), EmptyHandle.IsValid());
	TestTrue(TEXT("empty prepared payload is retained until commit"),
		Participant->Prepared.Contains(Empty.TransactionToken));
	if (!EmptyHandle.IsValid()) { return false; }
	Participant->Commit(Empty, *EmptyHandle);
	TestFalse(TEXT("commit releases the empty prepared payload"),
		Participant->Prepared.Contains(Empty.TransactionToken));

	const uint64 StaleToken = 61;
	const uint64 StaleKey = StaleToken << 8;
	Participant->bUseTestTransitionState = true;
	Participant->bTestTransitionActive = true;
	Participant->TestTransitionStatus.TransactionToken = 62;
	Participant->TestTransitionStatus.AttemptIndex = 0;
	Participant->Operations.Add(StaleKey, MakeShared<FAcStaticMeshLoadOperation>());
	Participant->LatestOperationKey = 62 << 8;
	bool bStaleReady = false;
	Participant->CompletePrepare(
		StaleKey,
		StaleToken,
		[&bStaleReady](TSharedPtr<const FMattekarRenditionPreparedHandle>)
		{
			bStaleReady = true;
		},
		[](FName) {});
	TestTrue(TEXT("stale completion reports terminal readiness"), bStaleReady);
	TestFalse(TEXT("stale completion releases its operation"),
		Participant->Operations.Contains(StaleKey));
	TestFalse(TEXT("stale completion never retains a prepared payload"),
		Participant->Prepared.Contains(StaleToken));

	const uint64 FailedToken = 71;
	const uint64 FailedKey = FailedToken << 8;
	const FString FailedSemanticKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(0x02001034, {});
	TSharedRef<FAcStaticMeshLoadOperation> FailedOperation =
		MakeShared<FAcStaticMeshLoadOperation>();
	FailedOperation->Context.TransactionToken = FailedToken;
	FailedOperation->Context.AttemptIndex = 0;
	FailedOperation->SemanticKeys.Add(FailedSemanticKey);
	FailedOperation->Paths.Add(FSoftObjectPath(
		TEXT("/MattekarRenditionTests/MissingSetup.MissingSetup")));
	FailedOperation->CandidateIdentities.Add(TEXT("catalog-missing"));
	FailedOperation->CatalogEpochs.Add(17);
	FailedOperation->Sources.Add(EAcSetupMeshPlanSource::CatalogCandidate);
	Participant->Operations.Add(FailedKey, FailedOperation);
	Participant->LatestOperationKey = FailedKey;
	Participant->TestTransitionStatus.TransactionToken = FailedToken;
	Participant->TestTransitionStatus.AttemptIndex = 0;
	bool bFailedReady = false;
	FName FailureReason;
	Participant->CompletePrepare(
		FailedKey,
		FailedToken,
		[&bFailedReady](TSharedPtr<const FMattekarRenditionPreparedHandle>)
		{
			bFailedReady = true;
		},
		[&FailureReason](FName Reason) { FailureReason = Reason; });
	TestFalse(TEXT("failed catalog completion is not prepared"), bFailedReady);
	TestEqual(TEXT("failed catalog completion reports the retry reason"),
		FailureReason, FName(TEXT("SetupMeshCandidateLoadFailed")));
	const TSet<FString>* FailedIdentities =
		Domain->SetupMeshResolver->FailedSetupMeshCache.FindCandidateIdentities(FailedSemanticKey);
	TestTrue(TEXT("failed catalog completion records the rejected identity"),
		FailedIdentities && FailedIdentities->Contains(TEXT("catalog-missing")));
	TestFalse(TEXT("failed completion releases its operation"),
		Participant->Operations.Contains(FailedKey));
	TestFalse(TEXT("failed completion retains no prepared payload"),
		Participant->Prepared.Contains(FailedToken));

	const uint64 TerminalToken = 72;
	const uint64 TerminalKey = (TerminalToken << 8) | 2;
	TSharedRef<FAcStaticMeshLoadOperation> TerminalOperation =
		MakeShared<FAcStaticMeshLoadOperation>();
	TerminalOperation->Context.TransactionToken = TerminalToken;
	TerminalOperation->Context.AttemptIndex = 2;
	TerminalOperation->Context.ResidentKeys.Add(AcAssetLibraryPrivate::SetupMeshResidentKey(0x02001034, {}));
	TerminalOperation->SemanticKeys.Add(FailedSemanticKey);
	TerminalOperation->Paths.Add(FSoftObjectPath(
		TEXT("/MattekarRenditionTests/MissingClassic.MissingClassic")));
	TerminalOperation->CandidateIdentities.Add(TEXT("terminal-missing"));
	TerminalOperation->CatalogEpochs.Add(17);
	TerminalOperation->Sources.Add(EAcSetupMeshPlanSource::CatalogCandidate);
	Participant->Operations.Add(TerminalKey, TerminalOperation);
	Participant->LatestOperationKey = TerminalKey;
	Participant->TestTransitionStatus.TransactionToken = TerminalToken;
	Participant->TestTransitionStatus.AttemptIndex = 2;
	TSharedPtr<const FMattekarRenditionPreparedHandle> TerminalHandle;
	bool bTerminalFailed = false;
	Participant->CompletePrepare(
		TerminalKey,
		TerminalToken,
		[&TerminalHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			TerminalHandle = MoveTemp(Handle);
		},
		[&bTerminalFailed](FName) { bTerminalFailed = true; });
	TestFalse(TEXT("terminal missing fallback does not retry"), bTerminalFailed);
	TestTrue(TEXT("terminal missing fallback prepares explicit absence"),
		TerminalHandle.IsValid());
	Domain->SetupMeshResolver->MirroredSetupMeshResidentKeys.Add(
		AcAssetLibraryPrivate::SetupMeshResidentKey(0x02001034, {}));
	Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Add(
		AcAssetLibraryPrivate::SetupMeshResidentKey(0x02001034, {}));
	if (TerminalHandle.IsValid())
	{
		Participant->Commit(TerminalOperation->Context, *TerminalHandle);
	}
	TestTrue(TEXT("terminal absence is committed to the owner cache"),
		Domain->SetupMeshResolver->MirroredSetupMeshCache.Contains(FailedSemanticKey));
	TestNull(TEXT("terminal absence has no mesh"),
		Domain->SetupMeshResolver->MirroredSetupMeshCache.FindRef(FailedSemanticKey).Get());
	TestEqual(TEXT("terminal absence has no memory charge"),
		Resolver->MirroredSetupMeshChargeBytes.FindChecked(FailedSemanticKey), 0ull);
	TestEqual(TEXT("terminal absence preserves candidate identity"),
		Domain->SetupMeshResolver->MirroredSetupMeshCandidateIdentities.FindRef(FailedSemanticKey),
		FString(TEXT("terminal-missing")));
	TestEqual(TEXT("first-time commit does not invalidate other resident actors"),
		Domain->SetupMeshResolver->SetupMeshGeneration, 1ull);

	FMattekarRenditionPrepareContext DepartedContext;
	DepartedContext.TransactionToken = 74;
	DepartedContext.ResidentKeys.Add(AcAssetLibraryPrivate::SetupMeshResidentKey(0x02001037, {}));
	FAcPreparedStaticMeshes DepartedPrepared;
	const FString DepartedSemanticKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(0x02001037, {});
	DepartedPrepared.Meshes.Add(DepartedSemanticKey, nullptr);
	DepartedPrepared.ChargeBytes.Add(DepartedSemanticKey, 0);
	DepartedPrepared.CandidateIdentities.Add(DepartedSemanticKey, TEXT("departed"));
	DepartedPrepared.CatalogEpochs.Add(DepartedSemanticKey, 17);
	Participant->Prepared.Add(DepartedContext.TransactionToken, MoveTemp(DepartedPrepared));
	FMattekarRenditionPreparedHandle DepartedHandle;
	Participant->Commit(DepartedContext, DepartedHandle);
	TestFalse(TEXT("commit does not resurrect a departed semantic target"),
		Domain->SetupMeshResolver->MirroredSetupMeshCache.Contains(DepartedSemanticKey));

	const uint64 ResidentToken = 73;
	const uint64 ResidentKey = ResidentToken << 8;
	TStrongObjectPtr<UStaticMesh> ResidentMesh(LoadObject<UStaticMesh>(
		nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	TestNotNull(TEXT("prepared-root fixture mesh loads"), ResidentMesh.Get());
	if (ResidentMesh.IsValid())
	{
		TSharedRef<FAcStaticMeshLoadOperation> ResidentOperation =
			MakeShared<FAcStaticMeshLoadOperation>();
		ResidentOperation->Context.TransactionToken = ResidentToken;
		ResidentOperation->Context.AttemptIndex = 0;
		ResidentOperation->Context.ResidentKeys.Add(
			AcAssetLibraryPrivate::SetupMeshResidentKey(0x02001035, {}));
		ResidentOperation->SemanticKeys.Add(AcAssetLibraryPrivate::SetupMeshSemanticKey(0x02001035, {}));
		ResidentOperation->Paths.Add(FSoftObjectPath(ResidentMesh.Get()));
		ResidentOperation->CandidateIdentities.Add(TEXT("resident-candidate"));
		ResidentOperation->CatalogEpochs.Add(17);
		ResidentOperation->Sources.Add(EAcSetupMeshPlanSource::CatalogCandidate);
		Participant->Operations.Add(ResidentKey, ResidentOperation);
		Participant->LatestOperationKey = ResidentKey;
		Participant->TestTransitionStatus.TransactionToken = ResidentToken;
		Participant->TestTransitionStatus.AttemptIndex = 0;
		TSharedPtr<const FMattekarRenditionPreparedHandle> ResidentHandle;
		Participant->CompletePrepare(
			ResidentKey,
			ResidentToken,
			[&ResidentHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
			{
				ResidentHandle = MoveTemp(Handle);
			},
			[](FName) {});
		TestTrue(TEXT("already-resident completion prepares a handle"),
			ResidentHandle.IsValid());
		const FAcPreparedStaticMeshes* ResidentPrepared =
			Participant->Prepared.Find(ResidentToken);
		TestTrue(TEXT("prepared mesh owns an explicit strong reference"),
			ResidentPrepared && ResidentPrepared->StrongMeshes.Num() == 1 &&
			ResidentPrepared->StrongMeshes[0].Get() == ResidentMesh.Get());
		if (ResidentHandle.IsValid())
		{
			const FString ResidentSemanticKey = ResidentOperation->SemanticKeys[0];
			const uint64 PreparedBytes = ResidentPrepared->ChargeBytes.FindChecked(ResidentSemanticKey);
			TestTrue(TEXT("loaded mesh has a measured admission charge"), PreparedBytes > 0);
			Resolver->ActiveSetupMeshResidentKeys.Add(ResidentOperation->Context.ResidentKeys[0]);
			Participant->Commit(ResidentOperation->Context, *ResidentHandle);
			TestEqual(TEXT("commit transfers the prepared charge without remeasuring"),
				Resolver->MirroredSetupMeshChargeBytes.FindChecked(ResidentSemanticKey), PreparedBytes);

			FAcPreparedStaticMeshes Absence;
			Absence.Meshes.Add(ResidentSemanticKey, nullptr);
			Absence.ChargeBytes.Add(ResidentSemanticKey, 0);
			Absence.CandidateIdentities.Add(ResidentSemanticKey, TEXT("missing-replacement"));
			Absence.CatalogEpochs.Add(ResidentSemanticKey, 18);
			Participant->Prepared.Add(ResidentToken, MoveTemp(Absence));
			Participant->Commit(ResidentOperation->Context, *ResidentHandle);
			TestEqual(TEXT("committed absence replaces the old mesh charge"),
				Resolver->MirroredSetupMeshChargeBytes.FindChecked(ResidentSemanticKey), 0ull);
		}
	}

	bool bAbortAcknowledged = false;
	Participant->Abort(
		Empty,
		EmptyHandle,
		[&bAbortAcknowledged]() { bAbortAcknowledged = true; });
	TestTrue(TEXT("abort acknowledges owner-local cleanup"), bAbortAcknowledged);
	Resolver->MirroredSetupMeshChargeBytes.Add(TEXT("reset-charge"), 100);
	Resolver->Reset();
	TestTrue(TEXT("reset releases all admission charges"), Resolver->MirroredSetupMeshChargeBytes.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcCooklessEditorClassicWorldArtPolicyTest,
	"Mattekar.Distribution.CooklessEditorClassicWorldArtPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCooklessEditorClassicWorldArtPolicyTest::RunTest(const FString&)
{
	// Imported Classic world art has no policy left to test: nothing reads it in any session kind.
	// What remains of the cookless world-art policy is the cooked-catalog-candidate rule and the
	// runtime-unsupported diagnostic suppression below.
	TestFalse(TEXT("cookless rejects a Classic cooked catalog candidate"),
		AcAssetLibraryPrivate::AllowsCookedWorldArtCatalogCandidate(
			true, EMattekarRenditionChoiceV1::Classic));
	TestTrue(TEXT("cookless preserves an authored Restored catalog candidate"),
		AcAssetLibraryPrivate::AllowsCookedWorldArtCatalogCandidate(
			true, EMattekarRenditionChoiceV1::Restored));
	TestTrue(TEXT("cookless preserves an authored Remastered catalog candidate"),
		AcAssetLibraryPrivate::AllowsCookedWorldArtCatalogCandidate(
			true, EMattekarRenditionChoiceV1::Remastered));
	TestFalse(TEXT("ordinary editor also rejects a Classic cooked catalog candidate"),
		AcAssetLibraryPrivate::AllowsCookedWorldArtCatalogCandidate(
			false, EMattekarRenditionChoiceV1::Classic));
	TestTrue(TEXT("ordinary editor preserves an authored Restored catalog candidate"),
		AcAssetLibraryPrivate::AllowsCookedWorldArtCatalogCandidate(
			false, EMattekarRenditionChoiceV1::Restored));
	const EMattekarRepresentationFallbackReason UnsupportedReason =
		AcAssetLibraryPrivate::RuntimeContentFallbackReason(
			EAcRuntimeContentRequestFailure::Unsupported,
			EMattekarRepresentationFallbackReason::RuntimeArchiveUnavailable);
	TestEqual(TEXT("unsupported runtime content preserves its distinct plan reason"),
		static_cast<uint8>(UnsupportedReason),
		static_cast<uint8>(EMattekarRepresentationFallbackReason::RuntimeSourceUnsupported));
	TestTrue(TEXT("unsupported runtime content suppresses the missing-world-art diagnostic"),
		AcAssetLibraryPrivate::HasRuntimeSourceUnsupportedReason(
			UnsupportedReason, EMattekarRepresentationFallbackReason::TerminalMissing));
	TestFalse(TEXT("ordinary construction failure still reports missing world art"),
		AcAssetLibraryPrivate::HasRuntimeSourceUnsupportedReason(
			EMattekarRepresentationFallbackReason::RuntimeConstructionFailure,
			EMattekarRepresentationFallbackReason::TerminalMissing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcCooklessTerrainArrayParserTest,
	"Mattekar.Distribution.CooklessTerrainArrayParser",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCooklessTerrainArrayParserTest::RunTest(const FString&)
{
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(24 + 0x21 * 4);
	FMemory::Memcpy(Bytes.GetData(), "ACTA", 4);
	auto WriteU16 = [&Bytes](int32 Offset, uint16 Value)
	{
		FMemory::Memcpy(Bytes.GetData() + Offset, &Value, sizeof(Value));
	};
	auto WriteU32 = [&Bytes](int32 Offset, uint32 Value)
	{
		FMemory::Memcpy(Bytes.GetData() + Offset, &Value, sizeof(Value));
	};
	WriteU16(4, 1);
	WriteU16(6, 24);
	WriteU32(8, 1);
	WriteU32(12, 1);
	WriteU32(16, 0x21);
	WriteU32(20, 1);
	AcAssetLibraryPrivate::FRuntimeTerrainArrayHeader Header;
	TestTrue(TEXT("valid ACTA header and exact payload parse"),
		AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Bytes, Header));
	TestEqual(TEXT("parsed slice count"), Header.Slices, 0x21u);

	TArray<uint8> Truncated = Bytes;
	Truncated.Pop();
	TestFalse(TEXT("truncated ACTA payload fails closed"),
		AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Truncated, Header));
	WriteU16(4, 3);
	TestFalse(TEXT("unknown ACTA version fails closed"),
		AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Bytes, Header));
	return true;
}

namespace
{
	// Issue #1682: the Restored terrain archive is ACTA v2 -- a 32-byte header, BC1, and the whole
	// mip chain stored level by level (8x8 slices: 8x8, 4x4, 2x2 and 1x1 levels). Distinct block
	// bytes per level prove each level lands in its own mip.
	constexpr int32 RestoredTerrainFixtureSlices = 0x21;
	const int32 RestoredTerrainFixtureLevelBlocks[] = {4, 1, 1, 1};

	TArray<uint8> MakeRestoredTerrainArrayFixture()
	{
		TArray<uint8> Bytes;
		Bytes.SetNumZeroed(32);
		FMemory::Memcpy(Bytes.GetData(), "ACTA", 4);
		auto WriteU16 = [&Bytes](int32 Offset, uint16 Value)
		{
			FMemory::Memcpy(Bytes.GetData() + Offset, &Value, sizeof(Value));
		};
		auto WriteU32 = [&Bytes](int32 Offset, uint32 Value)
		{
			FMemory::Memcpy(Bytes.GetData() + Offset, &Value, sizeof(Value));
		};
		WriteU16(4, 2);
		WriteU16(6, 32);
		WriteU32(8, 8);
		WriteU32(12, 8);
		WriteU32(16, RestoredTerrainFixtureSlices);
		WriteU32(20, 2);
		WriteU32(24, UE_ARRAY_COUNT(RestoredTerrainFixtureLevelBlocks));
		for (int32 Level = 0; Level < UE_ARRAY_COUNT(RestoredTerrainFixtureLevelBlocks); ++Level)
		{
			const int32 Start = Bytes.Num();
			Bytes.AddUninitialized(
				RestoredTerrainFixtureLevelBlocks[Level] * 8 * RestoredTerrainFixtureSlices);
			FMemory::Memset(Bytes.GetData() + Start, static_cast<uint8>(0x10 + Level),
				Bytes.Num() - Start);
		}
		return Bytes;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcRestoredTerrainArrayBc1Test,
	"Mattekar.Distribution.RestoredTerrainArrayBc1",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRestoredTerrainArrayBc1Test::RunTest(const FString&)
{
	constexpr int32 Slices = RestoredTerrainFixtureSlices;
	const int32* LevelBlocks = RestoredTerrainFixtureLevelBlocks;
	const TArray<uint8> Bytes = MakeRestoredTerrainArrayFixture();

	AcAssetLibraryPrivate::FRuntimeTerrainArrayHeader Header;
	TestTrue(TEXT("valid ACTA v2 BC1 header and stored mips parse"),
		AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Bytes, Header));
	TestEqual(TEXT("v2 mip count"), Header.MipCount, 4u);
	TestEqual(TEXT("v2 stored bytes cover every level"),
		Header.PixelBytes, static_cast<uint64>(Bytes.Num() - 32));

	TArray<uint8> Truncated = Bytes;
	Truncated.Pop();
	TestFalse(TEXT("truncated v2 payload fails closed"),
		AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Truncated, Header));
	TArray<uint8> ShortChain = Bytes;
	const uint32 OneMip = 1;
	FMemory::Memcpy(ShortChain.GetData() + 24, &OneMip, sizeof(OneMip));
	TestFalse(TEXT("a v2 mip count that is not the full chain fails closed"),
		AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(ShortChain, Header));
	TArray<uint8> Bgra = Bytes;
	const uint32 Bgra8Format = 1;
	FMemory::Memcpy(Bgra.GetData() + 20, &Bgra8Format, sizeof(Bgra8Format));
	TestFalse(TEXT("a v2 payload that is not BC1 fails closed"),
		AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Bgra, Header));

	TestTrue(TEXT("valid v2 payload reparses"),
		AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Bytes, Header));
	// The mips as written, before an upload takes them.
	UTexture2DArray* Filled = UTexture2DArray::CreateTransient(
		static_cast<int32>(Header.Width), static_cast<int32>(Header.Height), Slices, PF_DXT1);
	if (!TestNotNull(TEXT("a transient array to fill"), Filled))
	{
		return false;
	}
	AcAssetLibraryPrivate::FillBc1RuntimeTerrainArrayMips(*Filled->GetPlatformData(), Bytes, Header);
	const FTexturePlatformData* FilledPlatform = Filled->GetPlatformData();
	TestEqual(TEXT("BC1 terrain array keeps every stored mip"), FilledPlatform->Mips.Num(), 4);
	for (int32 Level = 0; Level < FilledPlatform->Mips.Num(); ++Level)
	{
		const FTexture2DMipMap& Mip = FilledPlatform->Mips[Level];
		TestEqual(FString::Printf(TEXT("mip %d holds every slice"), Level),
			static_cast<int32>(Mip.BulkData.GetBulkDataSize()), LevelBlocks[Level] * 8 * Slices);
		const uint8* Data = static_cast<const uint8*>(Mip.BulkData.LockReadOnly());
		TestEqual(FString::Printf(TEXT("mip %d carries its own level bytes"), Level),
			static_cast<int32>(Data[0]), 0x10 + Level);
		Mip.BulkData.Unlock();
	}

	UTexture2DArray* Array = AcAssetLibraryPrivate::CreateBc1RuntimeTerrainArray(
		Bytes, Header, NAME_None);
	if (!TestNotNull(TEXT("BC1 terrain array builds"), Array))
	{
		return false;
	}
	const FTexturePlatformData* Platform = Array->GetPlatformData();
	TestEqual(TEXT("BC1 terrain array pixel format"),
		static_cast<int32>(Platform->PixelFormat), static_cast<int32>(PF_DXT1));
	TestEqual(TEXT("BC1 terrain array slices"), Platform->GetNumSlices(), Slices);
	TestEqual(TEXT("BC1 terrain array uploads every stored mip"), Platform->Mips.Num(), 4);
	TestTrue(TEXT("BC1 terrain array is sRGB"), Array->SRGB != 0);
	// #4906: the upload takes the mips, so the array costs video memory alone. The null RHI (-nullrhi) creates no
	// texture, so it keeps them.
	FlushRenderingCommands();
	bool bAnyMipInRam = false;
	for (const FTexture2DMipMap& Mip : Platform->Mips)
	{
		bAnyMipInRam |= Mip.BulkData.IsBulkDataLoaded();
	}
	TestFalse(TEXT("and no copy left in RAM"), bAnyMipInRam && FApp::CanEverRender());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcRestoredTerrainArraySelectionTest,
	"Mattekar.Distribution.RestoredTerrainArraySelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRestoredTerrainArraySelectionTest::RunTest(const FString&)
{
	// Issue #1682 (user decision): terrain uses the highest array at or below the committed World
	// Art effective. Remastered has no terrain array, so it falls back to Restored when the Local
	// Restored array is available, else Classic.
	using AcAssetLibraryPrivate::SelectTerrainArrayRendition;
	using EChoice = EMattekarRenditionChoiceV1;
	TestTrue(TEXT("Remastered with a Restored array uses Restored"),
		SelectTerrainArrayRendition(EChoice::Remastered, true) == EChoice::Restored);
	TestTrue(TEXT("Remastered without a Restored array uses Classic"),
		SelectTerrainArrayRendition(EChoice::Remastered, false) == EChoice::Classic);
	TestTrue(TEXT("Restored uses Restored"),
		SelectTerrainArrayRendition(EChoice::Restored, true) == EChoice::Restored);
	TestTrue(TEXT("Restored without its array uses Classic"),
		SelectTerrainArrayRendition(EChoice::Restored, false) == EChoice::Classic);
	TestTrue(TEXT("Classic stays Classic"),
		SelectTerrainArrayRendition(EChoice::Classic, true) == EChoice::Classic);

	// The domain end to end: the off-thread read, the game-thread build, and the committed array.
	const FString Directory = FPaths::ConvertRelativePathToFull(
		AcTestScratch::Dir() / TEXT("RestoredTerrainArraySelection"));
	const FString ValidPath = Directory / TEXT("valid.acta");
	const FString InvalidPath = Directory / TEXT("invalid.acta");
	const FString ClassicPath = Directory / TEXT("classic.acta");
	TArray<uint8> ClassicBytes;
	ClassicBytes.SetNumZeroed(24 + 4 * 4 * RestoredTerrainFixtureSlices * 4);
	FMemory::Memcpy(ClassicBytes.GetData(), "ACTA", 4);
	const uint16 ClassicVersion[] = {1, 24};
	const uint32 ClassicShape[] = {4, 4, RestoredTerrainFixtureSlices, 1};
	FMemory::Memcpy(ClassicBytes.GetData() + 4, ClassicVersion, sizeof(ClassicVersion));
	FMemory::Memcpy(ClassicBytes.GetData() + 8, ClassicShape, sizeof(ClassicShape));
	if (!TestTrue(TEXT("Classic fixture written"), FFileHelper::SaveArrayToFile(ClassicBytes, *ClassicPath)))
	{
		return false;
	}
	TArray<uint8> Invalid = MakeRestoredTerrainArrayFixture();
	Invalid.Pop();
	if (!TestTrue(TEXT("valid fixture written"),
			FFileHelper::SaveArrayToFile(MakeRestoredTerrainArrayFixture(), *ValidPath)) ||
		!TestTrue(TEXT("invalid fixture written"), FFileHelper::SaveArrayToFile(Invalid, *InvalidPath)))
	{
		return false;
	}
	auto ReadRestored = [this](UAcAssetLibrary& Library, const FString& Path)
	{
		Library.StartRestoredTerrainArrayRead(Path);
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (Library.RestoredTerrainArrayLoad.IsValid() &&
			!Library.RestoredTerrainArrayLoad->Result.IsReady() && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.005f);
		}
		TestTrue(TEXT("the Restored terrain read finished"),
			Library.RestoredTerrainArrayLoad.IsValid() &&
			Library.RestoredTerrainArrayLoad->Result.IsReady());
		Library.PollRestoredTerrainArray();
	};
	auto Apply = [](UAcAssetLibrary& Library, EChoice Effective, EChoice Requested)
	{
		Library.ApplyWorldArtRenditionToTerrain(
			static_cast<uint8>(Effective), static_cast<uint8>(Requested));
	};
	UTexture2DArray* ClassicArray = UTexture2DArray::CreateTransient(4, 4, 1, PF_B8G8R8A8);

	UAcAssetLibrary* Library = NewObject<UAcAssetLibrary>();
	Library->ClassicSplatArray = ClassicArray;
	Library->SplatArray = ClassicArray;
	ReadRestored(*Library, ValidPath);
	if (!TestNotNull(TEXT("a valid Restored archive builds the Restored array"),
			Library->RestoredSplatArray.Get()))
	{
		return false;
	}
	Apply(*Library, EChoice::Remastered, EChoice::Remastered);
	TestTrue(TEXT("a Remastered commit draws the Restored array"),
		Library->SplatArray == Library->RestoredSplatArray);
	TestNull(TEXT("the Classic array is let go while the Restored one draws"), Library->ClassicSplatArray.Get());
	TestEqual(TEXT("a Remastered commit applies the Restored tier"),
		Library->AppliedTerrainRendition, static_cast<uint8>(EChoice::Restored));
	TestEqual(TEXT("a Remastered commit keeps the requested tier for authored surfaces"),
		Library->GetRequestedWorldArtTerrainRendition(), static_cast<uint8>(EChoice::Remastered));
	Library->FlushWorldPresentationCaches();
	TestTrue(TEXT("hibernation keeps the only array there is"),
		Library->SplatArray && Library->SplatArray == Library->RestoredSplatArray);
	Library->ResumeWorldPresentationCaches();

	// Back to Classic: the ground keeps an array while the Classic file is read, then draws it.
	Library->StartClassicTerrainArrayRead(ClassicPath);
	Apply(*Library, EChoice::Classic, EChoice::Classic);
	TestTrue(TEXT("the ground keeps the Restored array while the Classic one is read"),
		Library->SplatArray && Library->SplatArray == Library->RestoredSplatArray);
	TestEqual(TEXT("the switch itself applies at once"),
		Library->GetRequestedWorldArtTerrainRendition(), static_cast<uint8>(EChoice::Classic));
	auto PollClassic = [this](UAcAssetLibrary& Waiting)
	{
		TestTrue(TEXT("the Classic terrain read finished"), Waiting.ClassicTerrainArrayLoad.IsValid() &&
			Waiting.ClassicTerrainArrayLoad->Result.WaitFor(FTimespan::FromSeconds(10.0)));
		Waiting.PollClassicTerrainArray();
	};
	Library->bWorldPresentationHibernated = true;
	PollClassic(*Library);
	TestTrue(TEXT("a read that ends during hibernation waits for the resume"),
		!Library->ClassicSplatArray && Library->ClassicTerrainArrayLoad.IsValid());
	Library->ResumeWorldPresentationCaches();
	PollClassic(*Library);
	const UTexture2DArray* Classic = Cast<UTexture2DArray>(Library->ClassicSplatArray.Get());
	if (TestNotNull(TEXT("the Classic array is built again"), Classic))
	{
		TestTrue(TEXT("a Classic commit draws the Classic array"), Library->SplatArray == Classic);
		TestEqual(TEXT("the Classic array has its slices"), Classic->GetArraySize(), RestoredTerrainFixtureSlices);
		TestEqual(TEXT("the Classic array has its mips"), Classic->GetNumMips(), 3);
	}
	Apply(*Library, EChoice::Restored, EChoice::Restored);
	TestTrue(TEXT("a Restored commit draws the Restored array"),
		Library->SplatArray == Library->RestoredSplatArray);

	// Changing one's mind while the file is read builds nothing.
	Library->StartClassicTerrainArrayRead(ClassicPath);
	Apply(*Library, EChoice::Classic, EChoice::Classic);
	Apply(*Library, EChoice::Remastered, EChoice::Remastered);
	PollClassic(*Library);
	TestNull(TEXT("a read nothing wants any more is dropped"), Library->ClassicSplatArray.Get());
	TestTrue(TEXT("the ground still draws the Restored array"), Library->SplatArray == Library->RestoredSplatArray);

	UAcAssetLibrary* Broken = NewObject<UAcAssetLibrary>();
	Broken->ClassicSplatArray = ClassicArray;
	Broken->SplatArray = ClassicArray;
	AddExpectedError(TEXT("Restored terrain array malformed"), EAutomationExpectedErrorFlags::Contains, 1);
	ReadRestored(*Broken, InvalidPath);
	TestNull(TEXT("an invalid Restored archive builds nothing"), Broken->RestoredSplatArray.Get());
	TestTrue(TEXT("an invalid Restored archive is not retried"), Broken->bRestoredTerrainArrayFailed);
	Apply(*Broken, EChoice::Remastered, EChoice::Remastered);
	TestTrue(TEXT("Remastered with an invalid Restored archive draws Classic"),
		Broken->SplatArray == ClassicArray);
	TestEqual(TEXT("Remastered with an invalid Restored archive applies Classic"),
		Broken->AppliedTerrainRendition, static_cast<uint8>(EChoice::Classic));
	TestFalse(TEXT("a failed archive does not start another read"),
		Broken->RestoredTerrainArrayLoad.IsValid());
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcParticleMeshFactParserTest,
	"Mattekar.Distribution.ParticleMeshFactParser",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleMeshFactParserTest::RunTest(const FString&)
{
	// Formerly CooklessParticleAssetPolicy. Imported Classic particle assets have no policy left to
	// test (nothing loads or reads them in any session kind); what this covers is the mesh-fact parse
	// and the runtime authorization identity each fact derives.
	TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetBoolField(TEXT("billboard"), true);
	Object->SetBoolField(TEXT("additive"), false);
	Object->SetNumberField(TEXT("translucency"), 0.5);
	AcAssetLibraryPrivate::FParticleMeshFact Fact;
	TestTrue(TEXT("Local playback-map mesh fact parses"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("0x01000002"), Object, Fact));
	TestEqual(TEXT("mesh fact preserves Gfx DID"), Fact.GfxId, 0x01000002u);
	TestEqual(TEXT("mesh fact derives the runtime authorization identity"), Fact.AuthorizationPath,
		FString(TEXT("/Game/AcAssets/gfxobj_0x01000002/gfxobj_0x01000002/StaticMeshes/"
			"gfxobj_0x01000002.gfxobj_0x01000002")));
	TestTrue(TEXT("legacy billboard keeps full-facing behavior"),
		Fact.DrawPolicy.FacingMode == EAcParticleFacingMode::Full);
	TestTrue(TEXT("mesh fact selects the alpha-blend master"), Fact.bAlphaBlend);
	TestTrue(TEXT("mesh fact preserves positive translucency"),
		Fact.Translucency.IsSet() && FMath::IsNearlyEqual(Fact.Translucency.GetValue(), 0.5f));

	TSharedPtr<FJsonObject> Legacy = MakeShared<FJsonObject>();
	Legacy->SetBoolField(TEXT("luminous"), false);
	TestTrue(TEXT("legacy luminous fact parses"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("01000003"), Legacy, Fact));
	TestTrue(TEXT("legacy non-luminous fact remains alpha-blended"), Fact.bAlphaBlend);
	TestFalse(TEXT("zero/invalid Gfx identity fails closed"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("not-a-gfx"), Legacy, Fact));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcParticleDrawPolicyParserTest,
	"Mattekar.Particles.Facing.Manifest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleDrawPolicyParserTest::RunTest(const FString&)
{
	TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetBoolField(TEXT("billboard"), true);
	Object->SetNumberField(TEXT("facing_mode"), 1);
	AcAssetLibraryPrivate::FParticleMeshFact Fact;
	TestTrue(TEXT("explicit fixed mode parses"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("0x010030AD"), Object, Fact));
	TestTrue(TEXT("fixed snowflake overrides obsolete billboard flag"),
		Fact.DrawPolicy.FacingMode == EAcParticleFacingMode::Fixed);
	Object->SetNumberField(TEXT("facing_mode"), 5);
	Object->SetBoolField(TEXT("billboard"), false);
	TestTrue(TEXT("axial mode parses independently of legacy bool"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("0x010016C0"), Object, Fact));
	TestTrue(TEXT("blue portal retains its local-Z facing mode"),
		Fact.DrawPolicy.FacingMode == EAcParticleFacingMode::AxisZ);
	Object->SetNumberField(TEXT("facing_mode"), 2);
	Object->SetNumberField(TEXT("degrade_id"), 0x1100012D);
	Object->SetArrayField(TEXT("sort_center"), {
		MakeShared<FJsonValueNumber>(-0.01), MakeShared<FJsonValueNumber>(0.0),
		MakeShared<FJsonValueNumber>(0.01)});
	TSharedPtr<FJsonObject> Near = MakeShared<FJsonObject>();
	Near->SetNumberField(TEXT("gfx_id"), 0x0100173E);
	Near->SetNumberField(TEXT("facing_mode"), 2);
	Near->SetNumberField(TEXT("min_distance"), 0.0);
	Near->SetNumberField(TEXT("ideal_distance"), 64.0);
	Near->SetNumberField(TEXT("max_distance"), 64.0);
	TSharedPtr<FJsonObject> Far = MakeShared<FJsonObject>();
	Far->SetNumberField(TEXT("gfx_id"), 0);
	Far->SetNumberField(TEXT("facing_mode"), 1);
	Far->SetNumberField(TEXT("min_distance"), 64.0);
	Far->SetNumberField(TEXT("ideal_distance"), 3.4028235E+38);
	Far->SetNumberField(TEXT("max_distance"), 3.4028235E+38);
	Object->SetArrayField(TEXT("degrade_levels"), {
		MakeShared<FJsonValueObject>(Near), MakeShared<FJsonValueObject>(Far)});
	TestTrue(TEXT("flame facing and degrade metadata parse"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("0x0100173E"), Object, Fact));
	TestTrue(TEXT("off-center flame uses actual full-facing mode"),
		Fact.DrawPolicy.FacingMode == EAcParticleFacingMode::Full);
	TestEqual(TEXT("degrade DID survives"), Fact.DrawPolicy.DegradeId, 0x1100012Du);
	TestTrue(TEXT("sort center stays in raw AC axes and meters"),
		Fact.DrawPolicy.AcSortCenter.Equals(FVector(-0.01, 0, 0.01), 1.e-8));
	TestEqual(TEXT("ordered levels include null-mesh terminal"), Fact.DrawPolicy.DegradeLevels.Num(), 2);
	if (Fact.DrawPolicy.DegradeLevels.Num() == 2)
	{
		TestEqual(TEXT("near level Gfx identity"), Fact.DrawPolicy.DegradeLevels[0].GfxId, 0x0100173Eu);
		TestEqual(TEXT("terminal is invisible, not a missing record"), Fact.DrawPolicy.DegradeLevels[1].GfxId, 0u);
		TestEqual(TEXT("raw distance survives"), Fact.DrawPolicy.DegradeLevels[0].IdealDistance, 64.0f);
		TestEqual(TEXT("rounded JSON float-MaxValue sentinel is accepted"),
			Fact.DrawPolicy.DegradeLevels[1].MaxDistance, TNumericLimits<float>::Max());
	}
	Object->SetNumberField(TEXT("facing_mode"), 2.5);
	TestFalse(TEXT("fractional facing mode is not truncated"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("0x0100173E"), Object, Fact));
	Object->SetNumberField(TEXT("facing_mode"), 99);
	TestFalse(TEXT("invalid explicit mode cannot reopen legacy billboard heuristic"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("0x0100173E"), Object, Fact));
	Object->SetNumberField(TEXT("facing_mode"), 2);
	Far->SetNumberField(TEXT("max_distance"), 1.e100);
	TestFalse(TEXT("overflowed distance fails instead of becoming infinity"),
		AcAssetLibraryPrivate::ParseParticleMeshFact(TEXT("0x0100173E"), Object, Fact));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcAsyncManifestLoadAwaitTest,
	"Mattekar.Assets.AsyncManifestAwait",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAsyncManifestLoadAwaitTest::RunTest(const FString&)
{
	const FString TempDir = FPaths::Combine(
		FPaths::ProjectIntermediateDir(),
		FString::Printf(TEXT("AsyncManifestAwaitTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	IFileManager::Get().MakeDirectory(*TempDir, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*TempDir, false, true);
	};

	const FString SetupPath = FPaths::Combine(TempDir, TEXT("setup_particles.json"));
	const FString ScriptPath = FPaths::Combine(TempDir, TEXT("script_particles.json"));
	const FString ProgramPath = FPaths::Combine(TempDir, TEXT("particle_programs_v1.json"));
	const FString SurfacePath = FPaths::Combine(TempDir, TEXT("surface_response.json"));

	const FString SetupJson = TEXT(
		"{"
		"\"meshes\":{\"0x01000002\":{\"facing_mode\":2}},"
		"\"setups\":{\"0x02000010\":[{\"gfx\":\"0x01000002\",\"emitter_info\":\"0x32000001\","
		"\"emitter_type\":1,\"particle_type\":1,\"birthrate\":1.0,\"max_particles\":4,"
		"\"initial_particles\":1,\"total_particles\":4,\"total_seconds\":1.0,\"lifespan\":1.0,"
		"\"lifespan_rand\":0.0,\"min_offset\":0.0,\"max_offset\":0.0,\"min_a\":0.0,\"max_a\":0.0,"
		"\"min_b\":0.0,\"max_b\":0.0,\"min_c\":0.0,\"max_c\":0.0,\"start_scale\":1.0,"
		"\"final_scale\":1.0,\"scale_rand\":0.0,\"start_trans\":0.0,\"final_trans\":0.0,"
		"\"trans_rand\":0.0,\"is_parent_local\":true}]}"
		"}");
	const FString ScriptJson = TEXT(
		"{"
		"\"meshes\":{\"0x01000003\":{\"facing_mode\":5}},"
		"\"scripts\":{\"0x33000020\":[{\"gfx\":\"0x01000003\",\"emitter_info\":\"0x32000002\","
		"\"emitter_type\":1,\"particle_type\":1,\"birthrate\":1.0,\"max_particles\":2,"
		"\"initial_particles\":1,\"total_particles\":2,\"total_seconds\":1.0,\"lifespan\":1.0,"
		"\"lifespan_rand\":0.0,\"min_offset\":0.0,\"max_offset\":0.0,\"min_a\":0.0,\"max_a\":0.0,"
		"\"min_b\":0.0,\"max_b\":0.0,\"min_c\":0.0,\"max_c\":0.0,\"start_scale\":1.0,"
		"\"final_scale\":1.0,\"scale_rand\":0.0,\"start_trans\":0.0,\"final_trans\":0.0,"
		"\"trans_rand\":0.0,\"is_parent_local\":false}]},"
		"\"transparent\":{\"0x33000020\":[{\"start\":0.0,\"end\":1.0,\"time\":0.5}]},"
		"\"stops\":{\"0x33000020\":[7]},"
		"\"texture_velocity\":{\"0x33000020\":[{\"u\":0.25,\"v\":-0.5}]}"
		"}");
	const FString SurfaceJson = TEXT(
		"{"
		"\"schema_version\":2,"
		"\"profiles\":{\"Stone\":{\"physical_family\":\"mineral\",\"porosity\":0.4,"
		"\"wet_darkening\":0.5,\"wet_roughness\":0.3,\"wet_specular\":0.6,\"snow_retention\":0.7}},"
		"\"client_material_types\":{\"5\":{\"weather_profile\":\"Stone\",\"physical_family\":\"mineral\","
		"\"provenance\":\"test\",\"confidence\":\"high\"}},"
		"\"surfaces\":{\"0x08000123\":{\"weather_profile\":\"Stone\",\"physical_family\":\"mineral\","
		"\"provenance\":\"test\",\"confidence\":\"high\"}},"
		"\"slot_overrides\":[]"
		"}");

	TestTrue(TEXT("write setup_particles fixture"), FFileHelper::SaveStringToFile(SetupJson, *SetupPath));
	TestTrue(TEXT("write script_particles fixture"), FFileHelper::SaveStringToFile(ScriptJson, *ScriptPath));
	TestTrue(TEXT("write surface_response fixture"), FFileHelper::SaveStringToFile(SurfaceJson, *SurfacePath));

	// Async particle parse merges setup + script deterministically and populates the process cache.
	TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe>> ParticleFuture =
		AcAssetLibraryPrivate::StartAsyncParticleManifestLoad(SetupPath, ScriptPath, ProgramPath);
	const TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe> ParticleData =
		ParticleFuture.Get();
	TestTrue(TEXT("async particle manifest load returned data"), ParticleData.IsValid());
	if (ParticleData.IsValid())
	{
		TestTrue(TEXT("setup emitter specs parsed"), ParticleData->SetupParticleSpecs.Contains(0x02000010u));
		TestTrue(TEXT("script emitter specs parsed"), ParticleData->ScriptParticleSpecs.Contains(0x33000020u));
		TestTrue(TEXT("script transparent ramps parsed"), ParticleData->ScriptTransparentRamps.Contains(0x33000020u));
		TestTrue(TEXT("script stop emitters parsed"), ParticleData->ScriptStopEmitters.Contains(0x33000020u));
		TestTrue(TEXT("script texture velocities parsed"), ParticleData->ScriptTextureVelocities.Contains(0x33000020u));
		TestTrue(TEXT("parent-local emitter info indexed"), ParticleData->ParentLocalEmitterInfos.Contains(0x32000001u));
		TestFalse(TEXT("world-space emitter info not marked parent-local"), ParticleData->ParentLocalEmitterInfos.Contains(0x32000002u));
		TestEqual(TEXT("merged mesh facts include setup and script entries"), ParticleData->ParticleMeshPaths.Num(), 2);
		const TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe> CachedParticle =
			AcAssetLibraryPrivate::FindCachedParticleManifestData(SetupPath, ScriptPath, ProgramPath);
		TestTrue(TEXT("particle cache returns the exact shared immutable snapshot"), CachedParticle == ParticleData);
	}

	// Async surface identity parse populates all precedence layers and the process cache.
	TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>> SurfaceFuture =
		AcAssetLibraryPrivate::StartAsyncSurfaceIdentityRegistryLoad(SurfacePath);
	const TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> SurfaceData =
		SurfaceFuture.Get();
	TestTrue(TEXT("async surface identity load returned data"), SurfaceData.IsValid());
	if (SurfaceData.IsValid())
	{
		TestTrue(TEXT("Stone profile parsed"), SurfaceData->SurfaceWeatherProfiles.Contains(TEXT("Stone")));
		TestTrue(TEXT("Neutral fallback ensured"), SurfaceData->SurfaceWeatherProfiles.Contains(TEXT("Neutral")));
		TestTrue(TEXT("material type overlay parsed"), SurfaceData->MaterialTypeWeatherProfiles.Contains(5u));
		TestTrue(TEXT("surface DID overlay parsed"), SurfaceData->SurfaceDidWeatherProfiles.Contains(0x08000123u));
		const TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> CachedSurface =
			AcAssetLibraryPrivate::FindCachedSurfaceIdentityRegistry(SurfacePath);
		TestTrue(TEXT("surface cache returns the exact shared immutable snapshot"), CachedSurface == SurfaceData);
	}

	// Verify immediate on-demand lookup on a real UAcAssetLibrary awaits any pending async loads.
	UAcAssetLibrary* Library = NewObject<UAcAssetLibrary>();
	Library->SurfaceWeatherProfiles.Add(TEXT("Neutral"), FAcSurfaceWeatherProfile());
	const FAcSurfaceWeatherProfile& Neutral =
		Library->ResolveSurfaceWeatherProfile(TEXT("surface_0x08000123"), 0, 0, 0);
	TestEqual(TEXT("uninitialized library falls back cleanly to local maps"), Neutral.Name, FName(TEXT("Neutral")));
	return true;
}

#endif
