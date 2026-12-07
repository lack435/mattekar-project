// Particle simulation mirror. The client-side RE this matches -- function RVAs, struct
// offsets, verified per-type behavior, measured portal values, and the frida single-quad
// capping technique -- is documented in re/offsets/particles.md.

#include "AcParticles.h"
#include "AcBridgeLog.h"
#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcParticleGlowCard.h"
#include "AcWorldTeardownHelpers.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcParticleFacingMath.h"
#include "Util/AcParticleDegradeMath.h"
#include "Util/AcParticleMotionMath.h"
#include "Util/AcParticleWind.h"

#if WITH_EDITOR
#include "Editor.h"                 // GEditor
#include "LevelEditorViewport.h"    // GCurrentLevelEditingViewportClient
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAcParticles, Log, All);

// Additional presentation distance cap. Hidden particles must be hidden on the render side,
// not merely skip updates: retail suspends persistent ages but ages/cleans finite particles.
static TAutoConsoleVariable<float> CVarParticleCullDistanceM(TEXT("ac.ParticleCullDistanceM"), 150.0f,
	TEXT("Camera distance (meters) beyond which AC particle emitters are hidden. 0 = no extra cap."));

// Debug: cap simultaneously-alive particles per emitter (0 = no cap; 1 = isolate a single quad).
// Invaluable for comparing one quad's render/motion against acclient -- frida can cap acclient the
// same way (force ParticleEmitter::ShouldEmitParticle to 0 when num_particles >= 1). Live-tunable.
static TAutoConsoleVariable<int32> CVarParticleMaxAlive(TEXT("ac.ParticleMaxAlive"), 0,
	TEXT("Debug: cap alive particles per emitter (0 = no cap; 1 = isolate one quad)."));

// Additive quads only see the opaque scene, so the material scales retail's gamma-space add by
// the emitter's expected overlap: the fraction of the steady population that counts as stacked.
// 1 (the whole population) matched retail's brazier and wall-torch flames side by side; 0.5 left
// them visibly pale. Live-tunable for effects that spread their quads further apart.
static TAutoConsoleVariable<float> CVarParticleAdditiveStackOverlap(TEXT("ac.ParticleAdditiveStackOverlap"), 1.0f,
	TEXT("Fraction of an additive emitter's live population treated as overlapping (0 = every quad alone)."));

namespace AcParticlePrivate
{
	// Keep particle-specific helpers isolated when unity builds combine translation units.
	constexpr float AcParticleMetersToCm = 100.0f;

	// AC (right-handed Z-up) -> UE: the pipeline-wide C=(x,-y,z) convention (see docs/asset-pipeline.md).
	FVector AcVecToUe(const FVector& V) { return FVector(V.X, -V.Y, V.Z) * AcParticleMetersToCm; }

	// Debug: ac.DumpParticles 1 -> each live UAcParticleComponent logs its owner, world
	// transform, and the world position of its first alive instance once per second, to chase
	// placement bugs numerically (log-only; no visual change).
	TAutoConsoleVariable<int32> CVarDumpParticles(TEXT("ac.DumpParticles"), 0,
		TEXT("1 = log per-emitter world transform + first live particle world position each second."));

}

UAcParticleComponent::UAcParticleComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	SetMobility(EComponentMobility::Movable);
}

