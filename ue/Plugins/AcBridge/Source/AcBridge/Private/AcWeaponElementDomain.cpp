#include "AcWeaponElementDomain.h"
#include "AcWeaponElementDomainInternal.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDomainProfile.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcItemReplacement.h"
#include "AcItemReplacementComponent.h"
#include "AcLegacyViewDomain.h"
#include "AcObjectMirror.h"
#include "AcParticles.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWeaponElement.h"
#include "AcWeaponElementPlacement.h"
#include "AcWeaponElementRegistry.h"
#include "AcWeaponElementTable.h"
#include "AcWeaponElementWorld.h"
#include "CollisionQueryParams.h"
#include "Components/MeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "Util/AcWindGust.h"
#include "Util/AcWindWake.h"

static TAutoConsoleVariable<int32> CVarWeaponElementEffects(
	TEXT("ac.WeaponElementEffects"), 1,
	TEXT("1 draws the Remastered elemental weapon effects (issue #3244) while Effects is Remastered; 0 keeps the ")
	TEXT("retail emitters."));

static TAutoConsoleVariable<float> CVarWeaponElementWindScale(
	TEXT("ac.WeaponElementWindScale"), 0.35f,
	TEXT("How strongly the elemental weapon effects ride the weather's wind (#3308): User.Wind is the air's velocity ")
	TEXT("at the weapon times this. 1 the full air speed, 0 still."));

static constexpr float AcFadeInSeconds = 0.35f;
static constexpr float AcFadeOutSeconds = 0.5f;
// A hook that moves this far in the weapon's own frame (drawn, sheathed, dropped: a new placement) re-solves the blade.
static constexpr double AcResolveToleranceCm = 1.0;
// Reduced environmental motion keeps a quarter of the wind, as the environmental contact particles do.
static constexpr float AcReducedMotionWindScale = 0.25f;
// User.Ground: how far below the weapon the ground is looked for, and where it is taken to be when none is found (about
// a held weapon's height above the wielder's feet).
static constexpr double AcGroundTraceCm = 500.0;
static constexpr double AcGroundFallbackCm = 110.0;
// User.Ground is traced again once the effect has moved this far across, or this long has passed: a swing turns the
// blade in place over the same ground, and a trace per weapon per frame was a crowd's largest single cost (#4568).
static constexpr double AcGroundRetraceCm = 10.0;
static constexpr double AcGroundRetraceSeconds = 0.5;

// The overlay and the contact are read again once the blade has moved or turned this far from where they were last read.
static constexpr double AcBladeSettleCm = 0.25;
static constexpr double AcBladeSettleDegrees = 0.25;
// User.Wind is sent again once it has changed by this much (cm/s); the gust field moves it a little every frame.
static constexpr double AcWindResendCmPerSecond = 2.0;

// True, recording Value, when it differs from what Sent last held: the caller sends it.
template <typename ValueType>
static bool AcTakeIfChanged(TOptional<ValueType>& Sent, const ValueType& Value)
{
	if (Sent.IsSet() && Sent.GetValue() == Value)
	{
		return false;
	}
	Sent = Value;
	return true;
}

// True, recording Value, when it is more than Tolerance from what Sent last held.
static bool AcTakeIfMoved(TOptional<FVector>& Sent, const FVector& Value, double Tolerance)
{
	if (Sent.IsSet() && FVector::DistSquared(Sent.GetValue(), Value) <= Tolerance * Tolerance)
	{
		return false;
	}
	Sent = Value;
	return true;
}

// True, recording Frame, when the blade has moved or turned past the settle distances from Read, or Read is unset.
static bool AcTakeIfBladeMoved(TOptional<FTransform>& Read, const FTransform& Frame)
{
	if (Read.IsSet() &&
		FVector::DistSquared(Read->GetLocation(), Frame.GetLocation()) <= AcBladeSettleCm * AcBladeSettleCm &&
		Read->GetRotation().AngularDistance(Frame.GetRotation()) <= FMath::DegreesToRadians(AcBladeSettleDegrees) &&
		Read->GetScale3D().Equals(Frame.GetScale3D(), UE_KINDA_SMALL_NUMBER))
	{
		return false;
	}
	Read = Frame;
	return true;
}
// User.ArcTarget (#3276): how often a weapon looks again for a surface its arcs could land on, seconds.
static constexpr double AcArcLookSeconds = 0.2;
/** A weapon element system's component on Actor, under Root, inactive until presented. */
static UNiagaraComponent* AcSpawnEffectComponent(AActor& Actor, USceneComponent& Root, UNiagaraSystem& System)
{
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(&Actor);
	Component->SetupAttachment(&Root);
	Component->SetAutoActivate(false);
	Component->SetAutoDestroy(false);
	// The bridge's frame pump moves the weapon after the tick groups an attached system would otherwise simulate in;
	// ticking last places what a layer reads from Engine.Owner at this frame's pose (#3400).
	Component->SetTickBehavior(ENiagaraTickBehavior::ForceTickLast);
	Component->RegisterComponent();
	Component->SetAsset(&System);
	return Component;
}

/** An emitter's hook in its owner's own frame: UE axes, centimetres, unscaled (the actor's scale applies it). */
static FVector AcHookInObjectCm(const AcParticlePose& Pose, const AcVec3& Hook)
{
	const FQuat Root(Pose.rotation.x, Pose.rotation.y, Pose.rotation.z, Pose.rotation.w);
	const FQuat Part(Pose.part_rotation.x, Pose.part_rotation.y, Pose.part_rotation.z, Pose.part_rotation.w);
	const FVector World = FVector(Pose.part_origin.x, Pose.part_origin.y, Pose.part_origin.z) +
		Part.RotateVector(FVector(Hook.x, Hook.y, Hook.z));
	const FVector Local = Root.UnrotateVector(World - FVector(Pose.origin.x, Pose.origin.y, Pose.origin.z)) /
		FMath::Max(static_cast<double>(Pose.scale), UE_KINDA_SMALL_NUMBER);
	return FVector(Local.X, -Local.Y, Local.Z) * 100.0;
}

// The way the weapon's wielder faces, level: the object the frame attaches the weapon to (the frame pump places a
// held weapon each frame, so its actor's own attachment does not name the body), or the weapon itself lying alone.
// A mirrored AC object faces along its actor's -Y, as the weapon shot frames it.
static FVector AcWielderFacing(const AActor& Actor, uint32 ObjectId, const FAcFrameContextV2& Ctx, UAcObjectMirror& Mirror)
{
	const AActor* Wielder = nullptr;
	if (const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
			Ctx.PresentationProvider.GetPresentationFrame())
	{
		for (const FAcObjectAttachmentV1& Attachment : Frame->Attachments)
		{
			if (Attachment.ObjectId == ObjectId)
			{
				Wielder = Mirror.FindMirroredActor(Attachment.ParentId);
				break;
			}
		}
	}
	const FVector Forward = -(Wielder ? Wielder : &Actor)->GetActorRightVector();
	const FVector Level(Forward.X, Forward.Y, 0.0);
	return Level.IsNearlyZero() ? FVector::ForwardVector : Level.GetSafeNormal();
}

static bool AcHooksMoved(TConstArrayView<FVector> Solved, TConstArrayView<FVector> Current)
{
	if (Solved.Num() != Current.Num())
	{
		return true;
	}
	for (int32 Index = 0; Index < Solved.Num(); ++Index)
	{
		if (FVector::DistSquared(Solved[Index], Current[Index]) > AcResolveToleranceCm * AcResolveToleranceCm)
		{
			return true;
		}
	}
	return false;
}

void UAcWeaponElementDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	Effects = Owner.GetDomain<UAcEffectsDomain>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	SurfaceResponse = Owner.GetDomain<UAcSurfaceResponseDomain>();
	UiModel = Owner.GetUiModel();
	if (UiModel)
	{
		UiModel->OnCombatHit.AddUniqueDynamic(this, &UAcWeaponElementDomain::HandleCombatHit);
	}
	ResetElementAssetState();
}

