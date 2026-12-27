// Player-relative precipitation, rain-impact landings, and shelter/roof-height occlusion.
// UAcWeatherDomain is declared once in the public header and implemented across several
// translation units; this file carries the precipitation / rain-impact / shelter-and-roof
// pipeline. Pure code motion split out of AcWeatherDomain.cpp -- behavior is unchanged.

#include "AcWeatherDomain.h"
#include "AcSnowWeather.ush"
#include "Util/AcClimateSettle.h"
#include "Util/AcClimateWeather.h"
#include "Util/AcFrameMath.h"

#include "AcWeatherDomainInternal.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneDomain.h"
#include "AcCinematicCameraDomain.h"
#include "AcFrameContext.h"
#include "AcBridgeLog.h"
#include "AcLightingController.h"
#include "AcScreenshot.h"
#include "AcSeasonDomain.h"
#include "AcWeatherUserSettings.h"
#include "MattekarSettingsSubsystem.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "Util/AcWeatherMath.h"
#include "Util/AcRainMath.h"
#include "Util/AcRainGustMath.h"
#include "Util/AcRainOcclusionMath.h"
#include "Util/AcSurfaceMath.h"
#include "Util/AcWeatherVolumeMath.h"
#include "ac_bridge_protocol.h"

#include "Camera/CameraActor.h"
#include "Components/AudioComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/CollisionProfile.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Sound/SoundWaveProcedural.h"

namespace
{
	// Roof-depth capture footprint. Resolution/extent are scaled together so the texel size
	// stays 50 uu (0.5 m); the larger extent keeps per-particle occlusion covering the
	// enlarged precipitation field, and the wider recenter distance is coordinated with the
	// precipitation anchor recenter so the two systems relocate together rather than thrash.
	constexpr float RoofMaskRecenterDistance = 1000.0f;
	// Travel before a live field recenters. The step staggers the tiers; both the base and
	// the outer tier (base + 2*step = 1200 uu) stay inside the smallest box half-extent
	// (rain, 2600/2 = 1300 uu) so the live field always covers the player before its
	// retiring twin has faded out.
	constexpr float PrecipitationAnchorRecenterDistance = 1000.0f;
	constexpr float PrecipitationAnchorRecenterStep = 100.0f;
	// Duration of the opacity cross-fade when a layer relocates to a fresh anchor. The
	// retiring slot fades out while the warmed (born-full) new slot fades in over the same
	// window, so total density stays constant and the relocation reads as no change.
	constexpr float PrecipitationCrossfadeSeconds = 1.0f;
	// Keep in sync with the EmissiveBoost default in AcWeatherNiagaraGeneratorLibrary.cpp
	// (BuildWeatherMaterial): the sprites' authored constant-screen-brightness level.
	constexpr float PrecipEmissiveBoostAuthored = 1.7f;
	// Night precipitation dimming (weather checklist / s5 storm pass). The sprites are unlit
	// EXPOSURE-INVARIANT emissive -- constant on-screen brightness by design (a daylight
	// legibility fix) -- so against the remaster's dark night anchor they glare as pure white
	// streaks. Scale their emissive by the published night blend. The narrow exposure
	// profile needs a 0.25 night floor; the old broad discs used 0.08. 1 = day-constant.
	TAutoConsoleVariable<float> CVarPrecipNightEmissive(
		TEXT("ac.weather.PrecipNightEmissive"), 0.25f,
		TEXT("Precipitation sprite emissive at the authored-night anchor, as a fraction of\n")
		TEXT("the day value (blended by the day/night blend). 0.25 default keeps night rain\n")
		TEXT("readable, not glaring; 1 = the constant-screen-brightness day look."));
	constexpr int32 MaxRainImpactEventsV1 = 128;
	constexpr float RainImpactRingSeconds = 0.6f;
	constexpr float RainImpactPublishRate = 36.0f;
	constexpr float RainImpactRecenterDistance = 700.0f;
	constexpr float RainImpactAnchorGrid = 1000.0f;
	constexpr float RainImpactFieldHalfExtent = 1000.0f;

	TAutoConsoleVariable<int32> CVarForcePrecipitation(TEXT("ac.weather.ForcePrecipitation"), -1,
		TEXT("Force the VISIBLE precipitation field for testing "
			"(-1 = authored, 0 = none, 1 = rain, 2 = snow, 3 = dust, 4 = ash). This drives sprites "
			"only; the global snow-accumulation driver keys off the world snow-climate, so forcing "
			"snow in a warm region shows falling snow without accumulating it. Use "
			"ac.weather.surface.ForceSnow (rate) with ac.weather.surface.ForceSnowClimate (gate) to "
			"force accumulation anywhere."));
	TAutoConsoleVariable<float> CVarForceIntensity(TEXT("ac.weather.ForceIntensity"), -1.0f,
		TEXT("Force precipitation intensity for testing (-1 = authored, otherwise 0..1)."));
	TAutoConsoleVariable<int32> CVarDebugShelter(TEXT("ac.weather.DebugShelter"), 0,
		TEXT("Draw shelter rays and log coverage/exposure (0 = off, 1 = on)."));
}

/** Half the snow field's width, with what wind and flutter carry a flake past it. */
static constexpr double SnowFieldReachCm = 2600.0;

/** The snow material's ClimateFamily: AcClimateParticleOpacity's crystals, or a character scene's soft specks. */
static constexpr float SnowCrystals = 3.0f;
static constexpr float SnowSpecks = 4.0f;
/** Specks far behind a figure are small: this many times the flakes make the same light snowfall felt. */
static constexpr float SceneSnowCrowding = 2.0f;

void AcWeatherDomainInternal::StartPrecipitationLayer(UNiagaraComponent& Layer, const FVector& Anchor)
{
	// A stopped lightweight emitter keeps its spawns, and the next activation adds its own beside them: every
	// teleport thickened the snow, rain and ash until the engine's eight were full (#9502). A new instance starts
	// with none.
	Layer.DestroyInstance();
	Layer.SetWorldLocation(Anchor);
	Layer.SetWorldRotation(FRotator::ZeroRotator);
	Layer.SetWorldScale3D(FVector::OneVector);
	Layer.Activate(true);
}

bool AcWeatherDomainInternal::TraceRainDropLanding(const UWorld& World, const FVector& SpawnStart,
	const FVector& DropVelocity, float AnchorZ, float TraceDepth, const FCollisionQueryParams& WorldQuery,
	FAcWeatherCanopies& Canopies, const FCollisionQueryParams& CanopyQuery,
	FVector& OutLanding, float& OutFallSeconds)
{
	if (DropVelocity.Z >= -KINDA_SMALL_NUMBER)
	{
		return false;
	}
	const double VerticalSpeed = -DropVelocity.Z;
	const double SkyZ = FMath::Max(static_cast<double>(AnchorZ + RoofCaptureHeight), SpawnStart.Z);
	const double SkySeconds = (SkyZ - SpawnStart.Z) / VerticalSpeed;
	// Start the single WeatherBlocker trace at sky height upwind along the drop's trajectory so
	// ceilings and domes taller than RainImpactSpawnHeight (e.g. Sanamar's Royal Hall, #9894)
	// intercept the drop before it can spawn inside the room.
	const FVector SkyStart = SpawnStart - DropVelocity * SkySeconds;
	const double BottomZ = static_cast<double>(AnchorZ - TraceDepth);
	const double TraceSeconds = SpawnStart.Z > BottomZ ? (SpawnStart.Z - BottomZ) / VerticalSpeed : 0.0;
	const FVector TraceEnd = SpawnStart + DropVelocity * TraceSeconds;

	FHitResult Hit;
	bool bLands = World.LineTraceSingleByChannel(Hit, SkyStart, TraceEnd, ECC_GameTraceChannel1, WorldQuery);
	if (bLands && (Hit.bStartPenetrating || Hit.ImpactPoint.Z >= SpawnStart.Z))
	{
		return false;
	}

	const double CanopyTopZ = FMath::Max(static_cast<double>(AnchorZ + RainDropCanopyHeight), SpawnStart.Z);
	const double CanopySeconds = (CanopyTopZ - SpawnStart.Z) / VerticalSpeed;
	const FVector CanopyStart = SpawnStart - DropVelocity * CanopySeconds;
	const FBox CanopyPath(CanopyStart.ComponentMin(TraceEnd), CanopyStart.ComponentMax(TraceEnd));
	if (!Canopies.HoldsFootprint(CanopyPath))
	{
		// Widen past this path too, so the next drifted drops do not each gather again.
		const FBox Footprint = CanopyPath.ExpandBy(FVector(1000.0, 1000.0, 0.0));
		FBox Wider = Canopies.GetRegion();
		Wider = Wider.IsValid
			? FBox(FVector(FMath::Min(Wider.Min.X, Footprint.Min.X), FMath::Min(Wider.Min.Y, Footprint.Min.Y),
					FMath::Min(Wider.Min.Z, Footprint.Min.Z)),
				FVector(FMath::Max(Wider.Max.X, Footprint.Max.X), FMath::Max(Wider.Max.Y, Footprint.Max.Y),
					FMath::Max(Wider.Max.Z, Footprint.Max.Z)))
			: Footprint;
		Canopies.Gather(World, Wider, CanopyQuery);
	}
	double CanopyFraction = 1.0;
	if (Canopies.Intersect(CanopyStart, TraceEnd, CanopyFraction))
	{
		const FVector CanopyHit = FMath::Lerp(CanopyStart, TraceEnd, CanopyFraction);
		// Along a downward trajectory, a higher Z is strictly earlier in flight.
		if (!bLands || CanopyHit.Z > Hit.ImpactPoint.Z)
		{
			bLands = true;
			Hit.ImpactPoint = CanopyHit;
		}
	}
	if (!bLands)
	{
		return false;
	}
	const float FallSeconds = AcRainMath::FallSeconds(SpawnStart.Z, Hit.ImpactPoint.Z);
	if (FallSeconds <= 0.0f)
	{
		return false;
	}
	OutLanding = Hit.ImpactPoint;
	OutFallSeconds = FallSeconds;
	return true;
}