void UAcParticleComponent::InitEmitter(const FAcEmitterSpec& InSpec, const FAcParticleVisual& InVisual,
	const FTransform& ParentPartRelativeToMount, bool bManaged, uint32 ParentCellId)
{
	Spec = InSpec;
	bManagedByProgram = bManaged;
	bReceivesAirborneWind = AcUtil::IsOutdoorParticleCell(ParentCellId) && AcUtil::IsAirborneEmitter(Spec);
	if ((!InVisual.Mesh && !bManagedByProgram) || Spec.MaxParticles <= 0)
	{
		return;
	}
	Visual = InVisual;
	// Components are world-owned and recreated with their world. Resolve the frame
	// consumer once here, not through a per-emitter domain scan on every tick.
	const UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	Effects = Bridge ? Bridge->GetDomain<UAcEffectsDomain>() : nullptr;

	// The component is the parent part BEFORE the hook. Hook translation is applied to
	// each birth offset without hook rotation or parent scale; it is not another frame.
	SetRelativeTransform(ParentPartRelativeToMount);
	// Particle geometry does NOT inherit the parent object's scale in the client (a scaled-up
	// creature's spell effect is the same size as anyone's; emitter parts carry only the
	// ParticleEmitterInfo scales). Attached to a scaled mirrored actor (e.g. the 1.2x Lugian
	// player) the component would inherit that scale and inflate every offset/mesh by it --
	// seen live as the Focus Self glyph cage sitting high/wide vs acclient. Opt out.
	// SetAbsolute refreshes ComponentToWorld. Changing only the absolute-scale flag can
	// leave the cached inherited scale until a later parent update, even after setting 1.
	SetAbsolute(IsUsingAbsoluteLocation(), IsUsingAbsoluteRotation(), true);
	SetWorldScale3D(FVector::OneVector);

	// Component names are only unique inside their owner: identical pillar components can
	// share a name. Seed from the advancing global stream, not that repeating local name.
	Rand.GenerateNewSeed();

	Particles.SetNum(Spec.MaxParticles);
	Primitives.SetNum(Spec.MaxParticles);
	SelectedGfxIds.Init(0, Spec.MaxParticles);

	// Up-front burst = InitialParticles, CONFIRMED by static analysis of the client: ParticleEmitter::
	// InitEnd (0x51DF30) loops `i < initial_particles` calling EmitParticle. (The ACE port loops
	// TotalParticles instead, which is wrong -- TotalParticles is the lifetime emission CAP that
	// StopEmitter compares TotalEmitted against, so bursting it up front would both over-emit and
	// immediately stop the emitter.) Both fields are 0 for every DefaultScript emitter today
	// (verified in setup_particles.json), so it doesn't bite in practice -- but we match acclient.
	const int32 DebugMaxAlive = CVarParticleMaxAlive.GetValueOnGameThread();
	const int32 InitialCount = DebugMaxAlive > 0
		? FMath::Min3(Spec.InitialParticles, Spec.MaxParticles, DebugMaxAlive)
		: FMath::Min(Spec.InitialParticles, Spec.MaxParticles);
	for (int32 i = 0; i < InitialCount; ++i)
	{
		EmitOne();
	}

	SetComponentTickEnabled(!bManagedByProgram);
}

void UAcParticleComponent::SetDrawPolicy(const FAcParticleDrawPolicy& InPolicy, UAcAssetLibrary* InAssets)
{
	DrawPolicy = InPolicy;
	Assets = InAssets;
}

void UAcParticleComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bManagedByProgram) { AdvanceForView(DeltaTime); }
}

void UAcParticleComponent::AdvanceManaged(float DeltaTime, bool bCellEligible, bool bExamination)
{
	if (bManagedByProgram) { AdvanceForView(DeltaTime, bCellEligible, bExamination); }
}

void UAcParticleComponent::InvalidateVisual()
{
	Visual = {};
	for (int32 Index = 0; Index < Primitives.Num(); ++Index)
	{
		HideInstance(Index);
		SelectedGfxIds[Index] = 0;
	}
}

void UAcParticleComponent::AdvanceForView(float DeltaTime, bool bCellEligible, bool bExamination)
{
	// A rejected parent cell or hidden owner cannot draw whatever the camera says, so skip
	// the per-frame visual resolve, camera lookup and view-settings copy: the next visible
	// update refreshes all of them before any instance is presented.
	if ((!bIgnoreOwnerHidden && GetOwner() && GetOwner()->IsHidden()) || (!bExamination && !bCellEligible))
	{
		AdvanceParticles(DeltaTime, false);
		return;
	}

	// Missing geometry does not pause simulation or replay its initial burst later.
	// Only currently occupied slots become visible when the accepted mesh resolves.
	if (!Visual.Mesh && Assets.IsValid())
	{
		bool bPending = false;
		if (const FAcParticleVisual* Resolved = Assets->ResolveNativeParticleVisual(Spec.GfxId, bPending))
		{
			Visual = *Resolved;
		}
	}

	// Camera pose for the frame: needed for the distance cull below AND (for billboard emitters)
	// to face each sprite at the camera in UpdateInstance. The effects domain samples it once per
	// frame for every emitter; only an emitter without a domain (isolated worlds) looks it up itself.
	if (const USceneComponent* Viewer = PrivateViewer.Get())
	{
		// Unset view settings select the highest detail level (AcUtil::ParticleDegradeLevel).
		CamPos = Viewer->GetComponentLocation();
		bCamValid = true;
		ViewSettings = {};
	}
	else
	{
		bCamValid = Effects.IsValid() && Effects->GetParticleViewCamera(CamPos);
		if (!bCamValid) { bCamValid = SampleViewCamera(GetWorld(), CamPos); }
		ViewSettings = Effects.IsValid() ? Effects->GetParticleViewSettings() : FAcParticleViewSettings{};
	}
	// The native child is Frame::combine(parent-part, raw hook), with no parent scale.
	// GetEmitterOriginUe computes that same origin; hook rotation does not move it.
	const bool bGeyserRequested = GeyserRole && Assets.IsValid() &&
		Assets->GetRequestedEffectsRendition() == 2;
	GeyserViewOpacity = bGeyserRequested && bCamValid && !bExamination ?
		AcUtil::GeyserDistanceOpacity(FVector::Distance(CamPos, GetEmitterOriginUe()) * 0.01f, MaximumViewDistanceM()) : 1.0f;
	const bool bDraw = !(!bIgnoreOwnerHidden && GetOwner() && GetOwner()->IsHidden()) &&
		(bExamination || (bCellEligible && !(bCamValid && IsBeyondViewDistance(CamPos))));
	const FVector AirVelocity = bDraw && !bExamination && !PrivateViewer.IsValid() &&
		Effects.IsValid() && !bRetailCard && bReceivesAirborneWind ?
		Effects->GetAirborneParticleWind() : FVector::ZeroVector;
	AdvanceParticles(DeltaTime, bDraw, AirVelocity);
}

