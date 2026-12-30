#include "AcEffectsDomain.h"
#include "AcFixtureSmokeComponent.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCampfireComponent.h"
#include "AcContainedWaterComponent.h"
#include "AcDomainProfile.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcParticleGlowCard.h"
#include "AcParticlePresentation.h"
#include "AcParticlePrograms.h"
#include "AcPresentationFrame.h"
#include "AcPresentationFrameDomain.h"
#include "AcRetailFlame.h"
#include "AcStaticParticles.h"
#include "AcWeaponElementDomain.h"
#include "AcSpellEffectDomain.h"
#include "AcWorldPortalComponent.h"
#include "AcWorldTeardownHelpers.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "RenderingThread.h"
#include "Serialization/JsonSerializer.h"
#include "Util/AcFrameMath.h"
#include "Util/AcParticleDegradeMath.h"
#include "Util/AcParticlePresentationPolicy.h"
#include "Util/AcParticleWind.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

// An object whose actor draws its own effect in place of the native rows: a presenting portal, a
// fountain whose contained-water spout runs (#4212), a camp's bonfire burning in the fire ring kit, or a
// fire owner burning the kit's fire in place of its flame (AcRetailFlame: a server prop, chandelier, fort
// torch or wall torch, #4586, #4615). A server fixture's glow sprites give way on their own (IsServerFixtureGlow,
// #4705). The walk that reads this is skipped while the client frame stands
// still, so each of these calls InvalidateNativePresentationFor whenever its answer changes (#4327).
bool UAcEffectsDomain::HasActorParticleReplacement(const AActor& Actor)
{
	const UAcWorldPortalComponent* Portal = Actor.FindComponentByClass<UAcWorldPortalComponent>();
	return (Portal && Portal->IsPresenting()) || UAcContainedWaterComponent::ReplacesRetailSprites(Actor) ||
		UAcCampfireComponent::ReplacesRetailSprites(Actor) || AcRetailFlame::IsPresented(Actor);
}

// Where a native emitter's rows start, in UE world space.
static FVector NativeChildOrigin(const AcParticleVisualRange& Range, const FIntVector& WorldOrigin)
{
	return FAcNativeParticleState::ChildOrigin(Range, WorldOrigin);
}

void UAcEffectsDomain::InvalidateNativePresentationFor(const UObject& WorldContext)
{
	if (UAcEffectsDomain* Effects = Find(WorldContext))
	{
		Effects->InvalidateNativePresentation();
	}
}

UAcEffectsDomain* UAcEffectsDomain::Find(const UObject& WorldContext)
{
	const UWorld* World = WorldContext.GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcEffectsDomain>() : nullptr;
}

bool UAcEffectsDomain::DrawsRows(const FAcNativeParticleOwner& Owner, const FVector& Viewer, const FIntVector& WorldOrigin)
{
	if (!Owner.bPresent) { return false; }
	for (const auto& Pair : Owner.Emitters)
	{
		const FAcNativeParticleEmitter& Emitter = Pair.Value;
		if (!(Emitter.Range.flags & AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT) ||
			!FAcNativeParticleState::IsEmitterInView(Emitter, Viewer, NativeChildOrigin(Emitter.Range, WorldOrigin))) { continue; }
		if (Emitter.States.ContainsByPredicate(FAcNativeParticleState::IsDrawnRow))
		{
			return true;
		}
	}
	return false;
}

bool UAcEffectsDomain::DrawsNativeRows(uint32 ObjectId) const
{
	const FAcNativeParticleOwner* Owner = NativeParticles.GetOwners().Find(ObjectId);
	FVector Viewer = FVector::ZeroVector;
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	return Owner && World && GetParticleViewCamera(Viewer) && DrawsRows(*Owner, Viewer, World->OriginLocation);
}

void UAcEffectsDomain::ClearNativeParticlePrimitives()
{
	for (const auto& Pair : NativeParticles.GetOwners())
	{
		if (AActor* Actor = FindMirroredActor(Pair.Key))
		{
			if (!AcWorldTeardown::IsWorldTearingDown(Actor->GetWorld()))
			{
				if (UAcWorldPortalComponent* Portal = Actor->FindComponentByClass<UAcWorldPortalComponent>())
				{
					Portal->SetNativeAppearance(nullptr);
				}
			}
		}
	}
	if (IsValid(NativeParticlePoolActor)) { AcWorldTeardown::DestroyActorUnlessTearingDown(NativeParticlePoolActor); }
	NativeParticlePoolActor = nullptr;
	NativeParticlePrimitives.Reset();
	FreeNativeParticlePrimitives.Reset();
	FollowedNativeParticles.Reset();
	NativeVisibleRows = NativePendingRows = NativeMissingRows = 0;
	NativePresentationKey = {};
}

bool UAcEffectsDomain::FNativePresentationKey::Matches(const FNativePresentationKey& Other) const
{
	// Let a retained frame absorb sub-centimetre changes in wind displacement. Entering
	// calm, moving the viewer or rebasing the origin always re-presents it immediately.
	return bValid && Other.bValid && FrameIndex == Other.FrameIndex &&
		BridgeEpoch == Other.BridgeEpoch && Viewer == Other.Viewer &&
		AirVelocity.IsNearlyZero() == Other.AirVelocity.IsNearlyZero() && AirVelocity.Equals(Other.AirVelocity, 0.5) &&
		WorldOrigin == Other.WorldOrigin && bViewer == Other.bViewer &&
		bVisible == Other.bVisible && bAccepted == Other.bAccepted &&
		bWeaponElements == Other.bWeaponElements && bSpellEffects == Other.bSpellEffects &&
		bCreatureEffects == Other.bCreatureEffects &&
		bGlowCardsShown == Other.bGlowCardsShown && CameraDissolve == Other.CameraDissolve &&
		ViewSettings.bValid == Other.ViewSettings.bValid &&
		ViewSettings.bForceHighest == Other.ViewSettings.bForceHighest &&
		ViewSettings.FixedLevel == Other.ViewSettings.FixedLevel &&
		ViewSettings.DistanceOffsetM == Other.ViewSettings.DistanceOffsetM &&
		ViewSettings.Bias == Other.ViewSettings.Bias &&
		ViewSettings.SharedDistanceSquaredM2 == Other.ViewSettings.SharedDistanceSquaredM2;
}

