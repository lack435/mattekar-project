#include "AcCharacterSceneLights.h"

#include "AcCharacterLookDomain.h"
#include "AcCharacterSceneSpots.h"
#include "AcCharacterSceneVeil.h"
#include "AcFlameFlicker.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<float> CVarKey(TEXT("ac.CharacterScene.Key"), 1.0f,
	TEXT("Strength of the warm key light on a character scene's figure (#9476). The scene around it never takes it."));
static TAutoConsoleVariable<float> CVarFill(TEXT("ac.CharacterScene.Fill"), 1.0f,
	TEXT("Strength of the cool fill light on a character scene's figure (#9476)."));
static TAutoConsoleVariable<float> CVarRim(TEXT("ac.CharacterScene.Rim"), 1.0f,
	TEXT("Strength of the rim light behind a character scene's figure (#9476)."));

/** A figure's light ends just past it: remastered walls and props share its channels, and must not take it. */
static constexpr float SceneLightReach = 480.0f;
/** The one over the feet is aimed at the ground, so nothing past the pool takes it. */
static constexpr float GroundLightReach = 900.0f;

/** The entries of a body's palette that are its skin, in every retail heritage. */
static constexpr int32 SkinColors = 192;
/** The mean of those the lights are set for, how far another's is made up for, and the least and most of it. */
static constexpr float FairSkin = 0.2f;
static constexpr float MeteringShare = 0.35f;
static constexpr float LeastMetering = 0.6f;
static constexpr float MostMetering = 2.2f;
/** Skin paler than this gives up a share more, up close too, or its brightest part glares. */
static constexpr float PaleSkin = 0.15f;
static constexpr float PaleSkinShare = 0.45f;

/** How quickly the haze thins with height. */
static constexpr float HazeFalloff = 1000.0f;

struct FSceneLight
{
	/** Degrees round the figure from the camera's side toward the key's. */
	double Around;
	/** Centimetres from the figure's axis, over its feet, and over its feet where it aims. */
	double Distance;
	double Height;
	double AimHeight;
	float Intensity;
	float SourceRadius;
	FLinearColor Color;
	bool bShadow;
	const TAutoConsoleVariable<float>* Strength;
	/** The share of it left on a figure kept in shadow. */
	float InShadow;
	float InnerCone = 16.0f;
	float OuterCone = 28.0f;
	/** Lights the ground the figure stands on too, where it throws its shadow. */
	bool bGround = false;
	/** The fill over the whole figure: a spot colours it. */
	bool bFill = false;
};

static const FSceneLight SceneLights[] = {
	// The key: high at one side, over the whole body, falling off toward the boots.
	{38.0, 340.0, 230.0, 105.0, 560.0f, 130.0f, FLinearColor::White, true, &CVarKey, 0.02f},
	{-42.0, 380.0, 140.0, 95.0, 230.0f, 160.0f, FLinearColor::White, false, &CVarFill, 0.06f, 16.0f, 28.0f, false, true},
	// The rim, and a cooler one behind the other shoulder: dark cloth against a dark place has little else to show it.
	{-148.0, 300.0, 225.0, 125.0, 6000.0f, 30.0f, FLinearColor(1.0f, 0.86f, 0.70f), false, &CVarRim, 1.6f},
	{140.0, 300.0, 220.0, 115.0, 4500.0f, 30.0f, FLinearColor(0.72f, 0.85f, 1.0f), false, &CVarRim, 0.7f},
	// A little from low in front, for boots far from the key.
	{6.0, 320.0, 80.0, 45.0, 170.0f, 100.0f, FLinearColor(1.0f, 0.95f, 0.9f), false, &CVarFill, 0.12f, 10.0f, 26.0f},
	// A faint pool where it stands, from the key's side, so its own shadow falls on the ground.
	{35.0, 260.0, 330.0, 10.0, 500.0f, 30.0f, FLinearColor::White, true, &CVarFill, 1.0f, 4.0f, 34.0f, true},
};

