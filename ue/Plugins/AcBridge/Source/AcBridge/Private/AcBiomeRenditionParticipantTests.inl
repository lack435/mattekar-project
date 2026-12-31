// Included by AcBiomeRenditionParticipant.cpp under WITH_DEV_AUTOMATION_TESTS.
// Keep the participant and its prepared payload private to that translation unit.

#include "AcFrameContext.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeAuthoredBundleLoadPlanTest,
	"Mattekar.Biome.Provider.AuthoredBundleLoadPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeAuthoredBundleLoadPlanTest::RunTest(const FString&)
{
	FMattekarBiomePresentationResolution Resolution;
	Resolution.ProfileDefinitionPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered.DA_TemperateRemastered");
	auto AddSpecies = [&Resolution](const TCHAR* Key, const TCHAR* Mesh)
	{
		FMattekarBiomeSpeciesResolution& Species = Resolution.Species.AddDefaulted_GetRef();
		Species.SpeciesKey = Key;
		Species.MeshPath = Mesh;
		Species.MaterialPath =
			TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage.M_BiomeFoliage");
		Species.CandidateIdentity = FString(TEXT("candidate:")) + Key;
	};
	AddSpecies(TEXT("species/grass-blade"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMicroComposite.SM_ForestMicroComposite"));
	AddSpecies(TEXT("species/fern-clump"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestFernClump.SM_ForestFernClump"));
	AddSpecies(TEXT("species/desert-pebble"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertMicroComposite.SM_DesertMicroComposite"));
	AddSpecies(TEXT("species/dry-tuft"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryTuftClump.SM_DesertDryTuftClump"));

	Resolution.Species.Last().AlternateMeshPaths.Add(
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryTuftClump_B.SM_DesertDryTuftClump_B"));
	TArray<FSoftObjectPath> Paths;
	TestTrue(TEXT("authored bundle produces an async load plan"),
		BuildAuthoredBundleObjectPaths(Resolution, Paths));
	TestEqual(TEXT("profile, five shapes, and one shared material are staged"), Paths.Num(), 7);
	TestTrue(TEXT("the alternate loads in the same transaction"),
		Paths.Contains(FSoftObjectPath(Resolution.Species.Last().AlternateMeshPaths[0])));
	TestEqual(TEXT("profile is the first staged object"), Paths[0],
		FSoftObjectPath(Resolution.ProfileDefinitionPath));
	TestEqual(TEXT("shared material is deduplicated"),
		Paths.FilterByPredicate([](const FSoftObjectPath& Path)
		{
			return Path.ToString().Contains(TEXT("M_BiomeFoliage"));
		}).Num(), 1);

	FMattekarBiomePresentationResolution MissingMaterial = Resolution;
	MissingMaterial.Species[0].MaterialPath.Reset();
	TestFalse(TEXT("missing material path fails closed"),
		BuildAuthoredBundleObjectPaths(MissingMaterial, Paths));
	FMattekarBiomePresentationResolution MissingIdentity = Resolution;
	MissingIdentity.Species[0].CandidateIdentity.Reset();
	TestFalse(TEXT("missing candidate identity fails closed"),
		BuildAuthoredBundleObjectPaths(MissingIdentity, Paths));
	TestFalse(TEXT("an authored bundle is not a runtime species bundle"),
		IsRuntimeSpeciesBundle(Resolution));

	// The Local Restored bundle names retail Setups and no objects to load.
	FMattekarBiomePresentationResolution Runtime;
	FMattekarBiomeSpeciesResolution& RuntimeSpecies = Runtime.Species.AddDefaulted_GetRef();
	RuntimeSpecies.SpeciesKey = TEXT("species/desert-pebble");
	RuntimeSpecies.SetupId = 0x020005BA;
	RuntimeSpecies.CandidateIdentity = TEXT("candidate:desert-pebble");
	TestTrue(TEXT("Setup-only species form a runtime bundle"), IsRuntimeSpeciesBundle(Runtime));
	TestFalse(TEXT("a runtime bundle has no authored load plan"),
		BuildAuthoredBundleObjectPaths(Runtime, Paths));
	FMattekarBiomePresentationResolution MissingSetup = Runtime;
	MissingSetup.Species[0].SetupId = 0;
	TestFalse(TEXT("a species without a Setup is not a runtime bundle"),
		IsRuntimeSpeciesBundle(MissingSetup));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeOffPrepareTest,
	"Mattekar.Biome.Provider.OffPrepareAndQualityLatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeOffPrepareTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcBiomeDressingDomain> Domain(NewObject<UAcBiomeDressingDomain>());
	Domain->SetBiomeDressingQuality(EAcBiomeDressingQuality::Off);
	TSharedRef<FAcBiomeRenditionParticipant> Participant =
		MakeShared<FAcBiomeRenditionParticipant>(*Domain.Get());
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const EAcBiomeDressingQuality PreviousQuality = Settings->GetBiomeDressingQuality();
	Settings->SetBiomeDressingQuality(EAcBiomeDressingQuality::Off);
	FMattekarRenditionPrepareContext Context;
	Context.TransactionToken = 91;
	TSharedPtr<const FMattekarRenditionPreparedHandle> PreparedHandle;
	FName Failure;
	Participant->Prepare(
		Context,
		[&PreparedHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			PreparedHandle = MoveTemp(Handle);
		},
		[&Failure](FName Reason) { Failure = Reason; });
	Settings->SetBiomeDressingQuality(PreviousQuality);
	TestTrue(TEXT("Off prepares without any Base or Local provider"), PreparedHandle.IsValid());
	TestTrue(TEXT("provider-independent Off prepare has no failure"), Failure.IsNone());
	if (PreparedHandle)
	{
		TestTrue(TEXT("Off rebase remains valid across irrelevant continuity churn"),
			Participant->RebaseContinuity(Context, *PreparedHandle));
		Participant->Commit(Context, *PreparedHandle);
	}
	TestEqual(TEXT("startup Off remains Off"), Domain->GetBiomeDressingQuality(),
		EAcBiomeDressingQuality::Off);
	TestTrue(TEXT("startup Off does not retain the Classic-none provider"),
		Domain->GetProviderCandidateIdentity().IsEmpty());
	TestEqual(TEXT("startup Off does not retain the Classic-none catalog epoch"),
		Domain->GetCatalogEpoch(), uint64{0});

	FBiomeTransactionQualityLatch Latch;
	Settings->SetBiomeDressingQuality(EAcBiomeDressingQuality::Low);
	TestEqual(TEXT("transaction quality snapshots on the first attempt"),
		Latch.Capture(301), EAcBiomeDressingQuality::Low);
	Settings->SetBiomeDressingQuality(EAcBiomeDressingQuality::Ultra);
	TestEqual(TEXT("fallback attempts retain the original transaction quality"),
		Latch.Capture(301), EAcBiomeDressingQuality::Low);
	TestEqual(TEXT("a queued transaction snapshots the newer committed draft"),
		Latch.Capture(302), EAcBiomeDressingQuality::Ultra);
	Settings->SetBiomeDressingQuality(PreviousQuality);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeStreamingContinuityTest,
	"Mattekar.Biome.Provider.StreamingContinuity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeStreamingContinuityTest::RunTest(const FString&)
{
	const FString FixtureRoot = FPaths::Combine(
		FPaths::ProjectDir(), TEXT("../tests/biome/p0/contracts_v1"));
	TArray<uint8> ExclusionBytes, DressingBytes, BoundsBytes;
	if (!FFileHelper::LoadFileToArray(ExclusionBytes,
			*FPaths::Combine(FixtureRoot, TEXT("biome_exclusions.acbx"))) ||
		!FFileHelper::LoadFileToArray(DressingBytes,
			*FPaths::Combine(FixtureRoot, TEXT("biome_dressing.acbd"))) ||
		!FFileHelper::LoadFileToArray(BoundsBytes,
			*FPaths::Combine(FixtureRoot, TEXT("dynamic_bounds.acbo"))))
	{
		AddError(TEXT("biome continuity fixtures must load"));
		return false;
	}
	FString Error;
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Artifacts =
		FAcBiomePreparedArtifacts::Parse(ExclusionBytes, DressingBytes, Error);
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> Bounds =
		FAcBiomeDynamicBoundsArtifact::Parse(BoundsBytes, Error);
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestTrue(TEXT("biome fixtures parse"), Artifacts.IsValid() && Bounds.IsValid()) ||
		!TestNotNull(TEXT("synthetic species mesh loads"), Mesh))
	{
		return false;
	}
	TArray<FAcBiomeSpeciesBinding> Bindings;
	for (const TCHAR* Species : {TEXT("species/grass-blade"), TEXT("species/fern-clump")})
	{
		FAcBiomeSpeciesBinding& Binding = Bindings.AddDefaulted_GetRef();
		Binding.SpeciesKey = Species;
		Binding.Mesh = Mesh;
		Binding.MeshCandidateIdentity = FString::Printf(TEXT("test:%s:mesh"), Species);
		Binding.MaterialCandidateIdentity = FString::Printf(TEXT("test:%s:material"), Species);
		Binding.LodPolicy = TEXT("test-static");
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false);
	if (!TestNotNull(TEXT("isolated streaming world creates"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);
	FAcFrameContextV2 Frame;
	Frame.World = World;
	Frame.bInWorld = true;
	for (bool bBridgeLost : {false, true})
	{
		TStrongObjectPtr<UAcBiomeDressingDomain> Domain(NewObject<UAcBiomeDressingDomain>(World));
		TSharedRef<FAcBiomeRenditionParticipant> Participant =
			MakeShared<FAcBiomeRenditionParticipant>(*Domain.Get());
		TestTrue(TEXT("old provider commits"), Domain->CommitPreparedArtifactForTesting(
			Artifacts, Bounds, Bindings, 1, Error));
		Domain->SetMesoProfileEnabledForTesting(true);
		Domain->SetResidentLandblocksForTesting({0x0F5A});
		Domain->SetBuildInstancesPerTickForTesting(1);
		Domain->TickDomain(Frame, 0.016f);
		TestTrue(TEXT("old provider block plan completes"), Domain->WaitForBlockPlanForTesting());
		Domain->TickDomain(Frame, 0.016f);
		AActor* PendingActor = Domain->GetPendingActorForTesting();
		TestTrue(TEXT("old provider is still streaming hidden instances"),
			PendingActor && PendingActor->IsHidden());

		FMattekarRenditionPrepareContext Context;
		Context.TransactionToken = 701;
		Context.ProposedGeneration = 2;
		TestTrue(TEXT("pending streaming snapshot captures"),
			Participant->CaptureContinuity(Context.ContinuitySnapshot));
		// Seed the same validated provider payload Prepare publishes, so stream progress
		// lands deterministically between preparation and the commit fence.
		FBiomePreparedTransaction Transaction;
		Transaction.Identity = 701;
		Transaction.Generation = Context.ProposedGeneration;
		Transaction.ProviderCandidateIdentity = TEXT("replacement-provider");
		Transaction.Artifacts = Artifacts;
		Transaction.DynamicBounds = Bounds;
		Transaction.SpeciesBindings = Bindings;
		Transaction.bClassic = bBridgeLost;
		TestTrue(TEXT("replacement provider is valid before streaming progresses"),
			Domain->ValidatePreparedArtifact(Artifacts, Bounds, Bindings,
				Context.ProposedGeneration, Error));
		Participant->Prepared.Add(Context.TransactionToken, MoveTemp(Transaction));
		const TSharedRef<const FMattekarRenditionPreparedHandle> Handle = MakeBiomeHandle(701);
		TestTrue(TEXT("matching snapshot can rebase"), Participant->RebaseContinuity(Context, *Handle));
		if (bBridgeLost)
		{
			Domain->OnBridgeLost();
		}
		else
		{
			Domain->TickDomain(Frame, 0.016f);
			TestEqual(TEXT("streaming commits the old block"), Domain->GetCommittedLandblockCount(), 1);
		}
		TArray<uint8> CurrentContinuity;
		Participant->CaptureContinuity(CurrentContinuity);
		TestNotEqual(TEXT("streaming or disconnect changes the old snapshot"),
			CurrentContinuity, Context.ContinuitySnapshot);
		TestFalse(TEXT("a different prepared handle is still rejected"),
			Participant->RebaseContinuity(Context, *MakeBiomeHandle(702)));
		if (TestTrue(TEXT("valid replacement survives streaming or disconnect"),
			Participant->RebaseContinuity(Context, *Handle)))
		{
			Participant->Commit(Context, *Handle);
			TestEqual(TEXT("commit releases old committed actors"), Domain->GetCommittedLandblockCount(), 0);
			TestNull(TEXT("commit releases old staging actors"), Domain->GetPendingActorForTesting());
			TestEqual(TEXT("commit publishes the requested provider"), Domain->GetProviderCandidateIdentity(),
				FString(TEXT("replacement-provider")));
			TestEqual(TEXT("Classic clears the artifact; a dressing provider replaces it"),
				Domain->GetArtifactGeneration(), bBridgeLost ? uint64{0} : Context.ProposedGeneration);
			TestFalse(TEXT("consumed prepared handles cannot rebase"), Participant->RebaseContinuity(Context, *Handle));
		}
		FBiomePreparedTransaction AbortedTransaction;
		AbortedTransaction.Identity = Handle->PayloadIdentity;
		Participant->Prepared.Add(Context.TransactionToken, MoveTemp(AbortedTransaction));
		TestTrue(TEXT("prepared handle is owned before abort"), Participant->RebaseContinuity(Context, *Handle));
		Participant->Abort(Context, Handle, []() {});
		TestFalse(TEXT("aborted prepared handles cannot rebase"), Participant->RebaseContinuity(Context, *Handle));
		Domain->ClearResolvedCandidateForTesting();
	}
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeRuntimeSpeciesLifecycleTest,
	"Mattekar.Biome.Provider.RuntimeSpeciesLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Issue #1682: the Restored species are the retail Setups the accepted Local set's bound-mesh
// corpus builds. Against that real corpus and the Local biome artifacts, a prepare builds every
// species mesh, certifies its materials, takes the shadow and LOD policy from the Local bindings
// and pins the meshes; abort, a replacing commit and clearing the candidate release every pin.
bool FAcBiomeRuntimeSpeciesLifecycleTest::RunTest(const FString&)
{
	auto LoadLocal = [](const TCHAR* Name, TArray<uint8>& OutBytes)
	{
		const FString Path = AcUtil::AcLooseArtifactPath(Name);
		return !Path.IsEmpty() && FFileHelper::LoadFileToArray(OutBytes, *Path);
	};
	TArray<uint8> BindingBytes, BoundsBytes, ExclusionBytes, DressingBytes;
	const FString CorpusPath =
		AcUtil::AcLooseArtifactPath(TEXT("runtime-bound-mesh-corpus.accontent"));
	if (CorpusPath.IsEmpty() || !LoadLocal(BiomeSpeciesBindingsName, BindingBytes) ||
		!LoadLocal(BiomeArtifactNames[0], BoundsBytes) ||
		!LoadLocal(BiomeArtifactNames[1], ExclusionBytes) ||
		!LoadLocal(BiomeArtifactNames[2], DressingBytes))
	{
		AddError(TEXT("the accepted Local set (bound-mesh corpus and biome payload) is required; "
			"launch_editor or the cookless reconcile provides it"));
		return false;
	}
	FString Error;
	TMap<FString, FAcBiomeRuntimeSpeciesRow> Rows;
	TestTrue(TEXT("the Local species bindings parse"),
		AcParseBiomeRuntimeSpeciesBindings(BindingBytes, Rows, Error));
	TestFalse(TEXT("the Local bindings declare a composition"), Rows.IsEmpty());
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> Bounds =
		FAcBiomeDynamicBoundsArtifact::Parse(BoundsBytes, Error);
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Artifacts =
		FAcBiomePreparedArtifacts::Parse(ExclusionBytes, DressingBytes, Error);
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache(NewObject<UAcRuntimeContentCacheDomain>());
	Cache->InitializeStandalone();
	ON_SCOPE_EXIT
	{
		Cache->Deinitialize();
	};
	// This test needs the real corpus and commit path. Keep its preparation independent of
	// shared worker traffic from cold mesh, distance-field, and card builds (#7690).
	Cache->bPrepareInlineForTesting = true;
	constexpr uint64 Budget = 256ull * 1024ull * 1024ull;
	if (!TestTrue(TEXT("the Local biome artifacts parse"), Bounds.IsValid() && Artifacts.IsValid()) ||
		!TestTrue(TEXT("the Local bound-mesh corpus mounts"),
			Cache->ConfigureArchive(CorpusPath, Budget, Error)))
	{
		AddError(Error);
		return false;
	}

	TStrongObjectPtr<UAcBiomeDressingDomain> Domain(NewObject<UAcBiomeDressingDomain>());
	Domain->SetRuntimeSetupCacheForTesting(Cache.Get());
	TSharedRef<FAcBiomeRenditionParticipant> Participant =
		MakeShared<FAcBiomeRenditionParticipant>(*Domain.Get());
	FMattekarBiomePresentationResolution Resolution;
	Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Restored;
	Resolution.ProviderRole = EMattekarRenditionPackRole::Local;
	Resolution.ProviderCandidateId = TEXT("runtime-species-test");
	for (const TPair<FString, FAcBiomeRuntimeSpeciesRow>& Row : Rows)
	{
		if (Row.Value.bOmitted)
		{
			continue;
		}
		FMattekarBiomeSpeciesResolution& Species = Resolution.Species.AddDefaulted_GetRef();
		Species.SpeciesKey = Row.Key;
		Species.SetupId = Row.Value.SetupId;
		Species.CandidateIdentity = TEXT("runtime-species-test:") + Row.Key;
	}

	// A pump decodes queued work inline and handles at least one completion. Give each
	// requested species one pump so a stalled queue or eviction loop fails deterministically.
	auto Prepare = [&](uint64 Token, TSharedPtr<const FMattekarRenditionPreparedHandle>& OutHandle)
	{
		TSharedRef<FBiomePrepareOperation> Operation = MakeShared<FBiomePrepareOperation>();
		Operation->Context.TransactionToken = Token;
		Operation->Context.ProposedGeneration = Token;
		Operation->Context.Request.Set(
			EMattekarRenditionFamily::Environment, EMattekarRenditionChoiceV1::Restored);
		Operation->Resolution = Resolution;
		Operation->RuntimeRows = Rows;
		Operation->Artifacts = Artifacts;
		Operation->DynamicBounds = Bounds;
		Operation->Identity = Token;
		Operation->bRuntimeSpecies = true;
		Operation->bAwaitingRuntimeMeshes = true;
		FName Failure = NAME_None;
		Operation->Ready = [&OutHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			OutHandle = MoveTemp(Handle);
		};
		Operation->Failed = [&Failure](FName Reason) { Failure = Reason; };
		const FBiomeOperationKey Key{Token, 0};
		Participant->Operations.Add(Key, Operation);
		if (!TestTrue(TEXT("every species Setup is requested"),
			FAcBiomeRenditionParticipant::RequestRuntimeSpeciesMeshes(*Domain, Resolution)))
		{
			Participant->Abort(Operation->Context, nullptr, []() {});
			return false;
		}
		int32 RemainingPumps = Resolution.Species.Num();
		while (Participant->AdvanceRuntimeSpecies(Key))
		{
			if (RemainingPumps-- == 0)
			{
				const FAcRuntimeContentCacheStats Stats = Cache->GetStats();
				AddError(FString::Printf(TEXT("prepare %llu still pending after %d pumps (resident %d, queued %d, prepared %d, evictions %llu)"),
					Token, Resolution.Species.Num(), Stats.ResidentCount, Stats.QueuedCount,
					Stats.PreparedCount, Stats.Evictions));
				Participant->Abort(Operation->Context, nullptr, []() {});
				return false;
			}
			Cache->Pump();
		}
		return TestTrue(*FString::Printf(TEXT("prepare %llu is ready (failure '%s', cache '%s')"),
			Token, *Failure.ToString(), *Cache->GetLastError()), OutHandle.IsValid());
	};
	auto NoPinsLeft = [&]()
	{
		for (const FMattekarBiomeSpeciesResolution& Species : Resolution.Species)
		{
			if (Cache->ReleaseBoundStaticMesh(Species.SetupId))
			{
				return false;
			}
		}
		return true;
	};

	TSharedPtr<const FMattekarRenditionPreparedHandle> Handle;
	if (!Prepare(501, Handle))
	{
		return false;
	}
	const FBiomePreparedTransaction* Prepared = Participant->Prepared.Find(501);
	if (!TestNotNull(TEXT("the prepared transaction is retained"), Prepared))
	{
		return false;
	}
	TestTrue(TEXT("the prepared transaction pins its meshes"), Prepared->RuntimeMeshPins.IsValid());
	TestEqual(TEXT("every species binds or is explicitly omitted"), Prepared->SpeciesBindings.Num(), Rows.Num());
	for (const FAcBiomeSpeciesBinding& Binding : Prepared->SpeciesBindings)
	{
		const FAcBiomeRuntimeSpeciesRow& Row = Rows.FindChecked(Binding.SpeciesKey);
		if (Row.bOmitted)
		{
			TestTrue(TEXT("an omitted species has no mesh"), Binding.bOmitted && !Binding.Mesh);
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s takes shadow and LOD policy from the Local bindings"),
			*Binding.SpeciesKey), Binding.bCastShadow == Row.bCastShadow &&
			Binding.LodPolicy == Row.LodPolicy && Binding.Mesh != nullptr &&
			Binding.Material == nullptr);
		if (Binding.Mesh)
		{
			const FVector Size = Binding.Mesh->GetBounds().BoxExtent * 2.0;
			TestTrue(*FString::Printf(TEXT("%s is visible ground-scale dressing, not a marker or prop"),
				*Binding.SpeciesKey), Size.GetMax() >= 10.0 && Size.GetMax() <= 150.0 && Size.Z >= 1.0);
		}
	}
	TestFalse(TEXT("pinned species meshes survive a budget squeeze"), Cache->SetBudgetBytes(1));
	FMattekarRenditionPrepareContext AbortContext;
	AbortContext.TransactionToken = 501;
	Participant->Abort(AbortContext, Handle, []() {});
	TestTrue(TEXT("abort releases every pin"), NoPinsLeft());
	TestTrue(TEXT("abort leaves the meshes evictable"), Cache->SetBudgetBytes(1));
	Cache->SetBudgetBytes(Budget);

	TSharedPtr<const FMattekarRenditionPreparedHandle> First, Second;
	if (!Prepare(502, First))
	{
		return false;
	}
	FMattekarRenditionPrepareContext FirstContext;
	FirstContext.TransactionToken = 502;
	Participant->Commit(FirstContext, *First);
	TestTrue(TEXT("the committed candidate holds the pins"), Domain->HasRuntimeSpeciesPinsForTesting());
	TestEqual(TEXT("the runtime bundle is the committed candidate"),
		Domain->GetProviderCandidateIdentity(), FString(TEXT("runtime-species-test")));
	if (Prepare(503, Second))
	{
		FMattekarRenditionPrepareContext SecondContext;
		SecondContext.TransactionToken = 503;
		Participant->Commit(SecondContext, *Second);
	}
	TestFalse(TEXT("the replacing candidate's pins survive a budget squeeze"),
		Cache->SetBudgetBytes(1));
	Domain->ClearResolvedCandidateForTesting();
	TestFalse(TEXT("clearing the candidate drops its pins"), Domain->HasRuntimeSpeciesPinsForTesting());
	TestTrue(TEXT("replace and clear leave no pin behind"), NoPinsLeft());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeQualitySwapContinuityTest,
	"Mattekar.Environment.Biome.QualitySwapContinuity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeQualitySwapContinuityTest::RunTest(const FString&)
{
	const FString FixtureRoot = FPaths::Combine(
		FPaths::ProjectDir(), TEXT("../tests/biome/p0/contracts_v1"));
	TArray<uint8> ExclusionBytes, DressingBytes, BoundsBytes;
	if (!FFileHelper::LoadFileToArray(ExclusionBytes,
			*FPaths::Combine(FixtureRoot, TEXT("biome_exclusions.acbx"))) ||
		!FFileHelper::LoadFileToArray(DressingBytes,
			*FPaths::Combine(FixtureRoot, TEXT("biome_dressing.acbd"))) ||
		!FFileHelper::LoadFileToArray(BoundsBytes,
			*FPaths::Combine(FixtureRoot, TEXT("dynamic_bounds.acbo"))))
	{
		AddError(TEXT("biome quality swap fixtures must load"));
		return false;
	}
	FString Error;
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Artifacts =
		FAcBiomePreparedArtifacts::Parse(ExclusionBytes, DressingBytes, Error);
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> Bounds =
		FAcBiomeDynamicBoundsArtifact::Parse(BoundsBytes, Error);
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestTrue(TEXT("biome fixtures parse"), Artifacts.IsValid() && Bounds.IsValid()) ||
		!TestNotNull(TEXT("cube mesh loads"), Mesh))
	{
		return false;
	}
	TArray<FAcBiomeSpeciesBinding> Bindings;
	for (const TCHAR* Species : {TEXT("species/grass-blade"), TEXT("species/fern-clump")})
	{
		FAcBiomeSpeciesBinding& Binding = Bindings.AddDefaulted_GetRef();
		Binding.SpeciesKey = Species;
		Binding.Mesh = Mesh;
		Binding.MeshCandidateIdentity = FString::Printf(TEXT("test:%s:mesh"), Species);
		Binding.MaterialCandidateIdentity = FString::Printf(TEXT("test:%s:material"), Species);
		Binding.LodPolicy = TEXT("test-static");
	}

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("quality swap preview world creates"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};

	TStrongObjectPtr<UAcBiomeDressingDomain> Domain(NewObject<UAcBiomeDressingDomain>(World));
	TSharedRef<FAcBiomeRenditionParticipant> Participant =
		MakeShared<FAcBiomeRenditionParticipant>(*Domain.Get());

	auto CommitTransaction = [&](uint64 Token, uint64 Generation, EAcBiomeDressingQuality Quality)
	{
		FMattekarRenditionPrepareContext Context;
		Context.TransactionToken = Token;
		Context.ProposedGeneration = Generation;
		FBiomePreparedTransaction Transaction;
		Transaction.Identity = Token;
		Transaction.Generation = Generation;
		Transaction.ProviderCandidateIdentity = TEXT("same-provider");
		Transaction.Artifacts = Artifacts;
		Transaction.DynamicBounds = Bounds;
		Transaction.SpeciesBindings = Bindings;
		Transaction.WorldTierRoot = AcWorldSet::GetTierRoot();
		Transaction.Quality = Quality;
		Transaction.bMesoProfileEnabled = true;
		Transaction.bRemasteredOnlyAdmitted = true;
		Participant->Prepared.Add(Token, MoveTemp(Transaction));
		const TSharedRef<const FMattekarRenditionPreparedHandle> Handle = MakeBiomeHandle(Token);
		Participant->Commit(Context, *Handle);
	};

	FAcFrameContextV2 Frame;
	Frame.World = World;
	Frame.bInWorld = true;

	// Initial High commit and full stream-in of block 0x0F5A.
	CommitTransaction(801, 1, EAcBiomeDressingQuality::High);
	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->SetBuildInstancesPerTickForTesting(8);
	Domain->TickDomain(Frame, 0.016f);
	if (!TestTrue(TEXT("initial High block plan finishes"), Domain->WaitForBlockPlanForTesting()))
	{
		return false;
	}
	Domain->TickDomain(Frame, 0.016f);
	AActor* HighActor = Domain->GetCommittedActorForTesting(0x0F5A);
	if (!TestNotNull(TEXT("High block committed"), HighActor))
	{
		return false;
	}
	TestFalse(TEXT("High block actor is visible"), HighActor->IsHidden());
	TestEqual(TEXT("High block reports one committed block"), Domain->GetCommittedLandblockCount(), 1);
	TestEqual(TEXT("High block reports two instances"), Domain->GetCommittedInstanceCount(), 2);

	// Live High -> Ultra rendition commit for the same provider must NOT drop the visible grass (#8219).
	CommitTransaction(802, 2, EAcBiomeDressingQuality::Ultra);
	TestEqual(TEXT("same-provider Ultra commit advances artifact generation"),
		Domain->GetArtifactGeneration(), static_cast<uint64>(2));
	TestEqual(TEXT("same-provider Ultra commit keeps committed block visible"),
		Domain->GetCommittedLandblockCount(), 1);
	TestEqual(TEXT("same-provider Ultra commit keeps the live actor"),
		Domain->GetCommittedActorForTesting(0x0F5A), HighActor);
	TestFalse(TEXT("old High actor stays visible immediately after Ultra commit"), HighActor->IsHidden());
	TestFalse(TEXT("block awaits rebuild before reporting settled"),
		Domain->IsLandblockRevealSafe(0x0F5A));

	// Stage the Ultra replacement over two ticks so we can observe the mid-build state.
	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->SetBuildInstancesPerTickForTesting(1);
	Domain->TickDomain(Frame, 0.016f);
	TestFalse(TEXT("old High actor stays visible while Ultra plan runs"), HighActor->IsHidden());
	if (!TestTrue(TEXT("Ultra replacement block plan finishes"), Domain->WaitForBlockPlanForTesting()))
	{
		return false;
	}
	Domain->TickDomain(Frame, 0.016f);
	AActor* PendingUltraActor = Domain->GetPendingActorForTesting();
	TestTrue(TEXT("Ultra replacement stages in a hidden actor"),
		PendingUltraActor && PendingUltraActor != HighActor && PendingUltraActor->IsHidden());
	TestEqual(TEXT("old High actor remains the committed actor while Ultra stages"),
		Domain->GetCommittedActorForTesting(0x0F5A), HighActor);
	TestFalse(TEXT("old High actor stays visible while Ultra stages"), HighActor->IsHidden());
	TestEqual(TEXT("committed landblock count stays one while Ultra stages"),
		Domain->GetCommittedLandblockCount(), 1);

	// Final tick reveals Ultra and retires High in the same tick.
	Domain->TickDomain(Frame, 0.016f);
	AActor* UltraActor = Domain->GetCommittedActorForTesting(0x0F5A);
	TestEqual(TEXT("Ultra replacement actor is now committed"), UltraActor, PendingUltraActor);
	TestTrue(TEXT("Ultra replacement actor is visible"), UltraActor && !UltraActor->IsHidden());
	TestTrue(TEXT("old High actor was retired when Ultra revealed"), HighActor->IsHidden());
	TestEqual(TEXT("committed landblock count stays one after swap"), Domain->GetCommittedLandblockCount(), 1);
	TestEqual(TEXT("committed instance count stays two after swap"), Domain->GetCommittedInstanceCount(), 2);
	TestTrue(TEXT("rebuilt block reports reveal-safe"), Domain->IsLandblockRevealSafe(0x0F5A));

	// A failed rebuild must leave the previously committed visible grass intact instead of dropping it.
	CommitTransaction(803, 3, EAcBiomeDressingQuality::High);
	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->SetBuildInstancesPerTickForTesting(1);
	Domain->TickDomain(Frame, 0.016f);
	if (!TestTrue(TEXT("High rebuild plan finishes"), Domain->WaitForBlockPlanForTesting()))
	{
		return false;
	}
	Domain->TickDomain(Frame, 0.016f);
	AActor* FailingPendingActor = Domain->GetPendingActorForTesting();
	if (!TestTrue(TEXT("High rebuild stages in a hidden actor before failure"),
			FailingPendingActor && FailingPendingActor != UltraActor))
	{
		return false;
	}
	FailingPendingActor->Destroy();
	Domain->TickDomain(Frame, 0.016f);
	TestNull(TEXT("failed staging clears pending block"), Domain->GetPendingActorForTesting());
	TestEqual(TEXT("failed rebuild preserves old committed actor"),
		Domain->GetCommittedActorForTesting(0x0F5A), UltraActor);
	TestTrue(TEXT("failed rebuild keeps old committed actor visible"), UltraActor && !UltraActor->IsHidden());
	TestEqual(TEXT("failed rebuild keeps committed landblock count"), Domain->GetCommittedLandblockCount(), 1);
	TestEqual(TEXT("failed rebuild keeps committed instance count"), Domain->GetCommittedInstanceCount(), 2);

	// Switching Off still clears everything.
	CommitTransaction(804, 4, EAcBiomeDressingQuality::Off);
	TestEqual(TEXT("Off clears committed blocks"), Domain->GetCommittedLandblockCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomePrepareLoadHandleThreadSafetyTest,
	"Mattekar.Biome.Provider.PrepareCancelReleasesLoadHandleOnGameThread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #9876: FBiomePrepareOperation owns a game-thread-only FStreamableHandle. The background
// artifact-read worker shares only FBiomeArtifactReadState, so cancelling or completing an
// operation on the game thread never leaves the worker releasing FStreamableHandle off-thread.
bool FAcBiomePrepareLoadHandleThreadSafetyTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcBiomeDressingDomain> Domain(NewObject<UAcBiomeDressingDomain>());
	FStreamableManager StreamableManager;

	TSharedRef<FAcBiomeRenditionParticipant> Participant =
		MakeShared<FAcBiomeRenditionParticipant>(*Domain.Get());

	const FBiomeOperationKey Key{9876, 0};
	FEvent* WorkerPosted = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* ReleaseWorker = FPlatformProcess::GetSynchEventFromPool(true);
	TFuture<void> WorkerFuture;
	ON_SCOPE_EXIT
	{
		ReleaseWorker->Trigger();
		if (WorkerFuture.IsValid())
		{
			WorkerFuture.Wait();
		}
		FPlatformProcess::ReturnSynchEventToPool(WorkerPosted);
		FPlatformProcess::ReturnSynchEventToPool(ReleaseWorker);
	};
	Participant->OnArtifactReadWorkerBeforeUnwindForTesting = [WorkerPosted, ReleaseWorker]()
	{
		WorkerPosted->Trigger();
		ReleaseWorker->Wait();
	};

	TSharedPtr<FBiomeArtifactReadState, ESPMode::ThreadSafe> WorkerReadState;
	TWeakPtr<FBiomePrepareOperation> WeakOperation;
	TWeakPtr<FStreamableHandle> WeakHandle;
	{
		TSharedRef<FBiomePrepareOperation> Operation = MakeShared<FBiomePrepareOperation>();
		Operation->Context.TransactionToken = Key.TransactionToken;
		Operation->Context.AttemptIndex = Key.AttemptIndex;
		Operation->ObjectPaths.Add(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
		Operation->LoadHandle = StreamableManager.RequestAsyncLoad(
			Operation->ObjectPaths, FStreamableDelegate(), FStreamableManager::AsyncLoadHighPriority);
		if (!TestTrue(TEXT("test operation acquired a streamable handle"), Operation->LoadHandle.IsValid()))
		{
			return false;
		}
		WorkerReadState = Operation->ReadState;
		WeakOperation = Operation;
		WeakHandle = Operation->LoadHandle;
		Participant->Operations.Add(Key, Operation);
		// Run the production ThreadPool artifact-read lambda and hold it right before unwind.
		WorkerFuture = Participant->LaunchArtifactRead(
			Key, Operation, FMattekarLocalBootstrapSnapshot(), {}, {});
	}

	TestTrue(TEXT("production artifact-read worker reached unwind gate"), WorkerPosted->Wait(10000));
	// While the production ThreadPool lambda is still unwinding, CancelAll on the game thread
	// must destroy FBiomePrepareOperation and its FStreamableHandle immediately on the game thread.
	Participant->CancelAll();
	TestTrue(TEXT("CancelAll marks ReadState cancelled"), WorkerReadState->bCancelled.Load());
	TestFalse(TEXT("CancelAll destroys FBiomePrepareOperation on the game thread while worker still holds its frame"),
		WeakOperation.IsValid());
	TestFalse(TEXT("CancelAll releases FStreamableHandle on the game thread while worker still holds its frame"),
		WeakHandle.IsValid());

	ReleaseWorker->Trigger();
	WorkerFuture.Wait();
	Participant->OnArtifactReadWorkerBeforeUnwindForTesting.Reset();

	// An uncancelled stale FinishArtifactRead for the same key after a newer operation replaced
	// it must be rejected by the ReadState identity check (not only by bCancelled).
	bool bNewFailed = false;
	TSharedRef<FBiomePrepareOperation> Replacement = MakeShared<FBiomePrepareOperation>();
	Replacement->Context.TransactionToken = Key.TransactionToken;
	Replacement->Context.AttemptIndex = Key.AttemptIndex;
	Replacement->Failed = [&bNewFailed](FName) { bNewFailed = true; };
	Participant->Operations.Add(Key, Replacement);

	const TSharedRef<FBiomeArtifactReadState, ESPMode::ThreadSafe> UncancelledStaleState =
		MakeShared<FBiomeArtifactReadState, ESPMode::ThreadSafe>();
	FBiomeArtifactReadResult StaleResult;
	StaleResult.bLoaded = false;
	StaleResult.Error = TEXT("stale worker");
	Participant->FinishArtifactRead(Key, UncancelledStaleState, MoveTemp(StaleResult));
	TestFalse(TEXT("uncancelled stale FinishArtifactRead is rejected by ReadState identity"), bNewFailed);
	TestTrue(TEXT("replacement operation remains active"), Participant->Operations.Contains(Key));
	Participant->CancelAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeUnboundSpeciesDroppedTest,
	"Mattekar.Biome.Provider.UnboundSpeciesDroppedWithWarning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeUnboundSpeciesDroppedTest::RunTest(const FString&)
{
	const FString Root = FPaths::Combine(
		FPaths::ProjectDir(), TEXT("../tests/biome/p0/contracts_v1"));
	TArray<uint8> ExclusionBytes, DressingBytes, BoundsBytes;
	if (!TestTrue(TEXT("fixture files load"),
			FFileHelper::LoadFileToArray(ExclusionBytes, *FPaths::Combine(Root, TEXT("biome_exclusions.acbx"))) &&
			FFileHelper::LoadFileToArray(DressingBytes, *FPaths::Combine(Root, TEXT("biome_dressing.acbd"))) &&
			FFileHelper::LoadFileToArray(BoundsBytes, *FPaths::Combine(Root, TEXT("dynamic_bounds.acbo")))))
	{
		return false;
	}
	FString Error;
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Artifacts =
		FAcBiomePreparedArtifacts::Parse(ExclusionBytes, DressingBytes, Error);
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> Bounds =
		FAcBiomeDynamicBoundsArtifact::Parse(BoundsBytes, Error);
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestTrue(TEXT("biome fixtures parse"), Artifacts.IsValid() && Bounds.IsValid()) ||
		!TestNotNull(TEXT("synthetic species mesh loads"), Mesh))
	{
		return false;
	}

	TStrongObjectPtr<UAcBiomeDressingDomain> Domain(NewObject<UAcBiomeDressingDomain>(GetTransientPackage()));
	TSharedRef<FAcBiomeRenditionParticipant> Participant =
		MakeShared<FAcBiomeRenditionParticipant>(*Domain.Get());

	// Partial match: grass-blade is bound, fern-clump is removed/unbound. The provider must
	// prepare with an omitted binding for fern-clump and populate the crash summary instead of
	// blanking the whole world.
	{
		FBiomePrepareOperation Operation;
		Operation.Context.TransactionToken = 98781;
		Operation.Context.ProposedGeneration = 1;
		Operation.Identity = 98781;
		Operation.Quality = EAcBiomeDressingQuality::High;
		Operation.Resolution.ProviderCandidateId = TEXT("test-provider-partial");
		Operation.Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Remastered;
		Operation.Artifacts = Artifacts;
		Operation.DynamicBounds = Bounds;
		bool bReady = false;
		FName FailedReason = NAME_None;
		Operation.Ready = [&bReady](TSharedPtr<const FMattekarRenditionPreparedHandle>) { bReady = true; };
		Operation.Failed = [&FailedReason](FName Reason) { FailedReason = Reason; };

		FBiomePreparedTransaction Transaction = FAcBiomeRenditionParticipant::MakeSpeciesTransaction(Operation);
		FAcBiomeSpeciesBinding& Grass = Transaction.SpeciesBindings.AddDefaulted_GetRef();
		Grass.SpeciesKey = TEXT("species/grass-blade");
		Grass.Mesh = Mesh;
		Grass.MeshCandidateIdentity = TEXT("test:grass:mesh");
		Grass.MaterialCandidateIdentity = TEXT("test:grass:material");
		Grass.LodPolicy = TEXT("test-static");

		Participant->PublishSpeciesTransaction(
			Operation, *Domain.Get(), {TEXT("species/grass-blade")}, MoveTemp(Transaction));

		TestTrue(TEXT("partial unbound species still publishes ready"), bReady);
		TestEqual(TEXT("partial unbound species does not fail"), FailedReason, FName(NAME_None));
		const FBiomePreparedTransaction* PreparedTx = Participant->Prepared.Find(98781);
		if (!TestNotNull(TEXT("prepared transaction exists"), PreparedTx))
		{
			return false;
		}
		TestTrue(TEXT("crash summary names the unbound species"),
			PreparedTx->UnboundSpeciesCrashSummary.Contains(TEXT("species/fern-clump")));
		const FAcBiomeSpeciesBinding* OmittedFern = PreparedTx->SpeciesBindings.FindByPredicate(
			[](const FAcBiomeSpeciesBinding& Candidate)
			{
				return Candidate.SpeciesKey == TEXT("species/fern-clump");
			});
		TestTrue(TEXT("unbound species receives an omitted binding without a mesh"),
			OmittedFern && OmittedFern->bOmitted && OmittedFern->Mesh == nullptr);

		// Verify block planning drops only the unbound species and still emits grass-blade.
		UAcBiomeDressingDomain::FBlockPlanInput PlanInput;
		PlanInput.Landblock = 0x0F5A;
		PlanInput.Artifact = PreparedTx->Artifacts->GetDressing();
		PlanInput.Quality = EAcBiomeDressingQuality::Ultra;
		PlanInput.bRemasteredOnlyAdmitted = true;
		PlanInput.bMesoProfileEnabled = true;
		for (const FAcBiomeSpeciesBinding& Binding : PreparedTx->SpeciesBindings)
		{
			PlanInput.SpeciesBindings.Add({Binding.SpeciesKey, Binding.MeshCandidateIdentity,
				Binding.MaterialCandidateIdentity, Binding.LodPolicy, Binding.bOmitted, 10.0f});
		}
		TArray<UAcBiomeDressingDomain::FGroupPlan> Groups;
		FString PlanError;
		TestTrue(TEXT("block plan succeeds with dropped unbound species"),
			UAcBiomeDressingDomain::BuildBlockPlan(PlanInput, Groups, PlanError));
		TestEqual(TEXT("block plan keeps only the bound grass-blade group"), Groups.Num(), 1);
		if (Groups.Num() == 1)
		{
			TestEqual(TEXT("kept group binds grass-blade"),
				PlanInput.SpeciesBindings[Groups[0].BindingIndex].SpeciesKey,
				FString(TEXT("species/grass-blade")));
		}
		Participant->Prepared.Remove(98781);
	}

	// Zero match: none of the artifact's admitted placements match any bound species. A truly
	// broken/mismatched file must still fail closed.
	{
		FBiomePrepareOperation Operation;
		Operation.Context.TransactionToken = 98782;
		Operation.Context.ProposedGeneration = 2;
		Operation.Identity = 98782;
		Operation.Quality = EAcBiomeDressingQuality::High;
		Operation.Resolution.ProviderCandidateId = TEXT("test-provider-broken");
		Operation.Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Remastered;
		Operation.Artifacts = Artifacts;
		Operation.DynamicBounds = Bounds;
		bool bReady = false;
		FName FailedReason = NAME_None;
		Operation.Ready = [&bReady](TSharedPtr<const FMattekarRenditionPreparedHandle>) { bReady = true; };
		Operation.Failed = [&FailedReason](FName Reason) { FailedReason = Reason; };

		FBiomePreparedTransaction Transaction = FAcBiomeRenditionParticipant::MakeSpeciesTransaction(Operation);
		FAcBiomeSpeciesBinding& Unrelated = Transaction.SpeciesBindings.AddDefaulted_GetRef();
		Unrelated.SpeciesKey = TEXT("species/unrelated");
		Unrelated.Mesh = Mesh;
		Unrelated.MeshCandidateIdentity = TEXT("test:unrelated:mesh");
		Unrelated.MaterialCandidateIdentity = TEXT("test:unrelated:material");
		Unrelated.LodPolicy = TEXT("test-static");

		Participant->PublishSpeciesTransaction(
			Operation, *Domain.Get(), {TEXT("species/unrelated")}, MoveTemp(Transaction));

		TestFalse(TEXT("zero-match artifact must not publish ready"), bReady);
		TestEqual(TEXT("zero-match artifact fails with BiomeSpeciesCoverageIncomplete"),
			FailedReason, FName(TEXT("BiomeSpeciesCoverageIncomplete")));
	}

	Domain->ClearResolvedCandidateForTesting();
	return true;
}