float UAcParticleComponent::ParticleCullDistanceM()
{
	return CVarParticleCullDistanceM.GetValueOnGameThread();
}

float UAcParticleComponent::PeakOpacityScale(float StartScale, float FinalScale, float StartTrans, float FinalTrans)
{
	return StartTrans < FinalTrans ? StartScale
		: StartTrans > FinalTrans ? FinalScale
		: 0.5f * (StartScale + FinalScale);
}

float UAcParticleComponent::AdditiveStackDepth(const FAcEmitterSpec& InSpec, float Overlap, float QuadRadiusM)
{
	if (InSpec.MaxParticles <= 1 || !FMath::IsFinite(Overlap))
	{
		return 1.0f;
	}
	// Quads born scattered over a region wider than themselves rarely cover one another (the
	// 5 m purple dungeon haze 0x32000406), and counting them stacked lifts each lone quad K^1.2 over
	// a dark wall. The caller sizes the quad where it is brightest: a haze card that grows while
	// it fades out only stacks while it is still small.
	float Share = 1.0f;
	if (InSpec.MaxOffset > 0.0f)
	{
		const float Radius = FMath::Abs(QuadRadiusM);
		Share = Radius > 0.0f && FMath::IsFinite(Radius) ? FMath::Square(Radius / (Radius + InSpec.MaxOffset)) : 0.0f;
	}
	const double Burst = FMath::Min(InSpec.InitialParticles, InSpec.MaxParticles);
	double Alive = 1.0;
	if ((InSpec.EmitterType & 1) != 0)
	{
		// Birthrate is the interval between births; a zero interval fills every slot at once.
		Alive = InSpec.Birthrate > 0.0
			? FMath::Min(static_cast<double>(InSpec.MaxParticles), FMath::Max(InSpec.Lifespan, 0.0) / InSpec.Birthrate)
			: static_cast<double>(InSpec.MaxParticles);
	}
	// An up-front burst is born in one place at once, whatever the emitter type.
	Alive = FMath::Max(Alive, Burst);
	return 1.0f + static_cast<float>(FMath::Max(Alive - 1.0, 0.0)) * FMath::Clamp(Overlap, 0.0f, 1.0f) * Share;
}

float UAcParticleComponent::MaximumViewDistanceM() const
{
	// Retail's ParticleEmitter::UpdateParticles hides beyond its degrade table; the cap only tightens it.
	const float CullM = ParticleCullDistanceM();
	const bool bGeyserRequested = GeyserRole && Assets.IsValid() &&
		Assets->GetRequestedEffectsRendition() == 2;
	// The fire burst keeps retail's reach; it only fades out toward it instead of popping.
	const float AuthoredM = bGeyserRequested && GeyserRole != FireBurstRole ? AcUtil::RemasteredGeyserDistanceM :
		AcUtil::ParticleMaxDegradeDistance(DrawPolicy);
	return CullM > 0 ? FMath::Min(CullM, AuthoredM) : AuthoredM;
}

bool UAcParticleComponent::IsBeyondViewDistance(const FVector& InCamPos, float* OutSlackCm) const
{
	const float SlackCm = static_cast<float>(FVector::Distance(InCamPos, GetEmitterOriginUe())) -
		MaximumViewDistanceM() * 100.0f;
	if (OutSlackCm) { *OutSlackCm = SlackCm; }
	return SlackCm > 0.0f;
}