void UAcWeaponElementDomain::CancelElementAssetPrewarm()
{
	if (ElementPrewarmHandle.IsValid())
	{
		ElementPrewarmHandle->CancelHandle();
		ElementPrewarmHandle.Reset();
	}
}

void UAcWeaponElementDomain::ResetElementAssetState()
{
	CancelElementAssetPrewarm();
	bElementPrewarmRequested = false;
	const int32 Count = FAcWeaponElementRegistry::Shipped().GetIndexCount();
	Systems.Reset();
	Overlays.Reset();
	Systems.SetNum(Count);
	WorldSystems.Reset();
	WorldSystems.SetNum(Count);
	Overlays.SetNum(Count);
	SystemReadsStrength.Init(false, Count);
	SystemReadsTint.Init(false, Count);
	SystemReadsGround.Init(false, Count);
	SystemReadsGroundNormal.Init(false, Count);
	SystemReadsFacing.Init(false, Count);
	SystemReadsArcTarget.Init(false, Count);
	SystemReadsHit.Init(false, Count);
	SystemReadsContact.Init(false, Count);
	ElementLoaded.Init(false, Count);
}

void UAcWeaponElementDomain::StartAsyncElementAssetPrewarm()
{
	if (bElementPrewarmRequested)
	{
		return;
	}
	bElementPrewarmRequested = true;
	TArray<FSoftObjectPath> Paths;
	auto QueueIfUnloaded = [&Paths](const TCHAR* Path)
	{
		if (!Path || !*Path)
		{
			return;
		}
		const FSoftObjectPath SoftPath(Path);
		if (SoftPath.IsValid() && !SoftPath.ResolveObject())
		{
			Paths.AddUnique(SoftPath);
		}
	};
	for (int32 Index = 1; Index < Systems.Num(); ++Index)
	{
		if (ElementLoaded.IsValidIndex(Index) && ElementLoaded[Index])
		{
			continue;
		}
		const EAcWeaponElement Element = static_cast<EAcWeaponElement>(Index);
		QueueIfUnloaded(AcWeaponElement::GetSystemPath(Element));
		QueueIfUnloaded(AcWeaponElement::GetWorldSystemPath(Element));
		QueueIfUnloaded(AcWeaponElement::GetOverlayPath(Element));
	}
	if (Paths.IsEmpty())
	{
		FinalizePrewarmedElementAssets();
	}
	else if (UAssetManager::IsInitialized())
	{
		ElementPrewarmHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
			MoveTemp(Paths),
			FStreamableDelegate::CreateWeakLambda(this, [this]()
			{
				FinalizePrewarmedElementAssets();
			}));
	}
}

void UAcWeaponElementDomain::EnsureElementLoaded(int32 Index)
{
	if (Index <= 0 || !ElementLoaded.IsValidIndex(Index) || ElementLoaded[Index])
	{
		return;
	}
	ElementLoaded[Index] = true;
	const EAcWeaponElement Element = static_cast<EAcWeaponElement>(Index);
	Systems[Index] = AcWeaponElement::LoadSystem(Element);
	if (!Systems[Index])
	{
		UE_LOG(LogAcObjectMirror, Warning,
			TEXT("AC_WEAPON_ELEMENT no %s system at %s; that element keeps its Classic effect"),
			AcWeaponElement::GetName(Element), AcWeaponElement::GetSystemPath(Element));
	}
	else
	{
		if (AcWeaponElement::GetWorldSystemPath(Element))
		{
			WorldSystems[Index] = AcWeaponElement::LoadWorldSystem(Element);
			if (!WorldSystems[Index])
			{
				UE_LOG(LogAcObjectMirror, Warning,
					TEXT("AC_WEAPON_ELEMENT no %s world system at %s; that element draws without it"),
					AcWeaponElement::GetName(Element), AcWeaponElement::GetWorldSystemPath(Element));
			}
		}
		// A parameter either system reads is handed to both (one the other does not declare is ignored), so the
		// world system can read what the first does not.
		const UNiagaraSystem* World = WorldSystems[Index];
		const auto Reads = [&](bool (*Read)(const UNiagaraSystem&))
		{
			return Read(*Systems[Index]) || (World && Read(*World));
		};
		SystemReadsStrength[Index] = Reads(&AcWeaponElement::ReadsStrength);
		SystemReadsTint[Index] = Reads(&AcWeaponElement::ReadsTint);
		SystemReadsGround[Index] = Reads(&AcWeaponElement::ReadsGround);
		SystemReadsGroundNormal[Index] = Reads(&AcWeaponElement::ReadsGroundNormal);
		SystemReadsFacing[Index] = Reads(&AcWeaponElement::ReadsFacing);
		SystemReadsArcTarget[Index] = Reads(&AcWeaponElement::ReadsArcTarget);
		SystemReadsHit[Index] = Reads(&AcWeaponElement::ReadsHit);
		SystemReadsContact[Index] = Reads(&AcWeaponElement::ReadsContact);
	}
	if (AcWeaponElement::GetOverlayPath(Element))
	{
		Overlays[Index] = AcWeaponElement::LoadOverlay(Element);
		if (!Overlays[Index])
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("AC_WEAPON_ELEMENT no %s overlay at %s; its weapons keep their own look"),
				AcWeaponElement::GetName(Element), AcWeaponElement::GetOverlayPath(Element));
		}
	}
}

void UAcWeaponElementDomain::FinalizePrewarmedElementAssets()
{
	for (int32 Index = 1; Index < Systems.Num(); ++Index)
	{
		EnsureElementLoaded(Index);
	}
	ElementPrewarmHandle.Reset();
	if (Effects)
	{
		Effects->InvalidateNativePresentation();
	}
}

void UAcWeaponElementDomain::LoadElementAssets()
{
	ResetElementAssetState();
	bElementPrewarmRequested = true;
	for (int32 Index = 1; Index < Systems.Num(); ++Index)
	{
		EnsureElementLoaded(Index);
	}
}

void UAcWeaponElementDomain::Deinitialize()
{
	CancelElementAssetPrewarm();
	if (UiModel)
	{
		UiModel->OnCombatHit.RemoveDynamic(this, &UAcWeaponElementDomain::HandleCombatHit);
	}
	UiModel = nullptr;
	PendingStrikes.Reset();
	RecentStruck.Reset();
	ReleaseAll();
}

void UAcWeaponElementDomain::OnBridgeLost()
{
	RecentStruck.Reset();
	ReleaseAll();
}

bool UAcWeaponElementDomain::IsEnabledByConsole()
{
	return CVarWeaponElementEffects.GetValueOnGameThread() != 0;
}

bool UAcWeaponElementDomain::IsActive() const
{
	return IsEnabledByConsole() && Assets &&
		Assets->GetRequestedEffectsRendition() == 2 &&
		(!LegacyView || LegacyView->GetNativePresentationMode() == EAcLegacyViewMode::Remastered);
}

static uint64 AcPresentationKey(uint32 ObjectId, uint32 PartIndex)
{
	return (static_cast<uint64>(ObjectId) << 32) | PartIndex;
}

static bool AcHasPartPose(const AcParticleEmitterState& Emitter)
{
	const uint32 Valid = AC_PARTICLE_POSE_ROOT_VALID | AC_PARTICLE_POSE_PART_VALID;
	return (Emitter.pose.flags & Valid) == Valid;
}

TConstArrayView<uint32> UAcWeaponElementDomain::GetSetupEmitters(uint32 SetupId) const
{
	if (const TArray<uint32>* Known = SetupEmitters.Find(SetupId))
	{
		return *Known;
	}
	const TArray<FAcEmitterSpec>* Specs = Assets ? Assets->FindSetupParticleSpecs(SetupId) : nullptr;
	if (!Specs)
	{
		// Not cached: the manifests may still be loading.
		return {};
	}
	TArray<uint32>& Emitters = SetupEmitters.Add(SetupId);
	for (const FAcEmitterSpec& Spec : *Specs)
	{
		Emitters.AddUnique(Spec.EmitterInfoId);
	}
	return Emitters;
}

