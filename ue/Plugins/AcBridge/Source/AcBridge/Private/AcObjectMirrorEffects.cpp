// ============================================================================
// AcObjectMirror lights, particles, dissolves, and animation-hook effects (issue #524 split)
// ============================================================================

#include "AcEffectsDomain.h"
#include "AcSetupLightService.h"
#include "AcExteriorLightSchedule.h"
#include "AcFixtureLight.h"
#include "Engine/World.h"
#include "AcParticleGlowCard.h"
#include "AcParticleHazeCard.h"
#include "AcStaticParticles.h"
#include "Util/AcParticleMotionMath.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcSurfaceResponseDomain.h"          // ADR 0029 environment-state seam publisher
#include "AcEnvironmentInteractionDomain.h"   // ADR 0029 contact-frame seam publisher
#include "AcWaterDomain.h"                    // issue #1581 wading wake (bow spray)
#include "AcWorldStreamer.h"                  // #4225 a placed light's cell
#include "AcWeaponElementDomain.h"            // #3366 a set's tint on its weapons' lights
#include "AcSpellEffectDomain.h"              // #4742 a spell projectile's own light
#include "MattekarRenditionSubsystem.h"
#include "MattekarPlayerSettings.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeReader.h"    // v20 script-event ring (ReadScriptEvents)
#include "AcAssetLibrary.h"
#include "AcFrameContext.h"
#include "AcPresentationFrame.h"    // #4884 a stopped missile's lights
#include "AcDomainProfile.h"
#include "AcObjectMirrorEffectsInternal.h"
#include "Util/AcFrameMath.h"
#include "Util/AcWindGust.h"
#include "HAL/IConsoleManager.h"

#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/LightComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollectionInstance.h"

#include "AcBridgeLog.h"

namespace AcEffectsDomainPrivate
{
	FName ResolvePartAttachmentBone(const USkeletalMeshComponent* Mesh, int32 PartIndex)
	{
		if (Mesh == nullptr || PartIndex < 0)
		{
			return NAME_None;
		}
		// Cookless runtime rigs use PartNN; imported/cooked skeletal assets use bone_NN.
		// Passing a missing cooked name to a runtime rig silently attaches at the component root,
		// dropping the part's bind/animated translation (most visibly, portal emitters sink ~1.4 m).
		const FName RuntimeName(*FString::Printf(TEXT("Part%02d"), PartIndex));
		if (Mesh->GetBoneIndex(RuntimeName) != INDEX_NONE)
		{
			return RuntimeName;
		}
		const FName CookedName(*FString::Printf(TEXT("bone_%02d"), PartIndex));
		return Mesh->GetBoneIndex(CookedName) != INDEX_NONE ? CookedName : NAME_None;
	}

	FAcSetupEmitterMount ResolveSetupEmitterMount(AActor& Actor, const FAcEmitterSpec& Spec)
	{
		const ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(&Actor);
		USkeletalMeshComponent* Rig = Skeletal ? Skeletal->GetSkeletalMeshComponent() : nullptr;
		// Only a record with the raw hook offset can hang from the part; the baked one is measured from the root.
		const FName Bone = Spec.bHasPartOffset ? ResolvePartAttachmentBone(Rig, Spec.PartIndex) : NAME_None;
		if (Bone != NAME_None)
		{
			return {Rig, Bone, FTransform::Identity};
		}
		return {Actor.GetRootComponent(), NAME_None, AcUtil::ParticleSetupPartFrameUe(Spec)};
	}
}

namespace
{
	using AcEffectsDomainPrivate::MaxTrackedEffectEmitters;
	using AcEffectsDomainPrivate::ResolvePartAttachmentBone;
}

class FAcEffectsRenditionParticipant final : public IMattekarRenditionParticipant
{
public:
	explicit FAcEffectsRenditionParticipant(UAcEffectsDomain& InOwner) : Owner(&InOwner) {}
	virtual FName GetParticipantId() const override { return TEXT("effects.source_hooks"); }
	virtual uint8 GetFamilyMask() const override
	{
		return 1u << static_cast<uint8>(EMattekarRenditionFamily::Effects);
	}
	virtual void GetResidentKeys(TArray<uint64>& OutKeys) const override
	{
		if (Owner.IsValid()) { Owner->GetRenditionResidentKeys(OutKeys); }
		else { OutKeys.Reset(); }
	}
	virtual bool CaptureContinuity(TArray<uint8>& OutBytes) const override
	{
		return Owner.IsValid() && Owner->CaptureRenditionContinuity(OutBytes);
	}
	virtual void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) override
	{
		UAcEffectsDomain* Domain = Owner.Get();
		if (Domain == nullptr || Domain->RenditionSubsystem == nullptr ||
			Context.ResidentKeys.Num() > FMattekarRenditionP1Limits::MaxResidentKeysPerParticipant ||
			Prepared.Num() >= FMattekarRenditionP1Limits::MaxTerminalCallbacksPerTransaction)
		{
			Failed(TEXT("EffectsPrepareBoundedFailure"));
			return;
		}
		// CharacterPresentation owns the typed bundle resolution for these setup
		// keys. Effects stages only its object-local attachment ownership here;
		// resolving a second time would let a stale Effects row reject an otherwise
		// atomic character generation before CharacterPresentation retires it.
		uint64 Identity = 1099511628211ull;
		Identity = HashCombineFast(Identity, Context.CatalogEpoch);
		Identity = HashCombineFast(Identity, static_cast<uint64>(
			Context.ProposedEffective.Get(EMattekarRenditionFamily::Effects)));
		for (const uint64 Key : Context.ResidentKeys)
		{
			if (Key == 0 || Key > MAX_uint32)
			{
				Failed(TEXT("EffectsResidentKeyInvalid"));
				return;
			}
			Identity = HashCombineFast(Identity, Key);
		}
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Identity;
		Handle->AccountedBytes = Context.ResidentKeys.Num() * sizeof(uint64);
		Prepared.Add(Context.TransactionToken, Identity);
		Ready(Handle);
	}
	virtual bool RebaseContinuity(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) override
	{
		const uint64* Identity = Prepared.Find(Context.TransactionToken);
		if (Identity == nullptr || *Identity != Handle.PayloadIdentity || !Owner.IsValid())
		{
			return false;
		}
		TArray<uint8> Current;
		if (!Owner->CaptureRenditionContinuity(Current) ||
			Current.Num() > FMattekarRenditionP1Limits::MaxContinuityBytes)
		{
			return false;
		}
		// Effects stages no asset or actor-host snapshot. Typed effect resolution runs
		// when components are created; commit revokes existing visuals so they resolve
		// again. Host generations and setup membership can advance before that fence.
		return true;
	}
	virtual void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) override
	{
		uint64 Identity = 0;
		if (Prepared.RemoveAndCopyValue(Context.TransactionToken, Identity) &&
			Identity == Handle.PayloadIdentity && Owner.IsValid())
		{
			Owner->CommitRenditionGeneration(Context.ProposedGeneration);
		}
	}
	virtual void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override
	{
		Prepared.Remove(Context.TransactionToken);
		Acknowledge();
	}