void UAcWeatherDomain::ResetPrecipitationField(float RestartDelaySeconds)
{
	// Teleport / world-origin rebase: hard-clear both slots at once so the old field never
	// drags across the view, rather than letting particles finish (that graceful path is only
	// for in-place travel recycles).
	for (int32 Index = 0; Index < PrecipitationComponents.Num(); ++Index)
	{
		if (UNiagaraComponent* Component = PrecipitationComponents[Index])
		{
			Component->DeactivateImmediate();
		}
		if (PrecipitationComponentsB.IsValidIndex(Index))
		{
			if (UNiagaraComponent* Component = PrecipitationComponentsB[Index])
			{
				Component->DeactivateImmediate();
			}
		}
		if (PrecipitationAnchorValid.IsValidIndex(Index))
		{
			PrecipitationAnchorValid[Index] = 0;
		}
		if (PrecipitationLiveSlot.IsValidIndex(Index))
		{
			PrecipitationLiveSlot[Index] = 0;
		}
	}
	PrecipitationRestartDelay = FMath::Max(PrecipitationRestartDelay, RestartDelaySeconds);
}

void UAcWeatherDomain::ResetRainImpacts()
{
	const bool bHadValidEpoch = bRainImpactFamilyActive || !RainImpactFrame.Events.IsEmpty();
	for (UNiagaraComponent* Drop : RainDropComponents)
	{
		if (Drop && Drop->IsActive()) { Drop->DeactivateImmediate(); }
	}
	RainImpactFrame.Events.Reset();
	if (bHadValidEpoch)
	{
		++RainImpactFrame.ImpactEpoch;
		if (RainImpactFrame.ImpactEpoch == 0)
		{
			UE_LOG(LogAcWeather, Fatal, TEXT("rain impact epoch exhausted"));
		}
	}
	RainImpactFrame.WeatherImpactGenerationV1 = RainImpactFrame.ImpactEpoch;
	RainImpactFrame.OldestImpactId = 0;
	RainImpactFrame.NewestImpactId = 0;
	RainImpactFrame.OverflowDropCount = 0;
	RainImpactFrame.bDiscontinuity = bHadValidEpoch;
	NextRainImpactId = 1;
	bRainImpactFamilyActive = false;
	RainDropActive.Init(0, RainDropComponents.Num());
	RainDropSpawnBudget = 0.0f;
	bHaveRainImpactAnchor = false;
}

void UAcWeatherDomain::SuppressRainImpactSpawning()
{
	for (UNiagaraComponent* Drop : RainDropComponents)
	{
		if (Drop && Drop->IsActive()) { Drop->DeactivateImmediate(); }
	}
	RainDropActive.Init(0, RainDropComponents.Num());
	RainDropSpawnBudget = 0.0f;
	bHaveRainImpactAnchor = false;
}