FAcWeaponElementClaim UAcWeaponElementDomain::Claim(const AcParticleEmitterState& Emitter) const
{
	return FAcWeaponElementTable::Shipped().Classify(Emitter.info_id, Emitter.pose.setup_id,
		GetSetupEmitters(Emitter.pose.setup_id));
}

bool UAcWeaponElementDomain::ReplacesEmitter(uint32 ObjectId, const AcParticleEmitterState& Emitter,
	const AActor* OwnerActor) const
{
	const FAcWeaponElementClaim Claimed = Claim(Emitter);
	const int32 Element = static_cast<int32>(Claimed.Element);
	if (Element != 0 && ElementLoaded.IsValidIndex(Element) && !ElementLoaded[Element])
	{
		if (FApp::CanEverRender() && UAssetManager::IsInitialized())
		{
			UAcWeaponElementDomain* MutableThis = const_cast<UAcWeaponElementDomain*>(this);
			if (!MutableThis->bElementPrewarmRequested)
			{
				MutableThis->StartAsyncElementAssetPrewarm();
			}
			// While the async prewarm is in flight, let retail particles stand instead of stalling
			// the game thread on a ~300 ms Niagara sync load; FinalizePrewarmedElementAssets
			// invalidates native presentation as soon as the systems land (#8357).
			if (!ElementLoaded[Element] && ElementPrewarmHandle.IsValid())
			{
				return false;
			}
		}
		const_cast<UAcWeaponElementDomain*>(this)->EnsureElementLoaded(Element);
	}
	// Creatures run some of the same emitters on their bodies; only a static item actor holds a weapon. A part
	// first seen without its pose stays retail until it can be placed.
	return Element != 0 && Systems.IsValidIndex(Element) && Systems[Element] &&
		(Claimed.Strength >= 1.0f || SystemReadsStrength[Element]) &&
		(Claimed.Tint.A <= 0.0f || SystemReadsTint[Element]) && Cast<AStaticMeshActor>(OwnerActor) &&
		(AcHasPartPose(Emitter) || Presentations.Contains(AcPresentationKey(ObjectId, Emitter.part_index))) &&
		IsActive();
}

void UAcWeaponElementDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// Prewarm the Remastered weapon element Niagara systems asynchronously while the roster is up,
	// so world entry finds them resident instead of stalling the first in-world frames (#8357).
	if (IsActive() && !bElementPrewarmRequested && FApp::CanEverRender())
	{
		StartAsyncElementAssetPrewarm();
	}
	if (!Ctx.bInWorld || !Ctx.Frame || !Ctx.World || !Effects || !Mirror)
	{
		ReleaseAll();
		return;
	}
	if (IsActive() && !bElementPrewarmRequested)
	{
		StartAsyncElementAssetPrewarm();
	}
	Profile = FTickProfile();
	WarmUpSeconds = 0.0;
	Profile.bEnabled = AcDomainProfile::IsEnabled();
	const double TickStartSeconds = Profile.bEnabled ? FPlatformTime::Seconds() : 0.0;
	ON_SCOPE_EXIT
	{
		if (Profile.bEnabled)
		{
			UE_LOG(LogAcObjectMirror, Log,
				TEXT("[weapon-prof] total %.3f | presented %d | census %.3f | resolves %d %.3f | parameters %.3f | ground %.3f | contact %.3f | arc %.3f | hit %.3f | overlay %.3f"),
				(FPlatformTime::Seconds() - TickStartSeconds) * 1000.0, Profile.Presented, Profile.CensusMs,
				Profile.Resolves, Profile.ResolveMs, Profile.ParametersMs, Profile.GroundMs, Profile.ContactMs,
				Profile.ArcMs, Profile.HitMs, Profile.OverlayMs);
		}
	};
	TSet<uint64> Seen;
	const TArray<TPair<uint32, bool>> Strikes = MoveTemp(PendingStrikes);
	PendingStrikes.Reset();
	if (IsActive())
	{
		UpdateWindFrame(Ctx);
		// The player's blows land on the player's own effects near the creature struck (#3276); in missile stance where
		// the projectile that struck flew, which may still be in the air.
		const double Now = Ctx.World->GetTimeSeconds();
		const bool bRanged = UiModel && UiModel->GetActionBar().bValid &&
			UiModel->GetActionBar().Presentation == EAcUiActionBarPresentation::Missile;
		for (const TPair<uint32, bool>& Struck : Strikes)
		{
			if (bRanged)
			{
				RangedStrikes.Add({Struck.Key, Struck.Value, Now});
			}
			else if (const AActor* Target = Mirror->FindMirroredActor(Struck.Key))
			{
				NoteStrike(Ctx.PlayerGuid, *Target, Struck.Key, Struck.Value, Now);
			}
		}
		RecentFlights.RemoveAll([Now](const FFlight& Flight)
		{
			return Now - Flight.Seconds > AcFlightMemorySeconds;
		});
		for (int32 Index = 0; Index < RangedStrikes.Num();)
		{
			const FRangedStrike& Strike = RangedStrikes[Index];
			const AActor* Target = Mirror->FindMirroredActor(Strike.TargetId);
			if (!Target || NoteRangedStrike(Ctx.PlayerGuid, *Target, Strike.TargetId, Strike.bCritical, Now,
				Now - Strike.Seconds >= AcFlightWaitSeconds))
			{
				RangedStrikes.RemoveAt(Index);
			}
			else
			{
				++Index;
			}
		}
		TickImpacts(Now);
		struct FPart
		{
			TArray<FVector> HooksCm;
			uint32 SetupId = 0;
			uint8 Element = 0;
			float Strength = 0.0f;
			FLinearColor Tint{FLinearColor::Transparent};
			bool bRunning = false;
		};
		for (const TPair<uint32, FAcNativeParticleOwner>& OwnerPair : Effects->GetNativeParticles().GetOwners())
		{
			AActor* Actor = OwnerPair.Value.bPresent ? Mirror->FindMirroredActor(OwnerPair.Key) : nullptr;
			if (!Actor)
			{
				continue;
			}
			TMap<uint32, FPart> Parts;
			const double CensusStartSeconds = Profile.bEnabled ? FPlatformTime::Seconds() : 0.0;
			for (const TPair<uint32, FAcNativeParticleEmitter>& EmitterPair : OwnerPair.Value.Emitters)
			{
				const AcParticleEmitterState& Census = EmitterPair.Value.Census;
				if (!(Census.flags & AC_PARTICLE_EMITTER_VALID) || !ReplacesEmitter(OwnerPair.Key, Census, Actor))
				{
					continue;
				}
				FPart& Part = Parts.FindOrAdd(Census.part_index);
				const FAcWeaponElementClaim Claimed = Claim(Census);
				Part.SetupId = Census.pose.setup_id;
				Part.Element = static_cast<uint8>(Claimed.Element);
				Part.Strength = FMath::Max(Part.Strength, Claimed.Strength);
				// The first emitter naming a colour gives it: a set runs one tinted emitter.
				if (Part.Tint.A <= 0.0f)
				{
					Part.Tint = Claimed.Tint;
				}
				Part.bRunning |= !(Census.flags & AC_PARTICLE_EMITTER_STOPPED);
				if (AcHasPartPose(Census))
				{
					Part.HooksCm.Add(AcHookInObjectCm(Census.pose, Census.hook_origin));
				}
			}
			if (Profile.bEnabled)
			{
				Profile.CensusMs += (FPlatformTime::Seconds() - CensusStartSeconds) * 1000.0;
			}
			for (TPair<uint32, FPart>& PartPair : Parts)
			{
				const uint64 Key = AcPresentationKey(OwnerPair.Key, PartPair.Key);
				FPart& Part = PartPair.Value;
				// A last-known pose names no part; an effect already placed keeps its blade through it. A part with
				// neither was not claimed (ReplacesEmitter), so the Effects domain still draws it.
				if (Part.HooksCm.IsEmpty())
				{
					const FPresentation* Existing = Presentations.Find(Key);
					if (!Existing)
					{
						continue;
					}
					Part.HooksCm = Existing->SolvedHooksCm;
				}
				Seen.Add(Key);
				Present(Key, *Actor, OwnerPair.Key, Part.SetupId, Part.Element, Part.Strength, Part.Tint, Part.HooksCm,
					Part.bRunning, Ctx, Dt);
			}
		}
	}
	else
	{
		// Effects off (Classic, or ac.WeaponElementEffects 0): a ranged blow still playing goes with the rest.
		ReleaseImpacts();
	}
	for (auto It = Presentations.CreateIterator(); It; ++It)
	{
		if (!Seen.Contains(It.Key()))
		{
			NoteFlight(It.Value(), Ctx.World->GetTimeSeconds());
			Retire(It.Value());
			It.RemoveCurrent();
		}
	}
}