void UAcEffectsDomain::SuppressLegacyParticles(uint32 ObjectId)
{
	if (AActor* Actor = FindMirroredActor(ObjectId))
	{
		PendingStaticParticles.Remove(Actor);
		TArray<UAcStaticParticleComponent*> Programs;
		Actor->GetComponents(Programs);
		for (UAcStaticParticleComponent* Program : Programs) { Program->DestroyComponent(); }
		TArray<UAcParticleComponent*> Components;
		Actor->GetComponents(Components);
		for (UAcParticleComponent* Component : Components) { Component->DestroyComponent(); }
	}
	if (FEffectActorState* State = EffectStates.Find(ObjectId))
	{
		State->SetupParticles.Reset();
		State->bSetupParticlesPending = false;
	}
}

bool UAcEffectsDomain::FinishStaticParticleAttempt(FPendingStaticParticles& Retry,
	const TArray<TWeakObjectPtr<UAcParticleComponent>>& Components, bool bPending)
{
	if (!bPending) { return true; }
	// All-or-retry prevents duplication when one of several Gfxs resolves first.
	for (const auto& Weak : Components)
	{
		if (UAcParticleComponent* Component = Weak.Get()) { Component->DestroyComponent(); }
	}
	Retry.NextAttempt = FPlatformTime::Seconds() + 0.1;
	return false;
}

void UAcEffectsDomain::TickPendingStaticParticles()
{
	const double Now = FPlatformTime::Seconds();
	for (auto It = PendingStaticParticles.CreateIterator(); It; ++It)
	{
		AActor* Actor = It.Key().Get();
		if (!Actor || Actor->IsActorBeingDestroyed()) { It.RemoveCurrent(); continue; }
		if (Now < It.Value().NextAttempt) { continue; }
		TArray<TWeakObjectPtr<UAcParticleComponent>> Components;
		bool bPending = false;
		AttachParticleEmitters(Actor, It.Value().SetupId, &Components, &bPending);
		if (FinishStaticParticleAttempt(It.Value(), Components, bPending))
		{
			It.RemoveCurrent();
		}
	}
}

void UAcEffectsDomain::OnWorldPreActorTick(UWorld* World, ELevelTick, float)
{
	// Before this world's actors tick, whether or not a bridge frame settles this tick: the
	// subsystem returns without dispatching domains on an unsettled read, and a distance
	// sleeper has no tick of its own to fall back on.
	if (World == nullptr || Subsystem == nullptr || World != Subsystem->GetWorld()) { return; }
	UpdateParticleViewCamera();
	WakeStaticParticleProgramsForView();
}

void UAcEffectsDomain::UpdateParticleViewCamera()
{
	// One lookup per frame replaces the per-emitter player-controller walk; every emitter
	// and every distance-sleeping program reads this sample.
	bParticleViewCameraValid = UAcParticleComponent::SampleViewCamera(
		Subsystem ? Subsystem->GetWorld() : nullptr, ParticleViewCameraPos);
	ParticleViewCameraFrame = GFrameCounter;
}

void UAcEffectsDomain::UpdateParticleViewSettings(const FAcFrameContextV2& Ctx)
{
	// Effects is a frame consumer. AssetLibrary's provider tick runs before the
	// reader with an empty context, so it cannot sample this native policy.
	ParticleViewSettings = {};
	if (!Ctx.bInWorld || !Ctx.Frame) { return; }
	const AcParticleRenderPolicy& Source = Ctx.Frame->particles.render_policy;
	if ((Source.flags & AC_PARTICLE_RENDER_POLICY_VALID) &&
		FMath::IsFinite(Source.distance_offset_m) && FMath::IsFinite(Source.effective_bias) &&
		FMath::IsFinite(Source.shared_distance_squared_m2) && Source.shared_distance_squared_m2 >= 0)
	{
		ParticleViewSettings = { true, (Source.flags & AC_PARTICLE_RENDER_FORCE_HIGHEST) != 0,
			Source.fixed_level, Source.distance_offset_m, Source.effective_bias, Source.shared_distance_squared_m2 };
	}
}

void UAcEffectsDomain::TickNativeParticles(const FAcFrameContextV2& Ctx, bool bVisible)
{
	if (!Ctx.bInWorld || !Ctx.Frame || !Ctx.World)
	{
		ClearSessionParticlePrograms();
		ClearNativeParticlePrimitives();
		NativeParticles.Reset();
		NativeParticleCursor = {};
		NativeParticleBridgeEpoch = 0;
		return;
	}
	if (NativeParticleBridgeEpoch != Ctx.BridgeEpoch ||
		(NativeParticleCursor.Epoch && NativeParticleCursor.Epoch != Ctx.Frame->particles.epoch))
	{
		ClearNativeParticlePrimitives();
		NativeParticleCursor = {};
		NativeParticleBridgeEpoch = Ctx.BridgeEpoch;
	}
	const bool bProfile = AcDomainProfile::IsEnabled();
	double MsConsume = 0.0, MsDesired = 0.0, MsPresent = 0.0, MsHide = 0.0;
	bool bNewFrame = false, bSteady = false;
	ON_SCOPE_EXIT
	{
		if (bProfile)
		{
			UE_LOG(LogAcObjectMirror, Log,
				TEXT("[native-prof] newframe %d | steady %d | rows %u | consume %.3f | desired %.3f | present %.3f | hide %.3f"),
				bNewFrame ? 1 : 0, bSteady ? 1 : 0, NativeVisibleRows, MsConsume, MsDesired, MsPresent, MsHide);
		}
	};
	// The client publishes at its own rate and UE ticks at its own, so a tick often sees the
	// frame it already retained. Nothing in it can differ (same frame index under the same
	// epochs is the same published bytes, and the paired event ring holds nothing new for it),
	// so the census, the event read and the ownership diff all stand as they are.
	const bool bSession = Ctx.Reader && Ctx.Reader->IsNative();
	bool bAccepted = bSession ? TickSessionParticlePrograms(Ctx, bVisible) :
		NativeParticles.IsRetainedFrame(*Ctx.Frame, Ctx.BridgeEpoch);
	if (!bSession)
	{
		ClearSessionParticlePrograms();
	}
	bNewFrame = bSession && bAccepted;
	if (!bAccepted && !bSession)
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsConsume);
		const uint64 FrameBefore = NativeParticles.GetFrameIndex();
		TSet<uint32> PreviouslyOwned;
		for (const auto& Pair : NativeParticles.GetOwners()) { PreviouslyOwned.Add(Pair.Key); }
		FAcParticleEventBatch Events;
		if (Ctx.Reader) { Ctx.Reader->ReadParticleEvents(Ctx.Frame->particles, NativeParticleCursor, Events); }
		bAccepted = NativeParticles.Consume(*Ctx.Frame, Ctx.BridgeEpoch, &Events);
		// Retirement and bounded-cache eviction can remove an owner outright while
		// its world object remains resident. Revoke the replacement in that case.
		for (const uint32 ObjectId : PreviouslyOwned)
		{
			if (NativeParticles.GetOwners().Contains(ObjectId)) { continue; }
			if (AActor* Actor = FindMirroredActor(ObjectId))
			{
				if (UAcWorldPortalComponent* Portal = Actor->FindComponentByClass<UAcWorldPortalComponent>())
				{
					Portal->SetNativeAppearance(nullptr);
				}
			}
		}
		for (const auto& Pair : NativeParticles.GetOwners())
		{
			if (!PreviouslyOwned.Contains(Pair.Key)) { SuppressLegacyParticles(Pair.Key); }
		}
		bNewFrame = NativeParticles.GetFrameIndex() != FrameBefore;
	}
	FVector Viewer = FVector::ZeroVector;
	bool bViewer = false;
	if (const USceneComponent* Override = ParticleViewOverride.Get())
	{
		// A capture tool's camera (SetParticleViewOverride): the rows face the picture being taken.
		Viewer = Override->GetComponentLocation();
		bViewer = true;
	}
