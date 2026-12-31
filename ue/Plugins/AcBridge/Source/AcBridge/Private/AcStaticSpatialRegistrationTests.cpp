#include "AcSeasonDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcStaticSnowBindingService.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "Components/StaticMeshComponent.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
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
	// Two groups together outnumber the crowd a full streaming window brings (39,318 seen, #9184).
	constexpr uint32 CapGroupPlacements = 30000;
	TArray<FAcStaticSnowPlacementSample> CapPlacements;
	for (uint32 Index = 0; Index < 3; ++Index)
	{
		FAcStaticSnowPlacementSample Placement;
		Placement.Key = 0x223400000001ull + Index;
		Placement.StableGroupKey = Placement.Key;
		Placement.StreamGeneration = 1;
		Placement.LandblockWord = 0x2234;
		Placement.PlacementId = Index + 1;
		Placement.GroupPlacementCount = CapGroupPlacements;
		Placement.SpatialKind = EAcStaticSnowSpatialKindV1::HismGroup;
		CapPlacements.Add(Placement);
	}
	CapDomain->BoundStaticSnowPlacements = MoveTemp(CapPlacements);
	CapDomain->StaticBindingsRevision = 1;
	CapDomain->ReconcileStaticSpatialRegistrations();
	TestEqual(TEXT("the budget holds a crowded streaming window"),
		CapDomain->EnvironmentSpatialService.GetStatus().RegisteredPlacementCount,
		2 * CapGroupPlacements);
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
		CapDomain->StaticSpatialCapOmittedPlacementCount, uint64{CapGroupPlacements});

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
		2 * CapGroupPlacements);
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
		FAcStaticSnowBinding Binding;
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
		Domain->StaticBindingsRevision, Streamer->StaticSnow->DeltaBaseRevision);
	Domain->StaticSnowGateTerrainRevision = Streamer->GetTerrainSourceRevision();
	Domain->StaticSnowGateCache.Add(0x2222, TArray<uint8>());
	Domain->RefreshStaticSnowBindings();
	Domain->SampleHistorySnowGate(0x2222, FVector::ZeroVector);
	// Rebuilding the tiles for every placement that streamed in made long frames on arrival.
	TestTrue(TEXT("a landblock keeps its snow climate while placements stream"), Domain->StaticSnowGateCache.Contains(0x2222));
	++Streamer->State().TerrainSourceRevision;
	Domain->SampleHistorySnowGate(0x2222, FVector::ZeroVector);
	TestTrue(TEXT("new ground drops it before anything reads it"), Domain->StaticSnowGateCache.IsEmpty());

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

	// #9184: a placement the budget leaves out must not wear its last history for good.
	UAcWorldStreamer* CrowdedStreamer = NewObject<UAcWorldStreamer>();
	UAcSurfaceResponseDomain* Crowded = NewObject<UAcSurfaceResponseDomain>();
	Crowded->Streamer = CrowdedStreamer;
	Crowded->Assets = NewObject<UAcAssetLibrary>();
	TArray<UStaticMeshComponent*> Neighbours;
	for (uint32 PlacementId = 1; PlacementId <= 2; ++PlacementId)
	{
		UStaticMeshComponent* Neighbour = Neighbours.Add_GetRef(NewObject<UStaticMeshComponent>(CrowdedStreamer));
		FAcStaticSnowBinding Binding;
		Binding.Component = Neighbour;
		Binding.MaterialInstances.Add(UMaterialInstanceDynamic::Create(
			UMaterial::GetDefaultMaterial(MD_Surface), CrowdedStreamer));
		Binding.StableGroupKey = UAcWorldStreamer::StaticSnowKey(0x4444, PlacementId);
		Binding.StreamGeneration = 1;
		Binding.GroupPlacementCount = UAcSurfaceResponseDomain::MaxStaticSpatialPlacements;
		Binding.History = 0.6f;
		Binding.Mode = 2;
		CrowdedStreamer->AddStaticSnowBinding(0x4444, PlacementId, MoveTemp(Binding));
	}
	Crowded->EnvironmentSpatialService.BeginFrame(7, 3, true);
	Crowded->UpdateStaticSnowHistory();
	for (const UStaticMeshComponent* Neighbour : Neighbours)
	{
		const FAcStaticSnowBinding* Binding = CrowdedStreamer->StaticSnow->FindBindingForComponent(*Neighbour);
		if (!TestNotNull(TEXT("the neighbour is bound"), Binding)) { continue; }
		const bool bAdmitted = Crowded->ActiveStaticSpatialGroupKeys.Contains(Binding->StableGroupKey);
		TestEqual(TEXT("only a placement within the budget keeps its own history"), Binding->Mode, uint8{bAdmitted ? uint8{2} : uint8{1}});
		TestEqual(TEXT("bare ground clears the old snow either way"), Binding->History, 0.0f);
	}
	TestEqual(TEXT("the budget holds one of the two"), Crowded->ActiveStaticSpatialGroupKeys.Num(), 1);

	// In Winter both rest under the season's cover, and the one left out still follows deeper live snow.
	Crowded->Season = NewObject<UAcSeasonDomain>();
	FAcSeasonInputs Winter;
	Winter.Setting = EAcSeason::Winter;
	Winter.bAvailable = true;
	Winter.bRemasteredWorldArt = true;
	Crowded->Season->PublishInputsForTesting(Winter);
	for (UStaticMeshComponent* Neighbour : Neighbours)
	{
		CrowdedStreamer->SetStaticSurfaceSnowRestingFloor(*Neighbour, 0.7f);
	}
	for (const float LiveDepth : {0.0f, 1.0f})
	{
		Crowded->SnowCoverDepth = LiveDepth;
		Crowded->UpdateStaticSnowHistory();
		for (const UStaticMeshComponent* Neighbour : Neighbours)
		{
			const FAcStaticSnowBinding* Binding = CrowdedStreamer->StaticSnow->FindBindingForComponent(*Neighbour);
			if (!TestNotNull(TEXT("the neighbour is still bound"), Binding)) { continue; }
			const bool bAdmitted = Crowded->ActiveStaticSpatialGroupKeys.Contains(Binding->StableGroupKey);
			TestEqual(TEXT("a resting placement shows a value"), Binding->Mode, uint8{2});
			TestEqual(TEXT("it shows the winter's cover or deeper snow"), Binding->History,
				!bAdmitted && LiveDepth > 0.0f ? 1.0f : 0.7f);
		}
	}

	// A placement that streams out and back in wears its settled snow again, though its history did not change.
	UAcWorldStreamer* ReturnStreamer = NewObject<UAcWorldStreamer>();
	UAcSurfaceResponseDomain* Returning = NewObject<UAcSurfaceResponseDomain>();
	Returning->Streamer = ReturnStreamer;
	Returning->Assets = NewObject<UAcAssetLibrary>();
	UAcSurfaceResponseDomain::FAcStaticSnowHistory Settled;
	Settled.DepthM = 1.0f;
	Returning->StaticSnowHistory.Add(UAcWorldStreamer::StaticSnowKey(0x5555, 1), Settled);
	for (uint64 Visit = 1; Visit <= 2; ++Visit)
	{
		UStaticMeshComponent* Placed = NewObject<UStaticMeshComponent>(ReturnStreamer);
		FAcStaticSnowBinding Binding;
		Binding.Component = Placed;
		Binding.MaterialInstances.Add(UMaterialInstanceDynamic::Create(
			UMaterial::GetDefaultMaterial(MD_Surface), ReturnStreamer));
		Binding.StableGroupKey = UAcWorldStreamer::StaticSnowKey(0x5555, 1);
		Binding.StreamGeneration = Visit;
		Binding.GroupPlacementCount = 1;
		Binding.SpatialKind = EAcStaticSnowSpatialKindV1::HismGroup;
		ReturnStreamer->AddStaticSnowBinding(0x5555, 1, MoveTemp(Binding));
		Returning->EnvironmentSpatialService.BeginFrame(7, Visit, true);
		Returning->UpdateStaticSnowHistory();
		if (const FAcStaticSnowBinding* Bound = ReturnStreamer->StaticSnow->FindBindingForComponent(*Placed))
		{
			TestEqual(TEXT("each visit follows the placement's own history"), Bound->Mode, uint8{2});
			TestEqual(TEXT("each visit shows the settled snow"), Bound->History, 1.0f);
		}
		else
		{
			AddError(TEXT("the returning placement is not bound"));
		}
		ReturnStreamer->RemoveStaticSnowBindings(0x5555, EAcStaticSnowSpatialKindV1::HismGroup);
		Returning->RefreshStaticSnowBindings();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticSnowRestingFloorDeltaTest,
	"Mattekar.Environment.P2C.StaticSnowRestingFloorDelta",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #8931: a placement the winter roof slab cannot capture hands its affinity to its snow binding,
// and the surface domain sees it as a changed placement on the next delta.
bool FAcStaticSnowRestingFloorDeltaTest::RunTest(const FString& Parameters)
{
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Streamer);
	UStaticMeshComponent* Unbound = NewObject<UStaticMeshComponent>(Streamer);
	// Two instances of one instanced component: one binding each.
	for (const uint32 PlacementId : {5u, 6u})
	{
		FAcStaticSnowBinding Binding;
		Binding.Component = Component;
		Binding.InstanceIndex = static_cast<int32>(PlacementId) - 5;
		Binding.StableGroupKey = 0x80003333000000DDull;
		Binding.StreamGeneration = 40;
		Binding.GroupPlacementCount = 2;
		Streamer->AddStaticSnowBinding(0x3333, PlacementId, MoveTemp(Binding));
	}

	uint64 Revision = 0;
	bool bFull = false;
	TArray<FAcStaticSnowPlacementSample> Upserts;
	TArray<uint64> Removed;
	Streamer->GetStaticSurfaceSnowPlacementChanges(Revision, bFull, Upserts, Removed);
	TestEqual(TEXT("both instances are bound"), Upserts.Num(), 2);
	for (const FAcStaticSnowPlacementSample& Sample : Upserts)
	{
		TestEqual(TEXT("a new binding rests on no winter floor"), Sample.WinterRestingFloor, 0.0f);
	}

	Streamer->SetStaticSurfaceSnowRestingFloor(*Unbound, 0.5f);
	TestFalse(TEXT("an unbound component changes nothing"),
		Streamer->GetStaticSurfaceSnowPlacementChanges(Revision, bFull, Upserts, Removed));

	Streamer->SetStaticSurfaceSnowRestingFloor(*Component, 0.7f);
	TestTrue(TEXT("the floor publishes a change"),
		Streamer->GetStaticSurfaceSnowPlacementChanges(Revision, bFull, Upserts, Removed));
	TestFalse(TEXT("the change is a delta"), bFull);
	TestEqual(TEXT("every instance of the component changed"), Upserts.Num(), 2);
	for (const FAcStaticSnowPlacementSample& Sample : Upserts)
	{
		TestEqual(TEXT("the instance carries the floor"), Sample.WinterRestingFloor, 0.7f);
	}

	Streamer->SetStaticSurfaceSnowRestingFloor(*Component, 0.7f);
	TestFalse(TEXT("the same floor again publishes nothing"),
		Streamer->GetStaticSurfaceSnowPlacementChanges(Revision, bFull, Upserts, Removed));
	return true;
}
#endif