private:
	TWeakObjectPtr<UAcEffectsDomain> Owner;
	TMap<uint64, uint64> Prepared;
};

void UAcEffectsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	WorldPreActorTickHandle = FWorldDelegates::OnWorldPreActorTick.AddUObject(
		this, &UAcEffectsDomain::OnWorldPreActorTick);
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	CharacterPresentation = Owner.GetDomain<UAcCharacterPresentationDomain>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	SurfaceResponse = Owner.GetDomain<UAcSurfaceResponseDomain>();
	EnvironmentInteraction = Owner.GetDomain<UAcEnvironmentInteractionDomain>();
	Water = Owner.GetDomain<UAcWaterDomain>();
	RenditionSubsystem = Owner.GetWorld() && Owner.GetWorld()->GetGameInstance()
		? Owner.GetWorld()->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>()
		: nullptr;
	SetupLightService = NewObject<UAcSetupLightService>(this);
	SetupLightService->Initialize(Assets);
	SetupLightService->BindStreamer(Owner.GetDomain<UAcWorldStreamer>());
	RegisterRenditionParticipant();
}

void UAcEffectsDomain::Deinitialize()
{
	FWorldDelegates::OnWorldPreActorTick.Remove(WorldPreActorTickHandle);
	WorldPreActorTickHandle.Reset();
	UnregisterRenditionParticipant();
	OnBridgeLost();
	StopEnvironmentalContactParticles(true);
	RenditionSubsystem = nullptr;
	EnvironmentInteraction = nullptr;
	SurfaceResponse = nullptr;
	CharacterPresentation = nullptr;
	LegacyView = nullptr;
	Mirror = nullptr;
	Assets = nullptr;
	Subsystem = nullptr;
}

void UAcEffectsDomain::RegisterRenditionParticipant()
{
	if (RenditionSubsystem == nullptr || RenditionParticipant.IsValid()) { return; }
	TSharedRef<FAcEffectsRenditionParticipant> Participant =
		MakeShared<FAcEffectsRenditionParticipant>(*this);
	FString Error;
	if (!RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcObjectMirror, Error,
			TEXT("effects participant registration failed: %s"), *Error);
		return;
	}
	RenditionParticipant = Participant;
}

void UAcEffectsDomain::UnregisterRenditionParticipant()
{
	if (RenditionSubsystem == nullptr || !RenditionParticipant.IsValid()) { return; }
	FString Error;
	if (!RenditionSubsystem->UnregisterParticipant(
		RenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcObjectMirror, Warning,
			TEXT("effects participant unregister failed: %s"), *Error);
	}
	RenditionParticipant.Reset();
}

void UAcEffectsDomain::GetRenditionResidentKeys(TArray<uint64>& OutKeys) const
{
	TSet<uint32> Unique;
	for (const TPair<uint32, FEffectActorState>& Pair : EffectStates)
	{
		if (Pair.Value.SetupId != 0) { Unique.Add(Pair.Value.SetupId); }
	}
	OutKeys.Reset(Unique.Num());
	for (const uint32 SetupId : Unique) { OutKeys.Add(SetupId); }
	OutKeys.Sort();
}

bool UAcEffectsDomain::CaptureRenditionContinuity(TArray<uint8>& OutBytes) const
{
	TArray<uint32> ObjectIds;
	EffectStates.GetKeys(ObjectIds);
	ObjectIds.Sort();
	uint64 Identity = 1469598103934665603ull;
	for (const uint32 ObjectId : ObjectIds)
	{
		const FEffectActorState& State = EffectStates[ObjectId];
		Identity = HashCombineFast(Identity, State.ObjectEpoch);
		Identity = HashCombineFast(Identity, State.ActorHostGeneration);
		Identity = HashCombineFast(Identity,
			(static_cast<uint64>(State.SetupId) << 32) | ObjectId);
	}
	OutBytes.SetNumUninitialized(sizeof(uint64) * 2);
	const uint64 Count = static_cast<uint64>(ObjectIds.Num());
	FMemory::Memcpy(OutBytes.GetData(), &Identity, sizeof(uint64));
	FMemory::Memcpy(OutBytes.GetData() + sizeof(uint64), &Count, sizeof(uint64));
	return true;
}

void UAcEffectsDomain::CommitRenditionGeneration(uint64)
{
	ClearNativeParticlePrimitives();
	StopEnvironmentalContactParticles(false);
	TArray<uint32> ActiveIds;
	EffectStates.GetKeys(ActiveIds);
	for (const uint32 ObjectId : ActiveIds) { RevokeObject(ObjectId); }
	if (Assets != nullptr) { Assets->InvalidateParticleRenditionCache(); }
	for (const auto& Weak : StaticParticlePrograms)
	{
		if (UAcStaticParticleComponent* Program = Weak.Get()) { Program->InvalidateVisuals(); }
	}
}

void UAcEffectsDomain::UpdateParticleCellAdmission(const FAcFrameContextV2& Ctx)
{
	const auto Presentation = Ctx.PresentationProvider.GetPresentationFrame();
	if (!Ctx.bInWorld || !Ctx.Frame || !Presentation)
	{
		ParticleCells.Reset();
		return;
	}
	if (!Ctx.bCharacterScene && (!Ctx.Reader || !Ctx.Reader->IsNative()))
	{
		ParticleCells.Consume(Ctx.Frame->particle_cells, Ctx.Frame->particles.epoch,
			Ctx.BridgeEpoch, Presentation->SourceEpoch.WorldEpoch);
		return;
	}

	// Effects runs before WorldStreamer. Use completed residency from the prior
	// tick while it belongs to the same world and accepted teleport.
	const UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	const auto World = Ctx.PresentationProvider.GetWorldPresentationContext();
	if (!Streamer || !World || !World->bCoherent || !Presentation->bCoherent ||
		!(World->SourceEpoch == Presentation->SourceEpoch))
	{
		ParticleCells.Reset();
		return;
	}
	Streamer->PublishParticleCellAdmission(*World, ParticleCells);
}

void UAcEffectsDomain::WakeStaticParticleProgramsForCells()
{
	// Only membership changes can make a rejected cell eligible; identical frames cost nothing.
	if (WokenParticleCellRevision == ParticleCells.GetRevision()) { return; }
	WokenParticleCellRevision = ParticleCells.GetRevision();
	for (const auto& Weak : StaticParticlePrograms)
	{
		if (UAcStaticParticleComponent* Program = Weak.Get()) { Program->WakeForCellEligibility(); }
	}
}

