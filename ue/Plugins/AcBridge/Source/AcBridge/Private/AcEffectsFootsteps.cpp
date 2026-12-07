// Footstep contact bursts: what the ground under a footfall is, when a foot actually lands,
// and where the burst sits. The pooled Niagara spawning lives in AcEffectsEnvironmentalParticles.

#include "AcEffectsDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"
#include "AcEnvironmentPresentationState.h"
#include "AcEnvironmentSpatialService.h"
#include "AcSurfaceResponseDomain.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

namespace
{
	const FName FootstepContactOwner(TEXT("Effects.EnvironmentalContacts"));
	constexpr uint8 PlayerBodyTrackLane = 2;

	// Global rain wetness only reaches a footfall that the sky can rain on.
	constexpr float WetContactThreshold = 0.18f;
	// Grass and forest litter soak water up; only a heavy soak throws spray.
	constexpr float SoakedContactThreshold = 0.45f;
	constexpr float RoadDustThreshold = 0.35f;
	// Below this the roof-coverage field says the foot is under a building or porch roof, which
	// means a floor, not the terrain the heightfield describes.
	constexpr float ShelteredSkyExposure = 0.5f;
	// A planted foot bone rides a few centimetres above the sole. Well above the heightfield is
	// a structure (bridge, plaza, stairs); well below it is a cellar or dungeon cell.
	constexpr float StructureClearanceCm = 45.0f;
	constexpr float BelowTerrainCm = 60.0f;
	constexpr float SnowPuffDepthM = 0.02f;
	// The planted source foot bone rides the rendered surface (measured 2-4 cm above open
	// terrain), including floors and plazas that sit above the heightfield, so bursts spawn at
	// the foot rather than at terrain height (raised onto displaced snow), lifted just clear.
	constexpr float GroundLiftCm = 1.0f;

	// Fallback cadence while plant detection finds no step (nominal feet, an unfamiliar rig):
	// one step per stride of travel, bounded to a plausible walk/run cadence, starting once
	// the detector has been quiet for FallbackSilenceStrides strides.
	constexpr float FallbackStrideCm = 120.0f;
	constexpr float FallbackMinIntervalSeconds = 0.26f;
	constexpr float FallbackMaxIntervalSeconds = 0.6f;
	constexpr float FallbackSilenceStrides = 3.0f;
	// A plant this soon after a fallback step is the same footfall seen twice.
	constexpr float PlantAfterFallbackSeconds = 0.15f;
	// A swinging foot can stall mid-descent (measured 20-30 cm up) and look like a landing to
	// the height detector. See FAcFootPlantDetectorV1::IsLandingFoot.
	constexpr float PlantLowerFootToleranceCm = 6.0f;
	constexpr float PlantMaxSlopeTangent = 1.0f;
	// The mirrored contact position lags the rendered player; lead a fallback step forward so
	// it lands under the body rather than a stride behind it. A detected plant needs no lead:
	// a planted foot is stationary in the world.
	constexpr float FallbackLeadSeconds = 0.15f;

	// Ground albedos (linear) for the dust-like families; the material lights them.
	const FLinearColor DirtTint(0.30f, 0.22f, 0.14f);
	const FLinearColor DarkSoilTint(0.20f, 0.15f, 0.10f);
	const FLinearColor RoadTint(0.36f, 0.30f, 0.22f);
	const FLinearColor YellowSandTint(0.62f, 0.50f, 0.32f);
	const FLinearColor GreySandTint(0.46f, 0.44f, 0.41f);
	// Wet mud reads darker than the ground it churns up.
	const FLinearColor MudTint(0.06f, 0.032f, 0.014f);
	const FLinearColor AshTint(0.22f, 0.21f, 0.2f);
	const FLinearColor SnowTint(0.90f, 0.92f, 0.95f);
	const FLinearColor WaterTint(0.72f, 0.78f, 0.84f);
	// Turf flicked up by a step: small dark clumps, subtle against the lit grass.
	const FLinearColor GrassTint(0.035f, 0.06f, 0.02f);
	const FLinearColor LeafTint(0.34f, 0.22f, 0.08f);