#if WITH_EDITOR
	if (!bViewer && GEditor && GEditor->bIsSimulatingInEditor && GCurrentLevelEditingViewportClient)
	{
		Viewer = GCurrentLevelEditingViewportClient->GetViewLocation();
		bViewer = true;
	}
#endif
	if (!bViewer)
	{
		const APlayerController* PC = GEngine ? GEngine->GetFirstLocalPlayerController(Ctx.World) : nullptr;
		if (!PC) { PC = Ctx.World->GetFirstPlayerController(); }
		if (PC && PC->PlayerCameraManager)
		{
			Viewer = PC->PlayerCameraManager->GetCameraLocation();
			bViewer = true;
		}
	}
	// Everything below is a pure function of these inputs plus the retained census, the draw
	// policies and the resolved visuals. The policies change only with a rendition commit and
	// the visuals only through a resolve that reported pending, so while the inputs repeat, no
	// row was left pending, and the pool the last walk filled is still alive, the walk would
	// reproduce exactly the primitives it already left: skip it, counts included.
	if (!WeaponElements && Subsystem)
	{
		WeaponElements = Subsystem->GetDomain<UAcWeaponElementDomain>();
	}
	const bool bWeaponElements = WeaponElements && WeaponElements->IsActive();
	if (!SpellEffects && Subsystem)
	{
		SpellEffects = Subsystem->GetDomain<UAcSpellEffectDomain>();
	}
	// Either switch alone changes what ReplacesEmitter claims, so the key holds each (one flag missed a toggle of the
	// other while the first stayed on).
	const bool bSpellEffectsOn = SpellEffects && SpellEffects->AreSpellEffectsOn();
	const bool bCreatureEffectsOn = SpellEffects && SpellEffects->AreCreatureEffectsOn();
	const bool bSpellEffects = bSpellEffectsOn || bCreatureEffectsOn;
	const bool bGlowCardsShown = AcGlowCard::AreShown(Assets->GetRequestedEffectsRendition());
	FNativePresentationKey NextKey;
	NextKey.FrameIndex = NativeParticles.GetFrameIndex();
	NextKey.bWeaponElements = bWeaponElements;
	NextKey.bSpellEffects = bSpellEffectsOn;
	NextKey.bCreatureEffects = bCreatureEffectsOn;
	NextKey.bGlowCardsShown = bGlowCardsShown;
	for (const TPair<uint32, float>& Held : CameraDissolveHold)
	{
		NextKey.CameraDissolve += Held.Value;
	}
	NextKey.BridgeEpoch = Ctx.BridgeEpoch;
	NextKey.Viewer = Viewer;
	NextKey.AirVelocity = AirborneParticleWind;
	NextKey.WorldOrigin = Ctx.World->OriginLocation;
	NextKey.ViewSettings = ParticleViewSettings;
	NextKey.bViewer = bViewer;
	NextKey.bVisible = bVisible;
	NextKey.bAccepted = bAccepted;
	NextKey.bValid = true;
	// Each opacity change sends the renderer a command: record them all, in order, and send them once, not one task each
	// (#10333).
	const FRenderCommandList::FRecordScope RecordScope(FRenderCommandList::Create(ERenderCommandListFlags::CloseOnSubmit),
		FRenderCommandList::EStopRecordingAction::Submit);
	bSteady = NativePresentationKey.Matches(NextKey) && NativePendingRows == 0 &&
		(NativeParticlePrimitives.IsEmpty() || IsValid(NativeParticlePoolActor));
	if (bSteady)
	{
		PresentFollowedNativeParticles(Viewer);
		return;
	}
	NativePresentationKey = NextKey;
	FollowedNativeParticles.Reset();
	NativeVisibleRows = NativePendingRows = NativeMissingRows = 0;
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets->GetParticlePrograms();
	// A server fixture's glow sprites give way outside Classic as a placed fixture's do (AcGlowCard, #4705). The
	// flags are the presentation frame's: on a truncated client frame that is the last complete table (by its
	// contract), so a fixture keeps its classification through truncation, and an object first seen while
	// truncated, absent from it, keeps retail's sprites until a complete frame names it.
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Presentation =
		Ctx.PresentationProvider.GetPresentationFrame();
	const auto IsHiddenGlow = [this, &Programs, &Presentation, bGlowCardsShown](uint32 ObjectId,
		const AcParticleEmitterState& Census)
	{
		if (bGlowCardsShown || !Programs || !Presentation) { return false; }
		const FAcAnimatedObjectPresentationFrameV1* Published = Presentation->FindObject(ObjectId);
		const FAcEmitterSpec* Spec = Published ? Programs->EmitterInfos.Find(Census.info_id) : nullptr;
		return Spec && AcGlowCard::IsServerFixtureGlow(Published->Object.flags, *Spec,
			Assets->GetParticleDrawPolicy(Spec->GfxId).FacingMode);
	};
	UpdateNativePortalAppearances(bAccepted && bVisible && bViewer, Viewer, Ctx.World->OriginLocation);
	TSet<uint64> Used;
	if (bAccepted && bVisible && bViewer)
	{
		// Recycle vanished/replaced keys before allocating new ones. A frame with complete
		// slot churn must not temporarily double the bounded native primitive pool.
		{
			AcDomainProfile::FScopedMs DesiredScope(bProfile, MsDesired);
			TSet<uint64> Desired;
			for (const auto& O : NativeParticles.GetOwners())
			{
				if (!O.Value.bPresent) { continue; }
				const AActor* Actor = FindMirroredActor(O.Key);
				if (Actor && HasActorParticleReplacement(*Actor)) { continue; }
				const UAcFixtureSmokeComponent* Smoke = Actor ? Actor->FindComponentByClass<UAcFixtureSmokeComponent>() : nullptr;
				for (const auto& E : O.Value.Emitters)
				{
					if (Smoke && Smoke->ReplacesEmitter(E.Value.Census.info_id)) { continue; }
					if (AcUtil::IsSettlementMarkerGlow(E.Value.Census.pose.setup_id, E.Value.Census.info_id)) { continue; }
					if (IsHiddenGlow(O.Key, E.Value.Census)) { continue; }
					if (!(E.Value.Range.flags & AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT)) { continue; }
					if (bWeaponElements && WeaponElements->ReplacesEmitter(O.Key, E.Value.Census, Actor))
					{
						continue;
					}
					if (bSpellEffects && SpellEffects->ReplacesEmitter(E.Value, O.Key))
					{
						continue;
					}
					for (const auto& S : E.Value.States)
					{
						if (FAcNativeParticleState::IsDrawnRow(S))
						{
							Desired.Add((static_cast<uint64>(E.Value.Census.instance_serial) << 32) | S.slot_index);
						}
					}
				}
			}
			for (auto It = NativeParticlePrimitives.CreateIterator(); It; ++It)
			{
				if (!Desired.Contains(It.Key()))
				{
					if (UAcParticlePrimitive* P = It.Value().Primitive.Get())
					{
						P->HideParticle();
						FreeNativeParticlePrimitives.Add(P);
					}
					It.RemoveCurrent();
				}
			}
		}
		AcDomainProfile::FScopedMs PresentScope(bProfile, MsPresent);
		// A character's newest mirror pose frames its rows only when it was taken from the same client frame as the
		// retained census: the mirror skips an incoherent frame, and a rejected census keeps the last one, so rows of
		// one frame framed by a pose of another would jump. On such a walk they keep the client's placement.
		const bool bCharacterPoseAligned = Presentation && Presentation->bCoherent &&
			Presentation->SourceFrameIndex == NativeParticles.GetFrameIndex();
		for (const auto& OwnerPair : NativeParticles.GetOwners())
		{
			if (!OwnerPair.Value.bPresent) { continue; }
			const AActor* OwnerActor = FindMirroredActor(OwnerPair.Key);
			if (OwnerActor && HasActorParticleReplacement(*OwnerActor)) { continue; }
			// UE places a static item actor itself: a held weapon chases its target or sits on a replacement
			// creature's fitted hand. Rows that ride their parent stay on that drawn actor (#3357), framed by the
			// client's root. A character is drawn a short time behind its newest pose (the mirror's CharacterMotion),
			// so the rows riding its body are framed by that newest pose and carried onto the drawn body (#4999):
			// still, it is the client's placement; moving, they no longer lead it. A character is told by that motion
			// buffer, not its actor class (one with no runtime rig is drawn as a static mesh actor); an item never has one.
			FTransform CharacterNewest;
			const bool bCharacterOwner = OwnerActor && Mirror &&
				Mirror->TryGetNewestCharacterPose(OwnerPair.Key, CharacterNewest);
			const bool bCharacter = bCharacterOwner && bCharacterPoseAligned;
			const AActor* FollowActor = bCharacter ? OwnerActor : bCharacterOwner ? nullptr : Cast<AStaticMeshActor>(OwnerActor);
			const UAcFixtureSmokeComponent* Smoke = OwnerActor ? OwnerActor->FindComponentByClass<UAcFixtureSmokeComponent>() : nullptr;
			for (const auto& EmitterPair : OwnerPair.Value.Emitters)
			{
				if (Smoke && Smoke->ReplacesEmitter(EmitterPair.Value.Census.info_id)) { continue; }
				const FAcNativeParticleEmitter& Emitter = EmitterPair.Value;
				if (AcUtil::IsSettlementMarkerGlow(Emitter.Census.pose.setup_id, Emitter.Census.info_id)) { continue; }
				if (IsHiddenGlow(OwnerPair.Key, Emitter.Census)) { continue; }
				if (!(Emitter.Range.flags & AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT)) { continue; }
				// Drawn by the weapon element domain instead (issue #3244).
				if (bWeaponElements && WeaponElements->ReplacesEmitter(OwnerPair.Key, Emitter.Census, OwnerActor))
				{
					continue;
				}
				// Drawn by the spell effect domain instead (#4742).
				if (bSpellEffects && SpellEffects->ReplacesEmitter(Emitter, OwnerPair.Key))
				{
					continue;
				}
				const FVector ClientChildOrigin = NativeChildOrigin(Emitter.Range, Ctx.World->OriginLocation);
				// A world-space emitter's particles stay where they were born, so only a parent-local one follows.
				FTransform ClientRoot = CharacterNewest;
				const bool bFollow = !Emitter.bDrawnPose && FollowActor && Assets->IsParentLocalEmitter(Emitter.Census.info_id) && (bCharacter ||
					FAcNativeParticleState::TryGetRootTransform(Emitter.Census.pose, Ctx.World->OriginLocation, ClientRoot));
				const FTransform RootInverse = bFollow ? ClientRoot.Inverse() : FTransform::Identity;
				const FTransform Placement = bFollow ? FollowActor->GetActorTransform() : FTransform::Identity;
				const FVector ChildInRoot = RootInverse.TransformPosition(ClientChildOrigin);
				const FVector ChildOrigin = bFollow ? Placement.TransformPosition(ChildInRoot) : ClientChildOrigin;
				if (!FAcNativeParticleState::IsEmitterInView(Emitter, Viewer, ChildOrigin)) { continue; }
				const FAcEmitterSpec* Spec = Programs && !AirborneParticleWind.IsNearlyZero() ?
					Programs->EmitterInfos.Find(Emitter.Census.info_id) : nullptr;
				const bool bAirborne = Spec && AcUtil::IsAirborneEmitter(*Spec);
				const FAcParticleSetupProgram* BodySetup = Programs ? Programs->Setups.Find(Emitter.Census.pose.setup_id) : nullptr;
				const float BodyOpacity = BodyEffectOpacity(OwnerPair.Key, Emitter.ScriptId,
					BodySetup ? BodySetup->DefaultScript : 0);
				for (const AcParticleVisualState& State : Emitter.States)
				{
					if (!FAcNativeParticleState::IsDrawnRow(State)) { continue; }
					bool bPending = false;
					const FAcParticleDrawPolicy* Policy = Assets->FindParticleDrawPolicy(State.base_gfx_id);
					if (!Policy) { ++NativeMissingRows; continue; }
					const FTransform ClientRow = FAcNativeParticleState::WorldTransform(State, Ctx.World->OriginLocation);
					const FTransform RowInRoot = bFollow ? ClientRow * RootInverse : FTransform::Identity;
					FTransform Unfaced = bFollow ? RowInRoot * Placement : ClientRow;
					if (bAirborne && AcUtil::IsOutdoorParticleCell(State.cell_id))
					{
						Unfaced.AddToTranslation(AcUtil::ParticleWindOffset(AirborneParticleWind,
							FVector::Distance(ClientRow.GetLocation(), ClientChildOrigin), *Spec));
					}
					const FVector SortCenter(State.root_sort_center.x, State.root_sort_center.y, State.root_sort_center.z);
					const FVector ViewCenter = AcUtil::ParticleViewerCenter(Unfaced, SortCenter,
						ChildOrigin, Viewer, ParticleViewSettings);
					const int32 Level = AcUtil::ParticleDegradeLevel(*Policy,
						FVector::Distance(Viewer, ViewCenter) * 0.01, State.scale.z, ParticleViewSettings);
					const uint32 SelectedGfx = Level == INDEX_NONE ? State.base_gfx_id : Policy->DegradeLevels[Level].GfxId;
					if (!SelectedGfx) { continue; }
					const EAcParticleFacingMode Facing = Level == INDEX_NONE ? Policy->FacingMode :
						static_cast<EAcParticleFacingMode>(Policy->DegradeLevels[Level].FacingMode);
					const FAcParticleVisual* Visual = Assets->ResolveNativeParticleVisual(
						State.base_gfx_id, bPending, SelectedGfx, Emitter.Census.info_id);
					if (!Visual)
					{
						if (bPending) { ++NativePendingRows; } else { ++NativeMissingRows; }
						continue;
					}
					if (!IsValid(NativeParticlePoolActor))
					{
						FActorSpawnParameters Params;
						Params.ObjectFlags = RF_Transient | RF_DuplicateTransient;
						Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
						NativeParticlePoolActor = Ctx.World->SpawnActor<AActor>(Params);
						if (!NativeParticlePoolActor)
						{
							// A drawable row went unallocated, so this walk is not the steady
							// state its key describes: keep retrying every tick as before.
							NativePresentationKey.bValid = false;
							continue;
						}
						NativeParticlePoolActor->SetActorEnableCollision(false);
						USceneComponent* Root = NewObject<USceneComponent>(NativeParticlePoolActor);
						Root->SetMobility(EComponentMobility::Movable);
						NativeParticlePoolActor->SetRootComponent(Root);
						NativeParticlePoolActor->AddInstanceComponent(Root);
						Root->RegisterComponent();
					}
					const uint64 Key = (static_cast<uint64>(Emitter.Census.instance_serial) << 32) | State.slot_index;
					FNativeParticlePrimitiveSlot& Slot = NativeParticlePrimitives.FindOrAdd(Key);
					UAcParticlePrimitive* Primitive = Slot.Primitive.Get();
					if (!Primitive)
					{
						while (!FreeNativeParticlePrimitives.IsEmpty() && !Primitive)
						{
							Primitive = FreeNativeParticlePrimitives.Pop(EAllowShrinking::No).Get();
						}
						if (!Primitive)
						{
							Primitive = NewObject<UAcParticlePrimitive>(NativeParticlePoolActor);
							NativeParticlePoolActor->AddInstanceComponent(Primitive);
							Primitive->SetupAttachment(NativeParticlePoolActor->GetRootComponent());
							Primitive->RegisterComponent();
						}
						Slot.Primitive = Primitive;
						Slot.GfxId = 0;
					}
					if (Slot.GfxId != State.base_gfx_id || Slot.SelectedGfxId != SelectedGfx)
					{
						Primitive->SetVisual(*Visual);
						Slot.GfxId = State.base_gfx_id;
						Slot.SelectedGfxId = SelectedGfx;
					}
					Primitive->Present(Unfaced, SortCenter, Facing, &Viewer, State.material_alpha * BodyOpacity, &ViewCenter);
					Slot.FollowActor = bFollow ? FollowActor : nullptr;
					if (bFollow)
					{
						Slot.RowInRoot = RowInRoot;
						Slot.ChildInRoot = ChildInRoot;
						Slot.SortCenter = SortCenter;
						Slot.Facing = Facing;
						Slot.Alpha = State.material_alpha * BodyOpacity;
						FollowedNativeParticles.Add(Key);
					}
					Used.Add(Key);
					++NativeVisibleRows;
				}
			}
		}
	}
	AcDomainProfile::FScopedMs HideScope(bProfile, MsHide);
	for (auto It = NativeParticlePrimitives.CreateIterator(); It; ++It)
	{
		if (!Used.Contains(It.Key()))
		{
			if (UAcParticlePrimitive* Primitive = It.Value().Primitive.Get())
			{
				Primitive->HideParticle();
				FreeNativeParticlePrimitives.Add(Primitive);
			}
			It.RemoveCurrent();
		}
	}
}