void UAcCharacterSceneLights::Update(
	UWorld& World, const FVector& Feet, const FAcCharacterSceneSpot& Spot, double KeySide, float Metering, bool bShadowed,
	float ExposureScale)
{
	if (!IsValid(Rig))
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Rig = World.SpawnActor<AActor>(Params);
		if (!Rig)
		{
			return;
		}
		USceneComponent* Root = NewObject<USceneComponent>(Rig);
		Rig->SetRootComponent(Root);
		Root->RegisterComponent();
		Lights.Reset();
		Glows.Reset();
		for (const FSceneLight& Setup : SceneLights)
		{
			USpotLightComponent* Light = NewObject<USpotLightComponent>(Rig);
			Light->SetMobility(EComponentMobility::Movable);
			Light->LightingChannels.bChannel0 = Setup.bGround;
			Light->LightingChannels.bChannel1 = !Setup.bGround;
			Light->IntensityUnits = ELightUnits::Unitless;
			Light->bUseInverseSquaredFalloff = false;
			Light->LightFalloffExponent = 1.0f;
			Light->Intensity = 0.0f;
			Light->AttenuationRadius = Setup.bGround ? GroundLightReach : SceneLightReach;
			Light->InnerConeAngle = Setup.InnerCone;
			Light->OuterConeAngle = Setup.OuterCone;
			Light->SourceRadius = Setup.SourceRadius;
			Light->SetLightColor(Setup.Color);
			Light->CastShadows = Setup.bShadow;
			// The figure alone: nothing bounces into the scene, hangs in its fog or lights its smoke.
			Light->IndirectLightingIntensity = 0.0f;
			Light->VolumetricScatteringIntensity = 0.0f;
			Light->bAffectTranslucentLighting = false;
			Light->SetupAttachment(Root);
			Light->RegisterComponent();
			Lights.Add(Light);
		}
		Haze = NewObject<ULocalFogVolumeComponent>(Rig);
		Haze->SetMobility(EComponentMobility::Movable);
		Haze->SetHeightFogFalloff(HazeFalloff);
		Haze->SetupAttachment(Root);
		Haze->RegisterComponent();
	}
	/** What is left of the key and the fill as they pass the front, where they meet the figure squarely. */
	static constexpr float InPassing = 0.7f;
	const float Beside = FMath::Lerp(InPassing, 1.0f, static_cast<float>(FMath::Min(1.0, FMath::Abs(KeySide))));
	for (int32 Index = 0; Index < Lights.Num(); ++Index)
	{
		const FSceneLight& Setup = SceneLights[Index];
		// From one side to the other a light behind the figure goes round its back.
		const double Back = FMath::Abs(Setup.Around) > 90.0 ? FMath::Sign(Setup.Around) * 180.0 : 0.0;
		const double Around = Back + KeySide * (Setup.Around - Back);
		const FVector Out = FRotator(0.0, Spot.CameraYaw + 180.0 - Around, 0.0).Vector();
		const FVector Place = Feet + Out * Setup.Distance + FVector(0.0, 0.0, Setup.Height);
		const FVector Aim = Feet + FVector(0.0, 0.0, Setup.AimHeight);
		Lights[Index]->SetWorldLocationAndRotation(Place, (Aim - Place).Rotation());
		const FLinearColor Tint = Setup.bShadow ? Spot.KeyColor : Setup.bFill ? Spot.FillColor : FLinearColor::White;
		Lights[Index]->SetLightColor(Setup.Color * Tint, false);
		const float Scale = Setup.bGround ? Spot.GroundScale
			: Setup.Strength == &CVarRim ? Spot.RimScale : (Setup.bShadow ? Spot.KeyScale : Spot.FillScale) * Metering * Beside;
		const float Intensity = Setup.Intensity * Scale * (bShadowed ? Setup.InShadow : 1.0f) * ExposureScale *
			FMath::Max(0.0f, Setup.Strength->GetValueOnGameThread());
		if (!FMath::IsNearlyEqual(Lights[Index]->Intensity, Intensity, 0.001f * Intensity + 0.0001f))
		{
			Lights[Index]->SetIntensity(Intensity);
		}
	}
	while (Glows.Num() < Spot.Glows.Num())
	{
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Rig);
		Light->SetMobility(EComponentMobility::Movable);
		Light->IntensityUnits = ELightUnits::Unitless;
		Light->bUseInverseSquaredFalloff = false;
		Light->LightFalloffExponent = 2.0f;
		Light->Intensity = 0.0f;
		Light->SourceRadius = 40.0f;
		Light->VolumetricScatteringIntensity = 0.0f;
		Light->SetupAttachment(Rig->GetRootComponent());
		Light->RegisterComponent();
		Glows.Add(Light);
	}
	for (int32 Index = 0; Index < Glows.Num(); ++Index)
	{
		UPointLightComponent& Light = *Glows[Index];
		Light.SetVisibility(Spot.Glows.IsValidIndex(Index));
		if (!Spot.Glows.IsValidIndex(Index))
		{
			continue;
		}
		const FAcCharacterSceneGlow& Glow = Spot.Glows[Index];
		Light.SetWorldLocation(Feet + FRotator(0.0, Spot.CameraYaw, 0.0).RotateVector(
			FVector(Glow.Forward, Glow.Right, Glow.Height)));
		Light.SetAttenuationRadius(Glow.Reach);
		Light.SetLightColor(Glow.Color);
		const float Flicker = Glow.bFlickers
			? 1.0f + AcFlameFlicker::Strength() * AcFlameFlicker::Wave(World.GetTimeSeconds(), 0.0f) : 1.0f;
		Light.SetIntensity(Glow.Intensity * ExposureScale * Flicker);
	}
	Haze->SetVisibility(Spot.HazeDensity > 0.0f);
	if (Spot.HazeDensity > 0.0f)
	{
		Haze->SetWorldLocation(Feet + FRotator(0.0, Spot.CameraYaw, 0.0).Vector() * Spot.HazeForward);
		Haze->SetWorldScale3D(FVector(Spot.HazeReach / ULocalFogVolumeComponent::GetBaseVolumeSize()));
		// The two multiply.
		Haze->SetRadialFogExtinction(Spot.HazeDensity);
		Haze->SetHeightFogExtinction(1.0f);
	}
}