	TAutoConsoleVariable<int32> CVarFootstepDebug(
		TEXT("ac.FootstepDebug"), 0,
		TEXT("Log player footstep plant detection and surface classification (1 = plants/emits, 2 = every sample)."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarFootstepPreview(
		TEXT("ac.FootstepPreview"), 0,
		TEXT("Dev: fire one footstep burst of this class (1 dust, 2 ash, 3 leaves, 4 wet, 5 snow, 6 mud, 7 water, 8 grass) beside the player every 0.6 s; 0 stops."),
		ECVF_Default);
	constexpr float PreviewIntervalSeconds = 0.6f;
	constexpr float PreviewAheadCm = 90.0f;

	// Splashes, ripples and mud belong to the ground they hit. P3D wind drift translates a
	// whole burst component, which would slide a ripple away from its impact point, so these
	// classes do not drift as a whole; instead their airborne droplets and spray take the same
	// exposure-scaled wind as a per-particle acceleration while the ripple ignores it.
	// Airborne-only dust, ash, snow powder, leaves and grass turf keep the whole-burst drift.
	constexpr float ParticleWindResponsePerSecond = 4.0f;

	bool IsGroundBoundContact(EAcEnvironmentalContactParticleClassV1 Class)
	{
		using EClass = EAcEnvironmentalContactParticleClassV1;
		return Class == EClass::Wet || Class == EClass::Water || Class == EClass::Mud;
	}

	float ContactWindExposure(EAcEnvironmentalContactParticleClassV1 Class, float SkyExposure)
	{
		return IsGroundBoundContact(Class) ? 0.0f : SkyExposure;
	}

	FVector ContactParticleWind(EAcEnvironmentalContactParticleClassV1 Class, float SkyExposure,
		const FVector& ResolvedWindCmPerSecond)
	{
		if (!IsGroundBoundContact(Class) || !FMath::IsFinite(SkyExposure))
		{
			return FVector::ZeroVector;
		}
		return ResolvedWindCmPerSecond * (FMath::Clamp(SkyExposure, 0.0f, 1.0f) *
			ParticleWindResponsePerSecond);
	}

	FLinearColor PreviewTint(EAcEnvironmentalContactParticleClassV1 Class)
	{
		using EClass = EAcEnvironmentalContactParticleClassV1;
		switch (Class)
		{
		case EClass::Dust: return YellowSandTint;
		case EClass::Ash: return AshTint;
		case EClass::Leaves: return LeafTint;
		case EClass::Snow: return SnowTint;
		case EClass::Mud: return MudTint;
		case EClass::Grass: return GrassTint;
		default: return WaterTint;
		}
	}
}

bool FAcFootPlantDetectorV1::Advance(float HeightCm, double NowSeconds, bool bMayPlant)
{
	if (!FMath::IsFinite(HeightCm))
	{
		Reset();
		return false;
	}
	const double Dt = NowSeconds - PreviousSeconds;
	if (!bHavePrevious || Dt <= 1.0e-4)
	{
		if (!bHavePrevious)
		{
			FloorCm = HeightCm;
		}
		PreviousHeightCm = HeightCm;
		PreviousSeconds = NowSeconds;
		bHavePrevious = true;
		return false;
	}
	const float Rate = static_cast<float>((HeightCm - PreviousHeightCm) / Dt);
	PreviousHeightCm = HeightCm;
	PreviousSeconds = NowSeconds;
	FloorCm = FMath::Min(FloorCm + FloorRiseCmPerSecond * static_cast<float>(Dt), HeightCm);
	if (Rate < -DescendingCmPerSecond)
	{
		bDescending = true;
		return false;
	}
	if (!bDescending || Rate < -SettledCmPerSecond)
	{
		return false;
	}
	bDescending = false;
	if (!bMayPlant || HeightCm > FloorCm + PlantBandCm)
	{
		return false;
	}
	if (LastPlantSeconds >= 0.0 && NowSeconds - LastPlantSeconds < RefractorySeconds)
	{
		return false;
	}
	LastPlantSeconds = NowSeconds;
	return true;
}

bool FAcFootPlantDetectorV1::IsLandingFoot(const FVector& FootCm, const FVector* OtherFootCm,
	const FVector& BodyVelocityCmPerSecond, bool bGroundFollowing)
{
	if (OtherFootCm == nullptr)
	{
		return true;
	}
	const double Horizontal = BodyVelocityCmPerSecond.Size2D();
	const double SlopeTangent = bGroundFollowing && Horizontal > 1.0
		? FMath::Min(FMath::Abs(BodyVelocityCmPerSecond.Z) / Horizontal,
			static_cast<double>(PlantMaxSlopeTangent))
		: 0.0;
	const double Separation = FVector::Dist2D(FootCm, *OtherFootCm);
	return FootCm.Z <= OtherFootCm->Z + PlantLowerFootToleranceCm + SlopeTangent * Separation;
}

bool FAcFootPlantDetectorV1::IsGroundFollowing(float PreviousVerticalCmPerSecond,
	float VerticalCmPerSecond, float DeltaSeconds)
{
	if (DeltaSeconds <= SMALL_NUMBER)
	{
		return false;
	}
	return FMath::Abs(VerticalCmPerSecond - PreviousVerticalCmPerSecond) / DeltaSeconds <=
		GroundFollowMaxVerticalAccelCmPerSecond2;
}

FAcFootstepEffectV1 UAcEffectsDomain::ClassifyEnvironmentalContact(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentSpatialSampleV1& Spatial, EAcTerrainFootingV1 Footing,
	float ContactAbsoluteZ)
{
	using EClass = EAcEnvironmentalContactParticleClassV1;
	FAcFootstepEffectV1 None;
	if (!Environment.bValid || !Environment.bWeatherValid ||
		!Environment.bSpatialServicesValid || !Spatial.bValid ||
		Spatial.EnvironmentStateGeneration != Environment.EnvironmentStateGeneration)
	{
		return None;
	}
	// Interiors (dungeons, building cells) have neither terrain nor weather under foot. The
	// heightfield sample at an interior's XY describes the ground outside, so it must not leak in.
	if (Environment.bIndoors || Spatial.SkyExposure < ShelteredSkyExposure)
	{
		return None;
	}
	const float Clearance = Spatial.bTerrainHeightValid
		? ContactAbsoluteZ - Spatial.TerrainHeightAbsoluteCm : 0.0f;
	if (Clearance < -BelowTerrainCm)
	{
		return None;
	}
	const bool bOnStructure = Clearance > StructureClearanceCm;
	const float GlobalWetness = FMath::Max(
		Environment.bWetnessValid ? Environment.Wetness : 0.0f, Spatial.WetnessDriver);
	const float LocalWetness = FMath::Clamp(GlobalWetness, 0.0f, 1.0f) *
		FMath::Clamp(Spatial.SkyExposure, 0.0f, 1.0f);
	const bool bWet = LocalWetness >= WetContactThreshold;
	auto Make = [](EClass Class, const FLinearColor& Tint)
	{
		FAcFootstepEffectV1 Effect;
		Effect.Class = Class;
		Effect.Tint = Tint;
		return Effect;
	};
	const FAcFootstepEffectV1 Splash = Make(EClass::Wet, WaterTint);

	// A stone bridge or plaza is paved: rain splashes, nothing else comes off it.
	if (bOnStructure)
	{
		return bWet ? Splash : None;
	}
	if (Footing == EAcTerrainFootingV1::Water)
	{
		return Make(EClass::Water, WaterTint);
	}
	const bool bSnowDeposit = Spatial.TerrainSnowDepthM >= SnowPuffDepthM;
	if (Footing == EAcTerrainFootingV1::Ice)
	{
		return bSnowDeposit ? Make(EClass::Snow, SnowTint) : None;
	}
	if (bSnowDeposit || Footing == EAcTerrainFootingV1::Snow || Spatial.SnowClimate >= 0.5f)
	{
		return Make(EClass::Snow, SnowTint);
	}
	if (Footing == EAcTerrainFootingV1::Volcanic ||
		Environment.Precipitation == EAcEnvironmentPrecipitationFamilyV1::Ash)
	{
		return Make(EClass::Ash, AshTint);
	}
	if (Spatial.RoadWeight >= RoadDustThreshold)
	{
		return bWet ? Splash : Make(EClass::Dust, RoadTint);
	}
	switch (Footing)
	{
	case EAcTerrainFootingV1::Marsh:
		return Make(EClass::Mud, MudTint);
	case EAcTerrainFootingV1::Mud:
		return bWet ? Make(EClass::Mud, MudTint) : Make(EClass::Dust, DarkSoilTint);
	case EAcTerrainFootingV1::Dirt:
		return bWet ? Make(EClass::Mud, MudTint) : Make(EClass::Dust, DirtTint);
	case EAcTerrainFootingV1::YellowSand:
		return bWet ? None : Make(EClass::Dust, YellowSandTint);
	case EAcTerrainFootingV1::GreySand:
		return bWet ? None : Make(EClass::Dust, GreySandTint);
	case EAcTerrainFootingV1::Rock:
		return bWet ? Splash : None;
	case EAcTerrainFootingV1::Forest:
		if (LocalWetness >= SoakedContactThreshold) { return Splash; }
		return bWet ? None : Make(EClass::Leaves, LeafTint);
	case EAcTerrainFootingV1::Grass:
		return LocalWetness >= SoakedContactThreshold ? Splash : Make(EClass::Grass, GrassTint);
	default:
		break;
	}
	// Unknown terrain: only the weather is certain.
	if (bWet)
	{
		return Splash;
	}
	return Environment.Precipitation == EAcEnvironmentPrecipitationFamilyV1::Dust
		? Make(EClass::Dust, DirtTint) : None;
}

FVector UAcEffectsDomain::ResolveEnvironmentalContactSpawnPoint(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentSpatialSampleV1& Spatial, const FVector& ContactAbsoluteCm) const
{
	FVector Point = ContactAbsoluteCm;
	if (SurfaceResponse && IsOnOpenTerrain(Environment, Spatial, ContactAbsoluteCm))
	{
		// The feet walk the heightfield, but Ultra snow displaces its visible surface above
		// it; a burst left at the foot would be buried inside the drift.
		const float SnowTop = Spatial.TerrainHeightAbsoluteCm +
			SurfaceResponse->GetSnowCameraCollisionHeightCm(
				FVector2D(ContactAbsoluteCm.X, ContactAbsoluteCm.Y));
		Point.Z = FMath::Max(Point.Z, static_cast<double>(SnowTop));
	}
	// A foot under the waterline splashes at the surface, not on the riverbed (issue #1581).
	// A foot on a structure over the water (a bridge, a jetty) is above it and stays put. This
	// is not gated on the terrain clearance band: a wader is sunk below the heightfield by the
	// water depth, which is exactly the case the lift exists for.
	const bool bOutdoors = !Environment.bIndoors && Spatial.SkyExposure >= ShelteredSkyExposure;
	if (bOutdoors && Spatial.bWaterSurfaceValid && FMath::IsFinite(Spatial.WaterSurfaceAbsoluteCm))
	{
		// The flat authored surface: the waterline the client sinks the walker to.
		Point.Z = FMath::Max(Point.Z, static_cast<double>(Spatial.WaterSurfaceAbsoluteCm));
	}
	Point.Z += GroundLiftCm;
	return Point;
}

FVector UAcEffectsDomain::ResolveEnvironmentalContactGroundNormal(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentSpatialSampleV1& Spatial, const FVector& ContactAbsoluteCm)
{
	// Only a contact on the heightfield itself takes its slope; floors and platforms are level.
	return IsOnOpenTerrain(Environment, Spatial, ContactAbsoluteCm)
		? FVector(Spatial.TerrainNormal) : FVector::UpVector;
}

bool UAcEffectsDomain::IsOnOpenTerrain(const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentSpatialSampleV1& Spatial, const FVector& ContactAbsoluteCm)
{
	// A roofed or interior floor is not the heightfield, whatever the heightfield says.
	if (!Spatial.bTerrainHeightValid || Environment.bIndoors ||
		Spatial.SkyExposure < ShelteredSkyExposure)
	{
		return false;
	}
	const float Clearance = static_cast<float>(
		ContactAbsoluteCm.Z - Spatial.TerrainHeightAbsoluteCm);
	return Clearance >= -BelowTerrainCm && Clearance <= StructureClearanceCm;
}

bool UAcEffectsDomain::EmitEnvironmentalContactAt(
	const FAcEnvironmentPresentationState& Environment, uint64 TrackKey,
	uint64 ContactGeneration, const FVector& AbsoluteCm, const FVector& VelocityCmPerSecond,
	float SweepCm)
{
	FAcEnvironmentSpatialSampleV1 Spatial;
	if (!SurfaceResponse || !SurfaceResponse->QueryEnvironmentSpatialSample(
			FootstepContactOwner, Environment.EnvironmentStateGeneration, AbsoluteCm, Spatial))
	{
		++EnvironmentalContactParticleStats.SpatialRejectCount;
		return false;
	}
	const EAcTerrainFootingV1 Footing = Assets
		? Assets->FindTerrainFooting(Spatial.TerrainType) : EAcTerrainFootingV1::Unknown;
	const FAcFootstepEffectV1 Effect = ClassifyEnvironmentalContact(
		Environment, Spatial, Footing, static_cast<float>(AbsoluteCm.Z));
	if (CVarFootstepDebug.GetValueOnGameThread() > 0)
	{
		UE_LOG(LogAcObjectMirror, Log,
			TEXT("AC_FOOTSTEP classify track=0x%016llX terrain=%u footing=%d class=%d sky=%.2f road=%.2f wet=%.2f/%d driver=%.2f snow=%.3f clearance=%.1f indoors=%d"),
			static_cast<unsigned long long>(TrackKey), Spatial.TerrainType,
			static_cast<int32>(Footing), static_cast<int32>(Effect.Class), Spatial.SkyExposure,
			Spatial.RoadWeight, Environment.Wetness, Environment.bWetnessValid ? 1 : 0,
			Spatial.WetnessDriver, Spatial.TerrainSnowDepthM,
			Spatial.bTerrainHeightValid ? AbsoluteCm.Z - Spatial.TerrainHeightAbsoluteCm : -9999.0,
			Environment.bIndoors ? 1 : 0);
	}
	if (Effect.Class == EAcEnvironmentalContactParticleClassV1::None)
	{
		++EnvironmentalContactParticleStats.ClassificationRejectCount;
		return false;
	}
	// Deep enough that the foot plants under the surface and the Water domain is drawing the
	// wading wake, the wake owns the waterline (issue #1581); a splash from the submerged foot
	// would only compete with it. Without the wake (Classic water, reduced motion, low water
	// quality) the splash stays.
	float WadingDepthCm = 0.0f;
	if (IsWadingWakeDrawn() &&
		ResolveWadingDepthCm(Spatial, static_cast<float>(AbsoluteCm.Z), WadingDepthCm) &&
		WadingOwnsFootfall(Effect.Class, WadingDepthCm))
	{
		++EnvironmentalContactParticleStats.WadingSuppressedFootfallCount;
		return false;
	}
	const float YawDegrees = VelocityCmPerSecond.SizeSquared2D() > 1.0
		? FMath::RadiansToDegrees(FMath::Atan2(
			static_cast<float>(VelocityCmPerSecond.Y), static_cast<float>(VelocityCmPerSecond.X)))
		: 0.0f;
	const bool bSpawned = SpawnEnvironmentalContactParticle(Effect,
		ResolveEnvironmentalContactSpawnPoint(Environment, Spatial, AbsoluteCm), YawDegrees,
		ContactWindExposure(Effect.Class, Spatial.SkyExposure),
		ContactParticleWind(Effect.Class, Spatial.SkyExposure,
			EnvironmentalContactParticleStats.LastResolvedWindVelocityCmPerSecond),
		ResolveEnvironmentalContactGroundNormal(Environment, Spatial, AbsoluteCm));
	// Per-contact-sweep spawn telemetry; one per environmental contact event. Verbose.
	UE_LOG(LogAcObjectMirror, Verbose,
		TEXT("AC_P3C_CONTACT_INTENT track=0x%016llX class=%d generation=%llu sweep_cm=%.1f spawned=%d"),
		static_cast<unsigned long long>(TrackKey), static_cast<int32>(Effect.Class),
		static_cast<unsigned long long>(ContactGeneration), SweepCm, bSpawned ? 1 : 0);
	if (bSpawned)
	{
		++EnvironmentalContactParticleStats.EmittedCount;
		return true;
	}
	// A dropped spawn is a lost (cosmetic) contact effect -- usually a full pool. The
	// per-contact telemetry above is Verbose, so surface drops as a Warning, power-of-2
	// bucketed on the cumulative count so a full pool cannot flood.
	const uint64 Drops = EnvironmentalContactParticleStats.PoolCapacityDropCount;
	if (Drops > 0)
	{
		const uint32 Bucket = FMath::FloorLog2_64(Drops) + 1u;
		if (Bucket > EnvironmentalContactPoolDropLogBucket)
		{
			EnvironmentalContactPoolDropLogBucket = Bucket;
			UE_LOG(LogAcObjectMirror, Warning,
				TEXT("AC environmental contact particle dropped (pool full): %llu total drop(s)"),
				static_cast<unsigned long long>(Drops));
		}
	}
	return false;
}

bool UAcEffectsDomain::UpdatePlayerFootfalls(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentContactFrame& Contacts, float NowSeconds, int32& InOutEmissions,
	int32 MaxEmissions)
{
	const FAcEnvironmentFootContactV1* Feet[2] = { nullptr, nullptr }; // left, right
	for (const FAcEnvironmentFootContactV1& Foot : Contacts.PlayerFeet)
	{
		float SweepCm = 0.0f;
		if (IsAcceptedEnvironmentalFootContact(Foot, SweepCm))
		{
			Feet[Foot.bRight ? 1 : 0] = &Foot;
		}
	}
	const FAcEnvironmentFootContactV1* Representative = Feet[0] ? Feet[0] : Feet[1];
	if (Representative == nullptr)
	{
		PlayerFootfalls = FPlayerFootfallState();
		return false;
	}
	if (PlayerFootfalls.ObjectId != Representative->SourceObjectId)
	{
		PlayerFootfalls = FPlayerFootfallState();
		PlayerFootfalls.ObjectId = Representative->SourceObjectId;
	}

	const FAcEnvironmentMoverContactV1* Body = nullptr;
	for (const FAcEnvironmentMoverContactV1& Mover : Contacts.Movers)
	{
		if (Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody &&
			Mover.SourceObjectId == Representative->SourceObjectId &&
			Mover.ObjectEpoch == Representative->ObjectEpoch)
		{
			Body = &Mover;
			break;
		}
	}
	const bool bMoving = Body != nullptr && Body->bSourceMoving;
	const FVector Velocity = Body ? Body->VelocityCmPerSecond : FVector::ZeroVector;
	// Height relative to the body so slopes do not read as steps; the body position's lag is a
	// near-constant offset the detector's floor absorbs.
	const double BodyZ = Body ? Body->EndAbsoluteCm.Z : 0.0;
	const bool bGroundFollowing = Body != nullptr && Body->bHasSweep &&
		PlayerFootfalls.PreviousVelocitySeconds >= 0.0f &&
		FAcFootPlantDetectorV1::IsGroundFollowing(PlayerFootfalls.PreviousVerticalCmPerSecond,
			static_cast<float>(Velocity.Z), NowSeconds - PlayerFootfalls.PreviousVelocitySeconds);
	if (Body != nullptr && Body->bHasSweep)
	{
		PlayerFootfalls.PreviousVerticalCmPerSecond = static_cast<float>(Velocity.Z);
		PlayerFootfalls.PreviousVelocitySeconds = NowSeconds;
	}
	else
	{
		PlayerFootfalls.PreviousVelocitySeconds = -1.0f;
	}
	const int32 Debug = CVarFootstepDebug.GetValueOnGameThread();

	bool bPlanted[2] = { false, false };
	bool bPlantCapable = false;
	FAcFootPlantDetectorV1* Detectors[2] = { &PlayerFootfalls.Left, &PlayerFootfalls.Right };
	for (int32 Side = 0; Side < 2; ++Side)
	{
		// Only real source bones animate a gait; the nominal fallback feet glide with the body.
		if (Feet[Side] == nullptr ||
			Feet[Side]->Confidence != EAcEnvironmentContactConfidenceV1::LegacySourceBone)
		{
			Detectors[Side]->Reset();
			continue;
		}
		bPlantCapable = true;
		const float HeightCm = static_cast<float>(Feet[Side]->FootAbsoluteCm.Z - BodyZ);
		const FAcEnvironmentFootContactV1* Other = Feet[1 - Side];
		const bool bLanding = FAcFootPlantDetectorV1::IsLandingFoot(Feet[Side]->FootAbsoluteCm,
			Other ? &Other->FootAbsoluteCm : nullptr, Velocity, bGroundFollowing);
		bPlanted[Side] = Detectors[Side]->Advance(HeightCm, NowSeconds, bLanding);
		if (Debug >= 2)
		{
			UE_LOG(LogAcObjectMirror, Log,
				TEXT("AC_FOOTSTEP sample t=%.3f side=%d h=%.2f floor=%.2f moving=%d speed=%.0f plant=%d"),
				NowSeconds, Side, HeightCm, Detectors[Side]->FloorCm, bMoving ? 1 : 0,
				Velocity.Size2D(), bPlanted[Side] ? 1 : 0);
		}
	}
	const int32 Preview = CVarFootstepPreview.GetValueOnGameThread();
	if (Preview > 0 && Preview <= static_cast<int32>(EAcEnvironmentalContactParticleClassV1::Grass) &&
		(PreviewLastSeconds < 0.0f || NowSeconds - PreviewLastSeconds >= PreviewIntervalSeconds))
	{
		PreviewLastSeconds = NowSeconds;
		FAcFootstepEffectV1 Effect;
		Effect.Class = static_cast<EAcEnvironmentalContactParticleClassV1>(Preview);
		Effect.Tint = PreviewTint(Effect.Class);
		const FVector FeetMid = Feet[0] && Feet[1]
			? (Feet[0]->FootAbsoluteCm + Feet[1]->FootAbsoluteCm) * 0.5 : Representative->FootAbsoluteCm;
		// Place it beside the character from the camera's point of view, where the body cannot
		// hide it.
		FVector Ahead(1.0, 0.0, 0.0);
		UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
		if (APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr)
		{
			if (Controller->PlayerCameraManager)
			{
				const FRotator View = Controller->PlayerCameraManager->GetCameraRotation();
				Ahead = FRotator(0.0, View.Yaw + 90.0, 0.0).Vector();
			}
		}
		FAcEnvironmentSpatialSampleV1 Spatial;
		const FVector Point = FeetMid + Ahead * PreviewAheadCm;
		if (SurfaceResponse && SurfaceResponse->QueryEnvironmentSpatialSample(FootstepContactOwner,
			Environment.EnvironmentStateGeneration, Point, Spatial))
		{
			const FVector SpawnPoint =
				ResolveEnvironmentalContactSpawnPoint(Environment, Spatial, Point);
			const bool bSpawned = SpawnEnvironmentalContactParticle(Effect, SpawnPoint, 0.0f,
				ContactWindExposure(Effect.Class, Spatial.SkyExposure),
				ContactParticleWind(Effect.Class, Spatial.SkyExposure,
					EnvironmentalContactParticleStats.LastResolvedWindVelocityCmPerSecond),
				ResolveEnvironmentalContactGroundNormal(Environment, Spatial, Point));
			UE_LOG(LogAcObjectMirror, Log, TEXT("AC_FOOTSTEP preview class=%d at=%s lift=%.1f spawned=%d"),
				Preview, *SpawnPoint.ToCompactString(), SpawnPoint.Z - Point.Z, bSpawned ? 1 : 0);
		}
	}
	if (!bMoving)
	{
		// Idle weight shifts are not steps.
		PlayerFootfalls.MovingSinceSeconds = -1.0f;
		return true;
	}
	if (PlayerFootfalls.MovingSinceSeconds < 0.0f)
	{
		PlayerFootfalls.MovingSinceSeconds = NowSeconds;
	}

	const uint64 TrackKey =
		(static_cast<uint64>(Representative->SourceObjectId) << 8) | PlayerBodyTrackLane;
	auto Step = [&](const FAcEnvironmentFootContactV1& Foot, bool bFallback)
	{
		(bFallback ? PlayerFootfalls.LastFallbackSeconds : PlayerFootfalls.LastPlantSeconds) =
			NowSeconds;
		if (InOutEmissions >= MaxEmissions)
		{
			return;
		}
		FVector Point = Foot.FootAbsoluteCm;
		if (bFallback)
		{
			FVector Lead = Velocity * FallbackLeadSeconds;
			Lead.Z = 0.0;
			Point += Lead;
		}
		const bool bSpawned = EmitEnvironmentalContactAt(Environment, TrackKey,
			Contacts.ContactGeneration, Point, Velocity, 0.0f);
		if (Debug >= 1)
		{
			UE_LOG(LogAcObjectMirror, Log, TEXT("AC_FOOTSTEP step t=%.3f side=%d fallback=%d spawned=%d"),
				NowSeconds, Foot.bRight ? 1 : 0, bFallback ? 1 : 0, bSpawned ? 1 : 0);
		}
		if (bSpawned)
		{
			++InOutEmissions;
			++(bFallback ? EnvironmentalContactParticleStats.FallbackEmissionCount
				: EnvironmentalContactParticleStats.PlantEmissionCount);
		}
	};
	auto Since = [NowSeconds](float Seconds)
	{
		return Seconds < 0.0f ? TNumericLimits<float>::Max() : NowSeconds - Seconds;
	};
	for (int32 Side = 0; Side < 2; ++Side)
	{
		if (bPlanted[Side])
		{
			if (Since(PlayerFootfalls.LastFallbackSeconds) < PlantAfterFallbackSeconds)
			{
				// Still a detected step: it keeps the fallback quiet.
				PlayerFootfalls.LastPlantSeconds = NowSeconds;
				continue;
			}
			Step(*Feet[Side], false);
		}
	}

	const float Speed = static_cast<float>(Velocity.Size2D());
	const float Interval = FMath::Clamp(FallbackStrideCm / FMath::Max(Speed, 1.0f),
		FallbackMinIntervalSeconds, FallbackMaxIntervalSeconds);
	// Plant-capable feet get the detector's silence window, counted from the later of the last
	// plant and the start of this movement; nominal feet have no detector and step at once.
	const float DetectorSilence = bPlantCapable
		? FMath::Min(Since(PlayerFootfalls.LastPlantSeconds),
			Since(PlayerFootfalls.MovingSinceSeconds))
		: TNumericLimits<float>::Max();
	if (DetectorSilence >= Interval * FallbackSilenceStrides &&
		Since(PlayerFootfalls.LastFallbackSeconds) >= Interval)
	{
		const int32 Side = PlayerFootfalls.bNextFallbackRight ? 1 : 0;
		const FAcEnvironmentFootContactV1* Foot = Feet[Side] ? Feet[Side] : Representative;
		PlayerFootfalls.bNextFallbackRight = !PlayerFootfalls.bNextFallbackRight;
		Step(*Foot, true);
	}
	return true;
}
