#include "AcStaticParticles.h"
#include "AcParticlePoseSample.h"
#include "AcNativePresentationAudit.h"
#include "HAL/PlatformTime.h"
#include "AcHoltburgFixtureComponent.h"
#include "AcFixtureSmokeComponent.h"
#include "AcFireBurstComponent.h"
#include "AcFireplaceFireComponent.h"
#include "AcLavaRunComponent.h"
#include "AcGlowCardLightComponent.h"
#include "AcHazeCardComponent.h"
#include "AcStandingCandleComponent.h"
#include "AcWallTorchComponent.h"
#include "AcCupSconceComponent.h"
#include "AcFlameFixtureComponent.h"
#include "AcObjectMirrorEffectsInternal.h"
#include "AcStaticWeaponElementComponent.h"
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "AcExteriorLightSchedule.h"
#include "AcParticleGlowCard.h"
#include "AcParticleHazeCard.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "UObject/UObjectIterator.h"

// A dungeon's cell: an env cell the overworld does not see (not a building's, which is SeenOutside).
static bool IsDungeonVentCell(const UWorld* World, uint32 CellId)
{
	if ((CellId & 0xFFFF) < 0x100) { return false; }
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	bool bSeenOutside = false;
	return Streamer && Streamer->TryGetCellSeenOutside(CellId, bSeenOutside) && !bSeenOutside;
}

UAcStaticParticleComponent::UAcStaticParticleComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

bool UAcStaticParticleComponent::InitializeProgram(TSharedPtr<const FAcParticleProgramLibrary> InPrograms,
	uint32 InSetupId, UAcAssetLibrary* InAssets, UAcEffectsDomain* InEffects,
	uint32 InParentCellId, bool bInExamination, bool bInSharedPlacement, bool bInPlacedObject, bool bStartDefault,
	const FAcParticleSetupProgram* InSetup)
{
	if (!InPrograms || Programs || !GetOwner() || !GetOwner()->GetRootComponent()) { return false; }
	if (!GetAttachParent()) { AttachToComponent(GetOwner()->GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform); }
	const FAcParticleSetupProgram* Setup = InSetup ? InSetup : InPrograms->Setups.Find(InSetupId);
	if (!Setup || (bStartDefault && (!Setup->DefaultScript ||
		!Queue.Enqueue(Setup->DefaultScript, 0.0, InPrograms->Scripts)))) { return false; }
	Programs = MoveTemp(InPrograms);
	Assets = InAssets;
	Effects = InEffects;
	ParentCellId = InParentCellId;
	bExamination = bInExamination;
	bSharedPlacement = bInSharedPlacement;
	bPlacedObject = bInPlacedObject;
	SetupId = InSetupId;
	SessionDefaultScriptId = bSessionDriven && bStartDefault ? Setup->DefaultScript : 0;
	OwnerSetup = *Setup;
	// A retail glow card (AcParticleGlowCard.h): a lightless setup that draws nothing itself and
	// whose program draws only still camera-facing glow sprites.
	if (InAssets && !bInExamination && !InAssets->SetupLightDefs.Contains(InSetupId))
	{
		const auto FacingOf = [InAssets](uint32 GfxId) { return InAssets->GetParticleDrawPolicy(GfxId).FacingMode; };
		bGlowCard = InAssets->IsSetupMeshEmptyByDesign(InSetupId) &&
			AcGlowCard::DrawsOnlyGlow(*Programs, Setup->DefaultScript, FacingOf);
		// A lightless fixture with a halo beside its flame or sparks: its sprite gives way like a card's.
		bGlowFixture = !bGlowCard && AcGlowCard::FindGlow(*Programs, Setup->DefaultScript, FacingOf);
	}
	// A retail haze card (AcParticleHazeCard.h), indoors or out (a whirl indoors only): its lasting
	// haze replaces it under Remastered. A program sharing a block's scenery actor gets no stand-in,
	// so it keeps retail's.
	if (InAssets && !bInExamination && !bSharedPlacement && !bPlacedObject)
	{
		const auto FacingOf = [InAssets](uint32 GfxId) { return InAssets->GetParticleDrawPolicy(GfxId).FacingMode; };
		const FAcParticleOperation* Haze = AcHazeCard::FindHaze(*Programs, Setup->DefaultScript, FacingOf);
		const FAcEmitterSpec* HazeSpec = Haze ? Programs->EmitterInfos.Find(Haze->EmitterInfo) : nullptr;
		const EAcHazeKind Kind = HazeSpec ? AcHazeCard::HazeKind(*HazeSpec, FacingOf(HazeSpec->GfxId)) : EAcHazeKind::None;
		bHazeCard = HazeSpec && AcHazeCard::HasStandIn(HazeSpec->GfxId) && AcHazeCard::StandsInAt(Kind, InParentCellId);
		HazeCardKind = static_cast<uint8>(bHazeCard ? Kind : EAcHazeKind::None);
	}
	Random.GenerateNewSeed();
	// The initial update may put this owner to sleep before it ever ticks. Seed the world-time
	// baseline now so the first tick after that sleep measures the whole slept interval.
	LastTickWorldTime = GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0;
	AdvanceProgram(0.0f);
	return true;
}

