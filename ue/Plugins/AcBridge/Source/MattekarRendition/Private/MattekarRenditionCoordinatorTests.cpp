#include "MattekarRenditionSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionCatalog.h"
#include "MattekarRenditionSubsystemInternal.h"
#include "Misc/AutomationTest.h"

namespace
{
	enum class EScriptedPrepare : uint8
	{
		Ready,
		Failed,
		Hold
	};

	class FScriptedParticipant final : public IMattekarRenditionParticipant
	{
	public:
		FScriptedParticipant(
			FName InId,
			uint8 InFamilyMask,
			TArray<EScriptedPrepare> InScript)
			: Id(InId), FamilyMask(InFamilyMask), Script(MoveTemp(InScript))
		{
		}

		virtual FName GetParticipantId() const override { return Id; }
		virtual uint8 GetFamilyMask() const override { return FamilyMask; }
		virtual void GetResidentKeys(TArray<uint64>& OutKeys) const override
		{
			OutKeys = ResidentKeys;
			if (OnGetResidentKeys)
			{
				OnGetResidentKeys();
			}
		}
		virtual bool CaptureContinuity(TArray<uint8>& OutBytes) const override
		{
			OutBytes = ContinuityBytes;
			return bCaptureSucceeds;
		}

		virtual void Prepare(
			const FMattekarRenditionPrepareContext& Context,
			TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
			TFunction<void(FName)> Failed) override
		{
			++PrepareCount;
			Contexts.Add(Context);
			ReadyCallbacks.Add(Ready);
			FailedCallbacks.Add(Failed);
			if (OnPrepare)
			{
				OnPrepare();
			}
			const int32 ScriptIndex = FMath::Min(
				Context.AttemptIndex, Script.Num() - 1);
			const EScriptedPrepare Action = Script.IsValidIndex(ScriptIndex)
				? Script[ScriptIndex] : EScriptedPrepare::Ready;
			if (Action == EScriptedPrepare::Ready)
			{
				TSharedRef<const FMattekarRenditionPreparedHandle> Handle =
					MakeHandle(Context);
				LastPreparedHandle = Handle;
				Ready(Handle);
			}
			else if (Action == EScriptedPrepare::Failed)
			{
				Failed(TEXT("ScriptedFailure"));
			}
		}

		virtual bool RebaseContinuity(
			const FMattekarRenditionPrepareContext&,
			const FMattekarRenditionPreparedHandle&) override
		{
			++RebaseCount;
			ContinuityObservedAtRebase = ContinuityBytes;
			return bRebaseSucceeds;
		}

		virtual void Commit(
			const FMattekarRenditionPrepareContext& Context,
			const FMattekarRenditionPreparedHandle&) override
		{
			++CommitCount;
			LastCommittedGeneration = Context.ProposedGeneration;
			if (OnCommit)
			{
				OnCommit();
			}
		}

		virtual void Abort(
			const FMattekarRenditionPrepareContext&,
			TSharedPtr<const FMattekarRenditionPreparedHandle> Handle,
			TFunction<void()> Acknowledge) override
		{
			++AbortCount;
			AbortedHandle = Handle;
			if (bAcknowledgeAbort)
			{
				Acknowledge();
			}
			else
			{
				AbortAcknowledgements.Add(MoveTemp(Acknowledge));
			}
		}

		void ReadyHeld(int32 Index)
		{
			TSharedRef<const FMattekarRenditionPreparedHandle> Handle =
				MakeHandle(Contexts[Index]);
			LastPreparedHandle = Handle;
			ReadyCallbacks[Index](Handle);
		}

		void FailHeld(int32 Index, FName Reason = TEXT("HeldFailure"))
		{
			FailedCallbacks[Index](Reason);
		}

		static TSharedRef<const FMattekarRenditionPreparedHandle> MakeHandle(
			const FMattekarRenditionPrepareContext& Context)
		{
			TSharedRef<FMattekarRenditionPreparedHandle> Handle =
				MakeShared<FMattekarRenditionPreparedHandle>();
			Handle->PayloadIdentity = Context.ProposedGeneration * 10 +
				static_cast<uint64>(Context.AttemptIndex);
			Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
			return Handle;
		}