bool UAcParticleComponent::SampleViewCamera(const UWorld* World, FVector& OutCamPos)
{
#if WITH_EDITOR
	// Editor eject (F8): the view switches to the editor viewport's free camera, which NO
	// PlayerController reflects -- so read it straight from the active level-editor viewport
	// client while simulating/ejected. Packaged builds compile this out entirely.
	if (GEditor != nullptr && GEditor->bIsSimulatingInEditor && GCurrentLevelEditingViewportClient != nullptr)
	{
		OutCamPos = GCurrentLevelEditingViewportClient->GetViewLocation();
		return true;
	}
#endif
	if (World == nullptr) { return false; }
	// Possessed play: the controller that owns the LOCAL view (the game/follow-camera PC).
	const APlayerController* PC = GEngine ? GEngine->GetFirstLocalPlayerController(World) : nullptr;
	if (PC == nullptr) { PC = World->GetFirstPlayerController(); }
	if (PC == nullptr || PC->PlayerCameraManager == nullptr) { return false; }
	OutCamPos = PC->PlayerCameraManager->GetCameraLocation();
	return true;
}

void UAcParticleComponent::AdvanceParticles(float DeltaTime, bool bDraw, const FVector& AirVelocity)
{
	Clock += DeltaTime;
	if (!bDraw && SuspendsAgeWhileHidden())
	{
		// ParticleEmitter::UpdateParticles (0x51DCB0) advances last-update stamps for
		// immortal particles while hidden, without aging or admitting new particles.
		// Shifting our effective birth time preserves exactly that accumulated age.
		for (int32 Index = 0; Index < Particles.Num(); ++Index)
		{
			if (Particles[Index].bAlive) { Particles[Index].Birth += DeltaTime; }
			HideInstance(Index);
		}
		return;
	}

	// ac.DumpParticles: numeric placement trace, once per second per component.
	if (AcParticlePrivate::CVarDumpParticles.GetValueOnGameThread() != 0 &&
		FMath::FloorToInt(Clock) != FMath::FloorToInt(Clock - DeltaTime))
	{
		int32 First = INDEX_NONE;
		for (int32 i = 0; i < Particles.Num(); ++i) { if (Particles[i].bAlive) { First = i; break; } }
		FTransform Inst = FTransform::Identity;
		if (First != INDEX_NONE) { GetParticleTransform(First, Inst); }
		const AActor* Owner = GetOwner();
		UE_LOG(LogAcObjectMirror, Log, TEXT("[acdump] %s owner=%s gfx=0x%08X type=%d parentLocal=%d facing=%d alive=%d selected0=0x%08X visible0=%d compW=%s rot=%s scl=%s inst0=%s instRot=%s instScl=%s"),
			*GetName(), Owner ? *Owner->GetName() : TEXT("?"), Spec.GfxId, Spec.ParticleType,
			Spec.bParentLocal ? 1 : 0, static_cast<int32>(DrawPolicy.FacingMode), NumAlive,
			First != INDEX_NONE ? SelectedGfxIds[First] : 0,
			First != INDEX_NONE && Primitives[First] && Primitives[First]->IsVisible() ? 1 : 0,
			*GetComponentLocation().ToCompactString(),
			*GetComponentRotation().ToCompactString(),
			*GetComponentScale().ToCompactString(),
			First != INDEX_NONE ? *Inst.GetLocation().ToCompactString() : TEXT("none"),
			First != INDEX_NONE ? *Inst.GetRotation().Rotator().ToCompactString() : TEXT("-"),
			First != INDEX_NONE ? *Inst.GetScale3D().ToCompactString() : TEXT("-"));
	}

	// Kill + update pass.
	for (int32 i = 0; i < Particles.Num(); ++i)
	{
		FParticle& P = Particles[i];
		if (!P.bAlive)
		{
			continue;
		}
		if (Clock - P.Birth >= P.Lifespan)
		{
			P.bAlive = false;
			--NumAlive;
			--NumAdmitted;
			HideInstance(i);
			continue;
		}
		if (bDraw) { UpdateInstance(i, P, AirVelocity); }
		else { HideInstance(i); }
	}

	// Emission pass. ShouldEmit() branches on EmitterType: PerSec = one particle per Birthrate
	// SECONDS; PerMeter = one per Birthrate METERS the emitter moves. Anim-hook emitters on the
	// hands (e.g. the cast sparkle 0x32000109) are PerMeter -- emitting them on a timer blasted
	// straight to MaxParticles (~2x what the client shows, which only emits as the hand sweeps).
	if (!bStopped)
	{
		if (MaxLifetimeSeconds > 0.0f && Clock > MaxLifetimeSeconds)
		{
			// Persistent emitter whose StopParticle never arrived -- fail safe so it can't emit
			// forever (particles still fade out over their lifespan via Stop()).
			Stop();
		}
		else if ((Spec.TotalParticles <= 0 || TotalEmitted < Spec.TotalParticles)
				&& NumAdmitted < (CVarParticleMaxAlive.GetValueOnGameThread() > 0
					? FMath::Min(CVarParticleMaxAlive.GetValueOnGameThread(), Spec.MaxParticles)
					: Spec.MaxParticles)
				&& ShouldEmit())
		{
			if (bDraw) { EmitOne(); }
			else { RecordEmission(); } // Native finite admission, not a hidden geometry birth.
		}
		// Retail checks duration AFTER its one possible admission for this update.
		if ((Spec.TotalSeconds > 0.0 && Clock > Spec.TotalSeconds) ||
			(Spec.TotalParticles > 0 && TotalEmitted >= Spec.TotalParticles)) { bStopped = true; }
	}
	else if (NumAlive == 0)
	{
		// Admission-only entries still gate active emission, but after Stop they can
		// never produce geometry. Retire this presentation component rather than keep
		// ticking retail's inert bookkeeping count forever. Native state is untouched.
		if (bDestroyWhenDone)
		{
			DestroyComponent(); // event-spawned (anim-hook) emitter: fully done, clean up
			return;
		}
		SetComponentTickEnabled(false); // finite emitter finished; leave the (hidden) instances
	}
}