void UAcEffectsDomain::UpdateNativePortalAppearances(bool bDrawing, const FVector& Viewer, const FIntVector& WorldOrigin)
{
	// Keep the portal's hue tied to the actually executing swirl, rather than the
	// common (blue) anchor mesh shared by every colored Setup. Eligibility remains
	// native; an absent or ineligible swirl never becomes a permanently glowing replacement.
	// A swirl past its emitter's reach (about 100 m) only stops emitting, so the portal keeps
	// the hue it last drew rather than vanishing while its light still shows (#8329); one first
	// seen from there takes the hue of its emitter's particle mesh. A stopped swirl keeps nothing.
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets->GetParticlePrograms();
	for (const auto& OwnerPair : NativeParticles.GetOwners())
	{
		AActor* Actor = FindMirroredActor(OwnerPair.Key);
		UAcWorldPortalComponent* Portal = Actor ? Actor->FindComponentByClass<UAcWorldPortalComponent>() : nullptr;
		if (!Portal) { continue; }
		UMaterialInterface* Appearance = nullptr;
		float BestAlpha = 0.f;
		bool bBeyondReach = false;
		uint32 BeyondReachGfxId = 0;
		if (bDrawing && OwnerPair.Value.bPresent)
		{
			for (const auto& EmitterPair : OwnerPair.Value.Emitters)
			{
				const FAcNativeParticleEmitter& Emitter = EmitterPair.Value;
				if (!(Emitter.Range.flags & AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT) ||
					!FAcNativeParticleState::IsEmitterEligible(Emitter)) { continue; }
				if (!FAcNativeParticleState::IsEmitterInView(Emitter, Viewer, NativeChildOrigin(Emitter.Range, WorldOrigin)))
				{
					if (!(Emitter.Census.flags & AC_PARTICLE_EMITTER_STOPPED))
					{
						bBeyondReach = true;
						const FAcEmitterSpec* Spec = Programs ? Programs->EmitterInfos.Find(Emitter.Census.info_id) : nullptr;
						if (Spec && !BeyondReachGfxId) { BeyondReachGfxId = Spec->GfxId; }
					}
					continue;
				}
				for (const AcParticleVisualState& State : Emitter.States)
				{
					if (!FAcNativeParticleState::IsDrawnRow(State) || State.material_alpha <= BestAlpha) { continue; }
					bool bPending = false;
					const FAcParticleVisual* Visual = Assets->ResolveNativeParticleVisual(State.base_gfx_id, bPending);
					if (Visual && !Visual->Surfaces.IsEmpty())
					{
						Appearance = Visual->Surfaces[0].FullOpacity;
						BestAlpha = State.material_alpha;
					}
					else if (bPending) { ++NativePendingRows; }
				}
			}
		}
		if (!Appearance && bBeyondReach)
		{
			Appearance = Portal->GetNativeAppearance();
			if (!Appearance && BeyondReachGfxId)
			{
				bool bPending = false;
				const FAcParticleVisual* Visual = Assets->ResolveNativeParticleVisual(BeyondReachGfxId, bPending);
				if (Visual && !Visual->Surfaces.IsEmpty()) { Appearance = Visual->Surfaces[0].FullOpacity; }
				else if (bPending) { ++NativePendingRows; }
			}
		}
		Portal->SetNativeAppearance(Appearance);
	}
}