		FName Id;
		uint8 FamilyMask = 0;
		TArray<EScriptedPrepare> Script;
		TArray<FMattekarRenditionPrepareContext> Contexts;
		TArray<TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)>>
			ReadyCallbacks;
		TArray<TFunction<void(FName)>> FailedCallbacks;
		TArray<TFunction<void()>> AbortAcknowledgements;
		int32 PrepareCount = 0;
		int32 RebaseCount = 0;
		int32 CommitCount = 0;
		int32 AbortCount = 0;
		uint64 LastCommittedGeneration = 0;
		bool bAcknowledgeAbort = true;
		bool bRebaseSucceeds = true;
		bool bCaptureSucceeds = true;
		TArray<uint64> ResidentKeys;
		TArray<uint8> ContinuityBytes;
		TArray<uint8> ContinuityObservedAtRebase;
		TWeakPtr<const FMattekarRenditionPreparedHandle> AbortedHandle;
		TWeakPtr<const FMattekarRenditionPreparedHandle> LastPreparedHandle;
		TFunction<void()> OnPrepare;
		TFunction<void()> OnCommit;
		TFunction<void()> OnGetResidentKeys;
	};

	TSharedRef<FScriptedParticipant> RegisterScripted(
		FMattekarRenditionCoordinator& Coordinator,
		FName Id,
		uint8 FamilyMask,
		std::initializer_list<EScriptedPrepare> Script)
	{
		TArray<EScriptedPrepare> Actions;
		for (EScriptedPrepare Action : Script)
		{
			Actions.Add(Action);
		}
		TSharedRef<FScriptedParticipant> Participant =
			MakeShared<FScriptedParticipant>(Id, FamilyMask, MoveTemp(Actions));
		FString Error;
		Coordinator.RegisterParticipant(Participant, Error);
		return Participant;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionRuntimeWorldArtModelKeyTest,
	"Mattekar.Rendition.RuntimeWorldArtModelKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionRuntimeWorldArtModelKeyTest::RunTest(const FString&)
{
	TArray<uint8> Key;
	TestTrue(TEXT("0x02 Setup is admitted"),
		MattekarRenditionSubsystemInternal::TryMakeAcPortalWorldArtModelKey(0x02000001, Key));
	TestEqual(TEXT("Setup uses the AC-Portal namespace"), static_cast<int32>(Key[2]), 0);
	TestEqual(TEXT("Setup uses the Setup asset kind"), static_cast<int32>(Key[3]), 0);
	TestEqual(TEXT("Setup DID is retained"), static_cast<int32>(Key[13]), 0x02);

	TestTrue(TEXT("0x01 GfxObj is admitted"),
		MattekarRenditionSubsystemInternal::TryMakeAcPortalWorldArtModelKey(0x01000C1E, Key));
	TestEqual(TEXT("GfxObj uses the AC-Portal namespace"), static_cast<int32>(Key[2]), 0);
	TestEqual(TEXT("GfxObj uses the GfxObj asset kind"), static_cast<int32>(Key[3]), 1);
	TestEqual(TEXT("GfxObj key has the canonical length"), Key.Num(), 14);
	TestEqual(TEXT("GfxObj DID byte 0"), static_cast<int32>(Key[10]), 0x1E);
	TestEqual(TEXT("GfxObj DID byte 1"), static_cast<int32>(Key[11]), 0x0C);
	TestEqual(TEXT("GfxObj DID byte 2"), static_cast<int32>(Key[12]), 0x00);
	TestEqual(TEXT("GfxObj DID byte 3"), static_cast<int32>(Key[13]), 0x01);
	FString KeyError;
	TestTrue(TEXT("GfxObj key is canonical"),
		FMattekarRenditionCatalog::ValidateCanonicalAssetKey(Key, KeyError));
	FMattekarRepresentationPolicyV1 Policy;
	FMattekarRepresentationPolicyScopeV1& GfxObjScope = Policy.Scopes.AddDefaulted_GetRef();
	GfxObjScope.Namespace = 0;
	GfxObjScope.SemanticKind = 1;
	GfxObjScope.Family = static_cast<uint8>(EMattekarRenditionFamily::WorldArt);
	GfxObjScope.Rendition = static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	GfxObjScope.Preference = EMattekarRepresentationPreference::PreferRuntimeAllowCooked;
	GfxObjScope.bHasSemanticKind = true;
	TestEqual(TEXT("GfxObj policy scope uses canonical namespace and kind fields"),
		MattekarRenditionSubsystemInternal::ResolveRepresentationPolicyForAssetKey(
			Policy, Key, GfxObjScope.Family, GfxObjScope.Rendition),
		EMattekarRepresentationPreference::PreferRuntimeAllowCooked);

	const TArray<uint8> WaveKey = {1, 0, 0, 6, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x0A};
	FMattekarRepresentationPolicyScopeV1& WaveScope = Policy.Scopes.AddDefaulted_GetRef();
	WaveScope.Namespace = 0;
	WaveScope.SemanticKind = 6;
	WaveScope.Family = static_cast<uint8>(EMattekarRenditionFamily::AudioSources);
	WaveScope.Rendition = static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	WaveScope.Preference = EMattekarRepresentationPreference::PreferRuntimeAllowCooked;
	WaveScope.bHasSemanticKind = true;
	TestTrue(TEXT("test representation policy is canonical"), Policy.Validate(KeyError));
	TestEqual(TEXT("Wave policy scope retains its non-Setup kind"),
		MattekarRenditionSubsystemInternal::ResolveRepresentationPolicyForAssetKey(
			Policy, WaveKey, WaveScope.Family, WaveScope.Rendition),
		EMattekarRepresentationPreference::PreferRuntimeAllowCooked);
	const TArray<uint8> ShortKey = {1, 0, 0};
	TestEqual(TEXT("short key fails closed"),
		MattekarRenditionSubsystemInternal::ResolveRepresentationPolicyForAssetKey(
			Policy, ShortKey, GfxObjScope.Family, GfxObjScope.Rendition),
		EMattekarRepresentationPreference::CookedOnly);

	TestFalse(TEXT("non-model DID family is rejected"),
		MattekarRenditionSubsystemInternal::TryMakeAcPortalWorldArtModelKey(0x03000001, Key));
	TestTrue(TEXT("rejected key is empty"), Key.IsEmpty());

	// Issue #1515: a wield placement variant adds one qualifier (the 22-byte form) that round-trips
	// through ParseAcPortalSetupKeyImpl; the canonical (unset) form stays 14 bytes and parses with no
	// placement. This is the key identity that keeps a wield-posed runtime route distinct from canonical.
	TArray<uint8> CanonicalKey;
	TestTrue(TEXT("canonical Setup key builds"),
		MattekarRenditionSubsystemInternal::TryMakeAcPortalWorldArtModelKey(0x02000E08, CanonicalKey));
	TestEqual(TEXT("canonical key has no qualifier"), CanonicalKey.Num(), 14);
	uint32 ParsedDid = 0;
	TOptional<uint32> ParsedPlacement;
	TestTrue(TEXT("canonical key parses"),
		MattekarRenditionSubsystemInternal::ParseAcPortalSetupKeyImpl(
			CanonicalKey, ParsedDid, ParsedPlacement));
	TestEqual(TEXT("canonical DID round-trips"), ParsedDid, 0x02000E08u);
	TestFalse(TEXT("canonical key carries no placement"), ParsedPlacement.IsSet());

	TArray<uint8> WieldKey;
	TestTrue(TEXT("wield-variant Setup key builds"),
		MattekarRenditionSubsystemInternal::TryMakeAcPortalWorldArtModelKey(0x02000E08, WieldKey, 3));
	TestEqual(TEXT("wield-variant key carries a qualifier"), WieldKey.Num(), 22);
	ParsedPlacement.Reset();
	TestTrue(TEXT("wield-variant key parses"),
		MattekarRenditionSubsystemInternal::ParseAcPortalSetupKeyImpl(
			WieldKey, ParsedDid, ParsedPlacement));
	TestEqual(TEXT("wield-variant DID round-trips"), ParsedDid, 0x02000E08u);
	TestTrue(TEXT("wield-variant placement is set"), ParsedPlacement.IsSet());
	TestEqual(TEXT("wield-variant placement round-trips"), ParsedPlacement.Get(0), 3u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionNoOpCommitTest,
	"Mattekar.Rendition.P1C.NoOpFrameBoundaryCommit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionNoOpCommitTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> World = RegisterScripted(
		Coordinator, TEXT("World"), 1u << 0, { EScriptedPrepare::Ready });
	TSharedRef<FScriptedParticipant> Interface = RegisterScripted(
		Coordinator, TEXT("Interface"), 1u << 4, { EScriptedPrepare::Ready });
	World->ResidentKeys = {9, 2, 9, 4};
	World->ContinuityBytes = {1, 2, 3};
	FMattekarRenditionRequestVector Request =
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Remastered);
	FString Error;
	TestTrue(TEXT("transition starts"), Coordinator.RequestTransition(
		Request, EMattekarRenditionCause::Rendition, 10.0, Error));
	TestTrue(TEXT("ready waits for frame boundary"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::ReadyToCommit);
	TestEqual(TEXT("no early commit"), World->CommitCount + Interface->CommitCount, 0);
	TestTrue(TEXT("resident keys are snapshotted in stable unique order"),
		World->Contexts[0].ResidentKeys == TArray<uint64>({2, 4, 9}));
	TestTrue(TEXT("bounded continuity snapshot reaches Prepare"),
		World->Contexts[0].ContinuitySnapshot == TArray<uint8>({1, 2, 3}));
	Coordinator.OnBeginFrame(10.1);
	TestTrue(TEXT("committed at begin frame"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::Committed);
	TestEqual(TEXT("both participants committed"),
		World->CommitCount + Interface->CommitCount, 2);
	TestFalse(TEXT("successful commit releases the prepared payload"),
		World->LastPreparedHandle.IsValid());
	TestEqual(TEXT("previous generation retained"),
		Coordinator.GetStatus().RetiringGeneration, int64{1});
	for (const FMattekarRenditionFamilyStatus& Family : Coordinator.GetStatus().Families)
	{
		TestTrue(TEXT("requested is Remastered"),
			Family.Requested == EMattekarRenditionChoiceV1::Remastered);
		TestTrue(TEXT("effective remains Classic"),
			Family.Effective == EMattekarRenditionChoiceV1::Classic);
		// Environment (ADR 0030), Water (ADR 0031), and World Art (ADR 0027 P3-A) are the global
		// presentation families that elevate from the available mask; with no catalog status
		// supplied here only Classic is available, so a Remastered request downward-falls-back to
		// Classic for all three. Every other family stays the synthetic Classic no-op.
		const FName ExpectedFallback =
			(Family.Family == EMattekarRenditionFamily::Environment ||
				Family.Family == EMattekarRenditionFamily::Water ||
				Family.Family == EMattekarRenditionFamily::WorldArt)
			? FName(TEXT("RequestedUnavailableDownwardFallback"))
			: FName(TEXT("SyntheticClassicNoOp"));
		TestEqual(TEXT("fallback is inspectable"),
			Family.FallbackReason, ExpectedFallback);
	}
	Coordinator.OnBeginFrame(10.2);
	TestEqual(TEXT("retiring generation releases next frame"),
		Coordinator.GetStatus().RetiringGeneration, int64{0});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionEnvironmentDemandTest,
	"Mattekar.Rendition.P2.EnvironmentDemandAndDownwardFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionEnvironmentDemandTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	FMattekarRenditionStatusSnapshot Discovery;
	Discovery.Families.SetNum(8);
	for (int32 Index = 0; Index < Discovery.Families.Num(); ++Index)
	{
		Discovery.Families[Index].Family = static_cast<EMattekarRenditionFamily>(Index);
		Discovery.Families[Index].AvailableMask = 1u;
	}
	Discovery.Families[static_cast<int32>(EMattekarRenditionFamily::Environment)]
		.AvailableMask = 0x03u;
	Coordinator.UpdateCatalogStatus(Discovery);
	Coordinator.InitializeRequest(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Remastered));
	const FMattekarRenditionFamilyStatus& Available = Coordinator.GetStatus().Families[
		static_cast<int32>(EMattekarRenditionFamily::Environment)];
	TestEqual(TEXT("Remastered request falls downward to accepted Restored environment"),
		Available.Effective, EMattekarRenditionChoiceV1::Restored);
	TestEqual(TEXT("downward fallback is inspectable"), Available.FallbackReason,
		FName(TEXT("RequestedUnavailableDownwardFallback")));
	Coordinator.SetEnvironmentPresentationDemand(false);
	const FMattekarRenditionFamilyStatus& Disabled = Coordinator.GetStatus().Families[
		static_cast<int32>(EMattekarRenditionFamily::Environment)];
	TestEqual(TEXT("quality Off suppresses Environment provider demand"),
		Disabled.Effective, EMattekarRenditionChoiceV1::Classic);
	TestEqual(TEXT("quality suppression is inspectable"), Disabled.FallbackReason,
		FName(TEXT("QualityOff")));
	TestEqual(TEXT("quality Off preserves the saved Remastered request"),
		Disabled.Requested, EMattekarRenditionChoiceV1::Remastered);

	FMattekarRenditionCoordinator Rejected;
	Rejected.UpdateCatalogStatus(Discovery);
	Rejected.InitializeRequest(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Remastered));
	Rejected.BlockOwnerAtInitialization(TEXT("SyntheticOwnerFailure"));
	Rejected.SetEnvironmentPresentationDemand(false);
	FString Error;
	TestFalse(TEXT("owner-blocked Off transition is rejected"),
		Rejected.RequestTransition(
			FMattekarRenditionRequestVector::Uniform(
				EMattekarRenditionChoiceV1::Remastered),
			EMattekarRenditionCause::Quality, 1.0, Error));
	// The settings owner performs this rollback when RequestTransition rejects.
	Rejected.SetEnvironmentPresentationDemand(true);
	const FMattekarRenditionFamilyStatus& Restored = Rejected.GetStatus().Families[
		static_cast<int32>(EMattekarRenditionFamily::Environment)];
	TestEqual(TEXT("rejected Off restores the prior effective environment"),
		Restored.Effective, EMattekarRenditionChoiceV1::Restored);
	TestEqual(TEXT("rejected Off restores the prior fallback reason"),
		Restored.FallbackReason,
		FName(TEXT("RequestedUnavailableDownwardFallback")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionWaterDemandTest,
	"Mattekar.Rendition.P5C.WaterDemandAndDownwardFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// ADR 0031 P5C: dedicated water is the second global per-family presentation. Like Environment it
// elevates its effective rendition from the family available mask only while water presentation is
// demanded. This pins that a Water=Remastered request resolves to the highest available water
// rendition (not Classic) -- the regression that left dedicated water stuck at Classic in packaged
// builds even with an admitted water provider -- and that suppressing demand fails closed to Classic.
bool FMattekarRenditionWaterDemandTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	FMattekarRenditionStatusSnapshot Discovery;
	Discovery.Families.SetNum(8);
	for (int32 Index = 0; Index < Discovery.Families.Num(); ++Index)
	{
		Discovery.Families[Index].Family = static_cast<EMattekarRenditionFamily>(Index);
		Discovery.Families[Index].AvailableMask = 1u;
	}
	// Water advertises Classic+Restored (0x03) but not Remastered.
	Discovery.Families[static_cast<int32>(EMattekarRenditionFamily::Water)].AvailableMask = 0x03u;
	Coordinator.UpdateCatalogStatus(Discovery);
	Coordinator.InitializeRequest(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Remastered));
	const FMattekarRenditionFamilyStatus& Available = Coordinator.GetStatus().Families[
		static_cast<int32>(EMattekarRenditionFamily::Water)];
	TestEqual(TEXT("Remastered request falls downward to accepted Restored water"),
		Available.Effective, EMattekarRenditionChoiceV1::Restored);
	TestEqual(TEXT("water downward fallback is inspectable"), Available.FallbackReason,
		FName(TEXT("RequestedUnavailableDownwardFallback")));

	Coordinator.SetWaterPresentationDemand(false);
	const FMattekarRenditionFamilyStatus& Disabled = Coordinator.GetStatus().Families[
		static_cast<int32>(EMattekarRenditionFamily::Water)];
	TestEqual(TEXT("suppressed water demand fails closed to Classic"),
		Disabled.Effective, EMattekarRenditionChoiceV1::Classic);
	TestEqual(TEXT("water demand suppression is inspectable"), Disabled.FallbackReason,
		FName(TEXT("QualityOff")));
	TestEqual(TEXT("suppressed water demand preserves the saved request"),
		Disabled.Requested, EMattekarRenditionChoiceV1::Remastered);
	Coordinator.SetWaterPresentationDemand(true);
	TestEqual(TEXT("re-enabled water demand restores the accepted Restored effective"),
		Coordinator.GetStatus().Families[
			static_cast<int32>(EMattekarRenditionFamily::Water)].Effective,
		EMattekarRenditionChoiceV1::Restored);

	// A fully available water family elevates all the way to the exact Remastered request.
	FMattekarRenditionCoordinator FullyAvailable;
	FMattekarRenditionStatusSnapshot DiscoveryFull = Discovery;
	DiscoveryFull.Families[static_cast<int32>(EMattekarRenditionFamily::Water)].AvailableMask =
		0x07u;
	FullyAvailable.UpdateCatalogStatus(DiscoveryFull);
	FullyAvailable.InitializeRequest(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Remastered));
	const FMattekarRenditionFamilyStatus& Exact = FullyAvailable.GetStatus().Families[
		static_cast<int32>(EMattekarRenditionFamily::Water)];
	TestEqual(TEXT("available Remastered water resolves to the exact request"),
		Exact.Effective, EMattekarRenditionChoiceV1::Remastered);
	TestEqual(TEXT("exact water resolution has no fallback reason"),
		Exact.FallbackReason, FName());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionWorldArtDemandTest,
	"Mattekar.Rendition.P3A.WorldArtTerrainDemandAndDownwardFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// ADR 0027 P3-A: World Art (terrain ground) is the third global per-family presentation. Like
// Environment/Water it elevates its effective rendition from the family available mask while
// demanded. This pins that a World Art=Restored request resolves to the accepted Restored terrain
// (not Classic); that a Classic-only World Art available mask leaves effective Classic even under a
// Restored request (the safe downward fallback that keeps mesh consumers -- which have no Restored
// provider -- on Classic); and that suppressing demand fails closed to Classic.
bool FMattekarRenditionWorldArtDemandTest::RunTest(const FString&)
{
	const int32 WorldArtIndex = static_cast<int32>(EMattekarRenditionFamily::WorldArt);

	FMattekarRenditionCoordinator Coordinator;
	FMattekarRenditionStatusSnapshot Discovery;
	Discovery.Families.SetNum(8);
	for (int32 Index = 0; Index < Discovery.Families.Num(); ++Index)
	{
		Discovery.Families[Index].Family = static_cast<EMattekarRenditionFamily>(Index);
		Discovery.Families[Index].AvailableMask = 1u;
	}
	// World Art advertises Classic+Restored (0x03) -- a Restored terrain provider is admitted.
	Discovery.Families[WorldArtIndex].AvailableMask = 0x03u;
	Coordinator.UpdateCatalogStatus(Discovery);
	Coordinator.InitializeRequest(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Restored));
	const FMattekarRenditionFamilyStatus& Available =
		Coordinator.GetStatus().Families[WorldArtIndex];
	TestEqual(TEXT("Restored request elevates to accepted Restored terrain"),
		Available.Effective, EMattekarRenditionChoiceV1::Restored);
	TestEqual(TEXT("exact World Art resolution has no fallback reason"),
		Available.FallbackReason, FName());

	Coordinator.SetWorldArtPresentationDemand(false);
	const FMattekarRenditionFamilyStatus& Disabled =
		Coordinator.GetStatus().Families[WorldArtIndex];
	TestEqual(TEXT("suppressed World Art demand fails closed to Classic"),
		Disabled.Effective, EMattekarRenditionChoiceV1::Classic);
	TestEqual(TEXT("World Art demand suppression is inspectable"),
		Disabled.FallbackReason, FName(TEXT("QualityOff")));
	TestEqual(TEXT("suppressed World Art demand preserves the saved request"),
		Disabled.Requested, EMattekarRenditionChoiceV1::Restored);
	Coordinator.SetWorldArtPresentationDemand(true);
	TestEqual(TEXT("re-enabled World Art demand restores the Restored effective"),
		Coordinator.GetStatus().Families[WorldArtIndex].Effective,
		EMattekarRenditionChoiceV1::Restored);

	// Safety: with no Restored World Art provider (Classic-only mask) a Restored request stays
	// Classic, so the setup/contextual mesh consumers -- which have no Restored provider -- keep
	// resolving Classic. Only an admitted Restored provider (the terrain slice) elevates World Art.
	FMattekarRenditionCoordinator ClassicOnly;
	FMattekarRenditionStatusSnapshot DiscoveryClassic = Discovery;
	DiscoveryClassic.Families[WorldArtIndex].AvailableMask = 0x01u;
	ClassicOnly.UpdateCatalogStatus(DiscoveryClassic);
	ClassicOnly.InitializeRequest(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Restored));
	const FMattekarRenditionFamilyStatus& NoProvider =
		ClassicOnly.GetStatus().Families[WorldArtIndex];
	TestEqual(TEXT("Restored request with no Restored World Art provider stays Classic"),
		NoProvider.Effective, EMattekarRenditionChoiceV1::Classic);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionFallbackOrderTest,
	"Mattekar.Rendition.P1C.DeterministicFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionFallbackOrderTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> A = RegisterScripted(Coordinator, TEXT("A"),
		1u << 0, { EScriptedPrepare::Failed, EScriptedPrepare::Ready });
	TSharedRef<FScriptedParticipant> B = RegisterScripted(Coordinator, TEXT("B"),
		1u << 1, { EScriptedPrepare::Ready, EScriptedPrepare::Ready });
	FString Error;
	TestTrue(TEXT("transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored),
		EMattekarRenditionCause::Rendition, 20.0, Error));
	TestEqual(TEXT("fallback advances exactly once"),
		Coordinator.GetStatus().AttemptIndex, 1);
	TestTrue(TEXT("second attempt becomes ready"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::ReadyToCommit);
	TestEqual(TEXT("both participants prepared twice"), A->PrepareCount + B->PrepareCount, 4);
	TestTrue(TEXT("plan identity binds attempt"),
		Coordinator.GetStatus().PlanIdentity.Contains(TEXT(":a1:")));
	Coordinator.OnBeginFrame(20.1);
	TestEqual(TEXT("one atomic commit each"), A->CommitCount + B->CommitCount, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionFailedCandidateDownwardFallbackTest,
	"Mattekar.Rendition.P2.FailedCandidateDownwardFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionFailedCandidateDownwardFallbackTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	FMattekarRenditionStatusSnapshot Discovery;
	Discovery.Families.SetNum(8);
	for (int32 Index = 0; Index < Discovery.Families.Num(); ++Index)
	{
		Discovery.Families[Index].Family = static_cast<EMattekarRenditionFamily>(Index);
		Discovery.Families[Index].AvailableMask = 1u;
	}
	const int32 EnvironmentIndex = static_cast<int32>(EMattekarRenditionFamily::Environment);
	Discovery.Families[EnvironmentIndex].AvailableMask =
		(1u << static_cast<uint8>(EMattekarRenditionChoiceV1::Classic)) |
		(1u << static_cast<uint8>(EMattekarRenditionChoiceV1::Restored));
	Coordinator.UpdateCatalogStatus(Discovery);
	TSharedRef<FScriptedParticipant> Biome = RegisterScripted(
		Coordinator, TEXT("Biome"), 1u << EnvironmentIndex,
		{ EScriptedPrepare::Failed, EScriptedPrepare::Ready });
	FString Error;
	TestTrue(TEXT("Restored transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored),
		EMattekarRenditionCause::Rendition, 25.0, Error));
	TestEqual(TEXT("failed required Restored candidate retries once"),
		Coordinator.GetStatus().AttemptIndex, 1);
	TestEqual(TEXT("first attempt selects Restored"),
		Biome->Contexts[0].ProposedEffective.Get(EMattekarRenditionFamily::Environment),
		EMattekarRenditionChoiceV1::Restored);
	TestEqual(TEXT("retry selects the admitted Classic fallback"),
		Biome->Contexts[1].ProposedEffective.Get(EMattekarRenditionFamily::Environment),
		EMattekarRenditionChoiceV1::Classic);
	const FMattekarRenditionFamilyStatus& Environment =
		Coordinator.GetStatus().Families[EnvironmentIndex];
	TestEqual(TEXT("status reports the effective fallback"), Environment.Effective,
		EMattekarRenditionChoiceV1::Classic);
	TestEqual(TEXT("status reports why the candidate fell back"), Environment.FallbackReason,
		FName(TEXT("CandidatePrepareFailedDownwardFallback")));
	Coordinator.OnBeginFrame(25.1);
	TestEqual(TEXT("fallback generation commits"),
		Coordinator.GetStatus().CommittedGeneration, int64{2});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCallbackIdentityTest,
	"Mattekar.Rendition.P1C.DuplicateAndStaleCallbacks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCallbackIdentityTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> A = RegisterScripted(
		Coordinator, TEXT("A"), 1u << 0, { EScriptedPrepare::Hold, EScriptedPrepare::Ready });
	TSharedRef<FScriptedParticipant> B = RegisterScripted(
		Coordinator, TEXT("B"), 1u << 1, { EScriptedPrepare::Hold, EScriptedPrepare::Ready });
	FString Error;
	Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Restored), EMattekarRenditionCause::Rendition, 30.0, Error);
	A->ReadyHeld(0);
	A->ReadyHeld(0);
	A->FailHeld(0);
	TestEqual(TEXT("contradictory terminals counted"),
		Coordinator.GetStatus().DuplicateTerminalCallbacks, 2);
	Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Remastered), EMattekarRenditionCause::Rendition, 30.1, Error);
	A->ReadyHeld(1);
	B->ReadyHeld(1);
	TestTrue(TEXT("newer Apply replaces old transaction"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::ReadyToCommit);
	B->ReadyHeld(0);
	TestEqual(TEXT("late old callback rejected"), Coordinator.GetStatus().StaleCallbacks, 1);
	Coordinator.OnBeginFrame(30.2);
	TestEqual(TEXT("only latest generation is committed"),
		Coordinator.GetStatus().CommittedGeneration, int64{3});
	TestEqual(TEXT("participant A commits only the latest generation"),
		A->LastCommittedGeneration, uint64{3});
	TestEqual(TEXT("participant B commits only the latest generation"),
		B->LastCommittedGeneration, uint64{3});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionAbortTimeoutTest,
	"Mattekar.Rendition.P1C.AbortAcknowledgementTimeout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionAbortTimeoutTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> A = RegisterScripted(
		Coordinator, TEXT("A"), 1u << 0, { EScriptedPrepare::Ready });
	A->bAcknowledgeAbort = false;
	TSharedRef<FScriptedParticipant> B = RegisterScripted(
		Coordinator, TEXT("B"), 1u << 1, { EScriptedPrepare::Hold });
	TSharedPtr<FScriptedParticipant> Late;
	A->OnPrepare = [&]()
	{
		Late = RegisterScripted(
			Coordinator, TEXT("Late"), 1u << 2, { EScriptedPrepare::Ready });
	};
	FString Error;
	Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Remastered), EMattekarRenditionCause::Rendition, 40.0, Error);
	Coordinator.OnBeginFrame(55.0);
	TestTrue(TEXT("prepare timeout enters abort wait"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::WaitingForAbort);
	Coordinator.OnBeginFrame(57.1);
	TestTrue(TEXT("missed acknowledgement blocks owner"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::AbortUnresponsive);
	TestEqual(TEXT("previous generation remains committed"),
		Coordinator.GetStatus().CommittedGeneration, int64{1});
	TestEqual(TEXT("no partial commit"), A->CommitCount, 0);
	TestEqual(TEXT("pending Prepare receives Abort"), B->AbortCount, 1);
	TestFalse(TEXT("pending Prepare abort carries a null handle"), B->AbortedHandle.IsValid());
	TestEqual(TEXT("blocked status reports the current registration count"),
		Coordinator.GetStatus().ParticipantCount, 3);
	FMattekarRenditionStatusSnapshot DiscoveryFailure;
	DiscoveryFailure.FailureReason = TEXT("DiscoveryFailedAfterAbort");
	Coordinator.UpdateCatalogStatus(DiscoveryFailure);
	TestTrue(TEXT("abort failure remains typed after discovery failure"),
		Coordinator.GetStatus().FailureReason.Contains(TEXT("AbortAcknowledgementTimeout")) &&
		Coordinator.GetStatus().FailureReason.Contains(TEXT("DiscoveryFailedAfterAbort")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionSnapshotBoundsTest,
	"Mattekar.Rendition.P1C.ParticipantSnapshotBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionSnapshotBoundsTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> Participant = RegisterScripted(
		Coordinator, TEXT("Oversized"), 1u << 0, { EScriptedPrepare::Ready });
	Participant->ResidentKeys.SetNum(
		FMattekarRenditionP1Limits::MaxResidentKeysPerParticipant + 1);
	for (int32 Index = 0; Index < Participant->ResidentKeys.Num(); ++Index)
	{
		Participant->ResidentKeys[Index] = static_cast<uint64>(Index);
	}
	FString Error;
	Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Restored), EMattekarRenditionCause::Residency, 60.0, Error);
	TestTrue(TEXT("oversized snapshot retains previous generation"),
		Coordinator.GetStatus().State ==
			EMattekarRenditionTransitionState::RetainedPreviousGeneration);
	TestEqual(TEXT("Prepare never receives oversized snapshot"), Participant->PrepareCount, 0);
	TestEqual(TEXT("committed generation is unchanged"),
		Coordinator.GetStatus().CommittedGeneration, int64{1});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCallbackBoundTest,
	"Mattekar.Rendition.P1C.TerminalCallbackBound",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCallbackBoundTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> Participant = RegisterScripted(
		Coordinator, TEXT("Flooded"), 1u << 0, { EScriptedPrepare::Hold });
	RegisterScripted(Coordinator, TEXT("Pending"), 1u << 1,
		{ EScriptedPrepare::Hold });
	FString Error;
	Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Restored), EMattekarRenditionCause::Residency, 70.0, Error);
	for (int32 Index = 0;
		Index <= FMattekarRenditionP1Limits::MaxTerminalCallbacksPerTransaction;
		++Index)
	{
		Participant->ReadyHeld(0);
	}
	TestTrue(TEXT("callback overflow retains the previous generation"),
		Coordinator.GetStatus().State ==
			EMattekarRenditionTransitionState::RetainedPreviousGeneration);
	TestEqual(TEXT("callback count saturates at bound plus one"),
		Coordinator.GetStatus().TerminalCallbacks,
		FMattekarRenditionP1Limits::MaxTerminalCallbacksPerTransaction + 1);
	TestEqual(TEXT("previous generation remains committed"),
		Coordinator.GetStatus().CommittedGeneration, int64{1});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCallbackOrderTest,
	"Mattekar.Rendition.P1C.CallbackOrderInvariant",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCallbackOrderTest::RunTest(const FString&)
{
	auto Resolve = [](bool bReverse)
	{
		FMattekarRenditionCoordinator Coordinator;
		TSharedRef<FScriptedParticipant> A = RegisterScripted(
			Coordinator, TEXT("A"), 1u << 0,
			{ EScriptedPrepare::Hold, EScriptedPrepare::Ready });
		TSharedRef<FScriptedParticipant> B = RegisterScripted(
			Coordinator, TEXT("B"), 1u << 1,
			{ EScriptedPrepare::Hold, EScriptedPrepare::Ready });
		FString Error;
		Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Restored), EMattekarRenditionCause::Rendition,
			90.0, Error);
		(bReverse ? B : A)->FailHeld(0);
		(bReverse ? A : B)->FailHeld(0);
		return Coordinator.GetStatus().PlanIdentity;
	};
	TestEqual(TEXT("terminal callback order produces the same fallback plan"),
		Resolve(false), Resolve(true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionPrepareReentrancyTest,
	"Mattekar.Rendition.P1C.PrepareReentrancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionPrepareReentrancyTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> A = RegisterScripted(
		Coordinator, TEXT("A"), 1u << 0,
		{ EScriptedPrepare::Ready, EScriptedPrepare::Ready });
	TSharedRef<FScriptedParticipant> B = RegisterScripted(
		Coordinator, TEXT("B"), 1u << 1,
		{ EScriptedPrepare::Ready, EScriptedPrepare::Ready });
	bool bReentered = false;
	A->OnPrepare = [&Coordinator, &bReentered]()
	{
		if (!bReentered)
		{
			bReentered = true;
			FString Error;
			Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
				EMattekarRenditionChoiceV1::Remastered),
				EMattekarRenditionCause::Rendition, 100.1, Error);
		}
	};
	FString Error;
	Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Restored), EMattekarRenditionCause::Rendition,
		100.0, Error);
	TestTrue(TEXT("reentrant Apply serializes to a ready replacement"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::ReadyToCommit);
	TestEqual(TEXT("both participants prepare both serialized transactions"),
		A->PrepareCount + B->PrepareCount, 4);
	Coordinator.OnBeginFrame(100.2);
	TestEqual(TEXT("only replacement generation commits"),
		Coordinator.GetStatus().CommittedGeneration, int64{3});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCommitReentrancyTest,
	"Mattekar.Rendition.P1C.CommitReentrancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCommitReentrancyTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> A = RegisterScripted(
		Coordinator, TEXT("A"), 1u << 0,
		{ EScriptedPrepare::Ready, EScriptedPrepare::Ready });
	TSharedRef<FScriptedParticipant> B = RegisterScripted(
		Coordinator, TEXT("B"), 1u << 1,
		{ EScriptedPrepare::Ready, EScriptedPrepare::Ready });
	bool bReentered = false;
	A->OnCommit = [&Coordinator, &bReentered]()
	{
		if (!bReentered)
		{
			bReentered = true;
			FString Error;
			Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
				EMattekarRenditionChoiceV1::Remastered),
				EMattekarRenditionCause::Rendition, 110.1, Error);
		}
	};
	FString Error;
	Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Restored), EMattekarRenditionCause::Rendition,
		110.0, Error);
	Coordinator.OnBeginFrame(110.1);
	TestEqual(TEXT("all participants finish the first atomic commit"),
		A->LastCommittedGeneration + B->LastCommittedGeneration, uint64{4});
	TestTrue(TEXT("reentrant Apply waits as the next ready generation"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::ReadyToCommit);
	Coordinator.OnBeginFrame(110.2);
	TestEqual(TEXT("queued generation commits on the next frame"),
		Coordinator.GetStatus().CommittedGeneration, int64{3});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCatalogEpochTest,
	"Mattekar.Rendition.P1C.CatalogEpochReplacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCatalogEpochTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	Coordinator.InitializeRequest(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Classic));
	FMattekarRenditionStatusSnapshot InitialCatalog;
	InitialCatalog.CatalogSnapshotId = TEXT("catalog-a");
	Coordinator.UpdateCatalogStatus(InitialCatalog);
	TSharedRef<FScriptedParticipant> Participant = RegisterScripted(
		Coordinator, TEXT("Epoch"), 1u << 0,
		{ EScriptedPrepare::Hold, EScriptedPrepare::Hold });
	FString Error;
	Coordinator.RequestTransition(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Restored), EMattekarRenditionCause::Rendition, 80.0, Error);
	const int64 FirstToken = Coordinator.GetStatus().TransactionToken;
	FMattekarRenditionStatusSnapshot ChangedCatalog;
	ChangedCatalog.CatalogSnapshotId = TEXT("catalog-b");
	Coordinator.UpdateCatalogStatus(ChangedCatalog);
	TestEqual(TEXT("catalog change increments epoch"),
		Coordinator.GetStatus().CatalogEpoch, int64{2});
	TestTrue(TEXT("catalog change replaces the old transaction"),
		Coordinator.GetStatus().TransactionToken > FirstToken);
	Participant->ReadyHeld(0);
	TestEqual(TEXT("old-epoch completion is stale"),
		Coordinator.GetStatus().StaleCallbacks, 1);
	Participant->ReadyHeld(1);
	TestTrue(TEXT("new-epoch completion can commit"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::ReadyToCommit);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionAcknowledgedAbortReleaseTest,
	"Mattekar.Rendition.P1D.AcknowledgedAbortReleasesPreparedHandles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionAcknowledgedAbortReleaseTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> Ready = RegisterScripted(
		Coordinator, TEXT("Ready"), 1u << 0, { EScriptedPrepare::Ready });
	RegisterScripted(
		Coordinator, TEXT("Held"), 1u << 1, { EScriptedPrepare::Hold });
	FString Error;
	TestTrue(TEXT("transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored),
		EMattekarRenditionCause::Rendition, 120.0, Error));
	const double FirstTimeout = 120.0 + FMattekarRenditionP1Limits::PrepareDeadlineSeconds + 0.1;
	Coordinator.OnBeginFrame(FirstTimeout);
	TestEqual(TEXT("prepared participant acknowledged Abort"), Ready->AbortCount, 1);
	TestFalse(TEXT("acknowledged Abort releases the prepared handle"),
		Ready->AbortedHandle.IsValid());
	TestTrue(TEXT("first timeout retries the same request"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::Preparing);
	Coordinator.OnBeginFrame(
		FirstTimeout + FMattekarRenditionP1Limits::PrepareDeadlineSeconds + 0.1);
	TestTrue(TEXT("a timed out retry retains the previous generation"),
		Coordinator.GetStatus().State ==
			EMattekarRenditionTransitionState::RetainedPreviousGeneration);
	TestEqual(TEXT("retry also releases its prepared handle"), Ready->AbortCount, 2);
	TestEqual(TEXT("the request is retried once, not again"), Ready->PrepareCount, 2);
	TestEqual(TEXT("timed out transactions publish nothing"),
		Coordinator.GetStatus().CommittedGeneration, int64{1});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionTimeoutRetryTest,
	"Mattekar.Rendition.P1D.PrepareTimeoutRetriesOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionTimeoutRetryTest::RunTest(const FString&)
{
	// #4069: a startup prepare that misses its deadline during a transient stall retries the
	// same request with a fresh deadline and commits, rather than retaining Classic for the
	// rest of the session.
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> Fast = RegisterScripted(
		Coordinator, TEXT("Fast"), 1u << 0, { EScriptedPrepare::Ready });
	TSharedRef<FScriptedParticipant> Slow = RegisterScripted(
		Coordinator, TEXT("Slow"), 1u << 1, { EScriptedPrepare::Hold });
	const FMattekarRenditionRequestVector Request =
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored);
	FString Error;
	TestTrue(TEXT("transition starts"), Coordinator.RequestTransition(
		Request, EMattekarRenditionCause::Rendition, 200.0, Error));
	const int64 FirstGeneration = Coordinator.GetStatus().RequestedGeneration;
	const double Timeout = 200.0 + FMattekarRenditionP1Limits::PrepareDeadlineSeconds + 0.1;
	Coordinator.OnBeginFrame(Timeout);
	TestTrue(TEXT("timeout starts a retry"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::Preparing);
	TestTrue(TEXT("retry is a new generation"),
		Coordinator.GetStatus().RequestedGeneration > FirstGeneration);
	TestEqual(TEXT("retry keeps the original cause"),
		static_cast<uint8>(Coordinator.GetStatus().Cause),
		static_cast<uint8>(EMattekarRenditionCause::Rendition));
	if (!TestEqual(TEXT("slow participant is asked again"), Slow->PrepareCount, 2))
	{
		return false;
	}
	TestTrue(TEXT("retry keeps the requested rendition"),
		Slow->Contexts[1].Request == Request);
	TestTrue(TEXT("retry has a fresh deadline"),
		Slow->Contexts[1].DeadlineSeconds > Timeout);

	Coordinator.OnBeginFrame(Timeout + 1.0);
	TestTrue(TEXT("retry is still within its deadline"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::Preparing);
	Slow->ReadyHeld(1);
	Coordinator.OnBeginFrame(Timeout + 2.0);
	TestEqual(TEXT("retry commits"), Coordinator.GetStatus().CommittedGeneration,
		Coordinator.GetStatus().RequestedGeneration);
	TestEqual(TEXT("both participants commit once"), Fast->CommitCount + Slow->CommitCount, 2);

	// A fresh request after a retry earns its own retry.
	TestTrue(TEXT("second transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Classic),
		EMattekarRenditionCause::Rendition, 300.0, Error));
	const double SecondTimeout = 300.0 + FMattekarRenditionP1Limits::PrepareDeadlineSeconds + 0.1;
	const int64 SecondGeneration = Coordinator.GetStatus().RequestedGeneration;
	Coordinator.OnBeginFrame(SecondTimeout, /*bHoldPrepareDeadline=*/true);
	TestEqual(TEXT("a held deadline retries nothing"),
		Coordinator.GetStatus().RequestedGeneration, SecondGeneration);
	Coordinator.OnBeginFrame(SecondTimeout);
	TestTrue(TEXT("a new request's timeout is a new generation"),
		Coordinator.GetStatus().RequestedGeneration > SecondGeneration);
	TestTrue(TEXT("a new request's timeout retries again"),
		Coordinator.GetStatus().State == EMattekarRenditionTransitionState::Preparing);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionParticipantJoinSnapshotTest,
	"Mattekar.Rendition.P1D.ParticipantAndResidencySnapshotsFrozen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionParticipantJoinSnapshotTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> A = RegisterScripted(
		Coordinator, TEXT("A"), 1u << 0,
		{ EScriptedPrepare::Failed, EScriptedPrepare::Ready });
	TSharedRef<FScriptedParticipant> B = RegisterScripted(
		Coordinator, TEXT("B"), 1u << 1,
		{ EScriptedPrepare::Ready, EScriptedPrepare::Ready });
	A->ResidentKeys = {7, 3};
	B->ResidentKeys = {5};
	TSharedPtr<FScriptedParticipant> Late;
	bool bMutatedSnapshotInputs = false;
	A->OnPrepare = [&]()
	{
		if (!bMutatedSnapshotInputs)
		{
			bMutatedSnapshotInputs = true;
			A->ResidentKeys = {99};
			B->ResidentKeys = {88};
			Late = RegisterScripted(
				Coordinator, TEXT("Late"), 1u << 2, { EScriptedPrepare::Ready });
		}
	};
	FString Error;
	TestTrue(TEXT("transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored),
		EMattekarRenditionCause::Residency, 130.0, Error));
	TestTrue(TEXT("late participant registered during the first Prepare"),
		Late.IsValid());
	TestEqual(TEXT("active participant count stays on the frozen snapshot"),
		Coordinator.GetStatus().ParticipantCount, 2);
	TestTrue(TEXT("fallback reuses the first participant residency snapshot"),
		A->Contexts[1].ResidentKeys == TArray<uint64>({3, 7}));
	TestTrue(TEXT("fallback reuses the second participant residency snapshot"),
		B->Contexts[1].ResidentKeys == TArray<uint64>({5}));
	Coordinator.OnBeginFrame(130.1);
	TestEqual(TEXT("late participant is not added to the active snapshot"),
		Late->CommitCount, 0);
	TestTrue(TEXT("resident keys remain the start-time snapshot"),
		A->Contexts[0].ResidentKeys == A->Contexts[1].ResidentKeys);
	TestEqual(TEXT("start-time participants commit atomically"),
		A->CommitCount + B->CommitCount, 2);
	TestEqual(TEXT("idle status returns to the registered participant count"),
		Coordinator.GetStatus().ParticipantCount, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionSnapshotObserverReentrancyTest,
	"Mattekar.Rendition.P1D.SnapshotObserverReentrancyQueuesReplacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionSnapshotObserverReentrancyTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> A = RegisterScripted(
		Coordinator, TEXT("A"), 1u << 0, { EScriptedPrepare::Ready });
	TSharedRef<FScriptedParticipant> B = RegisterScripted(
		Coordinator, TEXT("B"), 1u << 1, { EScriptedPrepare::Ready });
	bool bReentered = false;
	bool bReplacementAccepted = false;
	FString ReentrantError;
	A->OnGetResidentKeys = [&]()
	{
		if (!bReentered)
		{
			bReentered = true;
			bReplacementAccepted = Coordinator.RequestTransition(
				FMattekarRenditionRequestVector::Uniform(
					EMattekarRenditionChoiceV1::Remastered),
				EMattekarRenditionCause::Residency, 135.1, ReentrantError);
		}
	};
	FString Error;
	TestTrue(TEXT("outer transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored),
		EMattekarRenditionCause::Rendition, 135.0, Error));
	TestTrue(TEXT("snapshot observer queues the replacement"), bReplacementAccepted);
	TestEqual(TEXT("only the replacement dispatches Prepare"),
		A->PrepareCount + B->PrepareCount, 2);
	TestTrue(TEXT("Prepare sees the replacement request"),
		A->Contexts[0].Request == FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Remastered));
	Coordinator.OnBeginFrame(135.2);
	TestEqual(TEXT("replacement commits without snapshot corruption"),
		Coordinator.GetStatus().CommittedGeneration, int64{3});
	TestEqual(TEXT("both frozen participants commit exactly once"),
		A->CommitCount + B->CommitCount, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionReregistrationIdentityTest,
	"Mattekar.Rendition.P1D.ReregistrationRejectsStaleCallbacks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionReregistrationIdentityTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> A = RegisterScripted(
		Coordinator, TEXT("A"), 1u << 0,
		{ EScriptedPrepare::Hold, EScriptedPrepare::Hold });
	TSharedRef<FScriptedParticipant> Old = RegisterScripted(
		Coordinator, TEXT("Replaceable"), 1u << 1, { EScriptedPrepare::Hold });
	FString Error;
	TestTrue(TEXT("first transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored),
		EMattekarRenditionCause::Residency, 140.0, Error));
	TestTrue(TEXT("active participant unregisters safely"),
		Coordinator.UnregisterParticipant(TEXT("Replaceable"), 140.1, Error));
	TestTrue(TEXT("unregister retains the previous generation"),
		Coordinator.GetStatus().State ==
			EMattekarRenditionTransitionState::RetainedPreviousGeneration);
	TSharedRef<FScriptedParticipant> Replacement = RegisterScripted(
		Coordinator, TEXT("Replaceable"), 1u << 1, { EScriptedPrepare::Hold });
	TestTrue(TEXT("replacement transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Remastered),
		EMattekarRenditionCause::Residency, 140.2, Error));
	Old->ReadyHeld(0);
	TestEqual(TEXT("old instance callback is rejected by transaction identity"),
		Coordinator.GetStatus().StaleCallbacks, 1);
	TestEqual(TEXT("replacement remains pending after the stale callback"),
		Replacement->CommitCount, 0);
	A->ReadyHeld(1);
	Replacement->ReadyHeld(0);
	Coordinator.OnBeginFrame(140.3);
	TestEqual(TEXT("old participant never commits"), Old->CommitCount, 0);
	TestEqual(TEXT("replacement commits exactly once"), Replacement->CommitCount, 1);
	TestEqual(TEXT("new transaction advances generation"),
		Coordinator.GetStatus().CommittedGeneration, int64{3});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionContinuityRebaseTest,
	"Mattekar.Rendition.P1D.LongPrepareRebasesContinuity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionContinuityRebaseTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	TSharedRef<FScriptedParticipant> Participant = RegisterScripted(
		Coordinator, TEXT("Rebase"), 1u << 0, { EScriptedPrepare::Hold });
	Participant->ContinuityBytes = {1, 2};
	FString Error;
	TestTrue(TEXT("transition starts"), Coordinator.RequestTransition(
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored),
		EMattekarRenditionCause::Rendition, 150.0, Error));
	Participant->ContinuityBytes = {8, 9};
	Participant->ReadyHeld(0);
	Coordinator.OnBeginFrame(150.1);
	TestEqual(TEXT("commit rebases continuity exactly once"),
		Participant->RebaseCount, 1);
	TestTrue(TEXT("Prepare received the bounded start-time continuity"),
		Participant->Contexts[0].ContinuitySnapshot == TArray<uint8>({1, 2}));
	TestTrue(TEXT("Rebase observes current continuity before commit"),
		Participant->ContinuityObservedAtRebase == TArray<uint8>({8, 9}));
	TestEqual(TEXT("rebased transaction commits atomically"),
		Coordinator.GetStatus().CommittedGeneration, int64{2});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionOwnerBlockTest,
	"Mattekar.Rendition.P1D.OwnerBlockRequiresNewCoordinator",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionOwnerBlockTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Blocked;
	Blocked.BlockOwnerAtInitialization(TEXT("SyntheticOwnerFailure"));
	FMattekarRenditionStatusSnapshot DiscoveryFailure;
	DiscoveryFailure.FailureReason = TEXT("SyntheticDiscoveryFailure");
	Blocked.UpdateCatalogStatus(DiscoveryFailure);
	FString Error;
	TestFalse(TEXT("blocked owner rejects transitions"),
		Blocked.RequestTransition(FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Restored),
			EMattekarRenditionCause::Rendition, 160.0, Error));
	TestTrue(TEXT("owner block is typed and visible"),
		Blocked.GetStatus().State == EMattekarRenditionTransitionState::OwnerBlocked &&
		Blocked.GetStatus().FailureReason.Contains(TEXT("SyntheticOwnerFailure")) &&
		Blocked.GetStatus().FailureReason.Contains(TEXT("SyntheticDiscoveryFailure")));

	FMattekarRenditionCoordinator Restarted;
	RegisterScripted(Restarted, TEXT("Recovered"), 1u << 0, { EScriptedPrepare::Ready });
	TestTrue(TEXT("new owner lifetime accepts transitions"),
		Restarted.RequestTransition(FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Restored),
			EMattekarRenditionCause::Rendition, 160.1, Error));
	Restarted.OnBeginFrame(160.2);
	TestEqual(TEXT("new owner lifetime commits"),
		Restarted.GetStatus().CommittedGeneration, int64{2});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCallbackLifetimeTest,
	"Mattekar.Rendition.P1D.CallbackLifetimeGuardsTeardown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCallbackLifetimeTest::RunTest(const FString&)
{
	TSharedPtr<FScriptedParticipant> DeferredPrepare;
	{
		TUniquePtr<FMattekarRenditionCoordinator> Coordinator =
			MakeUnique<FMattekarRenditionCoordinator>();
		DeferredPrepare = RegisterScripted(
			*Coordinator, TEXT("Deferred"), 1u << 0, { EScriptedPrepare::Hold });
		FString Error;
		TestTrue(TEXT("deferred transition starts"), Coordinator->RequestTransition(
			FMattekarRenditionRequestVector::Uniform(
				EMattekarRenditionChoiceV1::Restored),
			EMattekarRenditionCause::Rendition, 170.0, Error));
	}
	DeferredPrepare->ReadyHeld(0);
	DeferredPrepare->FailHeld(0);
	TestFalse(TEXT("destroyed owner ignores retained Prepare callbacks"),
		DeferredPrepare->LastPreparedHandle.IsValid());

	TSharedPtr<FScriptedParticipant> DeferredAbort;
	{
		TUniquePtr<FMattekarRenditionCoordinator> Coordinator =
			MakeUnique<FMattekarRenditionCoordinator>();
		DeferredAbort = RegisterScripted(
			*Coordinator, TEXT("Ready"), 1u << 0, { EScriptedPrepare::Ready });
		DeferredAbort->bAcknowledgeAbort = false;
		RegisterScripted(
			*Coordinator, TEXT("Held"), 1u << 1, { EScriptedPrepare::Hold });
		FString Error;
		TestTrue(TEXT("abort transition starts"), Coordinator->RequestTransition(
			FMattekarRenditionRequestVector::Uniform(
				EMattekarRenditionChoiceV1::Restored),
			EMattekarRenditionCause::Rendition, 180.0, Error));
		Coordinator->OnBeginFrame(
			180.0 + FMattekarRenditionP1Limits::PrepareDeadlineSeconds + 0.1);
		TestEqual(TEXT("participant retains one Abort acknowledgement"),
			DeferredAbort->AbortAcknowledgements.Num(), 1);
	}
	DeferredAbort->AbortAcknowledgements[0]();
	return true;
}

#endif