void UAcWeatherDomain::UpdateRainImpacts(const FAcFrameContextV2& Ctx, float RainIntensity, float Dt)
{
	RainImpactFrame.SourceFrameIndex = Ctx.PresentationFrame().SourceFrameIndex;
	RainImpactFrame.bDiscontinuity = false;
	if (CurrentPrecipitation != EAcEnvironmentPrecipitationFamilyV1::Rain)
	{
		if (bRainImpactFamilyActive) { ResetRainImpacts(); }
		return;
	}
	if (!bRainImpactFamilyActive)
	{
		// Entering Rain starts a fresh identity epoch even when the preceding epoch was empty.
		++RainImpactFrame.ImpactEpoch;
		if (RainImpactFrame.ImpactEpoch == 0)
		{
			UE_LOG(LogAcWeather, Fatal, TEXT("rain impact epoch exhausted"));
		}
		RainImpactFrame.WeatherImpactGenerationV1 = RainImpactFrame.ImpactEpoch;
		RainImpactFrame.Events.Reset();
		RainImpactFrame.OldestImpactId = 0;
		RainImpactFrame.NewestImpactId = 0;
		RainImpactFrame.OverflowDropCount = 0;
		RainImpactFrame.bDiscontinuity = true;
		NextRainImpactId = 1;
		bRainImpactFamilyActive = true;
	}

	const double Now = static_cast<double>(WeatherClock);
	RainImpactFrame.Events.RemoveAll([Now](const FAcRainImpactEventV1& Impact)
	{
		return Now >= Impact.ExpireWeatherSeconds + 2.0;
	});
	RainImpactFrame.OldestImpactId = RainImpactFrame.Events.IsEmpty()
		? 0 : RainImpactFrame.Events[0].ImpactId;
	RainImpactFrame.NewestImpactId = RainImpactFrame.Events.IsEmpty()
		? 0 : RainImpactFrame.Events.Last().ImpactId;
	if (RainIntensity <= 0.01f || !Ctx.World ||
		!Ctx.PresentationFrame().bHavePlayerPose || RainDropComponents.IsEmpty())
	{
		// Indoor/pose/intensity suppression stops new landings but retains the canonical queue,
		// clock, and epoch. Returning cannot replay or renumber an existing event.
		SuppressRainImpactSpawning();
		return;
	}
	const FIntVector Origin = Ctx.World->OriginLocation;
	for (int32 Index = 0; Index < RainDropComponents.Num(); ++Index)
	{
		if (!RainDropActive.IsValidIndex(Index) || RainDropActive[Index] == 0 ||
			Now < RainDropLandingTimes[Index])
		{
			continue;
		}
		RainDropActive[Index] = 0;
		if (RainDropComponents[Index]) { RainDropComponents[Index]->DeactivateImmediate(); }
		if (RainImpactFrame.Events.Num() >= MaxRainImpactEventsV1)
		{
			++RainImpactFrame.OverflowDropCount;
			continue;
		}
		FAcRainImpactEventV1 Impact;
		Impact.ImpactEpoch = RainImpactFrame.ImpactEpoch;
		Impact.ImpactId = NextRainImpactId++;
		if (NextRainImpactId == 0)
		{
			UE_LOG(LogAcWeather, Fatal, TEXT("rain impact id exhausted"));
		}
		Impact.SourceFrameIndex = Ctx.PresentationFrame().SourceFrameIndex;
		Impact.AbsolutePositionCm = FVector(
			RainDropLandings[Index].X + static_cast<double>(Origin.X),
			RainDropLandings[Index].Y + static_cast<double>(Origin.Y),
			RainDropLandings[Index].Z + static_cast<double>(Origin.Z));
		Impact.LandingWeatherSeconds = RainDropLandingTimes[Index];
		Impact.ExpireWeatherSeconds = RainDropLandingTimes[Index] + RainImpactRingSeconds;
		Impact.Confidence = EAcRainImpactConfidenceV1::WeatherTrace;
		Impact.bValid = true;
		RainImpactFrame.Events.Add(Impact);
		RainImpactFrame.OldestImpactId = RainImpactFrame.Events[0].ImpactId;
		RainImpactFrame.NewestImpactId = Impact.ImpactId;
	}
	const FVector2D PlayerXY(Ctx.PresentationFrame().PlayerUeLocation.X, Ctx.PresentationFrame().PlayerUeLocation.Y);
	const FVector2D AnchorXY(RainImpactAnchor.X, RainImpactAnchor.Y);
	if (!bHaveRainImpactAnchor ||
		FVector2D::DistSquared(PlayerXY, AnchorXY) > FMath::Square(RainImpactRecenterDistance))
	{
		RainImpactAnchor = FVector(
			FMath::GridSnap(Ctx.PresentationFrame().PlayerUeLocation.X, RainImpactAnchorGrid),
			FMath::GridSnap(Ctx.PresentationFrame().PlayerUeLocation.Y, RainImpactAnchorGrid),
			Ctx.PresentationFrame().PlayerUeLocation.Z);
		bHaveRainImpactAnchor = true;
	}

	auto NextRandomUnit = [this]()
	{
		RainDropRandomState ^= RainDropRandomState << 13;
		RainDropRandomState ^= RainDropRandomState >> 17;
		RainDropRandomState ^= RainDropRandomState << 5;
		return static_cast<float>(RainDropRandomState & 0x00ffffffu) / 16777216.0f;
	};
	AActor* ViewCamera = Subsystem ? Subsystem->GetFollowCameraActor() : nullptr;
	FVector2D ViewOrigin = FVector2D::ZeroVector;
	FVector2D ViewForward = FVector2D::ZeroVector;
	FVector2D ViewRight = FVector2D::ZeroVector;
	if (ViewCamera)
	{
		const FVector CameraLocation = ViewCamera->GetActorLocation();
		const FVector CameraForward = ViewCamera->GetActorForwardVector();
		ViewOrigin = FVector2D(CameraLocation.X, CameraLocation.Y);
		ViewForward = FVector2D(CameraForward.X, CameraForward.Y).GetSafeNormal();
		ViewRight = FVector2D(-ViewForward.Y, ViewForward.X);
	}
	// Drops land on tree canopies too. The canopies around the drop field change slowly, so gather them a
	// few times a second rather than per drop: over the whole spawn footprint (up to 1900 cm ahead and
	// 0.72 of that to either side, so within 2400 cm of the camera at any heading). A drop whose wind-drifted
	// path still leaves that region gathers again over both.
	const FCollisionQueryParams CanopyQuery(SCENE_QUERY_STAT(AcRainDropCanopies), false, EffectsActor);
	RainDropCanopyCountdown -= Dt;
	if (RainDropCanopyCountdown <= 0.0f)
	{
		RainDropCanopyCountdown = 0.25f;
		const FVector2D FieldCenter = ViewForward.IsNearlyZero() ? FVector2D(RainImpactAnchor.X, RainImpactAnchor.Y) : ViewOrigin;
		const double FieldHalfExtent = ViewForward.IsNearlyZero() ? RainImpactFieldHalfExtent : 2400.0;
		RainDropCanopies.Gather(*Ctx.World,
			FBox(FVector(FieldCenter.X - FieldHalfExtent, FieldCenter.Y - FieldHalfExtent,
					RainImpactAnchor.Z - AcWeatherDomainInternal::RainDropTraceDepth),
				FVector(FieldCenter.X + FieldHalfExtent, FieldCenter.Y + FieldHalfExtent,
					RainImpactAnchor.Z + AcWeatherDomainInternal::RainDropCanopyHeight)),
			CanopyQuery);
	}
	const float SpawnRate = FMath::Lerp(8.0f, RainImpactPublishRate,
		FMath::Clamp(RainIntensity, 0.0f, 1.0f));
	RainDropSpawnBudget = FMath::Min(RainDropSpawnBudget + SpawnRate * Dt,
		static_cast<float>(AcWeatherDomainInternal::RainDropPoolSize));
	while (RainDropSpawnBudget >= 1.0f)
	{
		const int32 DropIndex = RainDropActive.IndexOfByKey(0);
		if (DropIndex == INDEX_NONE) { break; }
		FVector2D DropXY;
		if (!ViewForward.IsNearlyZero())
		{
			// Condition only the spawn choice on the current view. Once launched, the drop
			// and its landing remain fixed in world space. The inset frustum footprint keeps
			// the bounded salient subset readable without forming a player-centered disc.
			const float Depth = FMath::Lerp(350.0f, 1900.0f,
				FMath::Pow(NextRandomUnit(), 0.7f));
			const float Lateral = FMath::Lerp(-0.72f, 0.72f, NextRandomUnit()) * Depth;
			DropXY = ViewOrigin + ViewForward * Depth + ViewRight * Lateral;
		}
		else
		{
			DropXY = FVector2D(
				RainImpactAnchor.X + FMath::Lerp(-RainImpactFieldHalfExtent,
					RainImpactFieldHalfExtent, NextRandomUnit()),
				RainImpactAnchor.Y + FMath::Lerp(-RainImpactFieldHalfExtent,
					RainImpactFieldHalfExtent, NextRandomUnit()));
		}
		const FVector SpawnStart(
			DropXY.X,
			DropXY.Y,
			RainImpactAnchor.Z + AcWeatherDomainInternal::RainImpactSpawnHeight);
		// Freeze the velocity for this short flight. The trace, visible streak and
		// published landing must describe the same trajectory even if wind turns.
		const FVector DropVelocity = AcRainGustMath::Velocity(SurfaceWind,
			SpawnStart + FVector(Origin), Ctx.World->GetTimeSeconds(), WindPhaseOffset);
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(AcRainDropSource), false, EffectsActor);
		RainDropSpawnBudget -= 1.0f;
		FVector Landing = FVector::ZeroVector;
		float FallSeconds = 0.0f;
		if (!AcWeatherDomainInternal::TraceRainDropLanding(*Ctx.World, SpawnStart, DropVelocity,
			RainImpactAnchor.Z, AcWeatherDomainInternal::RainDropTraceDepth, Query,
			RainDropCanopies, CanopyQuery, Landing, FallSeconds))
		{
			continue;
		}
		UNiagaraComponent* Drop = RainDropComponents[DropIndex];
		if (!Drop) { continue; }
		Drop->SetWorldLocation(SpawnStart);
		Drop->SetVariableVec3(TEXT("User.RainVelocity"), DropVelocity);
		Drop->SetVariableFloat(TEXT("User.DropLifetime"), FallSeconds);
		Drop->Activate(true);
		RainDropLandings[DropIndex] = Landing;
		RainDropLandingTimes[DropIndex] = static_cast<float>(Now + FallSeconds);
		RainDropActive[DropIndex] = 1;
	}
}

void UAcWeatherDomain::UpdateShelter(const FAcFrameContextV2& Ctx, float Dt)
{
	ShelterTraceCountdown -= Dt;
	// Keep the authoritative interior floor active on every frame, not just the
	// frames that refresh the trace grid. Otherwise the value sawtooths toward
	// zero between samples (especially visible at the 5 Hz Low cadence).
	const float InteriorFloor = (Ctx.WorldPresentation().bSuppressOverworld || Ctx.WorldPresentation().bInEnvCell) ? 0.85f : 0.0f;
	float Target = FMath::Max(ShelterCoveredFraction, InteriorFloor);
	if (ShelterTraceCountdown <= 0.0f)
	{
		const int32 Quality = EffectiveQuality();
		const float SampleHz = Quality >= 3 ? 15.0f : (Quality == 2 ? 10.0f : 5.0f);
		ShelterTraceCountdown = 1.0f / SampleHz;
		UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
		AActor* Camera = Subsystem ? Subsystem->GetFollowCameraActor() : nullptr;
		if (World && Camera)
		{
			const FName WeatherBlockerName = UCollisionProfile::Get()->ReturnChannelNameFromContainerIndex(
				static_cast<int32>(ECC_GameTraceChannel1));
			bShelterUsesFallback = WeatherBlockerName != FName(TEXT("WeatherBlocker"));
			if (bShelterUsesFallback && !bWarnedShelterFallback)
			{
				bWarnedShelterFallback = true;
				UE_LOG(LogAcWeather, Warning,
					TEXT("AC weather: WeatherBlocker channel unavailable; using complex Visibility shelter traces"));
			}
			const ECollisionChannel Channel = bShelterUsesFallback
				? ECC_Visibility : ECC_GameTraceChannel1;
			FCollisionQueryParams Query(SCENE_QUERY_STAT(AcWeatherShelter), true, Camera);
			Query.bTraceComplex = true;
			// Shelter is a property of the player footprint, not the third-person
			// camera. A camera offset beyond a shallow awning otherwise reports open
			// sky while the player is standing directly under cover. Start near head
			// height so low railings and the ground cannot count as overhead cover.
			const FVector Center = Ctx.PresentationFrame().bHavePlayerPose
				? Ctx.PresentationFrame().PlayerUeLocation + FVector(0.0f, 0.0f, 150.0f)
				: Camera->GetActorLocation();
			// A tree's leaves are cover too, though its collision body is only its trunk.
			ShelterCanopies.Gather(*World, FBox(Center - FVector(150.0, 150.0, 2000.0),
				Center + FVector(150.0, 150.0, 5000.0)), Query);
			int32 Covered = 0;
			for (int32 X = -1; X <= 1; ++X)
			{
				for (int32 Y = -1; Y <= 1; ++Y)
				{
					const FVector Start = Center + FVector(X * 150.0f, Y * 150.0f, 0.0f);
					const FVector End = Start + FVector(0.0f, 0.0f, 100000.0f);
					FHitResult Hit;
					bool bCovered = World->LineTraceSingleByChannel(Hit, Start, End, Channel, Query);
					double CanopyFraction = 1.0;
					if (ShelterCanopies.Intersect(Start, End, CanopyFraction) &&
						(!bCovered || CanopyFraction * (End - Start).Size() < Hit.Distance))
					{
						bCovered = true;
						Hit.ImpactPoint = FMath::Lerp(Start, End, CanopyFraction);
					}
					Covered += bCovered ? 1 : 0;
					if (CVarDebugShelter.GetValueOnGameThread() != 0)
					{
						const FVector DrawEnd = bCovered ? Hit.ImpactPoint : Start + FVector(0.0f, 0.0f, 3000.0f);
						DrawDebugLine(World, Start, DrawEnd, bCovered ? FColor::Red : FColor::Green,
							false, ShelterTraceCountdown, 0, 1.5f);
						if (bCovered) { DrawDebugSphere(World, Hit.ImpactPoint, 12.0f, 8, FColor::Yellow, false, ShelterTraceCountdown); }
					}
				}
			}
			ShelterCoveredFraction = static_cast<float>(Covered) / 9.0f;
			Target = FMath::Max(ShelterCoveredFraction, InteriorFloor);
			if (CVarDebugShelter.GetValueOnGameThread() != 0)
			{
				UE_LOG(LogAcWeather, Log,
					TEXT("AC weather shelter: covered %.2f smoothed %.2f path %s canopies %d local_exposure %.2f exterior_exposure %.2f"),
					ShelterCoveredFraction, ShelterAmount,
					bShelterUsesFallback ? TEXT("Visibility") : TEXT("WeatherBlocker"), ShelterCanopies.Num(),
					1.0f - ShelterAmount, FMath::Max(0.18f, 1.0f - ShelterAmount));
			}
		}
	}
	const float BlendSeconds = Target > ShelterAmount ? 0.15f : 0.5f;
	const float Alpha = 1.0f - FMath::Exp(-3.0f * Dt / BlendSeconds);
	ShelterAmount = FMath::Lerp(ShelterAmount, Target, FMath::Clamp(Alpha, 0.0f, 1.0f));
}

