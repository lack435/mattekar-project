#include "MattekarRepresentationPlanning.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	TArray<uint8> Repeated(const uint8 Value)
	{
		TArray<uint8> Result;
		Result.Init(Value, 32);
		return Result;
	}

	TArray<uint8> Hex(const TCHAR* Value)
	{
		TArray<uint8> Result;
		const FString Text(Value);
		for (int32 Index = 0; Index < Text.Len(); Index += 2)
		{
			Result.Add(static_cast<uint8>(FCString::Strtoi(
				*Text.Mid(Index, 2), nullptr, 16)));
		}
		return Result;
	}

	FMattekarRuntimeRecordReferenceV1 RuntimeRecord()
	{
		FMattekarRuntimeRecordReferenceV1 Result;
		Result.Artifact.PackContentId.Append(Repeated('l'));
		Result.Artifact.SetRelativePath = TEXT("Runtime/representative.accontent");
		Result.Artifact.Bytes = 4096;
		Result.Artifact.Sha256.Append(Repeated('a'));
		Result.ArchiveContract = TEXT("acsm");
		Result.ArchiveVersion = 1;
		Result.RecordKind = EMattekarArchiveRecordKind::AcsmV1;
		Result.SemanticRecordKey = Hex(TEXT("0100050101000000000006007265636f7264"));
		Result.ObjectKind = EMattekarPresentationObjectKind::StaticMesh;
		return Result;
	}

	FMattekarRendererCapabilityV1 BaseRenderer()
	{
		FMattekarRendererCapabilityV1 Result;
		Result.RHIFeatureLevel = 2;
		Result.bPlatformSupportsDistanceFields = true;
		Result.bPlatformSupportsHardwareRayTracing = true;
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarRepresentationPlanningTest,
	"Mattekar.Rendition.ADR0033P0RepresentationPlanning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRepresentationPlanningTest::RunTest(const FString&)
{
	FMattekarRepresentationPolicyV1 Policy;
	FMattekarRepresentationPolicyScopeV1& Scope = Policy.Scopes.AddDefaulted_GetRef();
	Scope.Namespace = 5;
	Scope.SemanticKind = 1;
	Scope.bHasSemanticKind = true;
	Scope.Family = 0;
	Scope.Rendition = 2;
	Scope.Preference = EMattekarRepresentationPreference::PreferRuntimeAllowCooked;
	FString Error;
	TestTrue(TEXT("representation policy validates"), Policy.Validate(Error));
	const TArray<uint8> TargetKey = Hex(TEXT("010005010100000000000600746172676574"));
	TestEqual(TEXT("Base policy enables the exact runtime scope"),
		Policy.Resolve(TargetKey, 5, 1, 0, 2),
		EMattekarRepresentationPreference::PreferRuntimeAllowCooked);
	TestEqual(TEXT("no policy match remains cooked-only"),
		Policy.Resolve(TargetKey, 5, 1, 1, 2),
		EMattekarRepresentationPreference::CookedOnly);

	TArray<FMattekarRepresentationRouteV1> Routes;
	Routes.Reserve(2);
	FMattekarRepresentationRouteV1& Runtime = Routes.AddDefaulted_GetRef();
	Runtime.Kind = EMattekarRepresentationKind::RuntimeArchive;
	FMattekarRepresentationRecordV2& RuntimeMember = Runtime.Records.AddDefaulted_GetRef();
	RuntimeMember.SemanticCoreId.Append(Repeated('s'));
	RuntimeMember.Kind = EMattekarRepresentationKind::RuntimeArchive;
	RuntimeMember.Runtime = RuntimeRecord();
	FMattekarRepresentationRouteV1& Cooked = Routes.AddDefaulted_GetRef();
	Cooked.Kind = EMattekarRepresentationKind::CookedObject;
	FMattekarRepresentationRecordV2& CookedMember = Cooked.Records.AddDefaulted_GetRef();
	CookedMember.SemanticCoreId.Append(Repeated('s'));
	CookedMember.Kind = EMattekarRepresentationKind::CookedObject;
	CookedMember.CookedObjectPath = TEXT("/Game/Mattekar/Representative.Representative");
	TArray<uint8> RuntimeRecordId;
	TestTrue(TEXT("runtime record-core v2 matches the portable reference"),
		FMattekarRepresentationPlannerV1::HashRecordV2(
			RuntimeMember, RuntimeRecordId, Error));
	TestEqual(TEXT("runtime record-core v2 parity"), RuntimeRecordId,
		Hex(TEXT("080241b8160140fd9c635fb2786e6cefa0fa8a9f41532134882202323e8443b2")));
	TArray<uint8> RuntimeRouteId;
	TestTrue(TEXT("runtime route identity hashes"),
		FMattekarRepresentationPlannerV1::HashRouteV1(Runtime, RuntimeRouteId, Error));
	Runtime.RouteId.Append(RuntimeRouteId);
	TestEqual(TEXT("runtime route identity parity"), RuntimeRouteId,
		Hex(TEXT("dd1c20da41d7a661fa11eee62a5f67504e12389c08f074df4656254992db145d")));
	TArray<uint8> CookedRouteId;
	TestTrue(TEXT("cooked route identity hashes"),
		FMattekarRepresentationPlannerV1::HashRouteV1(Cooked, CookedRouteId, Error));
	Cooked.RouteId.Append(CookedRouteId);
	TestEqual(TEXT("cooked route identity parity"), CookedRouteId,
		Hex(TEXT("2a517203e1cc40c23d27854bf4b1b57b61f8cd53dab2676e63362aab46042dd9")));
	FMattekarCandidateRepresentationsV2 Candidate;
	Candidate.SemanticCandidateCoreId.Append(Repeated('c'));
	Candidate.Routes = Routes;
	TArray<uint8> CandidateId;
	TestTrue(TEXT("candidate-core v2 identity hashes"),
		FMattekarRepresentationPlannerV1::HashCandidateV2(Candidate, CandidateId, Error));
	TestEqual(TEXT("candidate-core v2 parity"), CandidateId,
		Hex(TEXT("6da33ff829e62385d00bbf2af442c1ee955512d2b7e253d5c9d570043e1d9271")));

	FMattekarRendererCapabilityV1 Renderer = BaseRenderer();
	FMattekarRepresentationSelectionV1 Selected =
		FMattekarRepresentationPlannerV1::SelectRoute(
			Routes, EMattekarRepresentationPreference::PreferRuntimeAllowCooked,
			Renderer, true, {});
	TestEqual(TEXT("eligible route is runtime-first"), Selected.RouteIndex, 0);
	TestEqual(TEXT("runtime-first has no failure"), Selected.Reason,
		EMattekarRepresentationFallbackReason::Selected);

	TArray<TArray<uint8>> Unavailable;
	Unavailable.Add(RuntimeRouteId);
	Selected = FMattekarRepresentationPlannerV1::SelectRoute(
		Routes, EMattekarRepresentationPreference::PreferRuntimeAllowCooked,
		Renderer, true, Unavailable);
	TestEqual(TEXT("transaction-unavailable runtime falls to cooked"), Selected.RouteIndex, 1);
	TestEqual(TEXT("fallback cause remains typed"), Selected.RuntimeFailureReason,
		EMattekarRepresentationFallbackReason::TransactionUnavailable);

	// A requirement no runtime record provides. Distance fields no longer serve here: the
	// runtime static corpus generates them at load (ac.RuntimeDistanceFields ships on since the
	// raster retirement) and the planner credits that when the cvar is registered, as it is in
	// the editor that runs this test.
	Renderer.bRouteRequiresRayTracingGeometry = true;
	Selected = FMattekarRepresentationPlannerV1::SelectRoute(
		Routes, EMattekarRepresentationPreference::PreferRuntimeAllowCooked,
		Renderer, true, {});
	TestEqual(TEXT("unsupported renderer skips runtime before Prepare"), Selected.RouteIndex, 1);
	TestEqual(TEXT("renderer fallback cause remains typed"), Selected.RuntimeFailureReason,
		EMattekarRepresentationFallbackReason::RendererUnsupported);

	const uint8 RequestedValues[8] = {};
	FMattekarRepresentationPlanAssignmentV2 Assignment;
	Assignment.Family = 0;
	Assignment.TargetKey = TargetKey;
	Assignment.ProviderCandidateId.Append(Repeated('p'));
	Assignment.RepresentationRouteId.Append(Repeated('r'));
	TArray<FMattekarRepresentationPlanAssignmentV2> Assignments = {Assignment};
	FMattekarRepresentationPlanReasonV2 Reason;
	Reason.Family = 0;
	Reason.TargetKey = TargetKey;
	Reason.Reason = 0;
	TArray<FMattekarRepresentationPlanReasonV2> Reasons = {Reason};
	TArray<uint8> PlanHash;
	TestTrue(TEXT("v2 plan identity hashes"),
		FMattekarRepresentationPlannerV1::HashPlanV2(
			Repeated('n'), MakeArrayView(RequestedValues), MakeArrayView(RequestedValues),
			{}, Assignments, Reasons, PlanHash, Error));
	TestEqual(TEXT("native v2 plan hash matches the portable reference"), PlanHash,
		Hex(TEXT("063ef2ea1a793e235644819b7e38999e96ceb78af435fa3661c343e760440d32")));
	Assignments[0].RepresentationRouteId = Repeated('s');
	TArray<uint8> ChangedRoutePlanHash;
	TestTrue(TEXT("v2 plan identity rehashes after a route change"),
		FMattekarRepresentationPlannerV1::HashPlanV2(
			Repeated('n'), MakeArrayView(RequestedValues), MakeArrayView(RequestedValues),
			{}, Assignments, Reasons, ChangedRoutePlanHash, Error));
	TestNotEqual(TEXT("route identity changes the immutable plan hash"),
		ChangedRoutePlanHash, PlanHash);
	Reason.Reason = static_cast<uint8>(
		EMattekarRepresentationFallbackReason::RuntimeBudgetPressure);
	TArray<uint8> BudgetFallbackPlanHash;
	TestTrue(TEXT("v2 plan identity accepts typed runtime Prepare failures"),
		FMattekarRepresentationPlannerV1::HashPlanV2(
			Repeated('n'), MakeArrayView(RequestedValues), MakeArrayView(RequestedValues),
			{}, Assignments, Reasons, BudgetFallbackPlanHash, Error));
	TestEqual(TEXT("typed runtime failure keeps a complete plan hash"),
		BudgetFallbackPlanHash.Num(), SHA256_DIGEST_LENGTH);
	TArray<TArray<uint8>> PlanHashes = {PlanHash};
	TArray<uint8> ChainId;
	TestTrue(TEXT("v2 plan-chain identity hashes"),
		FMattekarRepresentationPlannerV1::HashPlanChainV2(PlanHashes, ChainId, Error));
	TestEqual(TEXT("native v2 chain id matches the portable reference"), ChainId,
		Hex(TEXT("06d799fe644d0f6962310fcc56ff9d046e16592231e3452f990f3c1670c2198b")));
	return true;
}

namespace
{
	// ADR 0033 P3: the runtime skeletal record represents the ACRG rig assembled with its
	// shared loop and per-part meshes into one USkeletalMesh. Build routes whose stored
	// identity matches the planner's recomputation so SelectRoute admits them.
	TArray<FMattekarRepresentationRouteV1> SkeletalRoutes(
		const FMattekarRuntimeRecordReferenceV1& RuntimeReference, bool& bOutHashed)
	{
		TArray<FMattekarRepresentationRouteV1> Routes;
		Routes.Reserve(2);
		FMattekarRepresentationRouteV1& Runtime = Routes.AddDefaulted_GetRef();
		Runtime.Kind = EMattekarRepresentationKind::RuntimeArchive;
		FMattekarRepresentationRecordV2& RuntimeMember = Runtime.Records.AddDefaulted_GetRef();
		RuntimeMember.SemanticCoreId.Append(Repeated('s'));
		RuntimeMember.Kind = EMattekarRepresentationKind::RuntimeArchive;
		RuntimeMember.Runtime = RuntimeReference;
		FMattekarRepresentationRouteV1& Cooked = Routes.AddDefaulted_GetRef();
		Cooked.Kind = EMattekarRepresentationKind::CookedObject;
		FMattekarRepresentationRecordV2& CookedMember = Cooked.Records.AddDefaulted_GetRef();
		CookedMember.SemanticCoreId.Append(Repeated('s'));
		CookedMember.Kind = EMattekarRepresentationKind::CookedObject;
		CookedMember.CookedObjectPath = TEXT("/Game/Mattekar/Character.Character");
		TArray<uint8> RuntimeRouteId;
		TArray<uint8> CookedRouteId;
		FString HashError;
		bOutHashed =
			FMattekarRepresentationPlannerV1::HashRouteV1(Runtime, RuntimeRouteId, HashError) &&
			FMattekarRepresentationPlannerV1::HashRouteV1(Cooked, CookedRouteId, HashError);
		Runtime.RouteId.Append(RuntimeRouteId);
		Cooked.RouteId.Append(CookedRouteId);
		return Routes;
	}

	FMattekarRuntimeRecordReferenceV1 SkeletalRuntimeRecord()
	{
		FMattekarRuntimeRecordReferenceV1 Result = RuntimeRecord();
		Result.ArchiveContract = TEXT("acrg");
		Result.ArchiveVersion = 1;
		Result.RecordKind = EMattekarArchiveRecordKind::AcrgV1;
		Result.ObjectKind = EMattekarPresentationObjectKind::SkeletalMesh;
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSkeletalRepresentationPlanningTest,
	"Mattekar.Rendition.ADR0033P3SkeletalRepresentationPlanning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSkeletalRepresentationPlanningTest::RunTest(const FString&)
{
	bool bHashed = false;
	TArray<FMattekarRepresentationRouteV1> Routes =
		SkeletalRoutes(SkeletalRuntimeRecord(), bHashed);
	TestTrue(TEXT("skeletal routes hash"), bHashed);

	FMattekarRendererCapabilityV1 Renderer = BaseRenderer();
	FMattekarRepresentationSelectionV1 Selected =
		FMattekarRepresentationPlannerV1::SelectRoute(
			Routes, EMattekarRepresentationPreference::PreferRuntimeAllowCooked,
			Renderer, true, {});
	TestEqual(TEXT("eligible skeletal route is runtime-first"), Selected.RouteIndex, 0);
	TestEqual(TEXT("skeletal runtime-first has no failure"), Selected.Reason,
		EMattekarRepresentationFallbackReason::Selected);

	// Skeletal meshes have no mesh distance field in UE, so SelectRoute exempts them from the
	// DistanceFields requirement (issue #1009): a distance-field-enabled renderer keeps the
	// skeletal runtime route rather than retreating every character to cooked. (The ADR0033P0
	// test proves the static-mesh retreat with a ray-tracing-geometry requirement instead.)
	Renderer.bDistanceFieldsEnabled = true;
	Selected = FMattekarRepresentationPlannerV1::SelectRoute(
		Routes, EMattekarRepresentationPreference::PreferRuntimeAllowCooked, Renderer, true, {});
	TestEqual(TEXT("distance-field-enabled renderer keeps the skeletal runtime route"),
		Selected.RouteIndex, 0);
	TestEqual(TEXT("skeletal runtime route is selected, not retreated"), Selected.Reason,
		EMattekarRepresentationFallbackReason::Selected);

	// A skeletal record outside the allowlist (wrong archive version) is ineligible.
	FMattekarRuntimeRecordReferenceV1 Ineligible = SkeletalRuntimeRecord();
	Ineligible.ArchiveVersion = 2;
	TArray<FMattekarRepresentationRouteV1> IneligibleRoutes =
		SkeletalRoutes(Ineligible, bHashed);
	TestTrue(TEXT("ineligible skeletal routes hash"), bHashed);
	Selected = FMattekarRepresentationPlannerV1::SelectRoute(
		IneligibleRoutes, EMattekarRepresentationPreference::PreferRuntimeAllowCooked,
		BaseRenderer(), true, {});
	TestEqual(TEXT("ineligible skeletal record retreats to cooked"), Selected.RouteIndex, 1);
	TestEqual(TEXT("ineligible skeletal fallback is typed"), Selected.RuntimeFailureReason,
		EMattekarRepresentationFallbackReason::RuntimeRecordIneligible);

	// A participant without the runtime-cache capability retreats even when the record is
	// eligible and the renderer supports the route.
	Selected = FMattekarRepresentationPlannerV1::SelectRoute(
		Routes, EMattekarRepresentationPreference::PreferRuntimeAllowCooked,
		BaseRenderer(), false, {});
	TestEqual(TEXT("capability-missing participant retreats to cooked"), Selected.RouteIndex, 1);
	TestEqual(TEXT("capability-missing fallback is typed"), Selected.RuntimeFailureReason,
		EMattekarRepresentationFallbackReason::ParticipantCapabilityMissing);
	return true;
}

#endif