void UAcWeaponElementDomain::Present(uint64 Key, AActor& Actor, uint32 ObjectId, uint32 SetupId, uint8 Element,
	float Strength, const FLinearColor& Tint, TConstArrayView<FVector> HooksCm, bool bRunning,
	const FAcFrameContextV2& Ctx, float Dt)
{
	FPresentation& Presentation = Presentations.FindOrAdd(Key);
	UNiagaraComponent* Component = Presentation.Component.Get();
	if (Component && (Presentation.Actor.Get() != &Actor || Presentation.Element != Element))
	{
		Retire(Presentation);
		Presentation = FPresentation();
		Component = nullptr;
	}
	if (!Component)
	{
		EnsureElementLoaded(Element);
		UNiagaraSystem* System = Systems.IsValidIndex(Element) ? Systems[Element].Get() : nullptr;
		USceneComponent* Root = Actor.GetRootComponent();
		if (!System || !Root)
		{
			return;
		}
		Component = AcSpawnEffectComponent(Actor, *Root, *System);
		Presentation = FPresentation();
		Presentation.Component = Component;
		if (UNiagaraSystem* WorldSystem = WorldSystems[Element])
		{
			Presentation.WorldComponent = AcSpawnEffectComponent(Actor, *Root, *WorldSystem);
		}
		Presentation.Actor = &Actor;
		Presentation.Element = Element;
		const AActor* Player = Mirror->FindMirroredActor(Ctx.PlayerGuid);
		Presentation.bLoosedByPlayer = Player &&
			FVector::DistSquared(Actor.GetActorLocation(), Player->GetActorLocation()) <= AcFlightLaunchCm * AcFlightLaunchCm;
		// The frame names no projectile's archer: one first seen unheld by the player while the player is in missile
		// stance is taken for the player's. An enemy's arrow would need its archer beside a player shooting too.
		Presentation.bPlayersProjectile = Presentation.bLoosedByPlayer && Mirror->GetHolder(ObjectId) == 0 &&
			UiModel && UiModel->GetActionBar().bValid &&
			UiModel->GetActionBar().Presentation == EAcUiActionBarPresentation::Missile;
	}
	// Everyone else's effects sleep once out of every view for a second (FXT_AcWeaponElement, Low through Ultra); the
	// player's own never do (#4568): one the player holds, or the player's projectile while nobody holds it. A weapon
	// someone else held and dropped near the player stays scalable.
	const uint32 Holder = Mirror->GetHolder(ObjectId);
	Presentation.bEverHeld |= Holder != 0;
	const bool bPlayers = Holder == Ctx.PlayerGuid ||
		(Holder == 0 && !Presentation.bEverHeld && Presentation.bPlayersProjectile);
	const bool bWasScalable = Presentation.SentPlayers.IsSet() && !Presentation.SentPlayers.GetValue();
	if (AcTakeIfChanged(Presentation.SentPlayers, bPlayers))
	{
		// Taken by the player from someone else: an effect asleep, or still draining its particles after a cull (it
		// reads active until they die), is unregistered here but not woken, so it starts again now.
		const bool bRestart = bPlayers && bWasScalable && bRunning;
		Presentation.ForEachComponent([bPlayers, bRestart](UNiagaraComponent& Each)
		{
			Each.SetAllowScalability(!bPlayers);
			if (bRestart)
			{
				AcRestart(Each);
			}
		});
	}
	++Profile.Presented;
	// The gaps between the pieces follow the mesh drawn: a Remastered replacement's shapes are its own.
	FString DrawnPayload = UAcItemReplacementComponent::FindDrawnPayload(Actor);
	bool bResolved = true;
	if (Presentation.SetupId != SetupId || AcHooksMoved(Presentation.SolvedHooksCm, HooksCm) ||
		Presentation.BridgePayload != DrawnPayload)
	{
		AcDomainProfile::FScopedMs Scope(Profile.bEnabled, Profile.ResolveMs);
		++Profile.Resolves;
		bResolved = Resolve(Presentation, Actor, ObjectId, SetupId, HooksCm, MoveTemp(DrawnPayload), Ctx);
	}
	// A weapon hidden while its Remastered mesh loads holds its element back until it shows (#7413), a payload switch
	// that cannot re-solve yet included.
	const bool bHiddenForLoad = UAcItemReplacementComponent::IsHiddenForLoad(Actor);
	if (!bResolved)
	{
		// A placed effect keeps drawing through a failed re-solve: it still takes this frame's wind, so it never
		// drifts on with air that has since dropped.
		if (bHiddenForLoad)
		{
			Presentation.Intensity = FMath::FInterpConstantTo(Presentation.Intensity, 0.0f, Dt, 1.0f / AcFadeOutSeconds);
		}
		Presentation.Wind = GetWindAt(*Component, Ctx);
		const bool bIntensityChanged = AcTakeIfChanged(Presentation.SentIntensity, Presentation.Intensity);
		const bool bWindChanged = AcTakeIfMoved(Presentation.SentWind, Presentation.Wind, AcWindResendCmPerSecond);
		if (bIntensityChanged || bWindChanged)
		{
			Presentation.ForEachComponent([&Presentation, bIntensityChanged, bWindChanged](UNiagaraComponent& Each)
			{
				if (bIntensityChanged)
				{
					AcWeaponElement::SetIntensity(Each, Presentation.Intensity);
				}
				if (bWindChanged)
				{
					AcWeaponElement::SetWind(Each, Presentation.Wind);
				}
			});
		}
		return;
	}
	const double Now = Ctx.World->GetTimeSeconds();
	const bool bBladeMoved = AcTakeIfBladeMoved(Presentation.ReadFrame, Component->GetComponentTransform());
	// The client stops an element's emitters (a stance or a buff ending) before it destroys them: fade with it.
	const bool bShown = bRunning && !bHiddenForLoad;
	Presentation.Intensity = FMath::FInterpConstantTo(Presentation.Intensity, bShown ? 1.0f : 0.0f, Dt,
		1.0f / (bShown ? AcFadeInSeconds : AcFadeOutSeconds));
	const bool bStrengthChanged = Presentation.Strength != Strength;
	Presentation.Strength = Strength;
	const bool bTintChanged = !Presentation.bTintSet || Presentation.Tint != Tint;
	Presentation.Tint = Tint;
	Presentation.bTintSet = true;
	{
		AcDomainProfile::FScopedMs Scope(Profile.bEnabled, Profile.ParametersMs);
		Presentation.Wind = GetWindAt(*Component, Ctx);
		const bool bIntensityChanged = AcTakeIfChanged(Presentation.SentIntensity, Presentation.Intensity);
		const bool bWindChanged = AcTakeIfMoved(Presentation.SentWind, Presentation.Wind, AcWindResendCmPerSecond);
		if (bIntensityChanged || bStrengthChanged || bTintChanged || bWindChanged)
		{
			Presentation.ForEachComponent(
				[&Presentation, bIntensityChanged, bStrengthChanged, bTintChanged, bWindChanged](UNiagaraComponent& Each)
			{
				if (bIntensityChanged)
				{
					AcWeaponElement::SetIntensity(Each, Presentation.Intensity);
				}
				if (bStrengthChanged)
				{
					AcWeaponElement::SetStrength(Each, Presentation.Strength);
				}
				if (bTintChanged)
				{
					AcWeaponElement::SetTint(Each, Presentation.Tint);
				}
				if (bWindChanged)
				{
					AcWeaponElement::SetWind(Each, Presentation.Wind);
				}
			});
		}
	}
	if (SystemReadsGround[Element] || SystemReadsGroundNormal[Element])
	{
		AcDomainProfile::FScopedMs Scope(Profile.bEnabled, Profile.GroundMs);
		const FVector From = Component->GetComponentLocation();
		if (Now - Presentation.GroundTracedSeconds >= AcGroundRetraceSeconds ||
			FVector::DistSquaredXY(From, Presentation.GroundTracedFrom) >= AcGroundRetraceCm * AcGroundRetraceCm)
		{
			Presentation.GroundZ = GetGroundBelow(*Component, Actor, Presentation.GroundNormal);
			Presentation.GroundTracedFrom = From;
			Presentation.GroundTracedSeconds = Now;
		}
		const bool bGround = SystemReadsGround[Element] &&
			AcTakeIfChanged(Presentation.SentGround, Presentation.GroundZ);
		const bool bGroundNormal = SystemReadsGroundNormal[Element] &&
			AcTakeIfChanged(Presentation.SentGroundNormal, Presentation.GroundNormal);
		if (bGround || bGroundNormal)
		{
			Presentation.ForEachComponent([&Presentation, bGround, bGroundNormal](UNiagaraComponent& Each)
			{
				if (bGround)
				{
					AcWeaponElement::SetGround(Each, Presentation.GroundZ);
				}
				if (bGroundNormal)
				{
					AcWeaponElement::SetGroundNormal(Each, Presentation.GroundNormal);
				}
			});
		}
	}
	// Only a surface that cannot move is a contact (FindContact), so a blade held still keeps the one it found.
	if (SystemReadsContact[Element] && (bBladeMoved || !Presentation.SentContact.IsSet()))
	{
		AcDomainProfile::FScopedMs Scope(Profile.bEnabled, Profile.ContactMs);
		FVector ContactNormal{FVector::UpVector};
		const FVector4f Contact = AcWeaponElementWorld::FindContact(*Component, Presentation.BladeLengthCm, Actor,
			Actor.GetAttachParentActor(), ContactNormal);
		if (AcTakeIfChanged(Presentation.SentContact, Contact) || Presentation.SentContactNormal != ContactNormal)
		{
			Presentation.SentContactNormal = ContactNormal;
			Presentation.ForEachComponent([&Contact, &ContactNormal](UNiagaraComponent& Each)
			{
				AcWeaponElement::SetContact(Each, Contact, ContactNormal);
			});
		}
	}
	if (SystemReadsFacing[Element] || SystemReadsArcTarget[Element] || SystemReadsHit[Element])
	{
		Presentation.Facing = AcWielderFacing(Actor, ObjectId, Ctx, *Mirror);
	}
	if (SystemReadsFacing[Element] && AcTakeIfChanged(Presentation.SentFacing, Presentation.Facing))
	{
		Presentation.ForEachComponent([&Presentation](UNiagaraComponent& Each)
		{
			AcWeaponElement::SetFacing(Each, Presentation.Facing);
		});
	}
	if (SystemReadsArcTarget[Element])
	{
		AcDomainProfile::FScopedMs Scope(Profile.bEnabled, Profile.ArcMs);
		if (Now >= Presentation.NextArcSeconds)
		{
			const AActor* Wielder = Mirror->FindMirroredActor(Holder);
			Presentation.ArcTarget = AcWeaponElementWorld::FindArcTarget(*Component, Presentation.BladeLengthCm,
				Presentation.Facing, Actor, Wielder, Presentation.ArcTurn++);
			Presentation.NextArcSeconds = Now + AcArcLookSeconds;
		}
		if (AcTakeIfChanged(Presentation.SentArcTarget, Presentation.ArcTarget))
		{
			Presentation.ForEachComponent([&Presentation](UNiagaraComponent& Each)
			{
				AcWeaponElement::SetArcTarget(Each, Presentation.ArcTarget);
			});
		}
	}
	if (SystemReadsHit[Element])
	{
		AcDomainProfile::FScopedMs Scope(Profile.bEnabled, Profile.HitMs);
		// A new holder or a teleport starts the blade's history afresh, or a blow could land along the old path.
		const FVector BladeStart = Component->GetComponentLocation();
		if (!AcBladeHistoryHolds(Presentation.RecentHands, Presentation.RecentHolder, Holder, BladeStart))
		{
			// Unheld before and after, it covered more than a teleport's jump in a frame: an arrow in the air.
			if (Holder == 0 && Presentation.RecentHolder == 0 && !Presentation.RecentHands.IsEmpty())
			{
				Presentation.FlewSeconds = Now;
			}
			Presentation.RecentHands.Reset();
			Presentation.RecentTips.Reset();
			Presentation.RecentHolder = Holder;
		}
		else if (Holder == 0 && !Presentation.RecentHands.IsEmpty() &&
			FVector::DistSquared(Presentation.RecentHands.Last(), BladeStart) >= AcFlightStepCm * AcFlightStepCm)
		{
			Presentation.FlewSeconds = Now;
		}
		Presentation.RecentHands.Add(BladeStart);
		Presentation.RecentTips.Add(AcWeaponElementWorld::GetTip(*Component, Presentation.BladeLengthCm));
		if (Presentation.RecentHands.Num() > AcStrikeRecentPoses)
		{
			Presentation.RecentHands.RemoveAt(0);
			Presentation.RecentTips.RemoveAt(0);
		}
		if (Presentation.HitTargetId != 0 && Now - Presentation.HitSeconds < AcFollowHitSeconds)
		{
			if (const AActor* Target = Mirror->FindMirroredActor(Presentation.HitTargetId))
			{
				const AcWeaponElementWorld::FStrikeSpot Spot{Presentation.HitBone, Presentation.HitLocal,
					Presentation.HitLocalBone};
				Presentation.HitPoint = AcWeaponElementWorld::GetStrikePoint(*Target, Spot);
				Presentation.HitBonePoint = AcWeaponElementWorld::GetStrikeBonePoint(*Target, Spot);
			}
		}
		FPresentation::FSentHits Hits;
		Hits.Hit = FVector4f(FVector3f(Presentation.HitPoint),
			static_cast<float>(FMath::Min(Now - Presentation.HitSeconds, AcNoHitSeconds)));
		Hits.Bone = Presentation.HitBonePoint;
		Hits.bCritical = Presentation.bHitCritical;
		// Each recent blow follows its own bone while anything left on it may still stand.
		for (FRecentBlow& Blow : Presentation.RecentBlows)
		{
			if (Blow.TargetId != 0 && Now - Blow.Seconds < AcFollowHitSeconds)
			{
				if (const AActor* Target = Mirror->FindMirroredActor(Blow.TargetId))
				{
					Blow.BonePoint = AcWeaponElementWorld::GetStrikeBonePoint(*Target,
						{Blow.Bone, Blow.LocalBone, Blow.LocalBone});
				}
			}
			Hits.Recent.Add(FVector4f(FVector3f(Blow.BonePoint), static_cast<float>(Now - Blow.Seconds)));
		}
		// Only the player's own weapons take blows, so every other weapon's hits hold the "none" values.
		if (AcTakeIfChanged(Presentation.SentHits, Hits))
		{
			Presentation.ForEachComponent([&Hits](UNiagaraComponent& Each)
			{
				AcWeaponElement::SetHit(Each, Hits.Hit, Hits.Bone, Hits.bCritical);
				AcWeaponElement::SetRecentHits(Each, Hits.Recent);
			});
		}
	}
	{
		AcDomainProfile::FScopedMs Scope(Profile.bEnabled, Profile.OverlayMs);
		PresentOverlay(Presentation, Actor, bBladeMoved);
	}
	// Both systems start and stop in the same frame: the world system's layers run on the first's schedule. One asleep
	// under its effect type's scalability (inactive, still with the scalability manager, which wakes it when it passes
	// again) is left asleep while the weapon's emitters run: a reset activation would unregister it and undo the cull
	// every frame. Once they stop it is deactivated for good, or the manager would wake an effect the weapon no longer
	// has (#4568).
	if (bShown && Presentation.ShownSinceSeconds < 0.0)
	{
		Presentation.ShownSinceSeconds = Now;
	}
	else if (!bShown)
	{
		Presentation.ShownSinceSeconds = -1.0;
	}
	Wake(Presentation, Actor, Now);
	const bool bFadedOut = Presentation.Intensity <= 0.0f;
	Presentation.ForEachComponent([bRunning, bFadedOut](UNiagaraComponent& Each)
	{
		const bool bAsleep = AcIsAsleep(Each);
		if (bRunning && !Each.IsActive() && !bAsleep)
		{
			AcRestart(Each);
		}
		else if (!bRunning && bFadedOut && (Each.IsActive() || bAsleep))
		{
			Each.Deactivate();
		}
	});
}