void UAcStaticParticleComponent::DestroyEmitter(uint32 Id)
{
	FAcStaticParticleEmitter Removed;
	if (Emitters.RemoveAndCopyValue(Id, Removed) && IsValid(Removed.Component))
	{
		Removed.Component->DestroyComponent();
	}
}

void UAcStaticParticleComponent::RecordNativeEvent(AcParticleOperation Operation, uint32 ScriptId,
	uint32 EmitterId, const FAcStaticParticleEmitter* Emitter) const
{
	UAcEffectsDomain* Domain = Effects.Get();
	if (!NativeObjectId || !Domain || NativeHistoryGeneration != Domain->NativeParticleHistory.GetGeneration())
	{
		return;
	}
	const UWorld* World = GetWorld();
	const FIntVector Origin = World ? World->OriginLocation : FIntVector::ZeroValue;
	const FTransform& Root = GetComponentTransform();
	FAcNativeParticleHistoryEvent Event{};
	Event.Operation = Operation;
	Event.ScriptId = ScriptId;
	Event.EmitterId = EmitterId;
	Event.Pose.flags = AC_PARTICLE_POSE_ROOT_VALID;
	if (ParentCellId)
	{
		Event.Pose.flags |= AC_PARTICLE_POSE_CELL_PRESENT;
	}
	Event.Pose.object_id = NativeObjectId;
	Event.Pose.setup_id = SetupId;
	Event.Pose.cell_id = ParentCellId;
	Event.Pose.origin = AcParticlePoseSample::PositionInCell(Root.GetLocation(), ParentCellId, Origin);
	Event.Pose.rotation = AcParticlePoseSample::RotationInAc(Root.GetRotation());
	Event.Pose.scale = static_cast<float>(Root.GetScale3D().Z);
	if (Emitter && IsValid(Emitter->Component))
	{
		Event.InfoId = Emitter->InfoId;
		Event.InstanceSerial = Emitter->InstanceSerial;
		const FTransform& Part = Emitter->Component->GetComponentTransform();
		Event.Pose.flags |= AC_PARTICLE_POSE_PART_VALID;
		Event.Pose.part_origin = AcParticlePoseSample::PositionInCell(Part.GetLocation(), ParentCellId, Origin);
		Event.Pose.part_rotation = AcParticlePoseSample::RotationInAc(Part.GetRotation());
	}
	Domain->NativeParticleHistory.Append(Event);
}

