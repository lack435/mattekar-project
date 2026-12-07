#include "AcFireBurstComponent.h"

#include "AcAssetLibrary.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcBridgeReaderTypes.h"
#include "AcLightingController.h"
#include "AcRetailFlame.h"
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "Components/PointLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

// At its height a burst keeps about this many puffs alight (60 over 2.4 s, each living 2 s).
static constexpr float FullBurstPuffs = 40.f;
// The light stands in the column, a metre and a half over the vent. A burst throws a lot of fire:
// at its height it lights the roof and the ground well round the cottage.
static constexpr float LightRiseCm = 150.f;
static constexpr float PeakLumens = 12000.f;
static constexpr float RadiusCm = 2000.f;
static constexpr float SourceRadiusCm = 90.f;
// How far over and under a dungeon geyser its floor is looked for, and the gap left as it is.
static constexpr double VentFloorAboveCm = 40.;
static constexpr double VentFloorBelowCm = 250.;
static constexpr double VentSeatToleranceCm = 5.;
static constexpr double DungeonLightScale = 30.;
// How often a seated burst looks at its floor again (the magma over it may arrive after it).
static constexpr float VentReseatSeconds = 2.f;
// Per second: it flares quickly and dies back more slowly.
static constexpr float FlareRate = 8.f;
static constexpr float FadeRate = 4.f;

UAcFireBurstComponent::UAcFireBurstComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcFireBurstComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	AActor* Actor = Program.GetOwner();
	if (!IsFireGeyser(SetupId) || !Actor)
	{
		return;
	}
	if (UAcFireBurstComponent* Existing = Actor->FindComponentByClass<UAcFireBurstComponent>())
	{
		// One burst per program: a companion whose program went (a server geyser's, rebuilt for a new cell) gives way.
		if (IsValid(Existing->Source)) { return; }
		Existing->DestroyComponent();
	}
	UAcFireBurstComponent* Component = NewObject<UAcFireBurstComponent>(Actor);
	Component->Source = &Program;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

float UAcFireBurstComponent::BurstStrength() const
{
	// A sleeping program's puffs are neither drawn nor aging.
	if (Source->IsDormant()) { return 0.f; }
	// The effects domain samples the particle camera once a frame for every emitter.
	FVector Camera = FVector::ZeroVector;
	const UAcEffectsDomain* Effects = Source->Effects.Get();
	const bool bCamera = Effects && Effects->GetParticleViewCamera(Camera);
	float Alight = 0.f;
	for (const TPair<uint32, FAcStaticParticleEmitter>& Pair : Source->Emitters)
	{
		const UAcParticleComponent* Emitter = Pair.Value.Component;
		if (IsValid(Emitter) && Emitter->GeyserRole == UAcParticleComponent::FireBurstRole &&
			!(bCamera && Emitter->IsBeyondViewDistance(Camera)))
		{
			// Each puff for as long as its fire burns (AcFireBurst: a vent's burns out between .65 and .9 of its
			// life, a chimney's from .55), not while it only lives on as smoke or shimmer.
			const float BurnsOutFrom = Emitter->bVentBurst ? .65f : .55f;
			Alight += Emitter->SumLiveParticles([BurnsOutFrom](float Age)
			{
				return 1.f - FMath::SmoothStep(BurnsOutFrom, .9f, Age);
			});
		}
	}
	return FMath::Min(Alight / FullBurstPuffs, 1.f);
}

void UAcFireBurstComponent::UpdateLight(float Strength)
{
	if (!Light && Strength > 0.f)
	{
		Light = NewObject<UPointLightComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Light);
		Light->SetupAttachment(Source);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetLightColor(FLinearColor(1.f, .3f, .08f));
		Light->SetIntensityUnits(ELightUnits::Lumens);
		Light->SetAttenuationRadius(RadiusCm);
		Light->SetSourceRadius(SourceRadiusCm);
		Light->bAffectTranslucentLighting = false;
		Light->SetRelativeLocation(FVector(0, 0, LightRiseCm));
		Light->RegisterComponent();
	}
	if (!Light) { return; }
	// Down to nothing, not to a threshold: a dungeon's strong light shows any cut-off.
	Light->SetVisibility(Strength > 0.f);
	// A dungeon is lit for its far darker exposure: there a vent's burst burns this much brighter, or the rock
	// round it would not react (as the dungeon's other fires, UAcFireplaceFireComponent's OwnFireDungeonScale).
	const double Scale = FloorDropCm && UAcLightingController::IsPlayerInDungeon() ? DungeonLightScale : 1.;
	Light->SetIntensity(static_cast<float>(Scale * PeakLumens * Strength * AcAuthoredProp::Flicker(GetWorld()->GetTimeSeconds())));
}

void UAcFireBurstComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source))
	{
		DestroyComponent();
		return;
	}
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	const bool bRemastered = Assets && Assets->GetRequestedEffectsRendition() == 2;
	UpdateSeat(bRemastered, DeltaTime);
	const float Target = bRemastered && Source->IsCellEligible() ? BurstStrength() : 0.f;
	if (Target == 0.f && Glow == 0.f) { return; }
	Glow += (Target - Glow) * FMath::Min(1.f, DeltaTime * (Target > Glow ? FlareRate : FadeRate));
	if (Glow < .0002f) { Glow = 0.f; }
	UpdateLight(Glow);
}

const FName UAcFireBurstComponent::MagmaFloorTag(TEXT("MattekarMagmaFloor"));
const FName UAcFireBurstComponent::ServerGeyserProgramTag(TEXT("MattekarServerGeyserProgram"));