void UAcEffectsDomain::PresentFollowedNativeParticles(const FVector& Viewer)
{
	for (const uint64 Key : FollowedNativeParticles)
	{
		const FNativeParticlePrimitiveSlot* Slot = NativeParticlePrimitives.Find(Key);
		const AActor* Actor = Slot ? Slot->FollowActor.Get() : nullptr;
		UAcParticlePrimitive* Primitive = Slot ? Slot->Primitive.Get() : nullptr;
		if (!Actor || !Primitive)
		{
			continue;
		}
		const FTransform& Placement = Actor->GetActorTransform();
		const FTransform Unfaced = Slot->RowInRoot * Placement;
		const FVector ViewCenter = AcUtil::ParticleViewerCenter(Unfaced, Slot->SortCenter,
			Placement.TransformPosition(Slot->ChildInRoot), Viewer, ParticleViewSettings);
		Primitive->Present(Unfaced, Slot->SortCenter, Slot->Facing, &Viewer, Slot->Alpha, &ViewCenter);
	}
}

FString UAcEffectsDomain::GetNativeParticleStats() const
{
	uint32 Present = 0, Emitters = 0, Rows = 0, Scripted = 0;
	for (const auto& Pair : NativeParticles.GetOwners())
	{
		if (!Pair.Value.bPresent) { continue; }
		++Present;
		Emitters += Pair.Value.Emitters.Num();
		for (const auto& E : Pair.Value.Emitters)
		{
			Rows += E.Value.States.Num();
			Scripted += E.Value.ScriptId ? 1u : 0u;
		}
	}
	// scripted: emitters whose creating PhysicsScript is known (v166, #4742 S2).
	return FString::Printf(TEXT("native_particles frame=%llu owners=%u placed_owners=%d emitters=%u scripted=%u occupied=%u visible=%u pending=%u missing=%u primitives=%d free=%d rejected=%llu forgotten_absent=%llu capacity_drops=%llu cell_flags=%u eligible_cells=%d session_pending=%d session_dropped=%llu "
		"policy_valid=%d force_highest=%d fixed_level=%d distance_offset_m=%.3f effective_bias=%.3f shared_distance_squared_m2=%.3f"),
		NativeParticles.GetFrameIndex(), Present, PlacedParticleOwners.Num(), Emitters, Scripted, Rows, NativeVisibleRows, NativePendingRows,
		NativeMissingRows, NativeParticlePrimitives.Num(), FreeNativeParticlePrimitives.Num(),
		NativeParticles.RejectedFrames, NativeParticles.ForgottenAbsentOwners, NativeParticles.CapacityDrops,
		ParticleCells.GetLastFlags(), ParticleCells.NumEligible(), PendingParticleEvents.Num(), DroppedSessionParticleEvents,
		ParticleViewSettings.bValid, ParticleViewSettings.bForceHighest, ParticleViewSettings.FixedLevel,
		ParticleViewSettings.DistanceOffsetM, ParticleViewSettings.Bias, ParticleViewSettings.SharedDistanceSquaredM2);
}

