// Issue #1581 wading: the airborne part of the wake. The churn, rings and foam the body leaves ON
// the water are shaded into the dedicated surface by UAcWaterDomain (AcWaterWake.ush), so they
// can never drift off it; this owns only the spray thrown up off the bow, which is in the air
// and so does not have to agree with the swell, and hands submerged footfalls over to the wake.

#include "AcEffectsDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcEnvironmentSpatialService.h"
#include "AcWaterDomain.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

namespace
{
	const FName WakeSprayRateParameter(TEXT("User.WakeSprayRate"));
	const FName ContactTintParameter(TEXT("User.ContactTint"));
	const FName ContactWindParameter(TEXT("User.ContactWind"));
	// Past this the planted foot is well under the surface, so its splash would be underwater.
	constexpr float FootfallSubmergedDepthCm = 30.0f;
	// Spray droplets per second at full churn and waist depth.
	constexpr float WakeSprayRateMax = 22.0f;
	const FLinearColor WakeSprayTint(0.74f, 0.80f, 0.86f, 1.0f);
}

bool UAcEffectsDomain::ResolveWadingDepthCm(const FAcEnvironmentSpatialSampleV1& Spatial,
	float FootAbsoluteZ, float& OutDepthCm)
{
	OutDepthCm = 0.0f;
	if (!Spatial.bValid || !Spatial.bWaterSurfaceValid ||
		!FMath::IsFinite(Spatial.WaterSurfaceAbsoluteCm) || !FMath::IsFinite(FootAbsoluteZ))
	{
		return false;
	}
	OutDepthCm = Spatial.WaterSurfaceAbsoluteCm - FootAbsoluteZ;
	return true;
}

bool UAcEffectsDomain::WadingOwnsFootfall(EAcEnvironmentalContactParticleClassV1 Class,
	float DepthCm)
{
	return Class == EAcEnvironmentalContactParticleClassV1::Water &&
		FMath::IsFinite(DepthCm) && DepthCm >= FootfallSubmergedDepthCm;
}

bool UAcEffectsDomain::IsWadingWakeDrawn() const
{
	return Water && Water->GetPlayerWadingWake().IsWading();
}

bool UAcEffectsDomain::EnsureWadingSprayComponent()
{
	if (!EnsureEnvironmentalContactParticlePool() || !EnvironmentalContactPoolActor ||
		!WadingSpraySystem)
	{
		return false;
	}
	if (WadingSprayComponent && WadingSprayComponent->GetOwner() == EnvironmentalContactPoolActor)
	{
		return true;
	}
	USceneComponent* Root = EnvironmentalContactPoolActor->GetRootComponent();
	if (!Root)
	{
		return false;
	}
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(
		EnvironmentalContactPoolActor, TEXT("AcWadingSpray"));
	Component->SetupAttachment(Root);
	Component->SetAutoActivate(false);
	Component->SetAutoDestroy(false);
	// Moved to the player's wake by the frame pump, after the tick groups: tick last so the spray is
	// thrown from this frame's wake, not the last one's (#3400).
	Component->SetTickBehavior(ENiagaraTickBehavior::ForceTickLast);
	Component->RegisterComponent();
	Component->SetAsset(WadingSpraySystem);
	WadingSprayComponent = Component;
	return true;
}

void UAcEffectsDomain::StopWadingSpray()
{
	if (WadingSprayComponent)
	{
		WadingSprayComponent->DeactivateImmediate();
	}
	EnvironmentalContactParticleStats.bWadingSprayActive = false;
}

void UAcEffectsDomain::UpdateWadingSpray(bool bReducedMotion)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const FAcWaterWadingWakeV1* Wake = Water ? &Water->GetPlayerWadingWake() : nullptr;
	const float Rate = Wake ? WakeSprayRateMax * Wake->GetIntensity() * Wake->GetDepth01() : 0.0f;
	if (!World || !Wake || bReducedMotion || !EnvironmentalContactParticleStats.bDemandActive ||
		Rate <= 0.0f)
	{
		if (WadingSprayComponent && WadingSprayComponent->IsActive())
		{
			// Let the droplets already thrown finish their arc.
			WadingSprayComponent->Deactivate();
		}
		EnvironmentalContactParticleStats.bWadingSprayActive = false;
		return;
	}
	if (!EnsureWadingSprayComponent())
	{
		return;
	}
	const FVector2D Heading = Wake->GetHeading();
	WadingSprayComponent->SetWorldLocationAndRotation(
		Wake->GetSurfaceAbsoluteCm() - FVector(World->OriginLocation),
		FRotator(0.0f, FMath::RadiansToDegrees(FMath::Atan2(Heading.Y, Heading.X)), 0.0f));
	WadingSprayComponent->SetVariableFloat(WakeSprayRateParameter, Rate);
	WadingSprayComponent->SetVariableLinearColor(ContactTintParameter, WakeSprayTint);
	WadingSprayComponent->SetVariableVec3(ContactWindParameter, FVector::ZeroVector);
	if (!WadingSprayComponent->IsActive())
	{
		WadingSprayComponent->Activate(true);
	}
	EnvironmentalContactParticleStats.bWadingSprayActive = true;
}