void UAcEffectsDomain::OnBridgeLost()
{
	ClearSessionParticlePrograms();
	ClearPlacedParticlePrograms();
	ClearSkyParticleRoots();
	ParticleViewSettings = {};
	ParticleCells.Reset();
	ClearNativeParticlePrimitives();
	NativeParticles.Reset();
	NativeParticleCursor = {};
	NativeParticleBridgeEpoch = 0;
	PendingStaticParticles.Reset();
	for (const auto& Weak : StaticParticlePrograms)
	{
		if (UAcStaticParticleComponent* Program = Weak.Get()) { Program->DestroyComponent(); }
	}
	StaticParticlePrograms.Reset();
	StaticParticleProgramPruneAt = 64;
	DistanceSleepingPrograms.Reset();
	bLastDistanceWakeCamValid = false;
	StopEnvironmentalContactParticles(false);
	if (Mirror != nullptr)
	{
		Mirror->AcknowledgeAllActorRetires(EAcActorRetireOwnerV1::Effects);
	}
	for (const TPair<uint64, TWeakObjectPtr<UAcParticleComponent>>& Pair : ScriptPersistentEmitters)
	{
		if (UAcParticleComponent* Emitter = Pair.Value.Get())
		{
			Emitter->Stop();
		}
	}
	EffectStates.Reset();
	ScriptPersistentEmitters.Reset();
	TransientEmitters.Reset();
	ActiveDissolves.Reset();
	ActorDissolveHold.Reset();
	CameraDissolveHold.Reset();
	CameraFadedHeldItems.Reset();
	TranslucencyHold.Reset();
	PartDissolveHold.Reset();
	HiddenDissolveSections.Reset();
	DissolveStuckSeconds.Reset();
	DissolveOverrides.Reset();
	DissolveMidSources.Reset();
	DissolveSourceRoots.Reset();
	FrontSurfaceStencils.Reset();
	FrontSurfaceComponents.Reset();
	ScriptEventsLastSeq = ~0u;
	ScriptEventsExtendedSeq = 0;
	++ScriptRingGeneration;
	ScriptSourceEpoch = {};
	ConfirmedScriptLifetimes.Reset();
	ScriptTransitionedObjectIds.Reset();
	ScriptEventFrame = {};
	bOriginalViewActive = false;
	if (SetupLightService != nullptr) { SetupLightService->Reset(); }
	InvalidateEnvironmentSeams();
}

// ADR 0029 P3 read-only effects seam intake -- a direct transcription of UAcWaterDomain's water
// intake gate. Counter-idempotent by (env generation, contact generation); rejects on
// invalid-environment, invalid-contacts, discontinuity, incomplete, then a same-source check
// (bridge/world/teleport epoch + source-frame serial). No contact-demand lease, no field, no effect
// mutation -- this only records whether the shared seam was coherently observed.
void UAcEffectsDomain::ConsumeEnvironmentSeams(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentContactFrame& Contacts)
{
	const bool bNewObservation =
		EnvironmentSeamStats.EnvironmentStateGeneration !=
			Environment.EnvironmentStateGeneration ||
		EnvironmentSeamStats.ContactGeneration != Contacts.ContactGeneration;
	EnvironmentSeamStats.EnvironmentStateGeneration = Environment.EnvironmentStateGeneration;
	EnvironmentSeamStats.ContactGeneration = Contacts.ContactGeneration;
	EnvironmentSeamStats.SourceFrameIndex = Contacts.SourceFrameIndex;
	EnvironmentSeamStats.BridgeEpoch = Environment.BridgeEpoch;
	EnvironmentSeamStats.WorldEpoch = Environment.WorldEpoch;
	EnvironmentSeamStats.TeleportSequence = Environment.TeleportSequence;
	EnvironmentSeamStats.ObservedMoverCount = 0;
	EnvironmentSeamStats.bCoherent = false;

	auto Reject = [&](EAcEffectsEnvironmentSeamStateV1 State, uint64& Counter)
	{
		EnvironmentSeamStats.State = State;
		if (bNewObservation)
		{
			++Counter;
		}
	};
	if (!Environment.bValid || !Environment.bWeatherValid)
	{
		Reject(EAcEffectsEnvironmentSeamStateV1::InvalidEnvironment,
			EnvironmentSeamStats.InvalidEnvironmentFrameCount);
		return;
	}
	if (!Contacts.bValid)
	{
		Reject(EAcEffectsEnvironmentSeamStateV1::InvalidContacts,
			EnvironmentSeamStats.InvalidContactFrameCount);
		return;
	}
	if (Contacts.bDiscontinuity)
	{
		Reject(EAcEffectsEnvironmentSeamStateV1::Discontinuity,
			EnvironmentSeamStats.DiscontinuityFrameCount);
		return;
	}
	if (Contacts.bIncomplete)
	{
		Reject(EAcEffectsEnvironmentSeamStateV1::Incomplete,
			EnvironmentSeamStats.IncompleteFrameCount);
		return;
	}
	const bool bSameSource =
		Contacts.SourceEpoch.BridgeEpoch == Environment.BridgeEpoch &&
		Contacts.SourceEpoch.WorldEpoch == Environment.WorldEpoch &&
		Contacts.SourceEpoch.LastAcceptedTeleportSequence == Environment.TeleportSequence &&
		Contacts.SourceFrameIndex == Environment.SourceFrameSerial;
	if (!bSameSource)
	{
		Reject(EAcEffectsEnvironmentSeamStateV1::SourceMismatch,
			EnvironmentSeamStats.SourceMismatchFrameCount);
		return;
	}

	EnvironmentSeamStats.State = EAcEffectsEnvironmentSeamStateV1::Coherent;
	EnvironmentSeamStats.bCoherent = true;
	EnvironmentSeamStats.ObservedMoverCount = static_cast<uint32>(Contacts.Movers.Num());
	if (bNewObservation)
	{
		++EnvironmentSeamStats.CoherentFrameCount;
	}
}

void UAcEffectsDomain::InvalidateEnvironmentSeams()
{
	AirborneParticleWind = FVector::ZeroVector;
	EnvironmentSeamStats.EnvironmentStateGeneration = 0;
	EnvironmentSeamStats.ContactGeneration = 0;
	EnvironmentSeamStats.SourceFrameIndex = 0;
	EnvironmentSeamStats.BridgeEpoch = 0;
	EnvironmentSeamStats.WorldEpoch = 0;
	EnvironmentSeamStats.TeleportSequence = 0;
	EnvironmentSeamStats.ObservedMoverCount = 0;
	EnvironmentSeamStats.State = EAcEffectsEnvironmentSeamStateV1::Unavailable;
	EnvironmentSeamStats.bCoherent = false;
}