void UAcStaticParticleComponent::ExecuteOperation(const FAcParticleOperation& Operation)
{
	if (Operation.Kind == EAcParticleOperation::Stop)
	{
		if (Operation.EmitterId)
		{
			if (const FAcStaticParticleEmitter* Entry = Emitters.Find(Operation.EmitterId);
				Entry && IsValid(Entry->Component))
			{
				RecordNativeEvent(AC_PARTICLE_STOP, Operation.SourceScriptId, Operation.EmitterId, Entry);
				Entry->Component->Stop();
			}
		}
		return;
	}
	if (Operation.Kind == EAcParticleOperation::Destroy)
	{
		if (const FAcStaticParticleEmitter* Entry = Emitters.Find(Operation.EmitterId);
			Operation.EmitterId && Entry && IsValid(Entry->Component))
		{
			RecordNativeEvent(AC_PARTICLE_DESTROY, Operation.SourceScriptId, Operation.EmitterId, Entry);
		}
		if (Operation.EmitterId) { DestroyEmitter(Operation.EmitterId); }
		return;
	}
	if (Operation.Kind != EAcParticleOperation::Create && Operation.Kind != EAcParticleOperation::CreateBlocking) { return; }
	if (Operation.EmitterId)
	{
		const FAcStaticParticleEmitter* Previous = Emitters.Find(Operation.EmitterId);
		if (Previous && IsValid(Previous->Component) && Operation.Kind == EAcParticleOperation::CreateBlocking) { return; }
		// Retail removes the predecessor BEFORE attempting creation, even if the new
		// info/parent is invalid. Stop is not replacement: it would retain the old tail.
		DestroyEmitter(Operation.EmitterId);
	}
	const FAcEmitterSpec* Definition = Programs->EmitterInfos.Find(Operation.EmitterInfo);
	const FAcParticleSetupProgram& Setup = OwnerSetup;
	if (!Definition || !Definition->GfxId || Definition->MaxParticles <= 0) { return; }
	FTransform PartFrame = FTransform::Identity;
	USceneComponent* Mount = this;
	FName Socket = NAME_None;
	if (Operation.PartIndex != MAX_uint32)
	{
		if (Operation.PartIndex >= uint32(Setup.PartCount)) { return; }
		const int32 PartIndex = static_cast<int32>(Operation.PartIndex);
		if (USkeletalMeshComponent* Rig = bPlacedObject ? GetOwner()->FindComponentByClass<USkeletalMeshComponent>() : nullptr)
		{
			Socket = AcEffectsDomainPrivate::ResolvePartAttachmentBone(Rig, PartIndex);
			if (Socket != NAME_None)
			{
				Mount = Rig;
				AddTickPrerequisiteComponent(Rig);
			}
		}
		if (Mount == this)
		{
			if (!Setup.bFramesPresent || !Setup.PartFramesUe.IsValidIndex(PartIndex)) { return; }
			PartFrame = Setup.PartFramesUe[PartIndex];
		}
	}
	FAcEmitterSpec Spec = *Definition;
	Spec.EmitterInfoId = Operation.EmitterInfo;
	Spec.AcOffset = Operation.Offset;
	Spec.AcRot = Operation.Orientation;
	Spec.PartIndex = static_cast<int32>(Operation.PartIndex);
	const uint32 Id = Operation.EmitterId ? Operation.EmitterId : NextEmitterId++;
	Spec.EmitterId = static_cast<int32>(Id);
	UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(GetOwner());
	Emitter->bDestroyWhenDone = true;
	Emitter->bIgnoreOwnerHidden = bSessionDriven;
	if (SetupId == 0x020003CB)
	{
		Emitter->GeyserRole = Operation.EmitterInfo == 0x32000011 ? 1 :
			(Operation.EmitterInfo == 0x32000012 ? 2 : 0);
	}
	// A fire geyser's burst (#3708): its puffs roll up as fire.
	else if (UAcFireBurstComponent::IsFireGeyser(SetupId) && Operation.EmitterInfo == 0x32000417)
	{
		Emitter->GeyserRole = UAcParticleComponent::FireBurstRole;
		// In a dungeon it vents superheated gas from the rock; a chimney's or an open-air vent's rolls on as smoke.
		Emitter->bVentBurst = IsDungeonVentCell(GetWorld(), ParentCellId);
	}
	FAcParticleVisual Visual;
	if (Assets.IsValid())
	{
		Emitter->SetDrawPolicy(Assets->GetParticleDrawPolicy(Spec.GfxId), Assets.Get());
		bool bPending = false;
		if (const FAcParticleVisual* Resolved = Assets->ResolveNativeParticleVisual(Spec.GfxId, bPending, 0, Spec.EmitterInfoId))
		{
			Visual = *Resolved;
		}
	}
	Emitter->SetScenePresentationEnabled(!bPlacedObject || bPlacedDrawPrimitives);
	Emitter->SetupAttachment(Mount, Socket);
	Emitter->RegisterComponent();
	Emitter->InitEmitter(Spec, Visual, PartFrame, /*bManaged*/ true, ParentCellId);
	// Every glow sprite a fixture draws gives way outside Classic, lit fixture or not (#3727): its
	// light, its remastered fixture or the glow card stand-in lights the spot instead.
	const bool bFixtureGlow = Assets.IsValid() && !bExamination && !bGlowCard &&
		AcGlowCard::IsGlowEmitter(Spec, Assets->GetParticleDrawPolicy(Spec.GfxId).FacingMode);
	const bool bHaze = bHazeCard && Assets.IsValid() && AcHazeCard::GivesWayTo(Spec,
		Assets->GetParticleDrawPolicy(Spec.GfxId).FacingMode, static_cast<EAcHazeKind>(HazeCardKind));
	static uint32 NextInstanceSerial = 0;
	const FAcStaticParticleEmitter& Added = Emitters.Add(Id, {Emitter, Clock, bFixtureGlow, bHaze, Operation.EmitterInfo,
		++NextInstanceSerial, Operation.SourceScriptId});
	++Creates;
	RecordNativeEvent(Operation.Kind == EAcParticleOperation::CreateBlocking ? AC_PARTICLE_CREATE_BLOCKING
		: AC_PARTICLE_CREATE, Operation.SourceScriptId, Id, &Added);
}