FVector UAcWeatherDomain::PrecipitationViewCenter(const FAcFrameContextV2& Ctx, bool* bOutCinematic) const
{
	// The field surrounds the viewer: the player, or the cinematic camera while it drives the
	// view, so a capture framed away from the player still stands in falling snow or rain.
	// A character scene's lies behind its figure: a flake at the lens would cross the face.
	const UAcCharacterSceneDomain* Scene =
		Ctx.bCharacterScene && Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
	if (Scene)
	{
		if (bOutCinematic) { *bOutCinematic = false; }
		return Scene->FindFieldBehind(Ctx.PresentationFrame().PlayerUeLocation, SnowFieldReachCm);
	}
	FAcCinematicPose CinematicPose;
	const UAcCinematicCameraDomain* Cinematic = Subsystem ? Subsystem->GetDomain<UAcCinematicCameraDomain>() : nullptr;
	const bool bCinematic = Cinematic && Cinematic->GetViewPose(CinematicPose);
	if (bOutCinematic) { *bOutCinematic = bCinematic; }
	return bCinematic ? CinematicPose.Location : Ctx.PresentationFrame().PlayerUeLocation;
}

void UAcWeatherDomain::UpdateRoofHeightMask(const FAcFrameContextV2& Ctx, bool bRain)
{
	if (!RoofDepthTarget || !RoofDepthCapture || !PrecipitationMaterial ||
		!Subsystem || !Ctx.PresentationFrame().bHavePlayerPose)
	{
		return;
	}
	UWorld* World = Subsystem->GetWorld();
	if (!World) { return; }

	// The masks follow the field they occlude, so a cinematic camera away from the player keeps roofs dry.
	bool bCinematicView = false;
	const FVector ViewCenter = PrecipitationViewCenter(Ctx, &bCinematicView);
	const FVector2D ViewXY(ViewCenter.X, ViewCenter.Y);
	const FVector2D CurrentCenter = RoofMaskMin + FVector2D(AcWeatherDomainInternal::RoofMaskExtent * 0.5f);
	const bool bNeedsRecenter = !bRoofMaskValid ||
		FVector2D::DistSquared(ViewXY, CurrentCenter) > FMath::Square(RoofMaskRecenterDistance);
	UAcWorldStreamer* Streamer = Subsystem->GetDomain<UAcWorldStreamer>();
	const bool bLandblockRealized = Ctx.PresentationFrame().bHavePlayerLandblock && Streamer &&
		Streamer->IsLandblockRealized(Ctx.PresentationFrame().PlayerLandblock, Ctx.WorldPresentation().bSuppressOverworld, Ctx.PresentationFrame().PlayerCellId);
	// A cinematic view can sit over a landblock still streaming that the player-landblock gate
	// never sees realize; there, refresh the mask on an interval (capture tooling only).
	const bool bRealizationRefresh = (bRoofCaptureAwaitingRealization && bLandblockRealized &&
		RoofCaptureLandblock == Ctx.PresentationFrame().PlayerLandblock) ||
		(bCinematicView && WeatherClock - LastRoofCaptureSeconds >= 2.0f);
	if (bNeedsRecenter || bRealizationRefresh)
	{
		const FVector2D SnappedCenter = bNeedsRecenter
			? FVector2D(
				FMath::GridSnap(ViewXY.X, RoofMaskRecenterDistance),
				FMath::GridSnap(ViewXY.Y, RoofMaskRecenterDistance))
			: CurrentCenter;
		if (bNeedsRecenter)
		{
			RoofMaskMin = SnappedCenter - FVector2D(AcWeatherDomainInternal::RoofMaskExtent * 0.5f);
		}
		const float CaptureZ = ViewCenter.Z + AcWeatherDomainInternal::RoofCaptureHeight;
		RoofDepthCapture->SetWorldLocation(FVector(SnappedCenter.X, SnappedCenter.Y, CaptureZ));
		// Pitch down; yaw -90 maps render-target U/V to world +X/+Y.
		RoofDepthCapture->SetWorldRotation(FRotator(-90.0f, -90.0f, 0.0f));
		// Queue the low-resolution view for the normal end-of-frame capture pass.
		// Synchronous CaptureScene flushes all pending render-state updates and causes
		// a visible game-thread spike once per refresh.
		RoofDepthCapture->CaptureSceneDeferred();
		LastRoofCaptureSeconds = WeatherClock;
		const FLinearColor MaskMinInvExtent(RoofMaskMin.X, RoofMaskMin.Y,
			1.0f / AcWeatherDomainInternal::RoofMaskExtent, 1.0f / AcWeatherDomainInternal::RoofMaskExtent);
		// Broadcast the recentered mask to every per-component material instance.
		auto ApplyRoofParams = [&MaskMinInvExtent, CaptureZ](UMaterialInstanceDynamic* Mid)
		{
			if (!Mid) { return; }
			Mid->SetVectorParameterValue(TEXT("RoofMaskMinInvExtent"), MaskMinInvExtent);
			Mid->SetScalarParameterValue(TEXT("RoofCaptureZ"), CaptureZ);
		};
		for (int32 Index = 0; Index < PrecipitationMIDs.Num(); ++Index)
		{
			ApplyRoofParams(PrecipitationMIDs[Index]);
			ApplyRoofParams(PrecipitationMIDsB.IsValidIndex(Index) ? PrecipitationMIDsB[Index] : nullptr);
		}
		// Impact drops already have immutable traced flights. Leave their mask outside
		// the world so neither overhead nor changing wind can erase a valid flight.
		bRoofMaskValid = true;
		RoofCaptureLandblock = Ctx.PresentationFrame().PlayerLandblock;
		// Streamed geometry can arrive after weather initializes. Capture once now, then
		// exactly once more when the streamer declares the player landblock realized.
		// This makes late roofs authoritative without a permanent 1 Hz render pass.
		bRoofCaptureAwaitingRealization = Ctx.PresentationFrame().bHavePlayerLandblock && !bLandblockRealized;
		if (CVarDebugShelter.GetValueOnGameThread() != 0)
		{
			UE_LOG(LogAcWeather, Log,
				TEXT("AC weather roof depth: %.0fcm square, %dx%d, min [%.0f %.0f], capture_z %.0f"),
				AcWeatherDomainInternal::RoofMaskExtent, AcWeatherDomainInternal::RoofMaskResolution, AcWeatherDomainInternal::RoofMaskResolution,
				RoofMaskMin.X, RoofMaskMin.Y, CaptureZ);
		}
	}
	if (!bRain)
	{
		bRainDepthValid = false;
		return;
	}
	if (!RainDepthTarget || !RainDepthCapture) { return; }
	const FVector Center(RoofMaskMin.X + AcWeatherDomainInternal::RoofMaskExtent * 0.5f,
		RoofMaskMin.Y + AcWeatherDomainInternal::RoofMaskExtent * 0.5f,
		ViewCenter.Z);
	const auto Projection = AcRainOcclusionMath::MakeProjection(
		Center, RainFieldVelocity, AcWeatherDomainInternal::RoofCaptureHeight);
	const bool bDirectionChanged = FVector::DotProduct(Projection.Forward, RainCaptureDirection) <
		FMath::Cos(FMath::DegreesToRadians(0.25f));
	// No stationary polling. During a wind transition, cap the extra depth view at 10 Hz;
	// each material keeps the basis of the actual capture, not the next wind sample.
	if (bRainDepthValid && !bNeedsRecenter && !bRealizationRefresh &&
		(!bDirectionChanged || WeatherClock - LastRainCaptureSeconds < 0.1f)) { return; }
	RainDepthCapture->SetWorldLocation(Projection.Origin);
	RainDepthCapture->SetWorldRotation(FRotationMatrix::MakeFromXY(
		Projection.Forward, Projection.Right).Rotator());
	RainDepthCapture->CaptureSceneDeferred();
	const float InvExtent = 1.0f / AcWeatherDomainInternal::RoofMaskExtent;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		for (UMaterialInstanceDynamic* Mid : {
			PrecipitationMIDs.IsValidIndex(Index) ? PrecipitationMIDs[Index].Get() : nullptr,
			PrecipitationMIDsB.IsValidIndex(Index) ? PrecipitationMIDsB[Index].Get() : nullptr})
		{
			if (!Mid) { continue; }
			Mid->SetTextureParameterValue(TEXT("RainDepthMask"), RainDepthTarget);
			Mid->SetVectorParameterValue(TEXT("RainCaptureOrigin"), FLinearColor(
				Projection.Origin.X, Projection.Origin.Y, Projection.Origin.Z, 1.0f));
			Mid->SetVectorParameterValue(TEXT("RainCaptureRight"), FLinearColor(
				Projection.Right.X * InvExtent, Projection.Right.Y * InvExtent, Projection.Right.Z * InvExtent, 0));
			Mid->SetVectorParameterValue(TEXT("RainCaptureDown"), FLinearColor(
				Projection.Down.X * InvExtent, Projection.Down.Y * InvExtent, Projection.Down.Z * InvExtent, 0));
			Mid->SetVectorParameterValue(TEXT("RainCaptureForward"), FLinearColor(
				Projection.Forward.X, Projection.Forward.Y, Projection.Forward.Z, 0));
		}
	}
	RainCaptureDirection = Projection.Forward;
	LastRainCaptureSeconds = WeatherClock;
	bRainDepthValid = true;
	if (CVarDebugShelter.GetValueOnGameThread() != 0)
	{
		UE_LOG(LogAcWeather, Log, TEXT("AC rain depth: direction %s origin %s"),
			*Projection.Forward.ToString(), *Projection.Origin.ToString());
	}
}

