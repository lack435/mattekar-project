#include "AcWaterDomain.h"
#include "AcWorldStreamer.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcEnvironmentPresentationState.h"
#include "AcSurfaceResponseDomain.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarContentBootstrap.h"
#include "MattekarPlayerSettings.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "Editor.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "AcWaterDomainTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterEnvironmentSeamIntakeTest,
	"Mattekar.Environment.P3A.WaterSeamIntake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterEnvironmentSeamIntakeTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcWaterDomain> Domain(NewObject<UAcWaterDomain>());
	FAcEnvironmentPresentationState Environment;
	Environment.BridgeEpoch = 4;
	Environment.WorldEpoch = 9;
	Environment.TeleportSequence = 2;
	Environment.SourceFrameSerial = 77;
	Environment.EnvironmentStateGeneration = 5;
	Environment.bValid = true;
	Environment.bWeatherValid = true;

	FAcEnvironmentContactFrame Contacts;
	Contacts.SourceEpoch.BridgeEpoch = Environment.BridgeEpoch;
	Contacts.SourceEpoch.WorldEpoch = Environment.WorldEpoch;
	Contacts.SourceEpoch.LastAcceptedTeleportSequence = Environment.TeleportSequence;
	Contacts.SourceFrameIndex = Environment.SourceFrameSerial;
	Contacts.ContactGeneration = 11;
	Contacts.bValid = true;
	FAcEnvironmentMoverContactV1 Mover;
	Mover.SourceObjectId = 0x50000001;
	Mover.Confidence = EAcEnvironmentContactConfidenceV1::BodySweep;
	Mover.bHasSweep = true;
	Contacts.Movers.Add(Mover);

	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	FAcWaterEnvironmentSeamStatsV1 Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestTrue(TEXT("same-frame environment and contacts are coherent"), Stats.bCoherent);
	TestEqual(TEXT("coherent observation records its contact frame"),
		Stats.SourceFrameIndex, uint64{77});
	TestEqual(TEXT("read-only intake observes bounded movers without requesting demand"),
		Stats.ObservedMoverCount, uint32{1});
	TestEqual(TEXT("first coherent observation increments once"), Stats.CoherentFrameCount, uint64{1});

	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestEqual(TEXT("re-reading one immutable publication does not churn counters"),
		Stats.CoherentFrameCount, uint64{1});

	++Contacts.ContactGeneration;
	++Contacts.SourceFrameIndex;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestFalse(TEXT("source-frame mismatch fails the child seam closed"), Stats.bCoherent);
	TestEqual(TEXT("source-frame mismatch has an explicit state"),
		Stats.State, EAcWaterEnvironmentSeamStateV1::SourceMismatch);
	TestEqual(TEXT("source-frame mismatch is counted once"),
		Stats.SourceMismatchFrameCount, uint64{1});
	TestEqual(TEXT("rejected input exposes no mover observations"),
		Stats.ObservedMoverCount, uint32{0});

	Environment.SourceFrameSerial = Contacts.SourceFrameIndex;
	++Contacts.ContactGeneration;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestTrue(TEXT("next same-frame publication recovers without resetting diagnostics"),
		Stats.bCoherent);
	TestEqual(TEXT("coherent recovery advances only the accepted counter"),
		Stats.CoherentFrameCount, uint64{2});
	TestEqual(TEXT("coherent recovery retains mismatch history"),
		Stats.SourceMismatchFrameCount, uint64{1});

	Environment.bValid = false;
	++Environment.EnvironmentStateGeneration;
	++Contacts.ContactGeneration;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestEqual(TEXT("invalid environment wins before child contact interpretation"),
		Stats.State, EAcWaterEnvironmentSeamStateV1::InvalidEnvironment);
	TestEqual(TEXT("invalid environment is counted"),
		Stats.InvalidEnvironmentFrameCount, uint64{1});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterProviderActivationDomainTest,
	"Mattekar.Water.P2BProviderActivationDomain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterProviderActivationDomainTest::RunTest(const FString&)
{
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("water"), TEXT("p0"),
		TEXT("contracts_v1")));
	TArray<uint8> Acwr;
	TArray<uint8> Acwb;
	TArray<uint8> Acwt;
	TArray<uint8> Acwm;
	TestTrue(TEXT("ACWR fixture loads"), FFileHelper::LoadFileToArray(
		Acwr, *FPaths::Combine(FixtureDirectory, TEXT("water_surface_registry.acwr"))));
	TestTrue(TEXT("ACWB fixture loads"), FFileHelper::LoadFileToArray(
		Acwb, *FPaths::Combine(FixtureDirectory, TEXT("water_index.acwb"))));
	TestTrue(TEXT("ACWT fixture loads"), FFileHelper::LoadFileToArray(
		Acwt, *FPaths::Combine(FixtureDirectory, TEXT("water_tiles.acwt"))));
	TestTrue(TEXT("ACWM fixture loads"), FFileHelper::LoadFileToArray(
		Acwm, *FPaths::Combine(FixtureDirectory, TEXT("water_masks.acwm"))));
	const FString RegistryPath = FPaths::Combine(
		FixtureDirectory, TEXT("water_surface_registry.acwr"));
	const uint64 RegistryBytes = static_cast<uint64>(Acwr.Num());
	TArray<uint8> VerifiedRegistry;
	FString VerifiedError;
	TFuture<bool> VerifiedRead = Async(EAsyncExecution::ThreadPool,
		[&VerifiedRegistry, &VerifiedError, RegistryPath, RegistryBytes]()
		{
			return FMattekarContentBootstrap::LoadLooseArtifactForTesting(
				RegistryPath, RegistryBytes,
				TEXT("9aa2196105abc716ae5cdd0e67356fd8ba750afbd79fa7b5371304e0348dffe6"),
				FAcWaterArtifactGroup::MaximumGroupBytes, VerifiedRegistry, VerifiedError);
		});
	TestTrue(TEXT("accepted-byte loader is worker-safe and verifies the exact fixture"),
		VerifiedRead.Get());
	TestEqual(TEXT("accepted-byte loader returns the exact fixture bytes"),
		VerifiedRegistry, Acwr);
	TArray<uint8> RejectedRegistry;
	FString RejectedError;
	TFuture<bool> RejectedRead = Async(EAsyncExecution::ThreadPool,
		[&RejectedRegistry, &RejectedError, RegistryPath, RegistryBytes]()
		{
			return FMattekarContentBootstrap::LoadLooseArtifactForTesting(
				RegistryPath, RegistryBytes, FString::ChrN(64, TEXT('0')),
				FAcWaterArtifactGroup::MaximumGroupBytes, RejectedRegistry, RejectedError);
		});
	TestFalse(TEXT("accepted-byte loader rejects a SHA-256 mismatch"), RejectedRead.Get());
	TestTrue(TEXT("SHA-256 mismatch reports accepted-record failure"),
		RejectedError.Contains(TEXT("accepted install record")));
	FString Error;
	const TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Group =
		FAcWaterArtifactGroup::Parse(Acwr, Acwb, Acwt, Acwm, Error);
	TestTrue(TEXT("fixture group validates for domain setup"), Group.IsValid());
	if (!Group || Group->GetIndexAndTiles().GetOwnershipRegions().IsEmpty())
	{
		return false;
	}
	const FAcWaterOwnershipRegionV1& FirstOwnership =
		Group->GetIndexAndTiles().GetOwnershipRegions()[0];
	const FAcWaterMaskRegionV1* FirstMask = Group->GetMask().FindRegion(FirstOwnership.RegionId);
	TestNotNull(TEXT("fixture ownership region has an ACWM runtime bound"), FirstMask);
	if (!FirstMask)
	{
		return false;
	}
	const uint32 Landblock = FirstMask->BoundLandblock;
	TStrongObjectPtr<UAcWaterDomain> Domain(NewObject<UAcWaterDomain>());
	TestNotNull(TEXT("water domain constructs"), Domain.Get());
	if (!Domain.Get())
	{
		return false;
	}
	const FMattekarWaterPresentationResolution First =
		AcWaterDomainTestsPrivate::MakeWaterResolution(TEXT("water-domain-first"), 41);
	TestTrue(TEXT("complete resolved candidate commits"),
		Domain->CommitResolvedCandidate(First, Acwr, Acwb, Acwt, Acwm, Error));
	TestEqual(TEXT("valid candidate diagnostic"), Error, FString());
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{Landblock});
	Domain->PumpStagingForTesting();
	const uint64 FirstGeneration = Domain->GetStagingStats().CandidateGeneration;
	TestTrue(TEXT("current pending completion is admissible"),
		Domain->WouldAcceptCompletionForTesting(
			FirstGeneration, First.ProviderCandidateId, Landblock));
	TestFalse(TEXT("wrong provider completion is stale"),
		Domain->WouldAcceptCompletionForTesting(
			FirstGeneration, TEXT("wrong-provider"), Landblock));
	Domain->SetResidentLandblocksForTesting({});
	TestTrue(TEXT("stream-out while pending drains the request"),
		AcWaterDomainTestsPrivate::PumpUntilNoPending(*Domain));
	TestFalse(TEXT("pending stream-out commits no staged payload"),
		Domain->HasStagedLandblock(Landblock));
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{Landblock});
	TestTrue(TEXT("resident landblock stages exact tile payloads asynchronously"),
		AcWaterDomainTestsPrivate::PumpUntilStaged(*Domain, Landblock));
	const FAcWaterStagingStatsV1 FirstStats = Domain->GetStagingStats();
	TestEqual(TEXT("one landblock is staged"), FirstStats.StagedLandblockCount, 1);
	TestTrue(TEXT("staged payload owns bounded bytes"),
		Domain->GetStagedLandblockBytes(Landblock) > 0 &&
		Domain->GetStagedLandblockBytes(Landblock) <= FirstStats.MaximumPayloadBytes);
	TestTrue(TEXT("staged and in-flight payload stays inside one shared bound"),
		FirstStats.ResidentBytes + FirstStats.ReservedAsyncBytes <=
			FirstStats.MaximumPayloadBytes);
	TestEqual(TEXT("retained ACWT source bytes are reported separately"),
		FirstStats.RetainedAcwtBytes, static_cast<uint64>(Acwt.Num()));
	TArray<UObject*> DomainOwnedObjects;
	GetObjectsWithOuter(Domain.Get(), DomainOwnedObjects, false);
	TestTrue(TEXT("dormant staging spawns no owned UObject or component"),
		DomainOwnedObjects.IsEmpty());

	TArray<uint8> CorruptMask = Acwm;
	CorruptMask[72] ^= 0x01;
	const FMattekarWaterPresentationResolution Invalid =
		AcWaterDomainTestsPrivate::MakeWaterResolution(TEXT("water-domain-invalid"), 42);
	TestFalse(TEXT("corrupt replacement candidate fails closed"),
		Domain->CommitResolvedCandidate(Invalid, Acwr, Acwb, Acwt, CorruptMask, Error));
	TestTrue(TEXT("corrupt replacement reports its validation failure"), !Error.IsEmpty());
	TestEqual(TEXT("failed replacement retains prior provider"),
		Domain->GetStagingStats().ProviderCandidateIdentity,
		FString(TEXT("water-domain-first")));
	TestTrue(TEXT("failed replacement retains prior staged landblock"),
		Domain->HasStagedLandblock(Landblock));

	const FMattekarWaterPresentationResolution Second =
		AcWaterDomainTestsPrivate::MakeWaterResolution(TEXT("water-domain-second"), 43);
	TestTrue(TEXT("new complete candidate commits"),
		Domain->CommitResolvedCandidate(Second, Acwr, Acwb, Acwt, Acwm, Error));
	const uint64 SecondGeneration = Domain->GetStagingStats().CandidateGeneration;
	TestTrue(TEXT("new candidate advances staging generation"),
		SecondGeneration != 0 && SecondGeneration != FirstGeneration);
	TestFalse(TEXT("old-generation completion is stale after replacement"),
		Domain->WouldAcceptCompletionForTesting(
			FirstGeneration, First.ProviderCandidateId, Landblock));
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{Landblock});
	TestTrue(TEXT("replacement candidate restages the resident landblock"),
		AcWaterDomainTestsPrivate::PumpUntilStaged(*Domain, Landblock));
	TestEqual(TEXT("replacement provider becomes current"),
		Domain->GetStagingStats().ProviderCandidateIdentity,
		FString(TEXT("water-domain-second")));

	Domain->SetResidentLandblocksForTesting({});
	Domain->PumpStagingForTesting();
	TestFalse(TEXT("stream-out evicts dormant staged payload"),
		Domain->HasStagedLandblock(Landblock));
	TestEqual(TEXT("stream-out releases all resident staging bytes"),
		Domain->GetStagingStats().ResidentBytes, 0ull);
	Domain->SetMaximumPayloadBytesForTesting(0);
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{Landblock});
	Domain->PumpStagingForTesting();
	const FAcWaterStagingStatsV1 DeferredStats = Domain->GetStagingStats();
	TestEqual(TEXT("budget miss is deferred instead of permanently failed"),
		DeferredStats.BudgetDeferredLandblockCount, 1);
	TestEqual(TEXT("budget miss does not blacklist the landblock"),
		DeferredStats.FailedLandblockCount, 0);
	Domain->SetMaximumPayloadBytesForTesting(FAcWaterTileStagePlanner::MaximumAsyncBytes);
	TestTrue(TEXT("deferred landblock retries when budget becomes available"),
		AcWaterDomainTestsPrivate::PumpUntilStaged(*Domain, Landblock));
	const uint64 DedicatedGeneration = Domain->GetStagingStats().CandidateGeneration;
	Domain->ClearResolvedCandidateForTesting();
	const FAcWaterStagingStatsV1 ClassicStats = Domain->GetStagingStats();
	TestTrue(TEXT("Classic commit advances the candidate generation"),
		ClassicStats.CandidateGeneration != DedicatedGeneration);
	TestEqual(TEXT("Classic commit clears the dedicated provider identity"),
		ClassicStats.ProviderCandidateIdentity, FString());
	TestEqual(TEXT("Classic commit releases retained ACWT bytes"),
		ClassicStats.RetainedAcwtBytes, 0ull);
	TestEqual(TEXT("Classic commit releases staged payload bytes"),
		ClassicStats.ResidentBytes, 0ull);

	const TArray<FString> ArtifactPaths{
		FPaths::Combine(FixtureDirectory, TEXT("water_surface_registry.acwr")),
		FPaths::Combine(FixtureDirectory, TEXT("water_index.acwb")),
		FPaths::Combine(FixtureDirectory, TEXT("water_tiles.acwt")),
		FPaths::Combine(FixtureDirectory, TEXT("water_masks.acwm")),
	};
	const FMattekarWaterPresentationResolution ParticipantResolution =
		AcWaterDomainTestsPrivate::MakeWaterResolution(TEXT("water-participant-valid"), 51);
	TSharedRef<IMattekarRenditionParticipant> Participant =
		Domain->CreateRenditionParticipantForTesting(ParticipantResolution, ArtifactPaths);
	auto MakeContext = [](uint64 Token, uint64 Epoch, EMattekarRenditionChoiceV1 Choice)
	{
		FMattekarRenditionPrepareContext Context;
		Context.TransactionToken = Token;
		Context.CatalogEpoch = Epoch;
		Context.ProposedGeneration = Token + 100;
		Context.Request = FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Classic);
		Context.ProposedEffective = Context.Request;
		Context.Request.Set(EMattekarRenditionFamily::Water, Choice);
		Context.ProposedEffective.Set(EMattekarRenditionFamily::Water, Choice);
		return Context;
	};
	FMattekarRenditionPrepareContext Context = MakeContext(
		1001, 51, EMattekarRenditionChoiceV1::Restored);
	TSharedPtr<const FMattekarRenditionPreparedHandle> PreparedHandle;
	FName Failure;
	Participant->Prepare(Context,
		[&PreparedHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			PreparedHandle = MoveTemp(Handle);
		},
		[&Failure](FName Reason) { Failure = Reason; });
	TestTrue(TEXT("participant worker prepare reaches one terminal callback"),
		AcWaterDomainTestsPrivate::PumpGameThreadUntil([&]() { return PreparedHandle.IsValid() || !Failure.IsNone(); }));
	TestTrue(TEXT("participant fixture prepare succeeds"), PreparedHandle.IsValid());
	if (!PreparedHandle)
	{
		return false;
	}
	Participant->Commit(Context, *PreparedHandle);
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{Landblock});
	TestTrue(TEXT("participant commit supplies the staged candidate"),
		AcWaterDomainTestsPrivate::PumpUntilStaged(*Domain, Landblock));
	const uint64 ParticipantGeneration = Domain->GetStagingStats().CandidateGeneration;

	FMattekarRenditionPrepareContext SameContext = MakeContext(
		1002, 51, EMattekarRenditionChoiceV1::Restored);
	PreparedHandle.Reset();
	Participant->Prepare(SameContext,
		[&PreparedHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			PreparedHandle = MoveTemp(Handle);
		},
		[&Failure](FName Reason) { Failure = Reason; });
	AcWaterDomainTestsPrivate::PumpGameThreadUntil([&]() { return PreparedHandle.IsValid() || !Failure.IsNone(); });
	if (!TestTrue(TEXT("same participant candidate prepares"), PreparedHandle.IsValid()))
	{
		return false;
	}
	Participant->Commit(SameContext, *PreparedHandle);
	TestEqual(TEXT("unchanged participant commit retains staging generation"),
		Domain->GetStagingStats().CandidateGeneration, ParticipantGeneration);
	TestTrue(TEXT("unchanged participant commit retains staged bytes"),
		Domain->HasStagedLandblock(Landblock));

	TArray<FString> MissingPaths = ArtifactPaths;
	MissingPaths[2] += TEXT(".missing");
	TSharedRef<IMattekarRenditionParticipant> MissingParticipant =
		Domain->CreateRenditionParticipantForTesting(ParticipantResolution, MissingPaths);
	FMattekarRenditionPrepareContext MissingContext = MakeContext(
		1003, 51, EMattekarRenditionChoiceV1::Restored);
	Failure = NAME_None;
	MissingParticipant->Prepare(MissingContext,
		[](TSharedPtr<const FMattekarRenditionPreparedHandle>) {},
		[&Failure](FName Reason) { Failure = Reason; });
	TestEqual(TEXT("missing artifact prepare fails before replacing the candidate"),
		Failure, FName(TEXT("WaterArtifactNotAdmitted")));
	TestEqual(TEXT("failed participant prepare retains prior provider"),
		Domain->GetStagingStats().ProviderCandidateIdentity,
		FString(TEXT("water-participant-valid")));

	FMattekarRenditionPrepareContext RetryContext = MakeContext(
		1004, 51, EMattekarRenditionChoiceV1::Restored);
	int32 StaleReadyCount = 0;
	int32 StaleFailureCount = 0;
	Participant->Prepare(RetryContext,
		[&StaleReadyCount](TSharedPtr<const FMattekarRenditionPreparedHandle>)
		{
			++StaleReadyCount;
		},
		[&StaleFailureCount](FName) { ++StaleFailureCount; });
	bool bAbortAcknowledged = false;
	Participant->Abort(RetryContext, nullptr,
		[&bAbortAcknowledged]() { bAbortAcknowledged = true; });
	TSharedPtr<const FMattekarRenditionPreparedHandle> RetryHandle;
	Participant->Prepare(RetryContext,
		[&RetryHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			RetryHandle = MoveTemp(Handle);
		},
		[&StaleFailureCount](FName) { ++StaleFailureCount; });
	TestTrue(TEXT("abort acknowledges synchronously"), bAbortAcknowledged);
	AcWaterDomainTestsPrivate::PumpGameThreadUntil([&]() { return RetryHandle.IsValid() || StaleFailureCount > 0; });
	if (!TestTrue(TEXT("same-token fallback prepare succeeds"), RetryHandle.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("aborted stale prepare emits no ready callback"), StaleReadyCount, 0);
	TestEqual(TEXT("aborted stale prepare emits no failure callback"), StaleFailureCount, 0);

	FMattekarRenditionPrepareContext ClassicContext = MakeContext(
		1005, 51, EMattekarRenditionChoiceV1::Classic);
	TSharedPtr<const FMattekarRenditionPreparedHandle> ClassicHandle;
	Participant->Prepare(ClassicContext,
		[&ClassicHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			ClassicHandle = MoveTemp(Handle);
		},
		[](FName) {});
	TestTrue(TEXT("Classic participant prepare is immediately ready"), ClassicHandle.IsValid());
	if (!ClassicHandle)
	{
		return false;
	}
	Participant->Commit(ClassicContext, *ClassicHandle);
	TestEqual(TEXT("Classic participant commit releases prior provider"),
		Domain->GetStagingStats().ProviderCandidateIdentity, FString());
	TestEqual(TEXT("Classic participant commit releases staged bytes"),
		Domain->GetStagingStats().ResidentBytes, 0ull);
	Domain->Deinitialize();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterVisibleOwnershipHandoffTest,
	"Mattekar.Water.P2.VisibleOwnershipHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterVisibleOwnershipHandoffTest::RunTest(const FString&)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	TestNotNull(TEXT("editor world is available"), World);
	if (!World) { return false; }
	UMaterialInterface* TerrainMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat.M_AcTerrainSplat"));
	UMaterialInterface* WaterMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface"));
	TestNotNull(TEXT("terrain ownership material was authored"), TerrainMaterial);
	TestNotNull(TEXT("dedicated water material was authored"), WaterMaterial);
	if (!TerrainMaterial || !WaterMaterial) { return false; }

	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("water"), TEXT("p0"),
		TEXT("contracts_v1")));
	TArray<uint8> Acwr, Acwb, Acwt, Acwm;
	FFileHelper::LoadFileToArray(Acwr, *FPaths::Combine(FixtureDirectory, TEXT("water_surface_registry.acwr")));
	FFileHelper::LoadFileToArray(Acwb, *FPaths::Combine(FixtureDirectory, TEXT("water_index.acwb")));
	FFileHelper::LoadFileToArray(Acwt, *FPaths::Combine(FixtureDirectory, TEXT("water_tiles.acwt")));
	FFileHelper::LoadFileToArray(Acwm, *FPaths::Combine(FixtureDirectory, TEXT("water_masks.acwm")));
	FString Error;
	const TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Group =
		FAcWaterArtifactGroup::Parse(Acwr, Acwb, Acwt, Acwm, Error);
	TestTrue(TEXT("handoff fixture validates"), Group.IsValid());
	if (!Group || Group->GetIndexAndTiles().GetOwnershipRegions().IsEmpty()) { return false; }
	const FAcWaterMaskRegionV1* Mask = Group->GetMask().FindRegion(
		Group->GetIndexAndTiles().GetOwnershipRegions()[0].RegionId);
	TestNotNull(TEXT("handoff fixture has a bound ownership region"), Mask);
	if (!Mask) { return false; }
	const uint32 Landblock = Mask->BoundLandblock;

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* TerrainActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	TestNotNull(TEXT("transient terrain owner allocates"), TerrainActor);
	if (!TerrainActor) { return false; }
	UProceduralMeshComponent* TerrainMesh = NewObject<UProceduralMeshComponent>(TerrainActor);
	TerrainActor->SetRootComponent(TerrainMesh);
	TerrainMesh->SetMaterial(0, TerrainMaterial);
	TerrainMesh->RegisterComponent();

	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	TStrongObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse(
		NewObject<UAcSurfaceResponseDomain>());
	TStrongObjectPtr<UAcWaterDomain> Domain(NewObject<UAcWaterDomain>());
	Streamer->SetTerrainActorForWaterTesting(Landblock, TerrainActor, 77);
	Domain->InitializeVisibleHandoffForTesting(
		World, Streamer.Get(), SurfaceResponse.Get());
	FMattekarWaterPresentationResolution Resolution =
		AcWaterDomainTestsPrivate::MakeWaterResolution(TEXT("water-visible-handoff"), 61);
	Resolution.RouteDefinitionPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/DA_AcWaterRoute_Restored.DA_AcWaterRoute_Restored");
	Resolution.RouteMaterialPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface");
	Resolution.SurfaceResponseMaterialPath = Resolution.RouteMaterialPath;
	TestTrue(TEXT("dedicated candidate commits without changing Classic immediately"),
		Domain->CommitResolvedCandidate(Resolution, Acwr, Acwb, Acwt, Acwm, Error));
	const FVector2D PondCentre(0.5 * (Mask->MinimumXcm + Mask->MaximumXcm),
		-0.5 * (Mask->MinimumYcm + Mask->MaximumYcm));
	float SurfaceHeight = -1.0f;
	TestFalse(TEXT("floating detail waits for the visible sheet"),
		Domain->TryGetFlatWaterHeight(Landblock, PondCentre, SurfaceHeight));
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{Landblock});
	TestTrue(TEXT("complete hidden surface stages and commits dedicated ownership"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, Landblock));
	TestTrue(TEXT("tiled pond admits floating detail without water vertices"),
		Domain->TryGetFlatWaterHeight(Landblock, PondCentre, SurfaceHeight));
	FVector Centre = FVector::ZeroVector;
	float Low = 0.0f;
	float High = 0.0f;
	uint8 BodyClass = 0;
	FAcWaterDigest BodyId{};
	TestTrue(TEXT("floaters sit on the rendered pond plane"),
		Domain->GetUnderwaterProbeForTesting(Landblock, Centre, Low, High, BodyClass, BodyId) &&
		SurfaceHeight == Low && SurfaceHeight == High);
	TestFalse(TEXT("points outside the committed pond stay dry"),
		Domain->TryGetFlatWaterHeight(Landblock, FVector2D(Mask->MaximumXcm + 1.0, PondCentre.Y), SurfaceHeight));
	TestTrue(TEXT("committed tiles have no collision, overlaps, or navigation authority"),
		Domain->DedicatedComponentsArePresentationOnlyForTesting(Landblock));
	TestTrue(TEXT("schema-v6 High quality initializes committed dedicated MIDs"),
		Domain->DedicatedComponentsUseWaterQualityForTesting(
			Landblock, EAcWaterQuality::High));
	Domain->SetWaterQuality(EAcWaterQuality::Ultra);
	TestTrue(TEXT("quality Apply updates already-committed dedicated MIDs"),
		Domain->DedicatedComponentsUseWaterQualityForTesting(
			Landblock, EAcWaterQuality::Ultra));
	TestEqual(TEXT("one exact ownership region is dedicated"),
		Domain->GetStagingStats().DedicatedOwnershipRegionCount, 1);
	TestTrue(TEXT("dedicated geometry creates at least one bounded component"),
		Domain->GetStagingStats().DedicatedComponentCount > 0);
	// ADR 0031 P4B / issue #7686: the committed surface MID carries the body-class foam STRENGTH
	// from the wave recipe. The contracts_v1 fixture body is a Pond (class 4): inland fresh water
	// carries zero seafoam while Ocean retains the full surf band.
	float FoamClassGate = -1.0f;
	TestTrue(TEXT("committed surface MID exposes the P4B foam class gate"),
		Domain->GetDedicatedComponentScalarForTesting(
			Landblock, TEXT("WaterFoamClassGate"), FoamClassGate));
	TestEqual(TEXT("a Pond-class body carries the recipe's foam strength"), FoamClassGate,
		UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(4));
	TestEqual(TEXT("a Pond-class body suppresses coastal seafoam"), FoamClassGate, 0.0f);

	// ADR 0031 P4C Reduced-Motion surface certification (section 9). RM caps motion (wave
	// amplitude/phase/normal, foam pulse) through one envelope and must NOT fall back rendition or
	// quality or change the surface identity. Assert the RM envelope reaches the committed surface
	// MID while the rendition/quality params (which must be PRESENT -- require a successful read so a
	// missing parameter cannot pass as unchanged zero) are unchanged.
	float RenditionBefore = -1.0f, QualityBefore = -1.0f;
	TestTrue(TEXT("surface MID exposes WaterEffectiveRendition"),
		Domain->GetDedicatedComponentScalarForTesting(
			Landblock, TEXT("WaterEffectiveRendition"), RenditionBefore));
	TestTrue(TEXT("surface MID exposes WaterQuality"),
		Domain->GetDedicatedComponentScalarForTesting(
			Landblock, TEXT("WaterQuality"), QualityBefore));
	const bool bPriorReduceMotion =
		UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion();
	UMattekarPlayerSettings::Get()->SetReduceEnvironmentalMotion(true);
	Domain->UpdateDedicatedSurfaceResponseBindingsForTesting();
	float ReducedMotion = -1.0f;
	TestTrue(TEXT("committed surface MID exposes the reduced-motion envelope"),
		Domain->GetDedicatedComponentScalarForTesting(
			Landblock, TEXT("WaterReducedMotion"), ReducedMotion));
	TestEqual(TEXT("Reduced Motion sets the surface RM envelope"), ReducedMotion, 1.0f);
	float RenditionAfter = -1.0f, QualityAfter = -1.0f;
	TestTrue(TEXT("WaterEffectiveRendition still present under RM"),
		Domain->GetDedicatedComponentScalarForTesting(
			Landblock, TEXT("WaterEffectiveRendition"), RenditionAfter));
	TestTrue(TEXT("WaterQuality still present under RM"),
		Domain->GetDedicatedComponentScalarForTesting(
			Landblock, TEXT("WaterQuality"), QualityAfter));
	TestEqual(TEXT("Reduced Motion does not fall back rendition"), RenditionAfter, RenditionBefore);
	TestEqual(TEXT("Reduced Motion does not fall back quality"), QualityAfter, QualityBefore);
	UMattekarPlayerSettings::Get()->SetReduceEnvironmentalMotion(bPriorReduceMotion);
	Domain->UpdateDedicatedSurfaceResponseBindingsForTesting();

	// ADR 0031 P4C Original-View surface certification (section 8). OV is an opaque full-screen
	// overlay (ADR 0022); the water domain must LEAVE the surface committed AND VISIBLE (not hidden,
	// released, or duplicated) so the overlay -- not the domain -- occludes it, and hold the
	// underwater fence until one Remastered-observed commit strictly after entry. Force the OV
	// verdict (the test has no live LegacyView) so the during-OV branch is genuinely exercised.
	const int32 ComponentsBeforeOv = Domain->GetStagingStats().DedicatedComponentCount;
	Domain->SetOriginalViewActiveForTesting(true);
	Domain->NotifyOriginalViewEnteredForTesting();
	TestTrue(TEXT("OV entry sets the suppression fence"), Domain->IsOvSuppressedForTesting());
	TestTrue(TEXT("OV entry leaves the dedicated surface committed"),
		Domain->HasDedicatedLandblock(Landblock));
	TestFalse(TEXT("OV entry leaves the surface VISIBLE (committed-but-covered, not hidden)"),
		Domain->IsDedicatedSurfaceActorHiddenForTesting(Landblock));
	TestEqual(TEXT("OV entry does not re-stage or duplicate the surface"),
		Domain->GetStagingStats().DedicatedComponentCount, ComponentsBeforeOv);
	// A candidate commit observed WHILE Original View is active must NOT release the fence (F3).
	Domain->NotifyCandidateCommittedForTesting();
	Domain->UpdateUnderwaterPassForTesting(1.0f);
	TestTrue(TEXT("a commit during Original View does not release the fence"),
		Domain->IsOvSuppressedForTesting());
	// Returning to Remastered: the next commit strictly after entry releases the fence.
	Domain->SetOriginalViewActiveForTesting(false);
	Domain->NotifyCandidateCommittedForTesting();
	Domain->UpdateUnderwaterPassForTesting(1.0f);
	TestFalse(TEXT("a Remastered commit after return releases the OV fence"),
		Domain->IsOvSuppressedForTesting());
	TestTrue(TEXT("return leaves exactly one owner (no duplicate surface)"),
		Domain->HasDedicatedLandblock(Landblock));
	TestFalse(TEXT("return leaves the surface visible"),
		Domain->IsDedicatedSurfaceActorHiddenForTesting(Landblock));
	TestEqual(TEXT("return leaves exactly one dedicated ownership region"),
		Domain->GetStagingStats().DedicatedOwnershipRegionCount, 1);

	Domain->ClearResolvedCandidateForTesting();
	TestFalse(TEXT("inverse Classic cut releases the dedicated owner"),
		Domain->HasDedicatedLandblock(Landblock));
	TestEqual(TEXT("inverse cut releases the ownership textures"),
		Streamer->GetWaterOwnershipResourceCount(), 0);
	FWaterRainRouteHandleV1 RestoredClassic;
	TestTrue(TEXT("Classic fallback retains the configured rain route"),
		SurfaceResponse->RestoreConfiguredWaterRainRouteToClassic(
			Mask->RegionId, RestoredClassic));
	TestEqual(TEXT("Classic fallback owns the rain route"),
		RestoredClassic.Renderer, EAcWaterRainRouteV1::TerrainClassic);

	TestTrue(TEXT("candidate can be staged again after inverse fallback"),
		Domain->CommitResolvedCandidate(Resolution, Acwr, Acwb, Acwt, Acwm, Error));
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{Landblock});
	TestTrue(TEXT("second dedicated handoff commits"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, Landblock));
	Streamer->ClearTerrainActorForWaterTesting(Landblock);
	TestFalse(TEXT("typed Unrealizing acknowledgement removes dedicated before terrain"),
		Domain->HasDedicatedLandblock(Landblock));
	TestEqual(TEXT("typed Unrealizing releases ownership resources"),
		Streamer->GetWaterOwnershipResourceCount(), 0);

	Domain->Deinitialize();
	TerrainActor->Destroy();
	return true;
}

#endif
