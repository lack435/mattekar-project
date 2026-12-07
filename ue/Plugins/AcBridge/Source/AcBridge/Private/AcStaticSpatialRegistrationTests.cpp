#include "AcSurfaceResponseDomain.h"
#include "AcWorldStreamer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticSpatialRegistrationTest,
	"Mattekar.Environment.P2C.StaticSpatialRegistration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStaticSpatialRegistrationTest::RunTest(const FString& Parameters)
{
	UAcSurfaceResponseDomain* Domain = NewObject<UAcSurfaceResponseDomain>();
	Domain->EnvironmentSpatialService.BeginFrame(7, 3, true);

	FAcStaticSnowPlacementSample StaticPlacement;
	StaticPlacement.Key = 0x123400000001ull;
	StaticPlacement.StableGroupKey = StaticPlacement.Key;
	StaticPlacement.StreamGeneration = 10;
	StaticPlacement.LandblockWord = 0x1234;
	StaticPlacement.PlacementId = 1;
	StaticPlacement.GroupPlacementCount = 1;
	StaticPlacement.SpatialKind = EAcStaticSnowSpatialKindV1::StaticComponent;

	FAcStaticSnowPlacementSample HismA;
	HismA.Key = 0x123400000002ull;
	HismA.StableGroupKey = (1ull << 63) | 0x123400000100ull;
	HismA.StreamGeneration = 11;
	HismA.LandblockWord = 0x1234;
	HismA.PlacementId = 2;
	HismA.GroupPlacementCount = 2;
	HismA.SpatialKind = EAcStaticSnowSpatialKindV1::HismGroup;
	FAcStaticSnowPlacementSample HismB = HismA;
	HismB.Key = 0x123400000003ull;
	HismB.PlacementId = 3;

	Domain->BoundStaticSnowPlacements = {StaticPlacement, HismA, HismB};
	Domain->StaticBindingsRevision = 1;
	Domain->ReconcileStaticSpatialRegistrations();
	TestEqual(TEXT("one static component and one HISM group register"),
		Domain->EnvironmentSpatialService.GetStatus().RegisteredGroupCount, uint32{2});
	TestEqual(TEXT("HISM placements count once through their group"),
		Domain->EnvironmentSpatialService.GetStatus().RegisteredPlacementCount, uint32{3});
	TestEqual(TEXT("both admitted groups drive existing history"),
		Domain->ActiveStaticSpatialGroupKeys.Num(), 2);
	TestEqual(TEXT("placement scan caches one record per spatial group"),
		Domain->StaticSpatialDesiredRegistrations.Num(), 2);
	TestEqual(TEXT("desired-group cache follows the binding revision"),
		Domain->StaticSpatialDesiredBindingsRevision, Domain->StaticBindingsRevision);
	TestTrue(TEXT("admitted HISM placement may advance existing history"),
		Domain->IsStaticSpatialPlacementAdmitted(HismA));
	const uint64 OldHismSerial = Domain->StaticSpatialRegistrationHandles.FindChecked(
		HismA.StableGroupKey).RegistrationSerial;
	UAcSurfaceResponseDomain::FAcStaticSnowHistory PreservedHistory;
	PreservedHistory.DepthM = 0.125f;
	Domain->StaticSnowHistory.Add(HismA.Key, PreservedHistory);

	Domain->EnvironmentSpatialService.BeginFrame(7, 3, true);
	HismA.StreamGeneration = 12;
	HismB.StreamGeneration = 12;
	Domain->BoundStaticSnowPlacements = {StaticPlacement, HismA, HismB};
	Domain->StaticBindingsRevision = 2;
	Domain->ReconcileStaticSpatialRegistrations();
	TestTrue(TEXT("new HISM stream replaces its registration handle"),
		Domain->StaticSpatialRegistrationHandles.FindChecked(
			HismA.StableGroupKey).RegistrationSerial != OldHismSerial);
	TestTrue(TEXT("replacement preserves the per-placement history record"),
		Domain->StaticSnowHistory.Contains(HismA.Key));
	TestTrue(TEXT("replacement preserves accumulated history depth"),
		FMath::IsNearlyEqual(Domain->StaticSnowHistory.FindChecked(HismA.Key).DepthM, 0.125f));

	Domain->EnvironmentSpatialService.BeginFrame(7, 3, true);
	Domain->BoundStaticSnowPlacements = {StaticPlacement};
	Domain->StaticBindingsRevision = 3;
	Domain->ReconcileStaticSpatialRegistrations();
	TestEqual(TEXT("HISM stream-out unregisters its placement charge"),
		Domain->EnvironmentSpatialService.GetStatus().RegisteredPlacementCount, uint32{1});
	TestFalse(TEXT("streamed-out group is no longer active"),
		Domain->ActiveStaticSpatialGroupKeys.Contains(HismA.StableGroupKey));

	Domain->EnvironmentSpatialService.BeginFrame(8, 3, true);
	Domain->ReconcileStaticSpatialRegistrations();
	TestEqual(TEXT("generation transition re-registers the still-bound static"),
		Domain->EnvironmentSpatialService.GetStatus().RegisteredPlacementCount, uint32{1});
	TestEqual(TEXT("replacement handle follows the current environment generation"),
		Domain->StaticSpatialRegistrationHandles.FindChecked(
			StaticPlacement.StableGroupKey).EnvironmentStateGeneration, uint64{8});

	Domain->EnvironmentSpatialService.BeginFrame(8, 3, false);
	Domain->ReconcileStaticSpatialRegistrations();
	TestFalse(TEXT("unavailable service makes bound history inert"),
		Domain->IsStaticSpatialPlacementAdmitted(StaticPlacement));

	UAcSurfaceResponseDomain* CapDomain = NewObject<UAcSurfaceResponseDomain>();
	CapDomain->EnvironmentSpatialService.BeginFrame(7, 3, true);
	TArray<FAcStaticSnowPlacementSample> CapPlacements;
	for (uint32 Index = 0; Index < 3; ++Index)
	{
		FAcStaticSnowPlacementSample Placement;
		Placement.Key = 0x223400000001ull + Index;
		Placement.StableGroupKey = Placement.Key;
		Placement.StreamGeneration = 1;
		Placement.LandblockWord = 0x2234;
		Placement.PlacementId = Index + 1;
		Placement.GroupPlacementCount = 8192;
		Placement.SpatialKind = EAcStaticSnowSpatialKindV1::HismGroup;
		CapPlacements.Add(Placement);
	}
	CapDomain->BoundStaticSnowPlacements = MoveTemp(CapPlacements);
	CapDomain->StaticBindingsRevision = 1;
	CapDomain->ReconcileStaticSpatialRegistrations();
	TestEqual(TEXT("bounded admission fills the placement budget"),
		CapDomain->EnvironmentSpatialService.GetStatus().RegisteredPlacementCount,
		UAcSurfaceResponseDomain::MaxStaticSpatialPlacements);
	TestEqual(TEXT("bounded admission keeps two fitting groups active"),
		CapDomain->ActiveStaticSpatialGroupKeys.Num(), 2);
	TestTrue(TEXT("stable admission order keeps the first hashed group"),
		CapDomain->ActiveStaticSpatialGroupKeys.Contains(0x223400000001ull));
	TestTrue(TEXT("stable admission order keeps the second hashed group"),
		CapDomain->ActiveStaticSpatialGroupKeys.Contains(0x223400000003ull));
	TestFalse(TEXT("stable admission order omits the last hashed group"),
		CapDomain->ActiveStaticSpatialGroupKeys.Contains(0x223400000002ull));
	TestEqual(TEXT("expected over-cap groups do not become service rejection warnings"),
		CapDomain->EnvironmentSpatialService.GetStatus().RegistrationCapRejectCount, uint64{0});
	TestEqual(TEXT("caller counts expected over-cap group omissions"),
		CapDomain->StaticSpatialCapOmissionCount, uint64{1});
	TestEqual(TEXT("caller counts expected over-cap placement omissions"),
		CapDomain->StaticSpatialCapOmittedPlacementCount, uint64{8192});

	const uint64 ReplacedGroupKey = 0x223400000001ull;
	const uint64 OldCapSerial = CapDomain->StaticSpatialRegistrationHandles.FindChecked(
		ReplacedGroupKey).RegistrationSerial;
	for (FAcStaticSnowPlacementSample& Placement : CapDomain->BoundStaticSnowPlacements)
	{
		if (Placement.StableGroupKey == ReplacedGroupKey)
		{
			++Placement.StreamGeneration;
			break;
		}
	}
	CapDomain->EnvironmentSpatialService.BeginFrame(7, 3, true);
	CapDomain->StaticBindingsRevision = 2;
	CapDomain->ReconcileStaticSpatialRegistrations();
	TestTrue(TEXT("replacement at a full cap receives a new handle"),
		CapDomain->StaticSpatialRegistrationHandles.FindChecked(
			ReplacedGroupKey).RegistrationSerial != OldCapSerial);
	TestEqual(TEXT("full-cap replacement preserves the placement charge"),
		CapDomain->EnvironmentSpatialService.GetStatus().RegisteredPlacementCount,
		UAcSurfaceResponseDomain::MaxStaticSpatialPlacements);
	TestEqual(TEXT("full-cap replacement does not become a service rejection"),
		CapDomain->EnvironmentSpatialService.GetStatus().RegistrationCapRejectCount, uint64{0});

	UAcSurfaceResponseDomain* BudgetDomain = NewObject<UAcSurfaceResponseDomain>();
	BudgetDomain->EnvironmentSpatialService.BeginFrame(7, 3, true);
	for (uint32 Index = 0; Index < FAcEnvironmentSpatialServiceV1::MaxMutationsPerFrame + 44; ++Index)
	{
		FAcStaticSnowPlacementSample Placement;
		Placement.Key = 0x323400000001ull + Index;
		Placement.StableGroupKey = Placement.Key;
		Placement.StreamGeneration = 1;
		Placement.LandblockWord = 0x3234;
		Placement.PlacementId = Index + 1;
		Placement.GroupPlacementCount = 1;
		Placement.SpatialKind = EAcStaticSnowSpatialKindV1::StaticComponent;
		BudgetDomain->BoundStaticSnowPlacements.Add(Placement);
	}
	BudgetDomain->StaticBindingsRevision = 1;
	BudgetDomain->ReconcileStaticSpatialRegistrations();
	TestEqual(TEXT("first reconciliation consumes exactly one frame's mutation budget"),
		BudgetDomain->EnvironmentSpatialService.GetStatus().RegisteredGroupCount,
		FAcEnvironmentSpatialServiceV1::MaxMutationsPerFrame);
	TestTrue(TEXT("over-budget reconciliation remains pending for the next frame"),
		BudgetDomain->bStaticSpatialReconcilePending);
	TestEqual(TEXT("bounded reconciliation does not submit mutation-budget rejections"),
		BudgetDomain->EnvironmentSpatialService.GetStatus().MutationBudgetRejectCount, uint64{0});

	BudgetDomain->EnvironmentSpatialService.BeginFrame(7, 3, true);
	BudgetDomain->ReconcileStaticSpatialRegistrations();
	TestEqual(TEXT("next frame converges the remaining spatial registrations"),
		BudgetDomain->EnvironmentSpatialService.GetStatus().RegisteredGroupCount,
		FAcEnvironmentSpatialServiceV1::MaxMutationsPerFrame + uint32{44});
	TestFalse(TEXT("converged reconciliation clears its pending state"),
		BudgetDomain->bStaticSpatialReconcilePending);
	TestEqual(TEXT("convergence still produces no mutation-budget rejections"),
		BudgetDomain->EnvironmentSpatialService.GetStatus().MutationBudgetRejectCount, uint64{0});

	FAcEnvironmentPresentationInputsV1 EnvironmentInputs;
	EnvironmentInputs.BridgeEpoch = 4;
	EnvironmentInputs.WorldEpoch = 9;
	EnvironmentInputs.TeleportSequence = 2;
	EnvironmentInputs.SourceFrameSerial = 77;
	EnvironmentInputs.PresentationGeneration = 3;
	EnvironmentInputs.bFrameValid = true;
	EnvironmentInputs.bWeatherValid = true;
	EnvironmentInputs.bSurfaceDetailEnabled = true;
	EnvironmentInputs.bCoverageValid = true;
	EnvironmentInputs.bSpatialServicesValid = true;
	Domain->EnvironmentStatePublisher.Publish(EnvironmentInputs);
	const uint64 LiveEnvironmentGeneration =
		Domain->EnvironmentStatePublisher.GetState().EnvironmentStateGeneration;
	Domain->EnvironmentSpatialService.BeginFrame(LiveEnvironmentGeneration, 3, true);
	const uint64 LiveServiceGeneration =
		Domain->EnvironmentSpatialService.GetStatus().ServiceGeneration;
	Domain->OnBridgeFrameUnsettled();
	const uint64 InvalidEnvironmentGeneration =
		Domain->EnvironmentStatePublisher.GetState().EnvironmentStateGeneration;
	TestFalse(TEXT("unsettled frame invalidates the public environment snapshot"),
		Domain->EnvironmentStatePublisher.GetState().bValid);
	TestTrue(TEXT("unsettled frame advances environment generation once"),
		InvalidEnvironmentGeneration > LiveEnvironmentGeneration);
	TestFalse(TEXT("unsettled frame closes the spatial-service window"),
		Domain->EnvironmentSpatialService.GetStatus().bAvailable);
	TestTrue(TEXT("unsettled frame advances the spatial-service generation"),
		Domain->EnvironmentSpatialService.GetStatus().ServiceGeneration > LiveServiceGeneration);
	TestTrue(TEXT("unsettled frame preserves durable static response history"),
		Domain->StaticSnowHistory.Contains(HismA.Key));

	const uint64 InvalidServiceGeneration =
		Domain->EnvironmentSpatialService.GetStatus().ServiceGeneration;
	Domain->OnBridgeFrameUnsettled();
	TestEqual(TEXT("repeated unsettled frames do not churn environment generation"),
		Domain->EnvironmentStatePublisher.GetState().EnvironmentStateGeneration,
		InvalidEnvironmentGeneration);
	TestEqual(TEXT("repeated unsettled frames do not churn service generation"),
		Domain->EnvironmentSpatialService.GetStatus().ServiceGeneration,
		InvalidServiceGeneration);

	EnvironmentInputs.SourceFrameSerial++;
	Domain->EnvironmentStatePublisher.Publish(EnvironmentInputs);
	const FAcEnvironmentPresentationState& Recovered =
		Domain->EnvironmentStatePublisher.GetState();
	Domain->EnvironmentSpatialService.BeginFrame(
		Recovered.EnvironmentStateGeneration, Recovered.PresentationGeneration, true);
	Domain->ReconcileStaticSpatialRegistrations();
	TestTrue(TEXT("next coherent frame republishes a valid environment snapshot"),
		Recovered.bValid);
	TestTrue(TEXT("coherent recovery advances environment generation"),
		Recovered.EnvironmentStateGeneration > InvalidEnvironmentGeneration);
	TestTrue(TEXT("coherent recovery reopens the spatial-service window"),
		Domain->EnvironmentSpatialService.GetStatus().bAvailable);
	TestEqual(TEXT("coherent recovery re-registers still-bound spatial placements"),
		Domain->EnvironmentSpatialService.GetStatus().RegisteredPlacementCount, uint32{1});
	TestEqual(TEXT("recovered handle follows the new environment generation"),
		Domain->StaticSpatialRegistrationHandles.FindChecked(
			StaticPlacement.StableGroupKey).EnvironmentStateGeneration,
		Recovered.EnvironmentStateGeneration);
	TestTrue(TEXT("coherent recovery still preserves durable response history"),
		Domain->StaticSnowHistory.Contains(HismA.Key));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticSnowBindingDeltaTest,
	"Mattekar.Environment.P2C.StaticSnowBindingDelta",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStaticSnowBindingDeltaTest::RunTest(const FString& Parameters)
{
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UAcSurfaceResponseDomain* Domain = NewObject<UAcSurfaceResponseDomain>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Streamer);
	Domain->Streamer = Streamer;
	auto Add = [&](uint32 Word, uint32 PlacementId, uint64 GroupKey,
		uint64 StreamGeneration, uint32 GroupPlacementCount)
	{
		UAcWorldStreamer::FAcStaticSnowBinding Binding;
		Binding.Component = Component;
		Binding.StableGroupKey = GroupKey;
		Binding.StreamGeneration = StreamGeneration;
		Binding.GroupPlacementCount = GroupPlacementCount;
		Binding.SpatialKind = EAcStaticSnowSpatialKindV1::HismGroup;
		Streamer->AddStaticSnowBinding(Word, PlacementId, MoveTemp(Binding));
	};

	const uint64 GroupA = 0x80001111000000AAull;
	const uint64 GroupB = 0x80002222000000BBull;
	const uint64 GroupC = 0x80001111000000CCull;
	const uint64 Key1 = UAcWorldStreamer::StaticSnowKey(0x1111, 1);
	const uint64 Key2 = UAcWorldStreamer::StaticSnowKey(0x1111, 2);
	const uint64 Key3 = UAcWorldStreamer::StaticSnowKey(0x2222, 3);
	const uint64 Key4 = UAcWorldStreamer::StaticSnowKey(0x2222, 4);
	Add(0x1111, 1, GroupA, 10, 2);
	Add(0x1111, 2, GroupA, 10, 2);
	Add(0x2222, 3, GroupB, 20, 1);
	Domain->RefreshStaticSnowBindings();
	TestEqual(TEXT("initial full snapshot creates three placement rows"),
		Domain->BoundStaticSnowPlacements.Num(), 3);
	TestEqual(TEXT("initial full snapshot indexes every placement"),
		Domain->BoundStaticSnowPlacementIndices.Num(), 3);
	TestEqual(TEXT("initial full snapshot creates two desired groups"),
		Domain->StaticSpatialDesiredRegistrations.Num(), 2);
	TestEqual(TEXT("shared group tracks both placement references"),
		Domain->StaticSpatialDesiredGroupReferences.FindRef(GroupA), uint32{2});

	UAcSurfaceResponseDomain::FAcStaticSnowHistory RemovedHistory;
	RemovedHistory.bBound = true;
	Domain->StaticSnowHistory.Add(Key1, RemovedHistory);
	Streamer->RemoveStaticSnowBindings(0x1111, EAcStaticSnowSpatialKindV1::HismGroup);
	Add(0x1111, 2, GroupC, 30, 1);
	Add(0x2222, 4, GroupB, 20, 2);
	TestEqual(TEXT("consumer revision remains the active delta base before refresh"),
		Domain->StaticBindingsRevision, Streamer->StaticSnowDeltaBaseRevision);
	Domain->RefreshStaticSnowBindings();

	TestEqual(TEXT("mixed delta keeps three placement rows"),
		Domain->BoundStaticSnowPlacements.Num(), 3);
	TestEqual(TEXT("mixed delta keeps three placement indices"),
		Domain->BoundStaticSnowPlacementIndices.Num(), 3);
	TestFalse(TEXT("removed placement leaves the index"),
		Domain->BoundStaticSnowPlacementIndices.Contains(Key1));
	for (const uint64 Key : {Key2, Key3, Key4})
	{
		const int32* Index = Domain->BoundStaticSnowPlacementIndices.Find(Key);
		TestTrue(TEXT("live placement remains indexed"), Index != nullptr);
		if (Index)
		{
			TestEqual(TEXT("index resolves to the matching placement"),
				Domain->BoundStaticSnowPlacements[*Index].Key, Key);
		}
	}
	TestFalse(TEXT("replaced group loses its final reference"),
		Domain->StaticSpatialDesiredRegistrations.Contains(GroupA));
	TestEqual(TEXT("replacement group owns one reference"),
		Domain->StaticSpatialDesiredGroupReferences.FindRef(GroupC), uint32{1});
	TestEqual(TEXT("expanded group owns two references"),
		Domain->StaticSpatialDesiredGroupReferences.FindRef(GroupB), uint32{2});
	TestEqual(TEXT("mixed delta leaves two desired groups"),
		Domain->StaticSpatialDesiredRegistrations.Num(), 2);
	TestFalse(TEXT("removed history becomes inactive without being erased"),
		Domain->StaticSnowHistory.FindChecked(Key1).bBound);
	return true;
}
#endif