float UAcCharacterSceneLights::MeterFigure(const FAcComposedLook& Look, float CloseUp)
{
	if (Look.Body.Palettes.IsEmpty())
	{
		return 1.0f;
	}
	const AcPalette& Palette = Look.Body.Palettes[0];
	const int32 Count = FMath::Min(static_cast<int32>(Palette.num_colors), SkinColors);
	float Sum = 0.0f;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Sum += FLinearColor(FColor(Palette.colors[Index])).GetLuminance();
	}
	const float Skin = FMath::Max(Sum / FMath::Max(Count, 1), 0.001f);
	// Only part of the way: dark skin stays dark, and what it wears may be white.
	const float Metered = FMath::Clamp(FMath::Pow(FairSkin / Skin, MeteringShare), LeastMetering, MostMetering);
	// Up close the place's own face light already shows the skin as its swatch.
	return FMath::Lerp(Metered, 1.0f, CloseUp) * FMath::Pow(FMath::Min(PaleSkin / Skin, 1.0f), PaleSkinShare);
}

void UAcCharacterSceneLights::Receive(AActor& Actor, bool bCustomDepth)
{
	Actor.ForEachComponent<UPrimitiveComponent>(true, [bCustomDepth](UPrimitiveComponent* Primitive)
	{
		Primitive->SetReceivesDecals(false);
		if (static_cast<bool>(Primitive->bRenderCustomDepth) != bCustomDepth)
		{
			Primitive->SetRenderCustomDepth(bCustomDepth);
		}
		Primitive->SetTranslucentSortPriority(UAcCharacterSceneVeil::FigureSortPriority);
		if (!Primitive->LightingChannels.bChannel1 || Primitive->LightingChannels.bChannel0)
		{
			Primitive->SetLightingChannels(false, true, Primitive->LightingChannels.bChannel2);
		}
	});
}

void UAcCharacterSceneLights::SetCustomDepth(AActor& Actor, bool bEnabled)
{
	Actor.ForEachComponent<UPrimitiveComponent>(true, [bEnabled](UPrimitiveComponent* Primitive)
	{
		if (static_cast<bool>(Primitive->bRenderCustomDepth) != bEnabled)
		{
			Primitive->SetRenderCustomDepth(bEnabled);
		}
	});
}

void UAcCharacterSceneLights::Clear()
{
	if (Rig)
	{
		Rig->Destroy();
	}
	Rig = nullptr;
	Lights.Reset();
	Glows.Reset();
	Haze = nullptr;
}