static FString ParticleDiagnosticId(uint32 Id)
{
	return FString::Printf(TEXT("0x%08X"), Id);
}

static TArray<TSharedPtr<FJsonValue>> ParticleDiagnosticVector(const AcVec3& Vector)
{
	return {MakeShared<FJsonValueNumber>(Vector.x), MakeShared<FJsonValueNumber>(Vector.y),
		MakeShared<FJsonValueNumber>(Vector.z)};
}

static TArray<TSharedPtr<FJsonValue>> ParticleDiagnosticRotation(const AcQuat& Rotation)
{
	return {MakeShared<FJsonValueNumber>(Rotation.w), MakeShared<FJsonValueNumber>(Rotation.x),
		MakeShared<FJsonValueNumber>(Rotation.y), MakeShared<FJsonValueNumber>(Rotation.z)};
}

static TSharedRef<FJsonObject> ParticleDiagnosticEmitter(const FAcNativeParticleEmitter& Emitter)
{
	const AcParticleEmitterState& Census = Emitter.Census;
	const AcParticlePose& Pose = Census.pose;
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("emitter_id"), ParticleDiagnosticId(Census.emitter_id));
	Json->SetStringField(TEXT("info_id"), ParticleDiagnosticId(Census.info_id));
	Json->SetStringField(TEXT("script_id"), ParticleDiagnosticId(Emitter.ScriptId));
	Json->SetNumberField(TEXT("instance_serial"), Census.instance_serial);
	Json->SetNumberField(TEXT("part_index"), Census.part_index);
	Json->SetNumberField(TEXT("flags"), Census.flags);
	Json->SetNumberField(TEXT("admitted_count"), Census.admitted_count);
	Json->SetNumberField(TEXT("occupied_count"), Census.occupied_count);
	Json->SetArrayField(TEXT("hook_origin_m"), ParticleDiagnosticVector(Census.hook_origin));
	Json->SetArrayField(TEXT("hook_rotation_wxyz"), ParticleDiagnosticRotation(Census.hook_rotation));

	const TSharedRef<FJsonObject> PoseJson = MakeShared<FJsonObject>();
	PoseJson->SetStringField(TEXT("setup_id"), ParticleDiagnosticId(Pose.setup_id));
	PoseJson->SetStringField(TEXT("cell_id"), ParticleDiagnosticId(Pose.cell_id));
	PoseJson->SetNumberField(TEXT("flags"), Pose.flags);
	PoseJson->SetBoolField(TEXT("last_known"), (Pose.flags & AC_PARTICLE_POSE_LAST_KNOWN) != 0);
	PoseJson->SetBoolField(TEXT("part_valid"), (Pose.flags & AC_PARTICLE_POSE_PART_VALID) != 0);
	PoseJson->SetBoolField(TEXT("root_valid"), (Pose.flags & AC_PARTICLE_POSE_ROOT_VALID) != 0);
	if (Pose.flags & AC_PARTICLE_POSE_ROOT_VALID)
	{
		PoseJson->SetArrayField(TEXT("origin_m"), ParticleDiagnosticVector(Pose.origin));
		PoseJson->SetArrayField(TEXT("rotation_wxyz"), ParticleDiagnosticRotation(Pose.rotation));
		PoseJson->SetNumberField(TEXT("scale"), Pose.scale);
	}
	if (Pose.flags & AC_PARTICLE_POSE_PART_VALID)
	{
		PoseJson->SetArrayField(TEXT("part_origin_m"), ParticleDiagnosticVector(Pose.part_origin));
		PoseJson->SetArrayField(TEXT("part_rotation_wxyz"), ParticleDiagnosticRotation(Pose.part_rotation));
	}
	Json->SetObjectField(TEXT("pose"), PoseJson);

	const TSharedRef<FJsonObject> Visuals = MakeShared<FJsonObject>();
	const bool bChildCellPresent = (Emitter.Range.flags & AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT) != 0;
	Visuals->SetBoolField(TEXT("child_cell_present"), bChildCellPresent);
	if (bChildCellPresent)
	{
		Visuals->SetStringField(TEXT("child_cell_id"), ParticleDiagnosticId(Emitter.Range.child_cell_id));
		Visuals->SetArrayField(TEXT("child_origin_m"), ParticleDiagnosticVector(Emitter.Range.child_origin));
	}
	Json->SetObjectField(TEXT("visuals"), Visuals);
	return Json;
}