void UAcParticleComponent::Stop()
{
	// Stop EMITTING; the live particles keep updating (fade over their remaining lifespan) and
	// the NumAlive==0 branch above then self-destructs the component if bDestroyWhenDone. Keep
	// ticking so that drain actually runs even if a finite emitter had already disabled its tick.
	bStopped = true;
	SetComponentTickEnabled(!bManagedByProgram);
}

FVector UAcParticleComponent::GetEmitterOriginUe() const
{
	return GetComponentTransform().TransformPositionNoScale(
		AcParticlePrivate::AcVecToUe(AcUtil::ParticleHookOffsetAc(Spec)));
}

void UAcParticleComponent::ApplyWorldOffset(const FVector& InOffset, bool bWorldShift)
{
	Super::ApplyWorldOffset(InOffset, bWorldShift);
	for (FParticle& Particle : Particles)
	{
		if (Particle.bAlive)
		{
			Particle.StartParentFrame.AddToTranslation(InOffset);
		}
	}
	if (bHasLastEmitLoc)
	{
		LastEmitLoc += InOffset;
	}
	if (bCamValid)
	{
		CamPos += InOffset;
	}
	// Attached primitives are world-absolute; USceneComponent::ApplyWorldOffset recursively
	// shifts them once, including their pre-facing sort centers.
}

bool UAcParticleComponent::ShouldEmit()
{
	// Retail gives the PerSecond bit priority when both admission bits are set.
	if ((Spec.EmitterType & 1) != 0) { return Clock - LastEmit > Spec.Birthrate; }
	// EmitterType 2 = BirthratePerMeter: emit one particle per Birthrate METERS the emitter has
	// moved since the last emission (the client gates on parent movement, not a clock). We track
	// the hook origin in the parent part, so an animating hand's sweep drives emission and a
	// rotating hook offset can travel even when the part origin is stationary.
	// With neither admission bit, the source never emits beyond its initial burst.
	if ((Spec.EmitterType & 2) != 0)
	{
		const FVector Cur = GetEmitterOriginUe();
		if (!bHasLastEmitLoc)
		{
			LastEmitLoc = Cur;
			bHasLastEmitLoc = true;
			return false; // no travel measured yet
		}
		const double MovedMetersSquared = FVector::DistSquared(Cur, LastEmitLoc) / 10000.0;
		return MovedMetersSquared > Spec.Birthrate * Spec.Birthrate;
	}
	return false;
}