float UAcWeaponElementDomain::GetHeldFireHeat(uint32 HolderId) const
{
	if (HolderId == 0 || !Mirror || !IsActive())
	{
		return 0.0f;
	}
	// A weapon's parts each carry an effect: take its hottest part, then sum the weapons.
	TMap<uint32, float, TInlineSetAllocator<4>> HeatByWeapon;
	for (const TPair<uint64, FPresentation>& Pair : Presentations)
	{
		const FPresentation& Presentation = Pair.Value;
		const float Heat = Presentation.Intensity * Presentation.Strength;
		if (!Presentation.Component.IsValid() || !(Heat > 0.0f))
		{
			continue;
		}
		const TCHAR* Name = AcWeaponElement::GetName(static_cast<EAcWeaponElement>(Presentation.Element));
		if (FCString::Strcmp(Name, TEXT("fire")) != 0 && FCString::Strcmp(Name, TEXT("fireorb")) != 0)
		{
			continue;
		}
		const uint32 ObjectId = static_cast<uint32>(Pair.Key >> 32);
		if (Mirror->GetHolder(ObjectId) != HolderId)
		{
			continue;
		}
		float& Hottest = HeatByWeapon.FindOrAdd(ObjectId, 0.0f);
		Hottest = FMath::Max(Hottest, FMath::Min(Heat, 1.0f));
	}
	float Total = 0.0f;
	for (const TPair<uint32, float>& Weapon : HeatByWeapon)
	{
		Total += Weapon.Value;
	}
	return Total;
}