// Public diagnostic getter. Effects consumes the PRIOR frame (it ticks before the seam publishers),
// so by the time this is read the live per-frame contact generation and source-frame index have
// intentionally advanced -- comparing them (as the water getter does for its current-frame intake)
// would reject every post-tick call. The meaningful stale-data check for a lagged read-only
// diagnostic is world identity: reject the stored coherent view only if the live owners have left
// the bridge/world/teleport epoch the observation came from (a teleport/reconnect/world reset), which
// means the lagged snapshot is from a different session. Bridge loss, Original View, and non-coherent
// frames additionally invalidate the stored stats directly in TickDomain/OnBridgeLost.
FAcEffectsEnvironmentSeamStatsV1 UAcEffectsDomain::GetEnvironmentSeamStats() const
{
	FAcEffectsEnvironmentSeamStatsV1 Result = EnvironmentSeamStats;
	if (!Result.bCoherent)
	{
		return Result;
	}
	auto RejectCurrent = [&](EAcEffectsEnvironmentSeamStateV1 State)
	{
		Result.State = State;
		Result.ObservedMoverCount = 0;
		Result.bCoherent = false;
	};
	if (!SurfaceResponse || !EnvironmentInteraction)
	{
		RejectCurrent(EAcEffectsEnvironmentSeamStateV1::Unavailable);
		return Result;
	}
	const FAcEnvironmentPresentationState& Environment =
		SurfaceResponse->GetEnvironmentPresentationState();
	if (!Environment.bValid || !Environment.bWeatherValid)
	{
		RejectCurrent(EAcEffectsEnvironmentSeamStateV1::InvalidEnvironment);
		return Result;
	}
	const FAcEnvironmentContactFrame& Contacts = EnvironmentInteraction->GetContactFrame();
	if (!Contacts.bValid)
	{
		RejectCurrent(EAcEffectsEnvironmentSeamStateV1::InvalidContacts);
		return Result;
	}
	const bool bSameWorld =
		Environment.BridgeEpoch == Result.BridgeEpoch &&
		Environment.WorldEpoch == Result.WorldEpoch &&
		Environment.TeleportSequence == Result.TeleportSequence &&
		Contacts.SourceEpoch.BridgeEpoch == Result.BridgeEpoch &&
		Contacts.SourceEpoch.WorldEpoch == Result.WorldEpoch &&
		Contacts.SourceEpoch.LastAcceptedTeleportSequence == Result.TeleportSequence;
	if (!bSameWorld)
	{
		RejectCurrent(EAcEffectsEnvironmentSeamStateV1::SourceMismatch);
	}
	return Result;
}

AActor* UAcEffectsDomain::FindMirroredActor(uint32 ObjectId) const
{
	return Mirror != nullptr ? Mirror->FindMirroredActor(ObjectId) : nullptr;
}

// Sample the foliage gust front once near the player. The contact resolver supplies the
// exposed peak velocity, including weather quality, shelter and reduced motion.
static FVector GustAtPlayer(const FAcFrameContextV2& Ctx, UMaterialParameterCollection* Collection,
	const FVector2D& Wind, const FVector& PeakVelocity)
{
	if (PeakVelocity.IsNearlyZero() || !Ctx.World || !Collection)
	{
		return PeakVelocity;
	}
	const UMaterialParameterCollectionInstance* Weather = Ctx.World->GetParameterCollectionInstance(Collection);
	if (!Weather)
	{
		return PeakVelocity;
	}
	AcWindGust::FState Field{};
	Field.Wind = Wind;
	FLinearColor Phase = FLinearColor::Transparent;
	Weather->GetVectorParameterValue(TEXT("WindPhaseOffset"), Phase);
	Weather->GetScalarParameterValue(TEXT("SnowWindBlend"), Field.SnowBlend);
	Field.PhaseOffset = FVector2D(Phase.R, Phase.G);
	const FVector Absolute = Ctx.PresentationFrame().PlayerUeLocation + FVector(Ctx.World->OriginLocation);
	const FVector Air = AcWindGust::AirVelocity(Field, FVector2D(Absolute.X, Absolute.Y), Ctx.World->GetTimeSeconds());
	const double PeakSpeed = FMath::Min(1.0, Wind.Size()) *
		(AcWindGust::SteadyAirCmPerSecond + AcWindGust::GustAirCmPerSecond);
	return PeakSpeed > UE_SMALL_NUMBER ? PeakVelocity * (Air.Size() / PeakSpeed) : FVector::ZeroVector;
}

void UAcEffectsDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	AcGlowCard::PollHotkey(GetWorld());
	AcHazeCard::PollHotkey(GetWorld());
	UAcSetupLightService::PollReviewHotkey(GetWorld());
	const bool bProfile = AcDomainProfile::IsEnabled();
	double MsView = 0.0, MsWake = 0.0, MsNative = 0.0, MsSeams = 0.0, MsPendingStatic = 0.0,
		MsSync = 0.0, MsScriptEvents = 0.0, MsDissolves = 0.0, MsLights = 0.0,
		MsPrune = 0.0;
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsView);
		UpdateParticleViewSettings(Ctx);
		UpdateParticleCellAdmission(Ctx);
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsWake);
		WakeStaticParticleProgramsForCells();
	}
	if (Mirror == nullptr || Assets == nullptr)
	{
		return;
	}
	// Native particle geometry is independent of mirror actor/rig residency and of
	// the character-presentation table. Adopt before any legacy setup/script admission.
	const bool bNativeVisible = !LegacyView ||
		LegacyView->GetNativePresentationMode() == EAcLegacyViewMode::Remastered;
	AirborneParticleWind = FVector::ZeroVector;
	if (bNativeVisible && Ctx.bInWorld && Ctx.PresentationFrame().bCoherent && SurfaceResponse &&
		Assets->GetRequestedEffectsRendition() == 2)
	{
		const FAcEnvironmentPresentationState& Environment = SurfaceResponse->GetEnvironmentPresentationState();
		const FVector Peak = ResolveEnvironmentalParticleWindVelocity(Environment, 1.0f,
			UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion());
		AirborneParticleWind = GustAtPlayer(Ctx, Assets->BiomeMotionMPC, Environment.SurfaceWind, Peak);
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsNative);
		TickNativeParticles(Ctx, bNativeVisible);
		UpdatePlacedParticlePrograms(Ctx, bNativeVisible);
	}
	if (!Ctx.bInWorld || !Ctx.PresentationFrame().bCoherent ||
		!Ctx.PresentationFrame().bObjectTableComplete)
	{
		uint32 DroppedScriptEvents = 0;
		FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
		if (Reader != nullptr)
		{
			TArray<AcScriptEvent> Discarded;
			FAcBridgeReader::FScriptEventReadResult ReadResult;
			Reader->ReadScriptEvents(ScriptEventsLastSeq, Discarded, ReadResult);
			DroppedScriptEvents = ReadResult.Dropped + Discarded.Num();
		}
		++ScriptRingGeneration;
		ScriptEventsExtendedSeq = 0;
		ConfirmedScriptLifetimes.Reset();
		ScriptEventFrame.SourceEpoch = Ctx.PresentationFrame().SourceEpoch;
		ScriptEventFrame.RingGeneration = ScriptRingGeneration;
		ScriptEventFrame.SequenceBefore = 0;
		ScriptEventFrame.SequenceAfter = 0;
		ScriptEventFrame.SourceFrameIndex = Ctx.PresentationFrame().SourceFrameIndex;
		ScriptEventFrame.Dropped = DroppedScriptEvents;
		ScriptEventFrame.bDiscontinuity = true;
		ScriptEventFrame.Events.Reset();
		InvalidateEnvironmentSeams();
		StopEnvironmentalContactParticles(false);
		return;
	}
	if (!bNativeVisible)
	{
		if (!bOriginalViewActive)
		{
			TArray<uint32> ActiveIds;
			EffectStates.GetKeys(ActiveIds);
			for (const uint32 ObjectId : ActiveIds) { RevokeObject(ObjectId); }
			for (const TWeakObjectPtr<UAcParticleComponent>& Weak : TransientEmitters)
			{
				if (UAcParticleComponent* Emitter = Weak.Get()) { Emitter->DestroyComponent(); }
			}
			TransientEmitters.Reset();
			bOriginalViewActive = true;
		}
		Mirror->AcknowledgeAllActorRetires(EAcActorRetireOwnerV1::Effects);
		FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
		if (Reader != nullptr)
		{
			TArray<AcScriptEvent> Discarded;
			FAcBridgeReader::FScriptEventReadResult ReadResult;
			Reader->ReadScriptEvents(ScriptEventsLastSeq, Discarded, ReadResult);
			if (ReadResult.bDiscontinuity)
			{
				++ScriptRingGeneration;
				ScriptEventsExtendedSeq = 0;
			}
			else
			{
				ScriptEventsExtendedSeq += Discarded.Num();
			}
		}
		ConfirmedScriptLifetimes.Reset();
		InvalidateEnvironmentSeams();
		StopEnvironmentalContactParticles(false);
		return;
	}
	bOriginalViewActive = false;
	// ADR 0029 P3 read-only seam intake. Effects ticks BEFORE EnvironmentInteraction/SurfaceResponse
	// (AcBridgeSubsystem registration order), so this reads the previous frame's env state + contact
	// frame; both come from that same prior frame, so they are internally same-source-consistent and
	// the gate reports Coherent. P3C consumes that completed pair for bounded contact bursts; the
	// accepted one-frame presentation lag is why emissions deduplicate by contact generation rather
	// than wall-clock tick count. Effects is intentionally not reordered.
	if (SurfaceResponse != nullptr && EnvironmentInteraction != nullptr)
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsSeams);
		const FAcEnvironmentPresentationState& Environment =
			SurfaceResponse->GetEnvironmentPresentationState();
		const FAcEnvironmentContactFrame& Contacts = EnvironmentInteraction->GetContactFrame();
		ConsumeEnvironmentSeams(Environment, Contacts);
		const bool bReducedMotion =
			UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion();
		// P3D is an environment-snapshot consumer, not a contact-work consumer. Keep existing
		// finite P3C bursts moving with the newest valid shared wind even on the routine transient
		// contact discontinuity frames that suppress new emissions.
		UpdateEnvironmentalContactParticleWind(Environment, Dt, bReducedMotion);
		// Issue #1581: the wading bow spray is a continuous body effect, not a per-generation
		// contact burst, so like the wind it runs every frame and rides through the transient
		// discontinuity frames below (the Water domain's wake holds through a missing sample).
		UpdateWadingSpray(bReducedMotion);
		if (EnvironmentSeamStats.bCoherent)
		{
			UpdateEnvironmentalContactDemand(&Environment, bReducedMotion);
			UpdateEnvironmentalContactParticles(Environment, Contacts, bReducedMotion);
		}
		// A non-coherent seam frame here is transient, NOT a teardown, so it must not stop the
		// effect. During normal play the contact producer flags bDiscontinuity every time the
		// live contact set changes -- a foot plants or lifts, a mover enters or leaves range --
		// and Effects also reads the PRIOR frame's env+contact pair, so their source indices only
		// line up on alternating frames. The gate therefore flaps Coherent<->Discontinuity every
		// few frames. The old StopEnvironmentalContactParticles(false) here wiped the per-foot
		// cadence tracks (reopening the ~0.32s footstep gate, so a single footfall sprayed a fresh
		// burst every few frames -- the flood) and DeactivateImmediate'd in-flight droplets
		// (clipping their arc -- the snow-like short life). Just skip this frame's emission: the
		// demand lease, cadence timing and in-flight droplets all persist, and emission resumes on
		// the next coherent frame. Genuine teardown (out of world, Original View, missing domains,
		// bridge loss) is still stopped hard by the surrounding branches and the lifecycle calls.
	}
	else
	{
		InvalidateEnvironmentSeams();
		StopEnvironmentalContactParticles(false);
	}
	{ AcDomainProfile::FScopedMs Scope(bProfile, MsPendingStatic); TickPendingStaticParticles(); }
	{ AcDomainProfile::FScopedMs Scope(bProfile, MsSync); SynchronizeMirroredEffects(Ctx); }
	Mirror->AcknowledgeAllActorRetires(EAcActorRetireOwnerV1::Effects);
	{ AcDomainProfile::FScopedMs Scope(bProfile, MsScriptEvents); ConsumeScriptEvents(Ctx); }
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsDissolves);
		ConsumeTranslucency(Ctx);
		ConsumePartTranslucency(Ctx);
		TickDissolves();
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsLights);
		if (SetupLightService != nullptr)
		{
			SetupLightService->UpdateSpawnedLights();
		}
	}
	{ AcDomainProfile::FScopedMs Scope(bProfile, MsPrune); PruneEmitterMaps(); }
	if (bProfile)
	{
		UE_LOG(LogAcObjectMirror, Log,
			TEXT("[effects-prof] states %d | view %.3f | wake %.3f | native %.3f | seams %.3f | pendingstatic %.3f | sync %.3f | scriptevents %.3f | dissolves %.3f | lights %.3f | prune %.3f"),
			EffectStates.Num(), MsView, MsWake, MsNative, MsSeams, MsPendingStatic, MsSync,
			MsScriptEvents, MsDissolves, MsLights, MsPrune);
	}
}