bool UAcStaticParticleComponent::IsCellEligible() const
{
	return bExamination || (bPlacedVisible && Effects.IsValid() && Effects->IsParticleCellEligible(ParentCellId));
}

void UAcStaticParticleComponent::AdvanceProgram(float DeltaTime)
{
	if (!Programs || !FMath::IsFinite(DeltaTime) || DeltaTime < 0.0f) { return; }
	Clock += DeltaTime;
	if (bDormant)
	{
		// The slept interval was hidden time. Apply it as such before anything this update
		// can see: every retained emitter was age-suspending, so one deferred hidden update
		// equals the per-frame hidden updates it replaced, and a wake into an eligible cell
		// then presents the same ages the emitter had when its cell was rejected.
		for (auto& Pair : Emitters)
		{
			if (IsValid(Pair.Value.Component))
			{
				Pair.Value.Component->AdvanceManaged(static_cast<float>(Clock - Pair.Value.LastUpdate), false, false);
				Pair.Value.LastUpdate = Clock;
			}
		}
		// ScheduleNextUpdate owns bDistanceDormant: it must still see the sleep it is leaving so
		// an owner that wakes into another state drops out of the domain's wake list.
		bDormant = false;
	}
	if (!Queue.AdvanceScripts(Clock, Programs->Scripts, Random,
		[this](const FAcParticleOperation& Op) { ExecuteOperation(Op); },
		[this](uint64 Ticket)
		{
			if (const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> Audit = PresentationAudit.Pin())
			{
				Audit->Complete(Ticket, EAcNativePresentationResult::Started, FPlatformTime::Seconds());
			}
		}) && !bReportedWorkLimit)
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("particles: setup0x%08X script work limit; retaining queued work"), SetupId);
		bReportedWorkLimit = true;
	}
	if (!bScheduleChecked && GetOwner())
	{
		bScheduleChecked = true;
		bExteriorSchedule = AcExteriorLightSchedule::OwnsScheduledLight(*GetOwner());
		DuskFraction = bExteriorSchedule ? AcExteriorLightSchedule::DuskFraction(*GetOwner()) : 0.0f;
	}
	const bool bScheduleDark = bExteriorSchedule && !bExamination && AcExteriorLightSchedule::CurrentLitFraction(
		DuskFraction, Assets.IsValid() ? Assets->GetRequestedEffectsRendition() : 0) <= 0.0f;
	// These fixtures, under any of their setups, draw their own authored firebed or flame.
	const AcAuthoredProp::ERole FixtureRole = AcAuthoredProp::Role(SetupId);
	const bool bAuthoredFireFixture = FixtureRole == AcAuthoredProp::ERole::SwampFireplace ||
		FixtureRole == AcAuthoredProp::ERole::FortTorch || FixtureRole == AcAuthoredProp::ERole::FortBrazier;
	for (auto It = Emitters.CreateIterator(); It; ++It)
	{
		UAcParticleComponent* Emitter = It.Value().Component;
		if (IsValid(Emitter))
		{
			Emitter->SetScheduleDark(bScheduleDark);
			if (bPlacedObject)
			{
				Emitter->SetScenePresentationEnabled(bPlacedDrawPrimitives);
				Emitter->SetPresentationReplaced(bPlacedReplaced);
			}
			else if (bAuthoredFireFixture)
			{
				// Keep the native program alive so Classic restores without a respawn.
				const UAcAssetLibrary* Library = Assets.Get();
				const bool bAuthoredHearth = GetOwner() && UAcAuthoredPropComponent::HasVisibleReplacement(
					*GetOwner(), SetupId, GetComponentLocation());
				Emitter->SetPresentationReplaced(!bExamination && bAuthoredHearth && Library &&
					Library->GetRequestedWorldArtTerrainRendition() == 2 &&
					Library->GetRequestedEffectsRendition() == 2);
			}
			// Glow cards, and the glow sprites of fixtures (torch and lantern halos), draw no more in
			// Restored/Remastered. The programs stay alive for Classic switches; their Gfx is shared
			// by other effects.
			if (bGlowCard || It.Value().bFixtureGlow)
			{
				Emitter->SetRetailCardReplaced(Assets.IsValid() && !AcGlowCard::AreShown(Assets->GetRequestedEffectsRendition()));
			}
			// Haze cards draw no more in Remastered: their lasting haze (UAcHazeCardComponent) does.
			else if (It.Value().bHaze)
			{
				Emitter->SetRetailCardReplaced(Assets.IsValid() && !AcHazeCard::AreShown(Assets->GetRequestedEffectsRendition()));
			}
			// A birth this update receives dt=0, not the entire preceding frame.
			Emitter->AdvanceManaged(static_cast<float>(Clock - It.Value().LastUpdate), IsCellEligible(), bExamination);
			It.Value().LastUpdate = Clock;
		}
		if (!IsValid(Emitter)) { It.RemoveCurrent(); }
	}
	Queue.AdvanceCalls(Clock, Programs->Scripts);
	ScheduleNextUpdate();
}