static bool ApplySnowLayerDensity(UMaterialInstanceDynamic* MidA, UMaterialInstanceDynamic* MidB,
	float Intensity, int32 Quality, int32 LayerIndex, bool bSceneSnow)
{
	const float Density = FMath::Min(1.0f, AcSnowLayerDensity(Intensity, Quality, LayerIndex) * (bSceneSnow ? SceneSnowCrowding : 1.0f));
	for (UMaterialInstanceDynamic* Mid : {MidA, MidB})
	{
		if (Mid)
		{
			Mid->SetScalarParameterValue(TEXT("SnowDensity"), Density);
			Mid->SetScalarParameterValue(TEXT("ClimateFamily"), bSceneSnow ? SnowSpecks : SnowCrystals);
		}
	}
	return Density > 0.0f;
}

/** The climate grid: (2 x radius + 1)^2 terrain vertices, one AC cell apart, centred on the player. */
static constexpr int32 ClimateSampleRadius = 2;
static constexpr int32 ClimateSampleCount = (2 * ClimateSampleRadius + 1) * (2 * ClimateSampleRadius + 1);
static constexpr double ClimateSampleSpacingMeters = 24.0;

void UAcWeatherDomain::UpdateTerrainClimate(const FAcFrameContextV2& Ctx)
{
	// Sample the exterior climate at the player's landblock every frame, regardless of EnvCell
	// enclosure. It feeds two independent consumers: the global snowfall driver, which must know
	// the exterior snow-climate even while the player is inside a snow-region building (#1074), and
	// the LOCAL precipitation family below, which -- unlike the driver -- suppresses terrain-specific
	// weather (snow/dust/ash) indoors so a building interior spawns no local field.
	uint8 TerrainType = 0xff;
	TArray<EAcTerrainClimate, TInlineAllocator<ClimateSampleCount>> Climates;
	const UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	if (Ctx.PresentationFrame().bHavePlayerLandblock && Streamer && Assets)
	{
		const uint32 Landblock = Ctx.PresentationFrame().PlayerLandblock;
		const FVector& Origin = Ctx.PresentationFrame().PlayerAcLocalOrigin;
		Streamer->SampleTerrainType(Landblock, Origin, TerrainType);
		// #7913: Winter makes the land it covers Snow climate, per sample and before settling, so the hold below
		// keeps working across a winter edge. The desert and volcanic studies are resolved first: standing in one,
		// no seasonal sample counts (a covered neighbour must not out-vote the dust or ash fallback below). A block
		// sheltered from Winter (#8155) takes no snowfall the same way.
		const bool bSeasonalClimate = Season && Season->GetSnowClimateSeason() == EAcSeason::Winter &&
			!Streamer->IsWinterClimateProtected(Landblock);
		// The climate belongs to the area, not to the terrain vertex under the player (#7158): sample a grid of
		// vertices around the player and hold the current climate while it keeps a share of them.
		const int32 BlockX = static_cast<int32>((Landblock >> 8) & 0xFFu);
		const int32 BlockY = static_cast<int32>(Landblock & 0xFFu);
		for (int32 StepX = -ClimateSampleRadius; StepX <= ClimateSampleRadius; ++StepX)
		{
			for (int32 StepY = -ClimateSampleRadius; StepY <= ClimateSampleRadius; ++StepY)
			{
				const double X = Origin.X + StepX * ClimateSampleSpacingMeters;
				const double Y = Origin.Y + StepY * ClimateSampleSpacingMeters;
				// A sample past the landblock edge reads the neighbouring landblock.
				const int32 BlockStepX = FMath::FloorToInt32(X / AcUtil::AcLandblockMeters);
				const int32 BlockStepY = FMath::FloorToInt32(Y / AcUtil::AcLandblockMeters);
				const int32 SampleX = BlockX + BlockStepX;
				const int32 SampleY = BlockY + BlockStepY;
				uint8 SampleType = 0xff;
				if (SampleX >= 0 && SampleX <= 0xFE && SampleY >= 0 && SampleY <= 0xFE &&
					Streamer->SampleTerrainType(static_cast<uint32>((SampleX << 8) | SampleY),
						FVector(X - BlockStepX * AcUtil::AcLandblockMeters, Y - BlockStepY * AcUtil::AcLandblockMeters, 0.0),
						SampleType))
				{
					const EAcTerrainClimate Authored = Assets->FindTerrainClimate(SampleType);
					Climates.Add(Authored == EAcTerrainClimate::None && bSeasonalClimate &&
						Season->IsSeasonalSnowClimate(SampleType, static_cast<uint32>((SampleX << 8) | SampleY))
						? EAcTerrainClimate::Snow : Authored);
				}
			}
		}
	}
	CurrentTerrainType = TerrainType;
	SettledTerrainClimate = AcClimateSettle::Settle<EAcTerrainClimate>(SettledTerrainClimate, Climates,
		EAcTerrainClimate::None);
	CurrentTerrainClimate = SettledTerrainClimate;
	// The authored desert/volcanic studies include ordinary sand and rock samples.
	// Airborne climate belongs to the area, not only to the texel under the player.
	if (CurrentTerrainClimate == EAcTerrainClimate::None && Assets &&
		Assets->GetRequestedWorldArtTerrainRendition() == 2 && Ctx.PresentationFrame().bHavePlayerLandblock)
	{
		const uint32 Landblock = Ctx.PresentationFrame().PlayerLandblock;
		if (AcWorldStreamerPrivate::IsVolcanicStudyLandblock(Landblock)) { CurrentTerrainClimate = EAcTerrainClimate::Ash; }
		else if (AcClimateWeather::IsDesertWeatherArea(Landblock)) { CurrentTerrainClimate = EAcTerrainClimate::Dust; }
	}
	bPlayerRegionSnowClimate = CurrentTerrainClimate == EAcTerrainClimate::Snow;
}