FLinearColor UAcWeaponElementDomain::GetLightTint(uint32 ObjectId) const
{
	for (const TPair<uint64, FPresentation>& Pair : Presentations)
	{
		const FPresentation& Presentation = Pair.Value;
		// Only while the effect shows: a stopped emitter's presentation lingers faded out (review).
		if (static_cast<uint32>(Pair.Key >> 32) == ObjectId && Presentation.Component.IsValid() &&
			Presentation.Intensity > 0.0f && Presentation.bTintSet && Presentation.Tint.A > 0.0f)
		{
			return Presentation.Tint;
		}
	}
	return FLinearColor::Transparent;
}

bool UAcWeaponElementDomain::ReplacesLights(uint32 ObjectId) const
{
	for (const TPair<uint64, FPresentation>& Pair : Presentations)
	{
		const FPresentation& Presentation = Pair.Value;
		// An effect asleep under scalability draws no light of its own, so the weapon keeps its native one (#4568).
		if (static_cast<uint32>(Pair.Key >> 32) == ObjectId && Presentation.Component.IsValid() &&
			!AcIsAsleep(*Presentation.Component) && Presentation.Intensity > 0.0f &&
			AcWeaponElement::ReplacesWeaponLights(static_cast<EAcWeaponElement>(Presentation.Element)))
		{
			return true;
		}
	}
	return false;
}

void UAcWeaponElementDomain::RaiseWeaponTranslucency(TMap<uint32, float>& InOutTranslucency) const
{
	for (const TPair<uint64, FPresentation>& Pair : Presentations)
	{
		const FPresentation& Presentation = Pair.Value;
		const float Translucency =
			AcWeaponElement::GetWeaponTranslucency(static_cast<EAcWeaponElement>(Presentation.Element));
		if (Translucency > 0.0f && Presentation.Component.IsValid() && !AcIsAsleep(*Presentation.Component) &&
			Presentation.Intensity > 0.0f)
		{
			float& Held = InOutTranslucency.FindOrAdd(static_cast<uint32>(Pair.Key >> 32));
			Held = FMath::Max(Held, Translucency);
		}
	}
}

TArray<UAcWeaponElementDomain::FEffectView> UAcWeaponElementDomain::GetEffectsForTooling() const
{
	TArray<FEffectView> Views;
	for (const TPair<uint64, FPresentation>& Pair : Presentations)
	{
		const FPresentation& Presentation = Pair.Value;
		if (!Presentation.Component.IsValid())
		{
			continue;
		}
		FEffectView& View = Views.AddDefaulted_GetRef();
		View.ObjectId = static_cast<uint32>(Pair.Key >> 32);
		View.PartIndex = static_cast<uint32>(Pair.Key & 0xFFFFFFFFull);
		View.Element = Presentation.Element;
		View.Strength = Presentation.Strength;
		View.Intensity = Presentation.Intensity;
		View.BladeLengthCm = Presentation.BladeLengthCm;
		View.Roundness = Presentation.Roundness;
		View.WindCmPerSecond = Presentation.Wind;
		View.Component = Presentation.Component;
		View.WorldComponent = Presentation.WorldComponent;
		View.Hooks = Presentation.OverlayHooks;
		View.Bridges = Presentation.Bridges;
	}
	return Views;
}

int32 UAcWeaponElementDomain::PlayHeroMoment(uint32 ObjectId)
{
	int32 Count = 0;
	for (const TPair<uint64, FPresentation>& Pair : Presentations)
	{
		if (Pair.Value.Component.IsValid() && (ObjectId == 0 || static_cast<uint32>(Pair.Key >> 32) == ObjectId))
		{
			Pair.Value.ForEachComponent([](UNiagaraComponent& Each)
			{
				AcWeaponElement::PlayHeroMoment(Each);
			});
			++Count;
		}
	}
	return Count;
}
static FAutoConsoleCommandWithWorldAndArgs GAcWeaponElementHeroCommand(
	TEXT("ac.WeaponElementHero"),
	TEXT("Play the elemental weapon effects' hero moment now (fire's and frost's breath), for review and capture. ")
	TEXT("Args: [object id] (0x hex or decimal); none plays every live effect's."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcWeaponElementDomain* Domain = Bridge ? Bridge->GetDomain<UAcWeaponElementDomain>() : nullptr;
		if (!Domain)
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("ac.WeaponElementHero: no bridge in this world"));
			return;
		}
		// No argument plays every effect's; an argument must be a real object id, never read as "all".
		uint32 ObjectId = 0;
		if (!Args.IsEmpty())
		{
			TCHAR* End = nullptr;
			const uint64 Parsed = FCString::Strtoui64(*Args[0], &End, 0);
			if (!End || *End != 0 || Parsed == 0 || Parsed > MAX_uint32)
			{
				UE_LOG(LogAcObjectMirror, Warning, TEXT("ac.WeaponElementHero: '%s' is not an object id"), *Args[0]);
				return;
			}
			ObjectId = static_cast<uint32>(Parsed);
		}
		UE_LOG(LogAcObjectMirror, Display, TEXT("ac.WeaponElementHero: %d effect(s)"), Domain->PlayHeroMoment(ObjectId));
	}));