void UAcStaticParticleComponent::SetOwnTickEnabled(bool bEnable)
{
	SetComponentTickEnabled(bEnable && !bSessionDriven);
}

void UAcStaticParticleComponent::ScheduleNextUpdate()
{
	// A due queue operation can move a distance sleeper to per-frame updates, a cell sleep or
	// retirement without the camera ever moving; leave the domain's wake list on the way out.
	const bool bWasDistanceDormant = bDistanceDormant;
	bDistanceDormant = false;
	if (Queue.IsIdle() && Emitters.IsEmpty())
	{
		bDormant = false;
		if (bWasDistanceDormant && Effects.IsValid()) { Effects->UnregisterDistanceSleeper(this); }
		SetComponentTickEnabled(false); // Retired: nothing can ever happen again.
		return;
	}
	// Per-frame updates are needed while anything can draw, or while any emitter ages,
	// admits or retires per update. Otherwise this owner sleeps until its queue has work due,
	// its cell becomes eligible (the effects domain wakes it), or -- when it slept in an
	// eligible cell only because every emitter lies beyond the presentation distance cap --
	// the camera has moved far enough to bring one back into range (the domain wakes it).
	const bool bCellEligible = IsCellEligible();
	bool bCanSleep = !bCellEligible;
	bool bDistanceSleep = false;
	FVector CamPos = FVector::ZeroVector;
	float SlackCm = TNumericLimits<float>::Max();
	if (bCanSleep)
	{
		for (auto It = Emitters.CreateConstIterator(); bCanSleep && It; ++It)
		{
			bCanSleep = !IsValid(It.Value().Component) || It.Value().Component->SuspendsAgeWhileHidden();
		}
	}
	else if (!bExamination && !bPlacedObject)
	{
		// Only fixed placements can use a wake keyed solely to camera motion.
		// An eligible owner retaining nothing has nothing to draw until its queue is due. One
		// retaining emitters can sleep only when the camera is known and every emitter is both
		// age-suspending and beyond its cap; the tightest margin bounds how far the camera may
		// move before any of them could be seen.
		const bool bCamValid = Effects.IsValid() && Effects->GetParticleViewCamera(CamPos);
		bCanSleep = true;
		for (auto It = Emitters.CreateConstIterator(); bCanSleep && It; ++It)
		{
			const UAcParticleComponent* Emitter = It.Value().Component;
			if (!IsValid(Emitter)) { continue; }
			float EmitterSlackCm = 0.0f;
			bCanSleep = bCamValid && Emitter->SuspendsAgeWhileHidden() &&
				Emitter->IsBeyondViewDistance(CamPos, &EmitterSlackCm);
			SlackCm = FMath::Min(SlackCm, EmitterSlackCm);
			bDistanceSleep = true;
		}
	}
	if (!bCanSleep)
	{
		bDormant = false;
		if (bWasDistanceDormant && Effects.IsValid()) { Effects->UnregisterDistanceSleeper(this); }
		if (GetComponentTickInterval() != 0.0f) { SetComponentTickIntervalAndCooldown(0.0f); }
		SetOwnTickEnabled(true);
		return;
	}
	bDormant = true;
	if (bDistanceSleep)
	{
		bDistanceDormant = true;
		DistanceSleepCamPos = CamPos;
		DistanceSleepSlackCm = FMath::Max(SlackCm, 0.0f);
		Effects->RegisterDistanceSleeper(this);
	}
	else if (bWasDistanceDormant && Effects.IsValid())
	{
		Effects->UnregisterDistanceSleeper(this);
	}
	double Due = 0.0;
	if (Queue.GetNextDueTime(Programs->Scripts, Due))
	{
		// UE fires an interval tick once its cooldown elapses; TickComponent measures the
		// elapsed owner time itself, so the first interval tick after a change is exact.
		SetComponentTickIntervalAndCooldown(static_cast<float>(FMath::Max(Due - Clock, 0.0)));
		SetOwnTickEnabled(true);
	}
	else
	{
		SetComponentTickEnabled(false);
	}
}

void UAcStaticParticleComponent::WakeForCellEligibility()
{
	// A distance sleeper's cell is already eligible; only camera movement can change its view.
	if (!bDormant || bDistanceDormant || !IsCellEligible()) { return; }
	SetComponentTickIntervalAndCooldown(0.0f);
	SetOwnTickEnabled(true);
}