FString UAcEffectsDomain::GetNativeParticleOwnerStats(uint32 ObjectId, const FAcCoherentPresentationFrameV1& Frame) const
{
	if (!Frame.bCoherent || !Frame.bObjectTableComplete || !Frame.bInWorld ||
		NativeParticles.GetFrameIndex() != Frame.SourceFrameIndex)
	{
		return TEXT("native_particle_owner unavailable");
	}
	const FAcAnimatedObjectPresentationFrameV1* Entry = Frame.FindObject(ObjectId);
	FAcNativeParticleOwner PlacedOwner{};
	const FAcNativeParticleOwner* Owner = NativeParticles.GetOwners().Find(ObjectId);
	if (!Owner && Entry && PlacedParticleSource == Frame.SourceEpoch)
	{
		const FPlacedParticleOwner* Placed = PlacedParticleOwners.Find(ObjectId);
		const UAcStaticParticleComponent* Program = Placed ? Placed->Program.Get() : nullptr;
		if (Program && Placed->ObjectEpoch == Entry->ObjectEpoch)
		{
			Program->SampleNativeOwner(Entry->Object, 0, PlacedOwner);
			Owner = &PlacedOwner;
		}
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("object_id"), ParticleDiagnosticId(ObjectId));
	Json->SetNumberField(TEXT("frame_index"), static_cast<double>(Frame.SourceFrameIndex));
	Json->SetNumberField(TEXT("epoch"), NativeParticles.GetParticleEpoch());
	Json->SetBoolField(TEXT("world_present"), Entry != nullptr);
	Json->SetBoolField(TEXT("visible"), Entry && (Entry->Object.flags & AC_OBJ_VISIBLE) != 0);
	Json->SetBoolField(TEXT("solid"), Entry && (Entry->Object.flags & AC_OBJ_SOLID) != 0);
	Json->SetBoolField(TEXT("hidden"), Entry && (Entry->Object.flags & AC_OBJ_NODRAW) != 0);
	Json->SetBoolField(TEXT("present"), Owner && Owner->bPresent);
	TArray<TSharedPtr<FJsonValue>> Emitters;
	if (Owner)
	{
		Json->SetNumberField(TEXT("owner_serial"), Owner->Serial);
		TArray<uint32> Ids;
		Owner->Emitters.GetKeys(Ids);
		Ids.Sort();
		for (const uint32 Id : Ids)
		{
			Emitters.Add(MakeShared<FJsonValueObject>(ParticleDiagnosticEmitter(Owner->Emitters.FindChecked(Id))));
		}
	}
	Json->SetArrayField(TEXT("emitters"), MoveTemp(Emitters));
	FString Output;
	FJsonSerializer::Serialize(Json, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Output));
	return FString(TEXT("native_particle_owner ")) + Output;
}