// Issue #1269: the wind / velocity / emissive parameter bindings of every precipitation
// sprite MID and emitter. Called only while a field is wanted or still fading (see the caller).
void UAcWeatherDomain::WritePrecipitationBindings(float EmissiveBoost)
{
	static const FName RainVelocityName(TEXT("User.RainVelocity"));
	static const FName RainCurrentVelocityName(TEXT("RainCurrentVelocity"));
	static const FName RainPrevailingVelocityName(TEXT("RainPrevailingVelocity"));
	static const FName ClimateWindName(TEXT("ClimateWind"));
	static const FName ClimateVelocityName(TEXT("User.ClimateVelocity"));
	static const FName SnowSpawnOffsetName(TEXT("User.SnowSpawnOffset"));
	static const FName DustLowSpawnRateName(TEXT("User.DustLowSpawnRate"));
	static const FName DustHighSpawnRateName(TEXT("User.DustHighSpawnRate"));
	static const FName EmissiveBoostName(TEXT("EmissiveBoost"));
	// Only the rain family's three A/B layers consume this binding. Anchors stay
	// fixed; changing wind never rotates the spawn box or restarts the simulation.
	for (int32 Index = 0; Index < 3; ++Index)
	{
		if (PrecipitationComponents.IsValidIndex(Index) && PrecipitationComponents[Index])
		{
			PrecipitationComponents[Index]->SetVariableVec3(RainVelocityName, RainFieldVelocity);
		}
		if (PrecipitationComponentsB.IsValidIndex(Index) && PrecipitationComponentsB[Index])
		{
			PrecipitationComponentsB[Index]->SetVariableVec3(RainVelocityName, RainFieldVelocity);
		}
		for (UMaterialInstanceDynamic* Mid : {
			PrecipitationMIDs.IsValidIndex(Index) ? PrecipitationMIDs[Index].Get() : nullptr,
			PrecipitationMIDsB.IsValidIndex(Index) ? PrecipitationMIDsB[Index].Get() : nullptr})
		{
			if (!Mid) { continue; }
			Mid->SetVectorParameterValue(RainCurrentVelocityName, FLinearColor(
				RainFieldVelocity.X, RainFieldVelocity.Y, RainFieldVelocity.Z, 0));
			Mid->SetVectorParameterValue(RainPrevailingVelocityName, FLinearColor(
				AcRainMath::DriftSpeed(SurfaceWind.X), AcRainMath::DriftSpeed(SurfaceWind.Y), -AcRainMath::FallSpeed, 0));
		}
	}
	// Long-lived snow, dust and ash follow the smoothed prevailing wind. Rapid gust speed
	// changes would displace the stateless emitter's whole age-derived trajectory.
	// Their material adds bounded shared-gust displacement; local curl adds fine eddies.
	for (int32 Index = 3; Index < 12; ++Index)
	{
		const bool bSnow = Index < 6;
		const bool bDust = Index >= 6 && Index < 9;
		const FVector2D Drift = SurfaceWind * (bSnow ? 700.0f : (bDust ? 650.0f : 260.0f));
		const FVector Velocity(Drift.X, Drift.Y, bSnow ? -150.0f : (bDust ? -25.0f : -95.0f));
		for (UMaterialInstanceDynamic* Mid : {
			PrecipitationMIDs.IsValidIndex(Index) ? PrecipitationMIDs[Index].Get() : nullptr,
			PrecipitationMIDsB.IsValidIndex(Index) ? PrecipitationMIDsB[Index].Get() : nullptr})
		{
			if (Mid) { Mid->SetVectorParameterValue(ClimateWindName, FLinearColor(SurfaceWind.X, SurfaceWind.Y, 0, 0)); }
		}
		for (UNiagaraComponent* Component : {
			PrecipitationComponents.IsValidIndex(Index) ? PrecipitationComponents[Index].Get() : nullptr,
			PrecipitationComponentsB.IsValidIndex(Index) ? PrecipitationComponentsB[Index].Get() : nullptr})
		{
			if (Component) { Component->SetVariableVec3(ClimateVelocityName, Velocity); }
			if (Component && bSnow)
			{
				// Feed the field from upwind: at blizzard speed, a centered birth box
				// otherwise carries most mature flakes past the player. Approximate
				// mean visible-age travel with a 2.25 s drift lead, keeping anchors fixed.
				Component->SetVariableVec3(SnowSpawnOffsetName, FVector(-Drift.X * 2.25f, -Drift.Y * 2.25f, 550.0f));
			}
			if (Component && bDust)
			{
				const float WindStrength = FMath::Clamp(static_cast<float>(SurfaceWind.Size()), 0.0f, 1.0f);
				Component->SetVariableFloat(DustLowSpawnRateName, 82.5f * WindStrength);
				Component->SetVariableFloat(DustHighSpawnRateName, 37.5f * WindStrength);
			}
		}
	}
	for (UMaterialInstanceDynamic* Mid : PrecipitationMIDs)
	{
		if (Mid) { Mid->SetScalarParameterValue(EmissiveBoostName, EmissiveBoost); }
	}
	for (UMaterialInstanceDynamic* Mid : PrecipitationMIDsB)
	{
		if (Mid) { Mid->SetScalarParameterValue(EmissiveBoostName, EmissiveBoost); }
	}
	if (PrecipitationMaterial)
	{
		PrecipitationMaterial->SetScalarParameterValue(EmissiveBoostName, EmissiveBoost);
	}
}

// Phase 1 of UpdatePrecipitation: the precipitation family and target intensity this frame
// wants from the climate, the weather gate, the force CVars, and the quality / cvar /
// missing-system gates. Reads state only; the caller applies the result.
void UAcWeatherDomain::ResolvePrecipitationTarget(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile,
	EPrecipitation& OutDesired, float& OutIntensity, int32& OutQuality, bool& bOutSwitchedOff) const
{
	bOutSwitchedOff = false;
	const bool bForcedState = AcWeatherDomainInternal::CVarForceState.GetValueOnGameThread() >= 0 &&
		AcWeatherDomainInternal::CVarWeatherEnabled.GetValueOnGameThread() != 0 && EffectiveQuality() > 0;
	const bool bWeatherGate = (Ctx.Frame->weather.flags & AC_WEATHER_ENABLED) != 0 || bForcedState;
	EAcEnvironmentPrecipitationFamilyV1 Desired = EAcEnvironmentPrecipitationFamilyV1::None;
	float Intensity = 0.0f;
	const EAcTerrainClimate LocalClimate =
		Ctx.WorldPresentation().bInEnvCell ? EAcTerrainClimate::None : CurrentTerrainClimate;
	if (LocalClimate == EAcTerrainClimate::Snow)
	{
		Desired = EAcEnvironmentPrecipitationFamilyV1::Snow;
		Intensity = SnowCycleIntensity >= 0.0f ? SnowCycleIntensity
			: AcSnowIntensity(Profile.RainIntensity, Profile.bStormCapable);
	}
	else if (LocalClimate == EAcTerrainClimate::Dust)
	{
		const bool bRaining = Profile.RainIntensity > 0.01f && bWeatherGate;
		Desired = bRaining ? EAcEnvironmentPrecipitationFamilyV1::Rain : EAcEnvironmentPrecipitationFamilyV1::Dust;
		const float DustIntensity = AcClimateWeather::DustIntensity(SurfaceWind.Size(), bRaining);
		Intensity = bRaining ? Profile.RainIntensity : DustIntensity;
	}
	else if (LocalClimate == EAcTerrainClimate::Ash)
	{
		Desired = EAcEnvironmentPrecipitationFamilyV1::Ash;
		Intensity = AcClimateWeather::AshIntensity(AshActivity);
	}
	else if (Profile.RainIntensity > 0.01f && bWeatherGate)
	{
		Desired = EAcEnvironmentPrecipitationFamilyV1::Rain;
		Intensity = Profile.RainIntensity;
	}
	const int32 Forced = CVarForcePrecipitation.GetValueOnGameThread();
	if (!bWeatherGate)
	{
		Desired = EAcEnvironmentPrecipitationFamilyV1::None;
		Intensity = 0.0f;
		bOutSwitchedOff = Forced < 0;
	}
	if (Forced >= 0)
	{
		Desired = static_cast<EAcEnvironmentPrecipitationFamilyV1>(FMath::Clamp(Forced, 0, 4));
		Intensity = Desired == EAcEnvironmentPrecipitationFamilyV1::None
			? 0.0f : FMath::Max(Intensity, 0.7f);
	}
	const float ForcedIntensity = CVarForceIntensity.GetValueOnGameThread();
	if (ForcedIntensity >= 0.0f) { Intensity = FMath::Clamp(ForcedIntensity, 0.0f, 1.0f); }

	// The quality / cvar / missing-system gates decide the final family before anything below
	// reads it (issue #1269 review: the binding writes must not run for a family these gates
	// then force off).
	const int32 Quality = EffectiveQuality();
	const bool bEnabled = Quality > 0 && AcWeatherDomainInternal::CVarWeatherEnabled.GetValueOnGameThread() != 0 &&
		AcWeatherDomainInternal::CVarPrecipitation.GetValueOnGameThread() != 0;
	if (!bEnabled)
	{
		Desired = EAcEnvironmentPrecipitationFamilyV1::None;
		Intensity = 0.0f;
		bOutSwitchedOff = true;
	}
	const int32 DesiredSystemIndex = static_cast<int32>(Desired) - 1;
	if (Desired != EAcEnvironmentPrecipitationFamilyV1::None &&
		(!PrecipitationSystems.IsValidIndex(DesiredSystemIndex) || !PrecipitationSystems[DesiredSystemIndex]))
	{
		Desired = EAcEnvironmentPrecipitationFamilyV1::None;
		Intensity = 0.0f;
	}
	OutDesired = Desired;
	OutIntensity = Intensity;
	OutQuality = Quality;
}