void UAcFireBurstComponent::ReconcileMirror(AActor& Actor, const AcObject& Object, bool bResting, UAcEffectsDomain* Effects,
	const UAcAssetLibrary* Assets)
{
	const bool bWanted = Effects && bResting && IsFireGeyser(Object.setup_id) && !(Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) &&
		!(Object.flags & AC_OBJ_NODRAW) && Assets && Assets->GetRequestedEffectsRendition() == 2;
	UAcStaticParticleComponent* Program = nullptr;
	TInlineComponentArray<UAcStaticParticleComponent*> Programs(&Actor);
	for (UAcStaticParticleComponent* Candidate : Programs)
	{
		if (Candidate->ComponentHasTag(ServerGeyserProgramTag)) { Program = Candidate; }
	}
	// A program for another setup or cell (the object changed or moved) is built again.
	if (Program && (!bWanted || Program->GetSetupId() != Object.setup_id || Program->ParentCellId != Object.cell_id))
	{
		AcRetailFlame::SetPresenting(*Program, false);
		Program->DestroyComponent();
		Program = nullptr;
	}
	if (!bWanted || Program) { return; }
	Program = Effects->AttachStaticParticleProgram(&Actor, Object.setup_id, Object.cell_id);
	if (!Program) { return; }
	Program->ComponentTags.AddUnique(ServerGeyserProgramTag);
	// The burst draws in its program's emitters now: the client's own rows for the same script give way.
	AcRetailFlame::SetPresenting(*Program, true);
}

void UAcFireBurstComponent::TagMagmaFloor(UStaticMeshComponent& Mesh, uint32 SetupId)
{
	if (SetupId == MagmaFloorSetup) { Mesh.ComponentTags.AddUnique(MagmaFloorTag); }
}

bool UAcFireBurstComponent::FindVentFloor(const UWorld& World, uint32 CellId, const FVector& Point, double& OutFloorZ)
{
	if ((CellId & 0xFFFF) < 0x100) { return false; }
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	// A dungeon's: a building's cell (the C68C cottage's oven) keeps its burst where retail set it.
	bool bSeenOutside = true;
	if (!Streamer || !Streamer->TryGetCellSeenOutside(CellId, bSeenOutside) || bSeenOutside) { return false; }
	AActor* Shell = Streamer->FindEnvCellShellActor(CellId);
	if (!Shell) { return false; }
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(AcVentFloor), true);
	const FVector Start = Point + FVector(0, 0, VentFloorAboveCm);
	const FVector End = Point - FVector(0, 0, VentFloorBelowCm);
	TOptional<double> Floor;
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Shell);
	for (UStaticMeshComponent* Mesh : Meshes)
	{
		FHitResult Hit;
		if (Mesh->LineTraceComponent(Hit, Start, End, Query) && Hit.ImpactNormal.Z > .7 &&
			(!Floor || Hit.ImpactPoint.Z > *Floor))
		{
			Floor = Hit.ImpactPoint.Z;
		}
	}
	if (!Floor) { return false; }
	// The game lays a sheet of magma over some of these floors (a server object, "Mag-Ma!", no collision): the
	// vent opens through its surface.
	for (TActorIterator<AStaticMeshActor> It(const_cast<UWorld*>(&World)); It; ++It)
	{
		const UStaticMeshComponent* Mesh = It->GetStaticMeshComponent();
		if (!Mesh || !Mesh->ComponentHasTag(MagmaFloorTag) || !Mesh->IsVisible()) { continue; }
		const FBox Box = Mesh->Bounds.GetBox();
		if (Point.X >= Box.Min.X && Point.X <= Box.Max.X && Point.Y >= Box.Min.Y && Point.Y <= Box.Max.Y &&
			Box.Max.Z > *Floor && Box.Max.Z < Start.Z)
		{
			Floor = Box.Max.Z;
		}
	}
	OutFloorZ = *Floor;
	return true;
}

void UAcFireBurstComponent::UpdateSeat(bool bRemastered, float DeltaTime)
{
	// The shell may build after the program, and the magma over it arrive later still: look again now and then.
	if ((SeatSearchCooldown -= DeltaTime) <= 0.f)
	{
		SeatSearchCooldown = FloorDropCm ? VentReseatSeconds : 1.f;
		double FloorZ = 0.;
		const FVector At = RetailLocation ? Source->GetAttachParent()->GetComponentTransform().TransformPosition(*RetailLocation) :
			Source->GetComponentLocation();
		if (FindVentFloor(*GetWorld(), Source->ParentCellId, At, FloorZ))
		{
			const double Drop = FMath::Max(0., At.Z - FloorZ);
			// A changed floor seats the burst again.
			if (RetailLocation && (!FloorDropCm || FMath::Abs(*FloorDropCm - Drop) > 1.))
			{
				Source->SetRelativeLocation(*RetailLocation);
				RetailLocation.Reset();
			}
			FloorDropCm = Drop;
		}
	}
	const bool bSeat = bRemastered && FloorDropCm && *FloorDropCm > VentSeatToleranceCm;
	if (bSeat && !RetailLocation)
	{
		RetailLocation = Source->GetRelativeLocation();
		Source->SetWorldLocation(Source->GetComponentLocation() - FVector(0, 0, *FloorDropCm));
	}
	else if (!bSeat && RetailLocation)
	{
		Source->SetRelativeLocation(*RetailLocation);
		RetailLocation.Reset();
	}
}

void UAcFireBurstComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (RetailLocation && IsValid(Source)) { Source->SetRelativeLocation(*RetailLocation); }
	RetailLocation.Reset();
	if (IsValid(Light)) { Light->DestroyComponent(); }
	Light = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