void UAcParticleComponent::EmitOne()
{
	int32 Slot = INDEX_NONE;
	for (int32 i = 0; i < Particles.Num(); ++i)
	{
		if (!Particles[i].bAlive) { Slot = i; break; }
	}
	if (Slot == INDEX_NONE)
	{
		return;
	}

	FParticle& P = Particles[Slot];
	P.bAlive = true;
	P.StartParentFrame = GetComponentTransform();
	P.StartParentFrame.SetScale3D(FVector::OneVector);
	P.Birth = Clock;
	P.Lifespan = FMath::Max(0.0, Spec.Lifespan + Rand.FRandRange(-1.0f, 1.0f) * Spec.LifespanRand);

	// Per-particle scale/translucency endpoints. Ground truth (CParticleEmitterInfo::
	// GetRandomStartScale/FinalScale @ 0x517C00/0x517C50, GetRandomStartTrans/FinalTrans @
	// 0x517CA0/0x517CF0): each endpoint is an INDEPENDENT roll of base +/- rand, clamped --
	// scale to [0.1, 10], translucency to [0, 1]. UpdateInstance ramps between these frozen
	// values, so scale_rand/trans_rand give each particle its own size/opacity (~half the
	// emitters carry a nonzero *_rand; reading Spec every frame dropped that variance).
	P.StartScale = FMath::Clamp(Spec.StartScale + Rand.FRandRange(-1.0f, 1.0f) * Spec.ScaleRand, 0.1f, 10.0f);
	P.FinalScale = FMath::Clamp(Spec.FinalScale + Rand.FRandRange(-1.0f, 1.0f) * Spec.ScaleRand, 0.1f, 10.0f);
	P.StartTrans = FMath::Clamp(Spec.StartTrans + Rand.FRandRange(-1.0f, 1.0f) * Spec.TransRand, 0.0f, 1.0f);
	P.FinalTrans = FMath::Clamp(Spec.FinalTrans + Rand.FRandRange(-1.0f, 1.0f) * Spec.TransRand, 0.0f, 1.0f);

	// Random spawn offset: a random direction with the OffsetDir component projected out,
	// scaled into [MinOffset, MaxOffset] -- the client's GetRandomOffset (@ 0x517FD0):
	// magnitude = (max - min) * rand[0,1] + min. (The rand must multiply only the (max - min)
	// SPAN, then add min -- multiplying the whole magnitude gave [0, max], collapsing spawn
	// shells that have a nonzero MinOffset toward the center.)
	FVector Rng(Rand.FRandRange(-1.0f, 1.0f), Rand.FRandRange(-1.0f, 1.0f), Rand.FRandRange(-1.0f, 1.0f));
	FVector Dir = Rng - Spec.OffsetDir * FVector::DotProduct(Spec.OffsetDir, Rng);
	if (AcUtil::NormalizeParticleDirection(Dir))
	{
		P.Offset = Dir * ((Spec.MaxOffset - Spec.MinOffset) * Rand.FRandRange(0.0f, 1.0f) + Spec.MinOffset);
	}
	else
	{
		P.Offset = FVector::ZeroVector;
	}

	const FVector RandA = Spec.A * ((Spec.MaxA - Spec.MinA) * Rand.FRandRange(0.0f, 1.0f) + Spec.MinA);
	const FVector RandB = Spec.B * ((Spec.MaxB - Spec.MinB) * Rand.FRandRange(0.0f, 1.0f) + Spec.MinB);
	const FVector RandC = Spec.C * ((Spec.MaxC - Spec.MinC) * Rand.FRandRange(0.0f, 1.0f) + Spec.MinC);

	P.A = RandA;
	P.B = RandB;
	P.C = RandC;
	if (static_cast<EAcParticleType>(Spec.ParticleType) == EAcParticleType::Explode)
	{
		const float Azimuth = Rand.FRandRange(-PI, PI);
		const float Elevation = Rand.FRandRange(-PI, PI);
		P.C = AcUtil::ParticleExplodeDirection(RandC, Azimuth, Elevation);
	}
	// Retail rotates only local parameters at birth. The resulting displacement stays in
	// world axes even when a parent-local emitter subsequently turns. Hook rotation never
	// enters this calculation, and Implode scales the complete rotated hook + spawn offset.
	AcUtil::InitializeParticleMotion(static_cast<EAcParticleType>(Spec.ParticleType),
		P.StartParentFrame.GetRotation(), AcUtil::ParticleHookOffsetAc(Spec),
		P.Offset, P.A, P.B, P.C);

	++NumAlive;
	RecordEmission();
	UpdateInstance(Slot, P);
}

void UAcParticleComponent::RecordEmission()
{
	++NumAdmitted;
	++TotalEmitted;
	LastEmit = Clock;
	LastEmitLoc = GetEmitterOriginUe(); // PerMeter travel is measured from the last EMISSION
	bHasLastEmitLoc = true;
}

float UAcParticleComponent::GetParticleLifeFraction(const FParticle& Particle, float Age)
{
	return Particle.Lifespan > 0.0 ? FMath::Min(Age / static_cast<float>(Particle.Lifespan), 1.0f) : 1.0f;
}

FTransform UAcParticleComponent::EvaluateSimulationTransform(const FParticle& Particle, float Age, float Scale) const
{
	const EAcParticleType Type = static_cast<EAcParticleType>(Spec.ParticleType);
	const FVector Position = AcUtil::ParticleDisplacementAc(Type, Age, Particle.Offset, Particle.A, Particle.B, Particle.C);
	const FTransform& ParentFrame = Spec.bParentLocal ? GetComponentTransform() : Particle.StartParentFrame;
	const FQuat WorldRotation = AcUtil::ParticleSimulationRotationUe(
		Type, Age, ParentFrame.GetRotation(), Particle.C);

	// The displacement is already in world axes. Only the origin follows parent-local motion.
	return FTransform(WorldRotation, ParentFrame.GetLocation() + AcParticlePrivate::AcVecToUe(Position),
		FVector(FMath::Max(Scale, KINDA_SMALL_NUMBER)));
}