// Phase 2 of UpdatePrecipitation: the gust-sampled rain-field velocity and, while any family is
// wanted or still fading, the wind / velocity / emissive bindings of the sprites and emitters.
void UAcWeatherDomain::UpdatePrecipitationBindings(const FAcFrameContextV2& Ctx, EPrecipitation Desired)
{
	// Night dimming for every precipitation sprite MID (both cross-fade slots + the shared
	// rain-impact material): a few scalar writes per tick, live-tunable, day unchanged.
	const float NightEmissive = FMath::Clamp(
		CVarPrecipNightEmissive.GetValueOnGameThread(), 0.0f, 1.0f);
	const float EmissiveBoost = PrecipEmissiveBoostAuthored *
		FMath::Lerp(1.0f, NightEmissive, UAcLightingController::GetNightBlend());
	const FVector GustWorldOrigin = Ctx.World ? FVector(Ctx.World->OriginLocation) : FVector::ZeroVector;
	const float GameTime = Ctx.World ? Ctx.World->GetTimeSeconds() : 0.0f;
	RainFieldVelocity = AcRainGustMath::Velocity(SurfaceWind,
		PrecipitationViewCenter(Ctx) + GustWorldOrigin, GameTime, WindPhaseOffset);
	// One gust sample for this bounded broad field. Blend the two fixed anchor samples
	// during relocation using their existing opacity weights, avoiding a phase jump.
	if (PrecipitationAnchorValid.IsValidIndex(0) && PrecipitationAnchorValid[0] &&
		PrecipitationComponents[0] && PrecipitationComponentsB[0])
	{
		const float Weight = PrecipitationOpacity[0] + PrecipitationOpacityB[0];
		if (Weight > 0.001f)
		{
			RainFieldVelocity = (
				AcRainGustMath::Velocity(SurfaceWind, PrecipitationComponents[0]->GetComponentLocation() + GustWorldOrigin, GameTime, WindPhaseOffset) * PrecipitationOpacity[0] +
				AcRainGustMath::Velocity(SurfaceWind, PrecipitationComponentsB[0]->GetComponentLocation() + GustWorldOrigin, GameTime, WindPhaseOffset) * PrecipitationOpacityB[0]) / Weight;
		}
	}
	// Issue #1269: the wind / velocity / emissive bindings below feed only the precipitation
	// sprites and emitters. In clear weather every slot is inactive and faded out, so about a
	// hundred material and Niagara parameter writes per frame changed nothing visible. Write them
	// while any family is wanted this frame or any slot is still fading; a resuming field gets
	// its parameters on the same frame it is wanted, before its slot activates below.
	bool bPrecipitationLive = Desired != EAcEnvironmentPrecipitationFamilyV1::None ||
		CurrentPrecipitation != EAcEnvironmentPrecipitationFamilyV1::None;
	for (int32 Index = 0; !bPrecipitationLive && Index < PrecipitationOpacity.Num(); ++Index)
	{
		bPrecipitationLive = PrecipitationOpacity[Index] > 0.0f ||
			(PrecipitationOpacityB.IsValidIndex(Index) && PrecipitationOpacityB[Index] > 0.0f);
	}
	if (bPrecipitationLive) { WritePrecipitationBindings(EmissiveBoost); }
}

// Phase 3a of UpdatePrecipitation: no field is wanted (or it is near zero), so every slot fades out.
void UAcWeatherDomain::FadeOutPrecipitationField(float Dt)
{
	// Weather off / near-zero: fade both slots out and let their particles finish
	// (InactiveResponse = Complete); a hard clear is reserved for teleports via
	// ResetPrecipitationField. Invalidate the anchors so a resume takes the first-
	// placement path and cleanly restarts spawning -- otherwise a component still in
	// its Complete finishing tail (IsActive() may remain true) would be kept and drain
	// to empty instead of repopulating.
	static const FName LayerOpacityName(TEXT("LayerOpacity"));
	const float FadeRate = 1.0f / PrecipitationCrossfadeSeconds;
	// Issue #1269: an opacity already at rest is not rewritten; the first idle pass after the
	// rig is built still writes every slot so a fresh MID never keeps its material default.
	const bool bForceOpacityWrite = !bPrecipitationOpacitySynced;
	for (int32 Index = 0; Index < PrecipitationComponents.Num(); ++Index)
	{
		UNiagaraComponent* const SlotA = PrecipitationComponents[Index];
		UNiagaraComponent* const SlotB = PrecipitationComponentsB.IsValidIndex(Index)
			? PrecipitationComponentsB[Index] : nullptr;
		if (SlotA && SlotA->IsActive()) { SlotA->Deactivate(); }
		if (SlotB && SlotB->IsActive()) { SlotB->Deactivate(); }
		if (PrecipitationOpacity.IsValidIndex(Index))
		{
			const float Previous = PrecipitationOpacity[Index];
			PrecipitationOpacity[Index] = FMath::FInterpConstantTo(
				PrecipitationOpacity[Index], 0.0f, Dt, FadeRate);
			if (UMaterialInstanceDynamic* Mid = PrecipitationMIDs.IsValidIndex(Index) ? PrecipitationMIDs[Index] : nullptr;
				Mid && (bForceOpacityWrite || PrecipitationOpacity[Index] != Previous))
			{
				Mid->SetScalarParameterValue(LayerOpacityName, PrecipitationOpacity[Index]);
			}
		}
		if (PrecipitationOpacityB.IsValidIndex(Index))
		{
			const float Previous = PrecipitationOpacityB[Index];
			PrecipitationOpacityB[Index] = FMath::FInterpConstantTo(
				PrecipitationOpacityB[Index], 0.0f, Dt, FadeRate);
			if (UMaterialInstanceDynamic* Mid = PrecipitationMIDsB.IsValidIndex(Index) ? PrecipitationMIDsB[Index] : nullptr;
				Mid && (bForceOpacityWrite || PrecipitationOpacityB[Index] != Previous))
			{
				Mid->SetScalarParameterValue(LayerOpacityName, PrecipitationOpacityB[Index]);
			}
		}
		if (PrecipitationAnchorValid.IsValidIndex(Index)) { PrecipitationAnchorValid[Index] = 0; }
	}
	bPrecipitationOpacitySynced = true;
}