bool UAcStaticParticleComponent::WakeForViewDistance(const FVector& CamPos, bool bCamValid, bool bCapChanged)
{
	if (!bDormant || !bDistanceDormant) { return false; }
	if (bCamValid && !bCapChanged &&
		FVector::DistSquared(CamPos, DistanceSleepCamPos) < FMath::Square(DistanceSleepSlackCm))
	{
		return true; // No emitter can have come into range yet.
	}
	// The camera may have brought an emitter into range, the cap it slept under changed, or the
	// camera was lost: the next update re-evaluates, applying the slept interval as hidden time first.
	SetComponentTickIntervalAndCooldown(0.0f);
	SetOwnTickEnabled(true);
	return false;
}

void UAcStaticParticleComponent::ApplyWorldOffset(const FVector& InOffset, bool bWorldShift)
{
	Super::ApplyWorldOffset(InOffset, bWorldShift);
	// The remembered camera is a world position: keep it in the rebased frame with the emitters.
	if (bDistanceDormant) { DistanceSleepCamPos += InOffset; }
}

void UAcStaticParticleComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	// Interval ticks and re-enabled ticks report the frame delta on their first run, not the
	// time this owner actually slept. Measure the elapsed owner time from the world clock.
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : -1.0;
	const float Elapsed = (Now >= 0.0 && LastTickWorldTime >= 0.0) ? static_cast<float>(Now - LastTickWorldTime) : DeltaTime;
	LastTickWorldTime = Now;
	AdvanceProgram(Elapsed);
}

void UAcStaticParticleComponent::InvalidateVisuals()
{
	for (const auto& Pair : Emitters)
	{
		if (IsValid(Pair.Value.Component)) { Pair.Value.Component->InvalidateVisual(); }
	}
}

void UAcStaticParticleComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (Programs)
	{
		RecordNativeEvent(AC_PARTICLE_OWNER_RETIRE);
	}
	if (Effects.IsValid()) { Effects->UnregisterDistanceSleeper(this); }
	Queue.Reset();
	if (AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		Emitters.Reset();
	}
	else
	{
		while (!Emitters.IsEmpty()) { DestroyEmitter(Emitters.CreateConstIterator().Key()); }
	}
	Programs.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

FString UAcStaticParticleComponent::GetStats() const
{
	FString Stats = FString::Printf(TEXT("owner=%s setup=0x%08X cell=0x%08X glowcard=%d glowfixture=%d hazecard=%d cellEligible=%d examination=%d clock=%.3f scripts=%d calls=%d emitters=%d creates=%llu dormant=%d distance=%d tick=%d interval=%.3f"),
		*GetNameSafe(GetOwner()), SetupId, ParentCellId, bGlowCard, bGlowFixture, bHazeCard,
		Effects.IsValid() && Effects->IsParticleCellEligible(ParentCellId), bExamination,
		Clock, Queue.NumScripts(), Queue.NumCalls(), Emitters.Num(), Creates,
		bDormant, bDistanceDormant, IsComponentTickEnabled(), GetComponentTickInterval());
	if (bPlacedObject)
	{
		Stats += FString::Printf(TEXT(" placed=1 replaced=%d"), bPlacedReplaced);
		for (const TPair<uint32, FAcStaticParticleEmitter>& Entry : Emitters)
		{
			if (const UAcParticleComponent* Emitter = Entry.Value.Component.Get(); IsValid(Emitter))
			{
				Stats += FString::Printf(TEXT(" info=0x%08X live=%d/%d socket=%s"), Entry.Value.InfoId,
					Emitter->GetLiveParticleCount(), Emitter->GetParticleSlotCount(), *Emitter->GetAttachSocketName().ToString());
			}
		}
	}
	return Stats;
}

void UAcStaticParticleComponent::VisitOriginalViewCards(const FVector& Camera, TFunctionRef<bool(uint32)> IsVisibleCell,
	TFunctionRef<void(uint32, const FAcParticleCard&)> Visit) const
{
	if (bExamination || bPlacedObject || bRemasteredOnly || !IsVisibleCell(ParentCellId))
	{
		return;
	}
	for (const TPair<uint32, FAcStaticParticleEmitter>& Entry : Emitters)
	{
		if (const UAcParticleComponent* Emitter = Entry.Value.Component.Get(); IsValid(Emitter))
		{
			Emitter->VisitDrawableCards(Camera, false, [&](const FAcParticleCard& Card)
			{
				Visit(ParentCellId, Card);
			});
		}
	}
}

