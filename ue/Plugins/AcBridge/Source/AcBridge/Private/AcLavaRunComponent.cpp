#include "AcLavaRunComponent.h"

#include "AcAssetLibrary.h"
#include "AcAuthoredPropPolicy.h"
#include "AcGlowSphere.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcFrameMath.h"

static constexpr uint32 RunFireSetup = 0x02000485;
// The run, landblock-local AC metres: its middle and reach (its 28 fires stand within 3 m of it), and
// its top fire, by the vent, which lays the flow (the next fire down stands 18 cm from it).
static constexpr uint32 RunLandblock = 0x1554;
static constexpr double RunX = 8., RunY = 80.;
static constexpr double RunReachCm = 450.;
static constexpr double TopFireX = 9.98, TopFireY = 82.05;
static constexpr double TopFireReachCm = 9.;
// The flow's frame: its origin on the gully floor at the lowest fire's foot, unrotated.
static constexpr double FrameX = 6., FrameY = 78., FrameZ = 111.;

// Two broad lights over the flow, each standing 3 m out from the slope so neither burns a hot spot
// into the gully: a strong one over the molten cascade below the vent and a softer one over the crust.
struct FRunLight
{
	FVector OffsetCm{FVector::ZeroVector};
	float Lumens = 0.f;
	float RadiusCm = 0.f;
};
static const FRunLight RunLights[] = {
	{FVector(138, -138, 860), 120000.f, 2600.f},
	{FVector(-212, 212, 100), 50000.f, 2000.f},
};
static constexpr float RunLightSourceRadiusCm = 150.f;
static const FLinearColor RunLightColor(1.f, .32f, .07f);

// Glowing air over the cascade: additive glow spheres (AcGlowSphere, as the glow card stand-ins
// use) along the gully a metre or two over the lava, largest and hottest below the vent. Each drifts
// a little on its own clock. Offsets in the flow's frame (cm).
struct FRunGlow
{
	FVector OffsetCm{FVector::ZeroVector};
	float RadiusCm = 0.f;
	float Strength = 0.f;
};
static const FRunGlow RunGlows[] = {
	{FVector(330, -330, 860), 380.f, .05f},
	{FVector(130, -130, 470), 340.f, .04f},
	{FVector(-90, 90, 60), 300.f, .025f},
};
static const FLinearColor RunGlowColor(1.f, .28f, .05f);

static FVector RunPointUe(const UWorld& World, double X, double Y, double Z)
{
	return AcUtil::AcWorldToUe(FVector(((RunLandblock >> 8) & 0xFF) * AcUtil::AcLandblockMeters + X,
		(RunLandblock & 0xFF) * AcUtil::AcLandblockMeters + Y, Z), &World);
}

bool UAcLavaRunComponent::IsRunFire(const UAcStaticParticleComponent& Program)
{
	const UWorld* World = Program.GetWorld();
	if (!World || Program.GetSetupId() != RunFireSetup || (Program.ParentCellId & 0xFFFF) >= 0x100 ||
		(Program.ParentCellId >> 16) != RunLandblock)
	{
		return false;
	}
	return FVector::DistSquared2D(Program.GetComponentLocation(), RunPointUe(*World, RunX, RunY, 0.)) <
		RunReachCm * RunReachCm;
}

UAcLavaRunComponent::UAcLavaRunComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.1f;
}

FSoftObjectPath UAcLavaRunComponent::FlowMeshPath()
{
	return FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_lava_run.SM_lava_run"));
}

void UAcLavaRunComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	AActor* Actor = Program.GetOwner();
	// Only an outdoor fire on the run's landblock can be one; where it stands is checked once it ticks.
	if (SetupId != RunFireSetup || !Actor || (Program.ParentCellId & 0xFFFF) >= 0x100 ||
		(Program.ParentCellId >> 16) != RunLandblock || Actor->FindComponentByClass<UAcLavaRunComponent>())
	{
		return;
	}
	UAcLavaRunComponent* Component = NewObject<UAcLavaRunComponent>(Actor);
	Component->Source = &Program;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

bool UAcLavaRunComponent::IsFlowShown() const
{
	return IsValid(Flow) && Flow->IsVisible();
}