void UAcEffectsDomain::SynchronizeMirroredEffects(const FAcFrameContextV2& Ctx)
{
	ScriptTransitionedObjectIds.Reset();
	TSet<uint32> Seen;
	const bool bNativeBackend = Ctx.Reader && Ctx.Reader->IsNative();
	const uint8 EffectsRendition = Assets ? Assets->GetRequestedEffectsRendition() : 0;
	// The objects and the creatures this frame, so an item a creature holds is told apart from one attached to a prop,
	// and one whose holder is missing this frame keeps what it was.
	TSet<uint32> Present;
	TSet<uint32> Creatures;
	for (const FAcAnimatedObjectPresentationFrameV1& Published : Ctx.PresentationFrame().Objects)
	{
		Present.Add(Published.Object.object_id);
		if (Published.Object.flags & AC_OBJ_IS_CREATURE)
		{
			Creatures.Add(Published.Object.object_id);
		}
	}
	for (const FAcAnimatedObjectPresentationFrameV1& Published : Ctx.PresentationFrame().Objects)
	{
		const AcObject& Object = Published.Object;
		AActor* Actor = FindMirroredActor(Object.object_id);
		const uint64 HostGeneration = Mirror->GetActorHostGeneration(Object.object_id);
		if (Actor == nullptr || HostGeneration == 0 || Object.cell_id == 0)
		{
			continue;
		}
		Seen.Add(Object.object_id);
		FEffectActorState* Previous = EffectStates.Find(Object.object_id);
		const FSessionParticleOwner* SessionOwner = bNativeBackend ? SessionParticleOwners.Find(Object.object_id) : nullptr;
		const bool bManagedParticleSource = bNativeBackend &&
			((SessionOwner && SessionOwner->WielderId) || HasPlacedParticleProgram(Object) || HasSessionDefaultProgram(Object));
		// A carried or dropped object can cross between an env cell and the outdoors without a Setup change;
		// keep its outdoor mark (set when its lights were attached) on the cell it stands in now.
		if (const bool bOutdoorNow = (Object.cell_id & 0xFFFFu) < 0x0100u;
			Previous != nullptr && UAcSetupLightService::IsOutdoorPlacement(*Actor) != bOutdoorNow)
		{
			UAcSetupLightService::SetOutdoorPlacement(*Actor, bOutdoorNow);
		}
		const bool bIdentityChanged = Previous == nullptr ||
			Previous->ObjectEpoch != Published.ObjectEpoch ||
			Previous->ActorHostGeneration != HostGeneration;
		if (bIdentityChanged) { ScriptTransitionedObjectIds.Add(Object.object_id); }
		if (bIdentityChanged && Previous != nullptr)
		{
			RevokeObject(Object.object_id);
			Previous = nullptr;
		}
		FEffectActorState& State = EffectStates.FindOrAdd(Object.object_id);
		State.ObjectEpoch = Published.ObjectEpoch;
		State.ActorHostGeneration = HostGeneration;
		const bool bLightsActive = (Object.flags & AC_OBJ_LIGHTS_ACTIVE) != 0;
		auto TryAttachSetupParticles = [&]()
		{
			if (bManagedParticleSource || NativeParticles.Owns(Object.object_id))
			{
				State.bSetupParticlesPending = false;
				return;
			}
			constexpr uint8 MaxSetupParticleAttempts = 9; // initial attempt + 2 seconds at 4 Hz
			bool bPending = false;
			AttachParticleEmitters(Actor, Object.setup_id, &State.SetupParticles, &bPending);
			if (bPending) { ++State.SetupParticleRetryCount; }
			const bool bRetry = bPending && State.SetupParticleRetryCount < MaxSetupParticleAttempts;
			State.bSetupParticlesPending = bRetry;
			State.NextSetupParticleRetryAt = bRetry ? FPlatformTime::Seconds() + 0.25 : 0.0;
			if (bRetry)
			{
				// Keep setup effects atomic during a short cookless-build window. Otherwise every
				// retry duplicates emitters that resolved first. The final bounded attempt keeps its
				// partial set so one permanently unavailable gfx cannot hide every setup emitter.
				for (const TWeakObjectPtr<UAcParticleComponent>& Weak : State.SetupParticles)
				{
					if (UAcParticleComponent* Particle = Weak.Get()) { Particle->DestroyComponent(); }
				}
				State.SetupParticles.Reset();
			}
		};
		// Placed light objects (lamps, braziers) get the fixture treatment; creatures carrying lights keep their
		// shadows and never glow. So does an item a creature holds: the treatment's lantern glow blew the Winter Orb's
		// snowglobe out white (#3299). A pickup or a drop changes it, so the lights are attached again then.
		const bool bCreature = (Object.flags & AC_OBJ_IS_CREATURE) != 0;
		const uint32 Holder = Mirror->GetHolder(Object.object_id);
		// A holder missing from this frame is unknown: keep the last decision (none yet: not a lamp) rather than
		// attach the lights again for one tick.
		const bool bFixtureHousing = !bCreature && (Holder == 0 || (!Creatures.Contains(Holder) &&
			(Present.Contains(Holder) || (Previous != nullptr && State.bFixtureHousing))));
		if (Previous != nullptr && State.SetupId == Object.setup_id && State.bFixtureHousing && !bFixtureHousing &&
			SetupLightService != nullptr)
		{
			// Picked up: the meshes get their authored look back before the lights are attached again.
			SetupLightService->ApplyFixtureHousingTreatment(Actor, false);
		}
		if (Previous == nullptr || State.SetupId != Object.setup_id || State.bFixtureHousing != bFixtureHousing ||
			State.bManagedParticleSource != bManagedParticleSource)
		{
			for (const TWeakObjectPtr<ULightComponent>& Weak : State.SetupLights)
			{
				if (ULightComponent* Light = Weak.Get()) { Light->DestroyComponent(); }
			}
			for (const TWeakObjectPtr<UAcParticleComponent>& Weak : State.SetupParticles)
			{
				if (UAcParticleComponent* Particle = Weak.Get()) { Particle->DestroyComponent(); }
			}
			State.SetupLights.Reset();
			State.SetupLightTint = FLinearColor::Transparent;
			State.SetupLightColors.Reset();
			State.bSetupLightsReplaced = false;
			State.bMissileLights = false;
			State.SetupParticles.Reset();
			State.SetupParticleRetryCount = 0;
			State.SetupId = Object.setup_id;
			State.bManagedParticleSource = bManagedParticleSource;
			// AC cell convention: cell words below 0x0100 are outdoor landcells; 0x0100+ are EnvCells.
			const bool bOutdoorCell = (Object.cell_id & 0xFFFFu) < 0x0100u;
			State.bFixtureHousing = bFixtureHousing;
			AttachSetupLights(Actor, Object.setup_id, bLightsActive, &State.SetupLights,
				bOutdoorCell, bFixtureHousing, bCreature);
			// A carried lantern keeps the exterior night schedule a placed one has; only its glow treatment differs.
			State.bExteriorSchedule = !bCreature && AcExteriorLightSchedule::OwnsScheduledLight(*Actor);
			State.DuskFraction = State.bExteriorSchedule ? AcExteriorLightSchedule::DuskFraction(*Actor) : 0.0f;
			TryAttachSetupParticles();
			State.bSetupLightsActive = bLightsActive;
		}
		else if (State.bSetupLightsActive != bLightsActive)
		{
			State.bSetupLightsActive = bLightsActive;
			for (const TWeakObjectPtr<ULightComponent>& Weak : State.SetupLights)
			{
				if (ULightComponent* Light = Weak.Get())
				{
					Light->SetVisibility(bLightsActive && !State.bSetupLightsReplaced);
					// The server's own state, which a presentation showing a dark light hands back to (#4586).
					if (bLightsActive) { Light->ComponentTags.AddUnique(AcFixtureLight::ServerLitTag); }
					else { Light->ComponentTags.Remove(AcFixtureLight::ServerLitTag); }
				}
			}
			// The fixture treatment must track SetLightHook transitions: a lamp lit at
			// runtime starts glowing/non-casting, and one extinguished restores its
			// authored look (review rv-58080-1 f1).
			if (State.SetupLights.Num() > 0 && State.bFixtureHousing)
			{
				if (SetupLightService != nullptr)
				{
					SetupLightService->ApplyFixtureHousingTreatment(Actor, bLightsActive);
				}
			}
		}
		if (SetupLightService)
		{
			SetupLightService->ApplyMissileRules((Object.flags & AC_OBJ_IS_MISSILE) != 0, State.SetupLights, State.bMissileLights);
		}
		// A Remastered element effect in a set's colour lights the weapon in it too (retail lights the Assault
		// weapons blue); its own colour comes back when the effect goes.
		const FLinearColor LightTint = WeaponElements && !State.SetupLights.IsEmpty()
			? WeaponElements->GetLightTint(Object.object_id) : FLinearColor::Transparent;
		if (LightTint != State.SetupLightTint)
		{
			if (State.SetupLightTint.A <= 0.0f)
			{
				State.SetupLightColors.Reset();
				for (const TWeakObjectPtr<ULightComponent>& Weak : State.SetupLights)
				{
					const ULightComponent* Light = Weak.Get();
					State.SetupLightColors.Add(Light ? Light->GetLightColor() : FLinearColor::White);
				}
			}
			for (int32 Index = 0; Index < State.SetupLights.Num(); ++Index)
			{
				if (ULightComponent* Light = State.SetupLights[Index].Get())
				{
					Light->SetLightColor(LightTint.A > 0.0f ? FLinearColor(LightTint.R, LightTint.G, LightTint.B)
						: State.SetupLightColors[Index]);
				}
			}
			State.SetupLightTint = LightTint;
		}
		// An element effect that draws the weapon's light itself (the Hollow weapons' crossfading pool) darkens the
		// weapon's own until it goes.
		// A Remastered spell projectile carries its own light too (#4742). A missile that has stopped is not drawn, and
		// lights nothing either (#4884): a bolt of an element no look draws, an arrow, a thrown weapon.
		const bool bLightsReplaced = !State.SetupLights.IsEmpty() &&
			((WeaponElements && WeaponElements->ReplacesLights(Object.object_id)) ||
				(SpellEffects && SpellEffects->ReplacesLights(Object.object_id)) || AcIsStoppedMissile(Object.flags));
		if (bLightsReplaced != State.bSetupLightsReplaced)
		{
			State.bSetupLightsReplaced = bLightsReplaced;
			for (const TWeakObjectPtr<ULightComponent>& Weak : State.SetupLights)
			{
				if (ULightComponent* Light = Weak.Get()) { Light->SetVisibility(State.bSetupLightsActive && !bLightsReplaced); }
			}
		}
		if (State.bSetupParticlesPending &&
			FPlatformTime::Seconds() >= State.NextSetupParticleRetryAt)
		{
			TryAttachSetupParticles();
		}
		if (State.bExteriorSchedule)
		{
			const bool bDark = AcExteriorLightSchedule::CurrentLitFraction(State.DuskFraction, EffectsRendition) <= 0.0f;
			for (const TWeakObjectPtr<UAcParticleComponent>& Weak : State.SetupParticles)
			{
				if (UAcParticleComponent* Particle = Weak.Get()) { Particle->SetScheduleDark(bDark); }
			}
		}
	}
	TArray<uint32> RetiredObjects;
	for (const TPair<uint32, FEffectActorState>& Pair : EffectStates)
	{
		if (!Seen.Contains(Pair.Key))
		{
			RetiredObjects.Add(Pair.Key);
		}
	}
	for (const uint32 ObjectId : RetiredObjects) { RevokeObject(ObjectId); }
}