void UAcStaticParticleComponent::VisitPlacedCards(const FVector& Camera,
	TFunctionRef<void(const FAcParticleCard&)> Visit, bool bAnyDistance) const
{
	if (!IsCellEligible() || !GetOwner() || GetOwner()->IsHidden())
	{
		return;
	}
	for (const TPair<uint32, FAcStaticParticleEmitter>& Entry : Emitters)
	{
		const UAcParticleComponent* Emitter = Entry.Value.Component.Get();
		if (!IsValid(Emitter))
		{
			continue;
		}
		if (bAnyDistance && Emitter->IsEmitting() && Emitter->GetLiveParticleCount() == 0)
		{
			FAcParticleCard Card;
			Card.GfxId = Emitter->GetEmitterGfxId();
			Card.Transform = Emitter->GetComponentTransform();
			Card.EmitterOrigin = Emitter->GetComponentLocation();
			Card.Opacity = KINDA_SMALL_NUMBER;
			Visit(Card);
			continue;
		}
		Emitter->VisitDrawableCards(Camera, bExamination || bAnyDistance, Visit);
	}
}

void UAcStaticParticleComponent::SetPlacedState(uint32 CellId, bool bOwnerVisible, bool bDrawPrimitives, bool bReplaced)
{
	const bool bPlacementChanged = ParentCellId != CellId || bPlacedVisible != bOwnerVisible;
	const uint32 PreviousCellId = ParentCellId;
	ParentCellId = CellId;
	bPlacedVisible = bOwnerVisible;
	bPlacedDrawPrimitives = bDrawPrimitives;
	bPlacedReplaced = bReplaced;
	// A server object's glow stand-in was chosen for the cell it stood in (#8555). A session program (a
	// mobile creature's, a player's, a missile's) never has one.
	if (PreviousCellId != CellId && bPlacedObject && !bSessionDriven && !bExamination)
	{
		UAcGlowCardLightComponent::ReattachForMove(*this, PreviousCellId);
	}
	if (bPlacementChanged && bDormant && IsCellEligible())
	{
		SetComponentTickIntervalAndCooldown(0.0f);
		SetOwnTickEnabled(true);
	}
}

void UAcEffectsDomain::VisitOriginalViewStaticParticles(const FVector& Camera, TFunctionRef<bool(uint32)> IsVisibleCell,
	TFunctionRef<void(uint32, const FAcParticleCard&)> Visit) const
{
	for (const TWeakObjectPtr<UAcStaticParticleComponent>& Weak : StaticParticlePrograms)
	{
		if (const UAcStaticParticleComponent* Program = Weak.Get())
		{
			Program->VisitOriginalViewCards(Camera, IsVisibleCell, Visit);
		}
	}
}

UAcStaticParticleComponent* UAcEffectsDomain::AttachStaticParticleProgram(AActor* Actor, uint32 SetupId,
	uint32 ParentCellId, bool bExamination, const FTransform* PlacementTransform, bool bPlacedObject, uint32 NativeObjectId)
{
	if (!Actor || !Assets || !Assets->GetParticlePrograms()) { return nullptr; }
	if (UAcStaticParticleComponent* Existing = PlacementTransform ? nullptr : Actor->FindComponentByClass<UAcStaticParticleComponent>())
	{
		if (Existing->GetSetupId() == SetupId)
		{
			if (NativeObjectId)
			{
				Existing->NativeObjectId = NativeObjectId;
				Existing->NativeHistoryGeneration = NativeParticleHistory.GetGeneration();
			}
			return Existing;
		}
		Existing->DestroyComponent();
	}
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets->GetParticlePrograms();
	const FAcParticleSetupProgram* Setup = Programs->Setups.Find(SetupId);
	if (!Setup || !Setup->DefaultScript) { return nullptr; }
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
	Program->NativeObjectId = NativeObjectId;
	Program->NativeHistoryGeneration = NativeParticleHistory.GetGeneration();
	Program->SetupAttachment(Actor->GetRootComponent());
	if (bPlacedObject) { Program->bPlacedDrawPrimitives = false; }
	if (PlacementTransform)
	{
		Program->SetRelativeTransform(PlacementTransform->GetRelativeTransform(Actor->GetRootComponent()->GetComponentTransform()));
	}
	Program->RegisterComponent();
	if (!Program->InitializeProgram(Programs, SetupId, Assets, this, ParentCellId, bExamination,
		/*bInSharedPlacement*/ PlacementTransform != nullptr, bPlacedObject))
	{
		Program->DestroyComponent();
		return nullptr;
	}
	// Prune amortized: a per-attach sweep is quadratic across a block-load burst of
	// thousands of placements. Sweeping once the list doubles bounds stale entries to
	// the live count while every wake/refresh/teardown pass still skips dead entries.
	if (StaticParticlePrograms.Num() >= StaticParticleProgramPruneAt)
	{
		StaticParticlePrograms.RemoveAll([](const auto& Weak) { return !Weak.IsValid(); });
		StaticParticleProgramPruneAt = FMath::Max(64, StaticParticlePrograms.Num() * 2);
	}
	StaticParticlePrograms.Add(Program);
	// A server object's program keeps the other fixture stand-ins to the world's scenery. Its glow stand-in
	// (a Virindi cache's halo, #8555) is attached by the placed-program owner, which knows whether the object
	// is a stationary creature (UAcEffectsDomain::UpdatePlacedParticlePrograms).
	if (bPlacedObject) { return Program; }
	if (!bExamination) { UAcFixtureSmokeComponent::AttachProgram(*Program); }
	if (!PlacementTransform && !bExamination)
	{
		UAcHoltburgFixtureComponent::AttachIfSupported(*Program, SetupId, ParentCellId);
		UAcStandingCandleComponent::Attach(*Program, SetupId);
		UAcFireplaceFireComponent::Attach(*Program, SetupId);
		UAcLavaRunComponent::Attach(*Program, SetupId);
		UAcFireBurstComponent::Attach(*Program, SetupId);
		UAcGlowCardLightComponent::Attach(*Program);
		UAcHazeCardComponent::Attach(*Program);
		UAcWallTorchComponent::Attach(*Program, SetupId);
		UAcCupSconceComponent::Attach(*Program, SetupId);
		UAcFlameFixtureComponent::Attach(*Program, SetupId);
		UAcStaticWeaponElementComponent::Attach(*Program, SetupId);
	}
	return Program;
}