void UAcLavaRunComponent::UpdateFlow(bool bShown)
{
	if (bShown && !Flow)
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(FlowMeshPath().TryLoad());
		if (!Mesh) { return; }
		const FVector Origin = RunPointUe(*GetWorld(), FrameX, FrameY, FrameZ);
		Flow = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Flow);
		Flow->SetupAttachment(Source);
		Flow->SetMobility(EComponentMobility::Movable);
		Flow->SetStaticMesh(Mesh);
		Flow->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Flow->SetCanEverAffectNavigation(false);
		Flow->SetCastShadow(false);
		Flow->RegisterComponent();
		// Placed once in the world as it stands: an origin rebase shifts it with the rest.
		Flow->SetWorldLocationAndRotation(Origin, FRotator::ZeroRotator);
		for (const FRunLight& Spec : RunLights)
		{
			UPointLightComponent* Light = NewObject<UPointLightComponent>(GetOwner());
			GetOwner()->AddInstanceComponent(Light);
			Light->SetupAttachment(Flow);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetIntensityUnits(ELightUnits::Lumens);
			Light->SetLightColor(RunLightColor);
			Light->SetAttenuationRadius(Spec.RadiusCm);
			Light->SetSourceRadius(RunLightSourceRadiusCm);
			Light->SetCastShadows(false);
			Light->bAffectTranslucentLighting = false;
			Light->SetRelativeLocation(Spec.OffsetCm);
			Light->RegisterComponent();
			Lights.Add(Light);
		}
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(RunGlows); ++Index)
		{
			const FRunGlow& Spec = RunGlows[Index];
			UStaticMeshComponent* Glow = AcGlowSphere::Create(*GetOwner(), *Flow);
			if (!Glow) { break; }
			Glow->SetRelativeLocation(Spec.OffsetCm);
			AcGlowSphere::SetShape(*Glow, Spec.RadiusCm, RunGlowColor * Spec.Strength, Index * 3.7f);
			Glow->RegisterComponent();
			Glows.Add(Glow);
		}
	}
	if (!Flow) { return; }
	Flow->SetVisibility(bShown);
	const double Now = GetWorld()->GetTimeSeconds();
	for (UStaticMeshComponent* Glow : Glows)
	{
		if (!IsValid(Glow)) { continue; }
		Glow->SetVisibility(bShown);
		// The air's noise runs on the clock it is handed.
		AcGlowSphere::SetDrift(*Glow, Now * 2.5);
	}
	for (int32 Index = 0; Index < Lights.Num(); ++Index)
	{
		if (UPointLightComponent* Light = Lights[Index]; IsValid(Light))
		{
			Light->SetVisibility(bShown);
			// The lava's light breathes slowly, each light on its own clock.
			const float Breath = .9f + .1f * static_cast<float>(AcAuthoredProp::Flicker(Now * .35 + Index * 7.));
			Light->SetIntensity(RunLights[Index].Lumens * Breath);
		}
	}
}

void UAcLavaRunComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source))
	{
		DestroyComponent();
		return;
	}
	if (!bChecked)
	{
		bChecked = true;
		if (!IsRunFire(*Source))
		{
			DestroyComponent();
			return;
		}
		bHost = FVector::DistSquared2D(Source->GetComponentLocation(),
			RunPointUe(*GetWorld(), TopFireX, TopFireY, 0.)) < TopFireReachCm * TopFireReachCm;
	}
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	const bool bEnabled = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2 &&
		Assets->GetRequestedEffectsRendition() == 2 && Source->IsCellEligible();
	bool bShown = false;
	if (bHost)
	{
		UpdateFlow(bEnabled);
		bShown = IsFlowShown();
	}
	else
	{
		if (!Host.IsValid() && (SearchCooldown -= DeltaTime) <= 0.f)
		{
			SearchCooldown = 2.f;
			for (TObjectIterator<UAcLavaRunComponent> It; It; ++It)
			{
				if (It->bHost && It->GetWorld() == GetWorld()) { Host = *It; break; }
			}
		}
		bShown = bEnabled && Host.IsValid() && Host->IsFlowShown();
	}
	// The sprites give way only while the flow shows.
	for (const auto& Pair : Source->Emitters)
	{
		if (IsValid(Pair.Value.Component)) { Pair.Value.Component->SetPresentationReplaced(bShown); }
	}
}

void UAcLavaRunComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (UPointLightComponent* Light : Lights)
	{
		if (IsValid(Light)) { Light->DestroyComponent(); }
	}
	for (UStaticMeshComponent* Glow : Glows)
	{
		if (IsValid(Glow)) { Glow->DestroyComponent(); }
	}
	Glows.Reset();
	if (IsValid(Flow)) { Flow->DestroyComponent(); }
	Lights.Reset();
	Flow = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