// Attach one UAcParticleComponent per DAT emitter to a freshly spawned mirror actor. No-op for
// setups without emitters (the overwhelmingly common case: one map lookup).
void UAcEffectsDomain::AttachParticleEmitters(AActor* Actor, uint32 SetupId,
	TArray<TWeakObjectPtr<UAcParticleComponent>>* OutComponents, bool* bOutPending)
{
	if (Actor && !bOutPending)
	{
		// Static DAT placements have no mirrored-owner retry state. An asynchronous
		// runtime mesh request is not a permanent absence (the cold-start pillar bug).
		TArray<TWeakObjectPtr<UAcParticleComponent>> Components;
		bool bPending = false;
		AttachParticleEmitters(Actor, SetupId, &Components, &bPending);
		if (bPending)
		{
			FPendingStaticParticles& Retry = PendingStaticParticles.FindOrAdd(Actor);
			Retry.SetupId = SetupId;
			FinishStaticParticleAttempt(Retry, Components, bPending);
		}
		else
		{
			PendingStaticParticles.Remove(Actor);
			if (OutComponents) { OutComponents->Append(Components); }
		}
		return;
	}
	if (bOutPending != nullptr) { *bOutPending = false; }
	if (Actor == nullptr)
	{
		return;
	}
	if (CharacterPresentation == nullptr)
	{
		return;
	}
	if (Cast<ASkeletalMeshActor>(Actor) != nullptr && !CharacterPresentation->HasRuntimeRig(SetupId))
	{
		return;
	}
	const TArray<FAcEmitterSpec>* Specs = Assets->FindSetupParticleSpecs(SetupId);
	const IConsoleVariable* DumpParticles =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DumpParticles"));
	const bool bDump = DumpParticles != nullptr && DumpParticles->GetInt() != 0;
	if (Specs == nullptr)
	{
		if (bDump)
		{
			UE_LOG(LogAcObjectMirror, Log, TEXT("[acdump] particle attach owner=%s setup=0x%08X specs=none"),
				*Actor->GetName(), SetupId);
		}
		return;
	}
	if (bDump)
	{
		UE_LOG(LogAcObjectMirror, Log, TEXT("[acdump] particle attach owner=%s setup=0x%08X specs=%d"),
			*Actor->GetName(), SetupId, Specs->Num());
	}
	for (const FAcEmitterSpec& Spec : *Specs)
	{
		FString AuthorizedMeshPath;
		const bool bAuthorized = CharacterPresentation->GetAuthorizedScriptEffectMeshPath(
			Spec.GfxId, AuthorizedMeshPath);
		bool bMeshPending = false;
		UStaticMesh* Mesh = bAuthorized
			? Assets->ResolveParticleMesh(Spec.GfxId, &bMeshPending)
			: nullptr;
		if (bMeshPending && bOutPending != nullptr) { *bOutPending = true; }
		if (Mesh == nullptr)
		{
			if (bDump)
			{
				UE_LOG(LogAcObjectMirror, Warning,
					TEXT("[acdump] particle attach setup=0x%08X gfx=0x%08X mesh=missing authorized=%d pending=%d"),
					SetupId, Spec.GfxId, bAuthorized ? 1 : 0, bMeshPending ? 1 : 0);
			}
			continue; // no runtime particle mesh (build pending, or a terminal corpus miss); skip this emitter
		}
		const FAcParticleVisual* Visual = Assets->ResolveParticleVisual(Spec.GfxId, Mesh, 0, Spec.EmitterInfoId);
		if (!Visual) { continue; }
		const AcEffectsDomainPrivate::FAcSetupEmitterMount Mount =
			AcEffectsDomainPrivate::ResolveSetupEmitterMount(*Actor, Spec);
		UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(Actor);
		Emitter->SetDrawPolicy(Assets->GetParticleDrawPolicy(Spec.GfxId), Assets);
		Emitter->AttachToComponent(Mount.Parent, FAttachmentTransformRules::KeepRelativeTransform, Mount.Bone);
		Emitter->SetHookTurnsWithPart(true);
		Emitter->RegisterComponent();
		Emitter->InitEmitter(Spec, *Visual, Mount.PartRelative);
		if (OutComponents != nullptr) { OutComponents->Add(Emitter); }
	}
}