// Phase 3b of UpdatePrecipitation: a field is wanted, so track the player's anchor and drive every
// layer's A/B slot placement and cross-fade.
void UAcWeatherDomain::UpdateActivePrecipitationField(const FAcFrameContextV2& Ctx, EPrecipitation FieldDesired,
	float Intensity, int32 Quality, float Dt)
{
	if (bSceneSnow != Ctx.bCharacterScene)
	{
		// Neither the scene nor the world starts with the other's flakes.
		ResetPrecipitationField(0.0f);
		bSceneSnow = Ctx.bCharacterScene;
		if (bSceneSnow)
		{
			// A wait left over from the world is not the scene's.
			PrecipitationRestartDelay = 0.0f;
		}
	}
	if (Ctx.PresentationFrame().bHavePlayerPose)
	{
		UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
		const FVector FieldCenter = PrecipitationViewCenter(Ctx);
		const FIntVector WorldOrigin = World ? World->OriginLocation : FIntVector::ZeroValue;
		FVector Travel = FVector::ZeroVector;
		bool bResetField = false;
		if (bHavePrecipitationAnchor)
		{
			Travel = FieldCenter - LastPrecipitationPlayerLocation;
			bResetField = WorldOrigin != LastPrecipitationWorldOrigin ||
				AcWeatherVolumeMath::IsTeleport(Travel.Size(), 3000.0f);
		}
		else
		{
			bHavePrecipitationAnchor = true;
		}
		if (bResetField)
		{
			ResetPrecipitationField(bSceneSnow ? 0.0f : 0.10f);
			ResetRainImpacts();
			bRoofMaskValid = false;
			Travel = FVector::ZeroVector;
		}
		LastPrecipitationPlayerLocation = FieldCenter;
		LastPrecipitationWorldOrigin = WorldOrigin;
		PrecipitationRestartDelay = FMath::Max(0.0f, PrecipitationRestartDelay - Dt);

		const bool bSnowField = FieldDesired == EPrecipitation::Snow;
		const bool bAmbientField = FieldDesired == EPrecipitation::Dust || FieldDesired == EPrecipitation::Ash;
		const float AmbientBudget = AcClimateWeather::LayerBudget(Intensity,
			FieldDesired == EPrecipitation::Dust ? 0.35f : 0.4f, Quality);
		const int32 ActiveLayerCount = bAmbientField ? FMath::CeilToInt(AmbientBudget) : bSnowField ? Quality
			: FMath::Clamp(FMath::RoundToInt(Intensity * Quality), 1, Quality);
		for (int32 Index = 0; Index < PrecipitationComponents.Num(); ++Index)
		{
			UNiagaraComponent* const SlotA = PrecipitationComponents[Index];
			UNiagaraComponent* const SlotB = PrecipitationComponentsB.IsValidIndex(Index)
				? PrecipitationComponentsB[Index] : nullptr;
			if (!SlotA || !SlotB) { continue; }
			UMaterialInstanceDynamic* const MidA = PrecipitationMIDs.IsValidIndex(Index)
				? PrecipitationMIDs[Index] : nullptr;
			UMaterialInstanceDynamic* const MidB = PrecipitationMIDsB.IsValidIndex(Index)
				? PrecipitationMIDsB[Index] : nullptr;
			const int32 FamilyIndex = Index / 3;
			const int32 LayerIndex = Index % 3;
			const bool bActiveFamily = FamilyIndex == static_cast<int32>(FieldDesired) - 1;
			const bool bTierLayer = LayerIndex < ActiveLayerCount && (!bSnowField ||
				ApplySnowLayerDensity(MidA, MidB, Intensity, Quality, LayerIndex, bSceneSnow));
			const uint8 LiveSlot = PrecipitationLiveSlot.IsValidIndex(Index) ? PrecipitationLiveSlot[Index] : 0;
			UNiagaraComponent* const LiveComp = LiveSlot == 0 ? SlotA : SlotB;
			UNiagaraComponent* const FreeComp = LiveSlot == 0 ? SlotB : SlotA;
			// Current fade weight of the retiring twin; a recycle waits until it is invisible.
			const float FreeOpacity = (LiveSlot == 0) ? PrecipitationOpacityB[Index] : PrecipitationOpacity[Index];

			// Physical-slot cross-fade targets; default both fade out (gated off / tapering).
			float TargetA = 0.0f;
			float TargetB = 0.0f;
			if (!bRoofMaskValid || !bActiveFamily || !bTierLayer ||
				PrecipitationRestartDelay > 0.0f)
			{
				// Taper both slots out gracefully and force a fresh placement next time.
				if (LiveComp->IsActive()) { LiveComp->Deactivate(); }
				if (FreeComp->IsActive()) { FreeComp->Deactivate(); }
				if (PrecipitationAnchorValid.IsValidIndex(Index))
				{
					PrecipitationAnchorValid[Index] = 0;
				}
			}
			else
			{
				const float Angle = static_cast<float>(LayerIndex) * 2.0943951f;
				const FVector Offset(FMath::Cos(Angle) * 240.0f, FMath::Sin(Angle) * 240.0f, 0.0f);
				const FVector DesiredAnchor = FieldCenter + Offset;
				const bool bAnchorValid = PrecipitationAnchorValid.IsValidIndex(Index) &&
					PrecipitationAnchorValid[Index] != 0;
				const float RecenterDistance = PrecipitationAnchorRecenterDistance +
					static_cast<float>(LayerIndex) * PrecipitationAnchorRecenterStep;
				const bool bRecycleAnchor = !bAnchorValid ||
					FVector::DistSquared(PrecipitationAnchors[Index], DesiredAnchor) >
						FMath::Square(RecenterDistance);
				if (!bRecycleAnchor)
				{
					// Anchor still covers the player: keep the live slot running and opaque.
					// Stateless Niagara evaluates particles in component-local space. Never move or
					// rotate a live component: that would drag every visible particle with the camera.
					if (!LiveComp->IsActive()) { LiveComp->Activate(true); }
					if (LiveSlot == 0) { TargetA = 1.0f; } else { TargetB = 1.0f; }
				}
				else if (!bAnchorValid)
				{
					// First placement for this layer: nothing to cross-fade from. Fade the live
					// slot in from zero so weather onset is not an abrupt appearance. A character scene
					// fades from one place to the next itself, and it is snowing there already.
					const float Onset = bSceneSnow ? 1.0f : 0.0f;
					if (FreeComp->IsActive()) { FreeComp->DeactivateImmediate(); }
					AcWeatherDomainInternal::StartPrecipitationLayer(*LiveComp, DesiredAnchor);
					if (LiveSlot == 0) { PrecipitationOpacity[Index] = Onset; TargetA = 1.0f; }
					else { PrecipitationOpacityB[Index] = Onset; TargetB = 1.0f; }
					PrecipitationAnchors[Index] = DesiredAnchor;
					PrecipitationAnchorValid[Index] = 1;
				}
				else if (FreeOpacity > 0.05f)
				{
					// A recenter is due, but the previous crossfade for this layer is still
					// fading its retiring twin out. Keep the live slot running and defer the
					// recenter until that twin is invisible, so a sustained sprint never hard-
					// clears a still-visible field (a pop) and never overlaps two crossfades
					// (a density dip). Recenters are throttled to the crossfade duration; the
					// box depth covers the small extra travel until the handoff.
					if (!LiveComp->IsActive()) { LiveComp->Activate(true); }
					if (LiveSlot == 0) { TargetA = 1.0f; } else { TargetB = 1.0f; }
				}
				else
				{
					// Cross-fade to a fresh anchor after meaningful travel: warm the free slot
					// to full at the new center (born full via WarmupTime) and fade it in while
					// the retiring slot fades out and its particles finish (InactiveResponse
					// Complete). Complementary weights keep total density constant, so neither a
					// gap nor a density pulse shows, and a live component is still never moved.
					// The free slot is fully faded out here (guarded above), so clearing its
					// spent analytic history is invisible.
					AcWeatherDomainInternal::StartPrecipitationLayer(*FreeComp, DesiredAnchor);
					if (LiveComp->IsActive()) { LiveComp->Deactivate(); }
					if (LiveSlot == 0)
					{
						PrecipitationOpacityB[Index] = 0.0f; // free slot B fades in
						TargetB = 1.0f;
					}
					else
					{
						PrecipitationOpacity[Index] = 0.0f; // free slot A fades in
						TargetA = 1.0f;
					}
					PrecipitationLiveSlot[Index] = LiveSlot == 0 ? 1 : 0;
					PrecipitationAnchors[Index] = DesiredAnchor;
					PrecipitationAnchorValid[Index] = 1;
				}
			}

			// Advance and apply the per-slot cross-fade weights so the sum stays constant.
			const float Density = bAmbientField ? FMath::Clamp(AmbientBudget - LayerIndex, 0.0f, 1.0f) : 1.0f;
			TargetA *= Density;
			TargetB *= Density;
			const float FadeRate = 1.0f / PrecipitationCrossfadeSeconds;
			PrecipitationOpacity[Index] = FMath::FInterpConstantTo(
				PrecipitationOpacity[Index], TargetA, Dt, FadeRate);
			PrecipitationOpacityB[Index] = FMath::FInterpConstantTo(
				PrecipitationOpacityB[Index], TargetB, Dt, FadeRate);
			if (MidA) { MidA->SetScalarParameterValue(TEXT("LayerOpacity"), PrecipitationOpacity[Index]); }
			if (MidB) { MidB->SetScalarParameterValue(TEXT("LayerOpacity"), PrecipitationOpacityB[Index]); }
		}
	}
}

void UAcWeatherDomain::UpdatePrecipitation(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, float Dt)
{
	const uint8 TerrainType = CurrentTerrainType;
	EAcEnvironmentPrecipitationFamilyV1 Wanted = EAcEnvironmentPrecipitationFamilyV1::None;
	float TargetIntensity = 0.0f;
	int32 Quality = 0;
	bool bSwitchedOff = false;
	ResolvePrecipitationTarget(Ctx, Profile, Wanted, TargetIntensity, Quality, bSwitchedOff);
	// A change of family fades the presented one out before the next fades in (#7158). Weather switched off
	// clears at once; the particle field still fades out below.
	AcClimateSettle::TFamilyBlend<EPrecipitation> Blend{CurrentPrecipitation, CurrentPrecipitationIntensity};
	if (bSwitchedOff)
	{
		Blend.Intensity = 0.0f;
	}
	if (AcClimateSettle::Advance(Blend, Wanted, TargetIntensity, Dt, EPrecipitation::None))
	{
		UE_LOG(LogAcWeather, Log, TEXT("AC weather: precipitation %d terrain %u target %.2f shelter %.2f quality %d"),
			static_cast<int32>(Wanted), TerrainType, TargetIntensity, ShelterAmount, Quality);
	}
	CurrentPrecipitation = Blend.Family;
	CurrentPrecipitationIntensity = Blend.Intensity;
	const EPrecipitation Desired = CurrentPrecipitation;
	const float Intensity = CurrentPrecipitationIntensity;
	UpdatePrecipitationBindings(Ctx, Desired);

	// EnvCells retain the exterior weather state for surfaces visible through real openings, but the
	// listener-local Niagara field, impacts, and audio fade out while the player is enclosed.
	const EPrecipitation FieldDesired = Ctx.WorldPresentation().bSuppressOverworld
			? EAcEnvironmentPrecipitationFamilyV1::None : Desired;
	// The capture renders a second view of nearby geometry. Pay that cost only while
	// precipitation can consume the result; invalidation guarantees a fresh capture
	// when weather resumes after travel or an origin rebase.
	if (FieldDesired != EAcEnvironmentPrecipitationFamilyV1::None)
	{
		UpdateRoofHeightMask(Ctx, FieldDesired == EPrecipitation::Rain);
	}
	SurfaceRainIntensity = CurrentPrecipitation == EAcEnvironmentPrecipitationFamilyV1::Rain
		? Intensity : 0.0f;
	SurfaceSnowIntensity = CurrentPrecipitation == EAcEnvironmentPrecipitationFamilyV1::Snow
		? Intensity : 0.0f;
	UpdateRainImpacts(Ctx,
		FieldDesired == EPrecipitation::Rain
			? SurfaceRainIntensity : 0.0f, Dt);

	if (FieldDesired == EAcEnvironmentPrecipitationFamilyV1::None || Intensity <= 0.01f)
	{
		FadeOutPrecipitationField(Dt);
	}
	else
	{
		UpdateActivePrecipitationField(Ctx, FieldDesired, Intensity, Quality, Dt);
	}
	// PR-F: rain audio is rendered by UAcAudioDomain from the public rain seam + shelter; nothing to do here.
}