// Edit weapon_elements_v1.json or weapon_element_systems_v1.json and see it on the next frame: both are read again,
// each element's system and overlay loaded again, and every placed effect dropped, so each weapon is classified anew
// and placed with its new element, strength and colour (#3571); a new element needs only its registry entry and
// assets (#3570).
static FAutoConsoleCommandWithWorldAndArgs GAcWeaponElementTableReloadCommand(
	TEXT("ac.WeaponElementTableReload"),
	TEXT("Read Resources/Effects/weapon_element_systems_v1.json and weapon_elements_v1.json again and re-place the ")
	TEXT("live weapon element effects. A malformed registry or table is refused and both in use kept."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
	{
		FString Error;
		if (!FAcWeaponElementTable::ReloadShipped(Error))
		{
			UE_LOG(LogAcBridge, Error, TEXT("ac.WeaponElementTableReload: kept the registry and table in use: %s"),
				*Error);
			return;
		}
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcWeaponElementDomain* Domain = Bridge ? Bridge->GetDomain<UAcWeaponElementDomain>() : nullptr;
		if (Domain)
		{
			Domain->ReplaceAll();
		}
		UE_LOG(LogAcBridge, Display, TEXT("ac.WeaponElementTableReload: reloaded%s"),
			Domain ? TEXT(", live effects re-placed") : TEXT(" (no bridge in this world)"));
	}));

void UAcWeaponElementDomain::UpdateWindFrame(const FAcFrameContextV2& Ctx)
{
	WindFrame = FWindFrame();
	if (!WakeFrame)
	{
		WakeFrame = MakeShared<AcWindWake::FState>();
	}
	*WakeFrame = AcWindWake::FState();
	const UMaterialParameterCollectionInstance* Weather = Assets && Assets->BiomeMotionMPC
		? Ctx.World->GetParameterCollectionInstance(Assets->BiomeMotionMPC) : nullptr;
	if (!Weather || !SurfaceResponse)
	{
		return;
	}
	float ReducedMotion = 0.0f;
	Weather->GetScalarParameterValue(TEXT("BiomeReducedMotion"), ReducedMotion);
	const float Scale = CVarWeaponElementWindScale.GetValueOnGameThread();
	const float Gain = (ReducedMotion > 0.0f ? AcReducedMotionWindScale : 1.0f) *
		(FMath::IsFinite(Scale) ? FMath::Max(Scale, 0.0f) : 0.0f);
	// A spell's wake is the projectile's own air, so it reaches a weapon under cover as well (#4951).
	AcWindWake::Read(*Weather, *WakeFrame);
	WindFrame.WakeGain = Gain;
	// The player's own shelter stands in for every wielder's: the effects that matter are the ones near the camera.
	const float Exposure = AcWeaponElement::GetWindExposure(SurfaceResponse->GetEnvironmentPresentationState());
	if (Exposure <= 0.0f)
	{
		return;
	}
	FLinearColor Wind = FLinearColor::Transparent;
	FLinearColor PhaseOffset = FLinearColor::Transparent;
	float SnowBlend = 0.0f;
	Weather->GetVectorParameterValue(TEXT("BiomeWind"), Wind);
	Weather->GetVectorParameterValue(TEXT("WindPhaseOffset"), PhaseOffset);
	Weather->GetScalarParameterValue(TEXT("SnowWindBlend"), SnowBlend);
	WindFrame.Wind = FVector2D(Wind.R, Wind.G);
	WindFrame.PhaseOffset = FVector2D(PhaseOffset.R, PhaseOffset.G);
	WindFrame.SnowBlend = SnowBlend;
	WindFrame.Exposure = Exposure * Gain;
}

FVector UAcWeaponElementDomain::GetWindAt(const UNiagaraComponent& Component, const FAcFrameContextV2& Ctx) const
{
	const FVector Location = Component.GetComponentLocation();
	const FVector Wake = WakeFrame && WindFrame.WakeGain > 0.0f
		? AcWindWake::AirVelocity(*WakeFrame, Location) * WindFrame.WakeGain : FVector::ZeroVector;
	if (WindFrame.Exposure <= 0.0f)
	{
		return Wake;
	}
	AcWindGust::FState State;
	State.Wind = WindFrame.Wind;
	State.PhaseOffset = WindFrame.PhaseOffset;
	State.SnowBlend = WindFrame.SnowBlend;
	// The gust field is laid out in absolute world XY, so a rebase does not move it.
	const FVector Absolute = Location + FVector(Ctx.World->OriginLocation);
	return AcWindGust::AirVelocity(State, FVector2D(Absolute.X, Absolute.Y), Ctx.World->GetTimeSeconds()) *
		WindFrame.Exposure + Wake;
}

float UAcWeaponElementDomain::GetGroundBelow(const UNiagaraComponent& Component, const AActor& Actor,
	FVector& OutNormal) const
{
	OutNormal = FVector::UpVector;
	const FVector Start = Component.GetComponentLocation();
	const FVector End = Start - FVector(0.0, 0.0, AcGroundTraceCm);
	// The weapon and the body holding it are not the ground.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcWeaponElementGround), false, &Actor);
	if (const AActor* Wielder = Actor.GetAttachParentActor())
	{
		Params.AddIgnoredActor(Wielder);
	}
	FHitResult Hit;
	const UWorld* World = Component.GetWorld();
	// The camera channel: streamed terrain blocks only it (and the weather's), and building shells and floors carry
	// camera collision too; a Visibility trace passed through the terrain and always fell back.
	if (!World || !World->LineTraceSingleByChannel(Hit, Start, End, ECC_Camera, Params))
	{
		return static_cast<float>(Start.Z - AcGroundFallbackCm);
	}
	OutNormal = Hit.ImpactNormal;
	return static_cast<float>(Hit.ImpactPoint.Z);
}

