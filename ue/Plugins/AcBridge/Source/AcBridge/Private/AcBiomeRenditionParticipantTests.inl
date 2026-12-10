// Included by AcBiomeRenditionParticipant.cpp under WITH_DEV_AUTOMATION_TESTS.
// Keep the participant and its prepared payload private to that translation unit.

#include "AcFrameContext.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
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

	TArray<FSoftObjectPath> Paths;
	TestTrue(TEXT("authored bundle produces an async load plan"),
		BuildAuthoredBundleObjectPaths(Resolution, Paths));
	TestEqual(TEXT("profile, four meshes, and one shared material are staged"),
		Paths.Num(), 6);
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