void UAcParticleComponent::VisitDrawableCards(const FVector& Camera, bool bAnyDistance,
	TFunctionRef<void(const FAcParticleCard&)> Visit) const
{
	if (NumAlive == 0 || (!bAnyDistance && IsBeyondViewDistance(Camera)))
	{
		return;
	}
	const FVector Origin = GetEmitterOriginUe();
	for (const FParticle& Particle : Particles)
	{
		if (Particle.bAlive)
		{
			const float Age = static_cast<float>(Clock - Particle.Birth);
			const float Fraction = GetParticleLifeFraction(Particle, Age);
			const float Scale = FMath::Lerp(Particle.StartScale, Particle.FinalScale, Fraction);
			const float Opacity = FMath::Clamp(1.0f - FMath::Lerp(Particle.StartTrans, Particle.FinalTrans, Fraction), 0.0f, 1.0f);
			if (Opacity > 0.0f)
			{
				Visit({Spec.GfxId, EvaluateSimulationTransform(Particle, Age, Scale), Origin, Opacity});
			}
		}
	}
}

void UAcParticleComponent::UpdateInstance(int32 Index, const FParticle& P, const FVector& AirVelocity)
{
	if (!bScenePresentationEnabled || (bRetailCard ? bRetailCardReplaced : bPresentationReplaced) || bScheduleDark)
	{
		HideInstance(Index);
		return;
	}
	const float T = static_cast<float>(Clock - P.Birth);

	// Scale + translucency ramp over the particle's life, between this particle's OWN rolled
	// endpoints (P.Start/Final*, frozen at emit -- see EmitOne), so scale_rand/trans_rand read.
	const float Interval = GetParticleLifeFraction(P, T);
	const float Scale = FMath::Lerp(P.StartScale, P.FinalScale, Interval);
	const float Trans = FMath::Lerp(P.StartTrans, P.FinalTrans, Interval);

	FTransform World = EvaluateSimulationTransform(P, T, Scale);
	if (!AirVelocity.IsNearlyZero())
	{
		const FVector BirthOrigin = P.StartParentFrame.TransformPositionNoScale(
			AcParticlePrivate::AcVecToUe(AcUtil::ParticleHookOffsetAc(Spec)));
		World.AddToTranslation(AcUtil::ParticleWindOffset(AirVelocity,
			FVector::Distance(World.GetLocation(), BirthOrigin), Spec));
	}
	const FVector ViewCenter = bCamValid ? AcUtil::ParticleViewerCenter(World, DrawPolicy.AcSortCenter,
		GetEmitterOriginUe(), CamPos, ViewSettings) : FVector::ZeroVector;
	const bool bGeyserRequested = GeyserRole && Assets.IsValid() &&
		Assets->GetRequestedEffectsRendition() == 2;
	// Remastered uses one procedural card through its smooth distance fade.
	// The source table's null terminal would otherwise erase it around 30 m.
	const int32 Level = bGeyserRequested ? INDEX_NONE : AcUtil::ParticleDegradeLevel(DrawPolicy,
		bCamValid ? FVector::Distance(CamPos, ViewCenter) * 0.01 : 0.0,
		Scale, bCamValid ? ViewSettings : FAcParticleViewSettings{});
	const uint32 SelectedGfx = Level == INDEX_NONE ? Spec.GfxId : DrawPolicy.DegradeLevels[Level].GfxId;
	const EAcParticleFacingMode Facing = Level == INDEX_NONE ? DrawPolicy.FacingMode :
		static_cast<EAcParticleFacingMode>(DrawPolicy.DegradeLevels[Level].FacingMode);
	if (Level != INDEX_NONE && !SelectedGfx) { HideInstance(Index); return; }
	const FAcParticleVisual* SelectedVisual = &Visual;
	if (SelectedGfx != Spec.GfxId)
	{
		bool bPending = false;
		SelectedVisual = Assets.IsValid() ? Assets->ResolveNativeParticleVisual(Spec.GfxId, bPending, SelectedGfx) : nullptr;
		if (!SelectedVisual) { HideInstance(Index); return; }
	}
	if (!SelectedVisual->Mesh) { HideInstance(Index); return; }
	if (bGeyserRequested && !GeyserMaterial)
	{
		GeyserMaterial = LoadObject<UMaterialInterface>(nullptr, GeyserRole == FireBurstRole ?
			TEXT("/Game/Mattekar/RuntimeContent/Effects/Fire/M_AcFireBurst.M_AcFireBurst") :
			TEXT("/Game/Mattekar/RuntimeContent/M_AcRemasteredGeyser.M_AcRemasteredGeyser"));
	}
	const bool bGeyser = bGeyserRequested && GeyserMaterial;
	if (bGeyser != bGeyserVisualActive)
	{
		SelectedGfxIds.Init(0, SelectedGfxIds.Num());
		bGeyserVisualActive = bGeyser;
	}
	FAcParticleVisual GeyserVisual;
	if (bGeyser)
	{
		GeyserVisual = *SelectedVisual;
		for (FAcParticleSurfaceMaterials& Surface : GeyserVisual.Surfaces)
		{
			Surface.FullOpacity = GeyserMaterial;
			Surface.Fading = GeyserMaterial;
		}
		SelectedVisual = &GeyserVisual;
	}
	if (!Primitives[Index])
	{
		UAcParticlePrimitive* Primitive = NewObject<UAcParticlePrimitive>(GetOwner());
		Primitives[Index] = Primitive;
		Primitive->SetupAttachment(this);
		Primitive->SetVisual(*SelectedVisual);
		SelectedGfxIds[Index] = SelectedGfx;
		Primitive->RegisterComponent();
	}
	if (SelectedGfxIds[Index] != SelectedGfx)
	{
		Primitives[Index]->SetVisual(*SelectedVisual);
		SelectedGfxIds[Index] = SelectedGfx;
	}
	// A burst puff's material fades it over its life itself (to smoke), so only the distance fade applies.
	const float LifeOpacity = bGeyser && GeyserRole == FireBurstRole ? 1.0f : FMath::Clamp(1.0f - Trans, 0.0f, 1.0f);
	Primitives[Index]->Present(World, DrawPolicy.AcSortCenter, Facing,
		bCamValid ? &CamPos : nullptr, LifeOpacity * (bGeyser ? GeyserViewOpacity : 1.0f),
		bCamValid ? &ViewCenter : nullptr);
	// Change-detected by the engine, so a steady value writes nothing; read live for tuning.
	// The quad is sized by this particle's own rolled endpoints (scale_rand / trans_rand).
	const float MeshHalfSizeM = static_cast<float>(SelectedVisual->Mesh->GetBounds().BoxExtent.GetMax()) /
		AcParticlePrivate::AcParticleMetersToCm;
	Primitives[Index]->SetCustomPrimitiveDataFloat(UAcParticlePrimitive::StackDepthDataIndex,
		AdditiveStackDepth(Spec, CVarParticleAdditiveStackOverlap.GetValueOnGameThread(),
			MeshHalfSizeM * PeakOpacityScale(P.StartScale, P.FinalScale, P.StartTrans, P.FinalTrans)));
	if (bGeyser)
	{
		// Birth seeds stay stable while the procedural wisps advect through the card.
		Primitives[Index]->SetCustomPrimitiveDataFloat(3, FMath::Frac(static_cast<float>(P.Birth * 0.61803398875)));
		// The steam's base mist, or how far through its life a burst puff is (it cools as it ages).
		Primitives[Index]->SetCustomPrimitiveDataFloat(4, GeyserRole == FireBurstRole ? Interval : GeyserRole == 2 ? 1.0f : 0.0f);
		// A dungeon vent's burst rather than a chimney's (M_AcFireBurst's BurstVent; 5 is the stack depth).
		Primitives[Index]->SetCustomPrimitiveDataFloat(6, GeyserRole == FireBurstRole && bVentBurst ? 1.0f : 0.0f);
	}
}