bool UAcWeaponElementDomain::Resolve(FPresentation& Presentation, AActor& Actor, uint32 ObjectId, uint32 SetupId,
	TConstArrayView<FVector> HooksCm, FString DrawnPayload, const FAcFrameContextV2& Ctx) const
{
	UNiagaraComponent* Component = Presentation.Component.Get();
	if (!Component)
	{
		return false;
	}
	// The mesh drawn for this placement, posed as the mirror poses it: the Classic canonical mesh, or while a Remastered
	// replacement shows, its coarsest LOD. A replacement keeps the retail length and grip (ADR 0045) but not its shape
	// (the Blade of the Quiddity is straighter than retail's, the Axe's shaft reaches higher), so the effect hugs and
	// bridges the one the player sees.
	// A payload the overlay just switched to may still be reading off the game thread (#4526): re-solve once it is.
	bool bPayloadPending = false;
	if (!DrawnPayload.IsEmpty() && !AcItemReplacement::RequestPayload(DrawnPayload, bPayloadPending) && bPayloadPending)
	{
		return false;
	}
	TArray<FVector3f> VerticesCm;
	const FAcRuntimeStaticMeshData* PosedMesh = nullptr;
	const uint32 Count = FMath::Min<uint32>(Ctx.Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcObject& Object = Ctx.Frame->objects[Index];
		if (Object.object_id != ObjectId)
		{
			continue;
		}
		const uint32 Variant =
			UAcObjectMirror::WieldPlacementVariant(Object.placement_id, Mirror->IsHeld(ObjectId)).Get(0);
		FTransform Pose;
		const TArray<FAcRuntimeStaticMeshData>* Lods =
			DrawnPayload.IsEmpty() ? nullptr : AcItemReplacement::FindPayloadLods(DrawnPayload);
		const FAcRuntimeStaticMeshData* Mesh =
			Lods && !Lods->IsEmpty() ? &Lods->Last() : AcItemReplacement::FindClassicMesh(SetupId);
		if (Mesh && AcItemReplacement::FindPoseTransform(SetupId, Variant, Pose))
		{
			VerticesCm.Reserve(Mesh->Vertices.Num());
			for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh->Vertices)
			{
				VerticesCm.Add(FVector3f(Pose.TransformPosition(FVector(Vertex.Position))));
			}
			PosedMesh = Mesh;
		}
		break;
	}
	AcWeaponElement::FBlade Blade;
	const EAcWeaponElement Element = static_cast<EAcWeaponElement>(Presentation.Element);
	const AcWeaponElement::EBladeExtent Extent = AcWeaponElement::GetBladeExtent(Element);
	// A look drawn on the crystal alone lies along the crystal: a Balister's limbs across its stock, not the stock.
	const TArray<FVector3f> CrystalCm = PosedMesh && AcWeaponElement::IsDrawnOnCrystal(Element)
		? AcItemReplacement::FindCrystalPoints(*PosedMesh, VerticesCm, DrawnPayload) : TArray<FVector3f>();
	// The mesh's triangles let a source in open air beside it move onto it; the crystal's points have none.
	if (!AcWeaponElement::SolveBlade(HooksCm, CrystalCm.IsEmpty() ? TConstArrayView<FVector3f>(VerticesCm) : CrystalCm,
			Extent, Blade, CrystalCm.IsEmpty() && PosedMesh ? TConstArrayView<uint32>(PosedMesh->Indices)
			: TConstArrayView<uint32>()))
	{
		return false;
	}
	if (PosedMesh)
	{
		AcWeaponElement::FollowCrystal(CrystalCm, Blade);
		AcWeaponElement::FindBridges(VerticesCm, PosedMesh->Indices, Blade);
	}
	Presentation.ForEachComponent([&Blade](UNiagaraComponent& Each)
	{
		AcWeaponElement::PlaceEffect(Each, Blade);
	});
	Presentation.Bridges.Reset();
	for (int32 Bridge = 0; Bridge < Blade.BridgeCount; ++Bridge)
	{
		Presentation.Bridges.Append({Blade.BridgeStarts[Bridge], Blade.BridgeEnds[Bridge], Blade.BridgeLefts[Bridge],
			Blade.BridgeRights[Bridge]});
	}
	Presentation.BridgePayload = MoveTemp(DrawnPayload);
	Presentation.SetupId = SetupId;
	Presentation.SolvedHooksCm = HooksCm;
	Presentation.BladeLengthCm = static_cast<float>(Blade.LengthCm);
	Presentation.Roundness = AcWeaponElement::GetRoundness(Blade);
	Presentation.OverlayHooks = AcWeaponElement::GetOverlayHooks(Blade);
	Presentation.OverlayProfile = AcWeaponElement::GetOverlayProfile(Blade);
	// A new blade (length, hooks, profile) reads the overlay and the contact afresh.
	Presentation.ReadFrame.Reset();
	Presentation.bOverlayDriven = false;
	UE_LOG(LogAcObjectMirror, Verbose,
		TEXT("AC_WEAPON_ELEMENT 0x%08X setup 0x%08X %s: %d hooks, %d vertices, blade %.1f cm x %.1f x %.1f"),
		ObjectId, SetupId, AcWeaponElement::GetName(static_cast<EAcWeaponElement>(Presentation.Element)),
		HooksCm.Num(), VerticesCm.Num(), Blade.LengthCm, Blade.HalfWidthCm, Blade.HalfThicknessCm);
	for (int32 Station = 0; Station < AcWeaponElement::BladeProfileStations; ++Station)
	{
		const FVector4f& Metal = Blade.Profile[Station];
		const FVector4f& Core = Blade.CoreProfile[Station];
		UE_LOG(LogAcObjectMirror, Verbose,
			TEXT("AC_WEAPON_ELEMENT 0x%08X station %d: centre %.2f %.2f half %.2f x %.2f, core %.2f %.2f half %.2f x %.2f"),
			ObjectId, Station, Metal.X, Metal.Y, Metal.Z, Metal.W, Core.X, Core.Y, Core.Z, Core.W);
	}
	if (UE_LOG_ACTIVE(LogAcObjectMirror, VeryVerbose))
	{
		const FVector Thickness = Blade.Axis ^ Blade.WidthAxis;
		for (const FVector3f& Vertex : VerticesCm)
		{
			const FVector Offset = FVector(Vertex) - Blade.Start;
			UE_LOG(LogAcObjectMirror, VeryVerbose, TEXT("AC_WEAPON_ELEMENT 0x%08X vertex %.2f %.2f %.2f"), ObjectId,
				Offset | Blade.Axis, Offset | Blade.WidthAxis, Offset | Thickness);
		}
	}
	return true;
}

void UAcWeaponElementDomain::PresentOverlay(FPresentation& Presentation, AActor& Actor, bool bBladeMoved)
{
	const UNiagaraComponent* Component = Presentation.Component.Get();
	UMaterialInterface* Material =
		Overlays.IsValidIndex(Presentation.Element) ? Overlays[Presentation.Element].Get() : nullptr;
	if (!Material || !Component)
	{
		return;
	}
	UMaterialInstanceDynamic* Overlay = Presentation.Overlay.Get();
	if (!Overlay)
	{
		Overlay = UMaterialInstanceDynamic::Create(Material, &Actor);
		Presentation.Overlay = Overlay;
		Presentation.bOverlayDriven = false;
	}
	// The overlay reads the blade where it stands: a weapon held still (most of a crowd's) needs no new values.
	if (!Presentation.bOverlayDriven || bBladeMoved ||
		Presentation.OverlayIntensity != Presentation.Intensity || Presentation.OverlayStrength != Presentation.Strength ||
		Presentation.OverlayTint != Presentation.Tint)
	{
		AcWeaponElement::SetOverlayTint(*Overlay, Presentation.Tint);
		AcWeaponElement::DriveOverlay(*Overlay, *Component, Presentation.Intensity, Presentation.Strength,
			Presentation.BladeLengthCm, Presentation.Roundness, Presentation.OverlayHooks, Presentation.OverlayProfile);
		Presentation.bOverlayDriven = true;
		Presentation.OverlayIntensity = Presentation.Intensity;
		Presentation.OverlayStrength = Presentation.Strength;
		Presentation.OverlayTint = Presentation.Tint;
	}
	// Every frame, so a mesh the mirror adds after placement (a Remastered item swap) is frosted too; a mesh that
	// already carries another overlay keeps it.
	const TInlineComponentArray<UMeshComponent*> Meshes(&Actor);
	for (UMeshComponent* Mesh : Meshes)
	{
		if (!Mesh->GetOverlayMaterial())
		{
			Mesh->SetOverlayMaterial(Overlay);
		}
	}
}

void UAcWeaponElementDomain::ClearOverlay(FPresentation& Presentation) const
{
	UMaterialInstanceDynamic* Overlay = Presentation.Overlay.Get();
	AActor* Actor = Presentation.Actor.Get();
	if (Overlay && Actor)
	{
		const TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh->GetOverlayMaterial() == Overlay)
			{
				Mesh->SetOverlayMaterial(nullptr);
			}
		}
	}
	Presentation.Overlay.Reset();
}

void UAcWeaponElementDomain::Retire(FPresentation& Presentation)
{
	ClearOverlay(Presentation);
	// Let what is already in the air (or on the ground) burn out, then each component removes itself.
	Presentation.ForEachComponent([](UNiagaraComponent& Each)
	{
		if (Each.IsActive())
		{
			Each.SetAutoDestroy(true);
			Each.Deactivate();
		}
		else
		{
			Each.DestroyComponent();
		}
	});
	Presentation.Component.Reset();
	Presentation.WorldComponent.Reset();
}

void UAcWeaponElementDomain::ReplaceAll()
{
	ReleaseAll();
	// The registry may have gained, lost or reordered elements, or moved one's assets.
	LoadElementAssets();
	// The native particle pass skips its walk while the client frame stands still; without this a newly unclaimed
	// retail emitter would stay hidden, or a newly claimed one stay drawn beside its replacement, until it moves.
	if (Effects)
	{
		Effects->InvalidateNativePresentation();
	}
}

void UAcWeaponElementDomain::ReleaseAll()
{
	for (TPair<uint64, FPresentation>& Pair : Presentations)
	{
		ClearOverlay(Pair.Value);
		Pair.Value.ForEachComponent([](UNiagaraComponent& Each)
		{
			Each.DestroyComponent();
		});
	}
	Presentations.Reset();
	ReleaseImpacts();
}

void UAcWeaponElementDomain::ReleaseImpacts()
{
	for (const FImpact& Impact : Impacts)
	{
		if (UNiagaraComponent* Component = Impact.Component.Get())
		{
			Component->DestroyComponent();
		}
	}
	Impacts.Reset();
	RecentFlights.Reset();
	RangedStrikes.Reset();
}