bool UAcEffectsDomain::HasFixtureLightNear(const FVector& Location, float RadiusCm) const
{
	return SetupLightService && SetupLightService->HasFixtureLightNear(Location, RadiusCm);
}

// The housing gate runs per mesh component: a setup whose model is a whole building keeps
// casting (its bounds dwarf the threshold); only lantern/candle/torch-scale housings qualify.
// Emissive rides the masters' EmissiveScale parameter (surface * scale), so the authored
// bright glass panes amplify most while dark frames stay dark. Skeletal owners (creatures
// carrying lights) never reach here -- see the bFixtureHousing call sites.
// The runtime masters read this custom-primitive-data float as an ADDITIVE emissive term
// (FixtureEmissiveBoost, build_runtime_content_base.py). Per-primitive data is the only
// mechanism that cannot bleed: world meshes share cached weather-wrapper MIDs, so an
// instance-parameter write would glow every mesh sharing the wrapper and clobber authored
// emissive overrides (review rv-58080-2 f4); MID-of-MID chaining is unsupported.
void UAcEffectsDomain::AttachSetupLights(AActor* Actor, uint32 SetupId, bool bActive,
	TArray<TWeakObjectPtr<ULightComponent>>* OutComponents, bool bOutdoor, bool bFixtureHousing,
	bool bCreatureLight, uint32 SourceCellId, uint32 PlacementModelId)
{
	if (SetupLightService != nullptr)
	{
		SetupLightService->AttachSetupLights(Actor, SetupId, bActive, OutComponents, bOutdoor, bFixtureHousing,
			bCreatureLight, SourceCellId, PlacementModelId);
	}
}

void UAcEffectsDomain::RefreshFixtureHousing(AActor& Actor)
{
	if (SetupLightService)
	{
		SetupLightService->RefreshFixtureHousing(Actor);
	}
}

void UAcEffectsDomain::DescribeCellLights(const TSet<uint32>& Cells, TMap<uint32, TArray<FString>>& OutLines) const
{
	if (SetupLightService != nullptr)
	{
		SetupLightService->DescribeCellLights(Cells, OutLines);
	}
}

void UAcEffectsDomain::RevokeObject(uint32 ObjectId)
{
	if (FEffectActorState* State = EffectStates.Find(ObjectId))
	{
		for (const TWeakObjectPtr<ULightComponent>& Weak : State->SetupLights)
		{
			if (ULightComponent* Light = Weak.Get()) { Light->DestroyComponent(); }
		}
		for (const TWeakObjectPtr<UAcParticleComponent>& Weak : State->SetupParticles)
		{
			if (UAcParticleComponent* Particle = Weak.Get()) { Particle->DestroyComponent(); }
		}
	}
	PartDissolveHold.Remove(ObjectId);
	ReconcileHiddenDissolveSections(ObjectId, nullptr);
	if (AActor* Actor = FindMirroredActor(ObjectId))
	{
		ApplyMeshDissolve(ObjectId, Actor, 0.0f);
	}
	const uint64 ObjectKey = static_cast<uint64>(ObjectId) << 32;
	for (auto Iterator = ScriptPersistentEmitters.CreateIterator(); Iterator; ++Iterator)
	{
		if ((Iterator.Key() & 0xFFFFFFFF00000000ull) == ObjectKey)
		{
			if (UAcParticleComponent* Emitter = Iterator.Value().Get())
			{
				Emitter->Stop();
			}
			Iterator.RemoveCurrent();
		}
	}
	ActiveDissolves.RemoveAll(
		[ObjectId](const FAcActiveDissolve& Item) { return Item.ObjectId == ObjectId; });
	ActorDissolveHold.Remove(ObjectId);
	CameraDissolveHold.Remove(ObjectId);
	TranslucencyHold.Remove(ObjectId);
	DissolveStuckSeconds.Remove(ObjectId);
	DropDissolveOverrides(ObjectId);
	EffectStates.Remove(ObjectId);
}

void UAcEffectsDomain::PruneEmitterMaps()
{
	TransientEmitters.RemoveAll(
		[](const TWeakObjectPtr<UAcParticleComponent>& Emitter) { return !Emitter.IsValid(); });
	for (auto Iterator = ScriptPersistentEmitters.CreateIterator(); Iterator; ++Iterator)
	{
		if (!Iterator.Value().IsValid()) { Iterator.RemoveCurrent(); }
	}
}