void UAcEffectsDomain::RegisterDistanceSleeper(UAcStaticParticleComponent* Program)
{
	if (Program) { DistanceSleepingPrograms.AddUnique(Program); }
}

void UAcEffectsDomain::UnregisterDistanceSleeper(UAcStaticParticleComponent* Program)
{
	DistanceSleepingPrograms.RemoveSwap(TWeakObjectPtr<UAcStaticParticleComponent>(Program));
}

void UAcEffectsDomain::WakeStaticParticleProgramsForView()
{
	// A sleeper's margin holds while the camera stays put and the cap it slept under is the
	// same, so that common frame costs nothing. Camera movement wakes only the sleepers it has
	// closed on; a widened or narrowed cap (the cull CVar, or a rendition switch that changes the
	// geyser fade) and a lost camera wake every sleeper once so it re-evaluates.
	const float CullM = UAcParticleComponent::ParticleCullDistanceM();
	const int32 Rendition = Assets ? static_cast<int32>(Assets->GetRequestedEffectsRendition()) : 0;
	const bool bCapChanged = CullM != LastDistanceWakeCullM || Rendition != LastDistanceWakeRendition;
	if (!bCapChanged && bLastDistanceWakeCamValid && bParticleViewCameraValid &&
		LastDistanceWakeCamPos == ParticleViewCameraPos) { return; }
	LastDistanceWakeCamPos = ParticleViewCameraPos;
	bLastDistanceWakeCamValid = bParticleViewCameraValid;
	LastDistanceWakeCullM = CullM;
	LastDistanceWakeRendition = Rendition;
	for (int32 Index = DistanceSleepingPrograms.Num() - 1; Index >= 0; --Index)
	{
		UAcStaticParticleComponent* Program = DistanceSleepingPrograms[Index].Get();
		if (Program == nullptr ||
			!Program->WakeForViewDistance(ParticleViewCameraPos, bParticleViewCameraValid, bCapChanged))
		{
			DistanceSleepingPrograms.RemoveAtSwap(Index);
		}
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcParticleProgramStats(
	TEXT("ac.ParticleProgramStats"), TEXT("Report owner-local static particle queues and emitter counts. 'summary' prints only the totals."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			const bool bSummaryOnly = Args.Num() > 0 && Args[0].Equals(TEXT("summary"), ESearchCase::IgnoreCase);
			int32 Programs = 0, Dormant = 0, Distance = 0, Ticking = 0;
			for (TObjectIterator<UAcStaticParticleComponent> It; It; ++It)
			{
				if (It->GetWorld() != World || !It->IsRegistered()) { continue; }
				if (!bSummaryOnly) { Output.Log(It->GetStats()); }
				++Programs;
				Dormant += It->IsDormant() ? 1 : 0;
				Distance += It->IsDistanceDormant() ? 1 : 0;
				Ticking += It->IsComponentTickEnabled() ? 1 : 0;
			}
			Output.Logf(TEXT("particle programs=%d dormant=%d distance=%d ticking=%d"), Programs, Dormant, Distance, Ticking);
		}));