float UAcParticleComponent::SumLiveParticles(TFunctionRef<float(float Age)> WeightOfAge) const
{
	float Sum = 0.f;
	for (const FParticle& P : Particles)
	{
		if (P.bAlive)
		{
			Sum += WeightOfAge(P.Lifespan > 0.0 ? FMath::Min(static_cast<float>((Clock - P.Birth) / P.Lifespan), 1.f) : 1.f);
		}
	}
	return Sum;
}

void UAcParticleComponent::HideInstance(int32 Index)
{
	if (Primitives.IsValidIndex(Index) && Primitives[Index])
	{
		Primitives[Index]->HideParticle();
	}
}

const UAcParticlePrimitive* UAcParticleComponent::GetParticlePrimitive(int32 Index) const
{
	return Primitives.IsValidIndex(Index) ? Primitives[Index].Get() : nullptr;
}

bool UAcParticleComponent::GetParticleTransform(int32 Index, FTransform& OutTransform) const
{
	if (const UAcParticlePrimitive* Primitive = GetParticlePrimitive(Index))
	{
		OutTransform = Primitive->GetComponentTransform();
		return true;
	}
	return false;
}

void UAcParticleComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (!AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		for (UAcParticlePrimitive* Primitive : Primitives)
		{
			if (Primitive)
			{
				Primitive->DestroyComponent();
			}
		}
	}
	Primitives.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