static const TCHAR* ParticleHistoryOperation(AcParticleOperation Operation)
{
	switch (Operation)
	{
	case AC_PARTICLE_CREATE: return TEXT("create");
	case AC_PARTICLE_CREATE_BLOCKING: return TEXT("create_blocking");
	case AC_PARTICLE_STOP: return TEXT("stop");
	case AC_PARTICLE_DESTROY: return TEXT("destroy");
	case AC_PARTICLE_OWNER_RETIRE: return TEXT("owner_retire");
	default: return TEXT("unknown");
	}
}

FString UAcEffectsDomain::GetNativeParticleEventHistory(int32 Limit) const
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetNumberField(TEXT("capacity"), FAcNativeParticleHistory::Capacity);
	// A world entry resets the history; a reader comparing sequences across one needs to know.
	Json->SetNumberField(TEXT("generation"), static_cast<double>(NativeParticleHistory.GetGeneration()));
	Json->SetNumberField(TEXT("retained"), NativeParticleHistory.Num());
	Json->SetNumberField(TEXT("overwritten"), static_cast<double>(NativeParticleHistory.GetOverwrittenCount()));
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FAcNativeParticleHistoryEvent& Event : NativeParticleHistory.ReadRecent(Limit))
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("sequence"), static_cast<double>(Event.Sequence));
		Row->SetStringField(TEXT("operation"), ParticleHistoryOperation(Event.Operation));
		Row->SetStringField(TEXT("emitter_id"), ParticleDiagnosticId(Event.EmitterId));
		Row->SetStringField(TEXT("info_id"), ParticleDiagnosticId(Event.InfoId));
		Row->SetStringField(TEXT("script_id"), ParticleDiagnosticId(Event.ScriptId));
		Row->SetNumberField(TEXT("instance_serial"), Event.InstanceSerial);
		const TSharedRef<FJsonObject> Pose = MakeShared<FJsonObject>();
		Pose->SetStringField(TEXT("object_id"), ParticleDiagnosticId(Event.Pose.object_id));
		Pose->SetStringField(TEXT("setup_id"), ParticleDiagnosticId(Event.Pose.setup_id));
		Pose->SetStringField(TEXT("cell_id"), ParticleDiagnosticId(Event.Pose.cell_id));
		Pose->SetNumberField(TEXT("flags"), Event.Pose.flags);
		Pose->SetArrayField(TEXT("origin_m"), ParticleDiagnosticVector(Event.Pose.origin));
		Pose->SetArrayField(TEXT("rotation_wxyz"), ParticleDiagnosticRotation(Event.Pose.rotation));
		Pose->SetNumberField(TEXT("scale"), Event.Pose.scale);
		if (Event.Pose.flags & AC_PARTICLE_POSE_PART_VALID)
		{
			Pose->SetArrayField(TEXT("part_origin_m"), ParticleDiagnosticVector(Event.Pose.part_origin));
			Pose->SetArrayField(TEXT("part_rotation_wxyz"), ParticleDiagnosticRotation(Event.Pose.part_rotation));
		}
		Row->SetObjectField(TEXT("pose"), Pose);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Json->SetArrayField(TEXT("events"), MoveTemp(Rows));
	FString Output;
	FJsonSerializer::Serialize(Json, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Output));
	return FString(TEXT("native_particle_events ")) + Output;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice NativeParticleStatsCommand(
	TEXT("ac.ParticleNativeStats"), TEXT("Read-only native particle counts, an owner census with 0x12345678, or events [N]."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcEffectsDomain* Effects = Bridge ? Bridge->GetDomain<UAcEffectsDomain>() : nullptr;
			if (!Effects)
			{
				Output.Log(TEXT("native_particles unavailable"));
				return;
			}
			if (Args.IsEmpty())
			{
				Output.Log(*Effects->GetNativeParticleStats());
				return;
			}
			static constexpr TCHAR Usage[] = TEXT("Usage: ac.ParticleNativeStats [0x12345678 | events [N]]");
			if (Args[0].Equals(TEXT("events"), ESearchCase::IgnoreCase))
			{
				int32 Limit = 64;
				if (Args.Num() > 2 || (Args.Num() == 2 && (!LexTryParseString(Limit, *Args[1]) || Limit < 0)))
				{
					Output.Log(Usage);
					return;
				}
				Output.Log(*Effects->GetNativeParticleEventHistory(Limit));
				return;
			}
			if (Args.Num() != 1 || Args[0].Len() != 10 || !Args[0].StartsWith(TEXT("0x")))
			{
				Output.Log(Usage);
				return;
			}
			const TCHAR* Digits = *Args[0] + 2;
			for (const TCHAR* Digit = Digits; *Digit; ++Digit)
			{
				if (!FChar::IsHexDigit(*Digit))
				{
					Output.Log(Usage);
					return;
				}
			}
			const UAcPresentationFrameDomain* Presentation = Bridge->GetDomain<UAcPresentationFrameDomain>();
			const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
				Presentation ? Presentation->GetPresentationFrame() : nullptr;
			Output.Log(Frame ? *Effects->GetNativeParticleOwnerStats(FParse::HexNumber(Digits), *Frame)
				: TEXT("native_particle_owner unavailable"));
		}));
