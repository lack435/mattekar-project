#pragma once

#include "AcWaterBuild.h"
#include "AcWaterInteractionField.h"
#include "Materials/MaterialInstanceDynamic.h"

// Definitions shared across the UAcWaterDomain translation units. The class is declared once in
// the public header and implemented across several .cpp files (the domain core, the rendition
// participant, the async staging pipeline, and the underwater pass). Its nested types are defined
// out of line here so every unit shares one definition (ODR), and the file-local wave-recipe
// helpers live here in namespace AcWaterDomainInternal because both the staging build and a test
// accessor use them. The module uses unity builds, so callers qualify the helpers explicitly
// rather than a file-scope using-directive.

#include "AcWaterDomain.h"
#include "AcSurfaceResponseDomain.h" // FWaterRainRouteHandleV1, FWaterSurfaceResponseHandleV1
#include "AcWorldStreamer.h"         // FAcWaterTerrainOwnershipBindingV1
#include "HAL/CriticalSection.h"
#include "Containers/Queue.h"

// Shared across the staging and rendition-participant TUs (formerly a file-local
// DEFINE_LOG_CATEGORY_STATIC in the monolith); defined once in AcWaterDomainStaging.cpp.
DECLARE_LOG_CATEGORY_EXTERN(LogAcWaterDomain, Log, All);

namespace AcWaterDomainInternal
{
	struct FAcWaterWakePolicyV1
	{
		/** Follow the player's body through the water. The wading sound needs it, so no graphics or
		 *  motion setting turns it off (issue #9299). */
		bool bTrackPlayer = false;
		bool bDrawPlayerWake = false;
		bool bCreatureWakes = false;
	};

	inline FAcWaterWakePolicyV1 ResolveWakePolicy(bool bDedicated, bool bReducedMotion, EAcWaterQuality Quality)
	{
		FAcWaterWakePolicyV1 Policy;
		Policy.bTrackPlayer = bDedicated;
		Policy.bDrawPlayerWake = bDedicated && !bReducedMotion && Quality >= EAcWaterQuality::Medium;
		Policy.bCreatureWakes = bDedicated && !bReducedMotion && Quality >= EAcWaterQuality::High;
		return Policy;
	}
}

struct UAcWaterDomain::FCandidate
{
	TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Artifacts;
	TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> AcwtBytes;
	TMap<uint32, TArray<FAcWaterDigest>> TilesByLandblock;
	TArray<uint8> TargetKey;
	FString ProviderCandidateIdentity;
	FString PackId;
	FString RouteDefinitionPath;
	FString RouteMaterialPath;
	FString SurfaceResponseMaterialPath;
	uint64 CatalogEpoch = 0;
	uint8 EffectiveRendition = 0;
	uint8 ProviderRole = 0;
};

/** Per-stamp material parameter names, formatted once: formatting them per component per frame
 *  was the dominant stationary cost of the surface binding pass. */
struct FAcWaterStampParameterNames
{
	FName PosRadius;
	FName Radius;
	FName DirKind;
	FName Kind;
};
inline const TArray<FAcWaterStampParameterNames>& WaterStampParameterNames()
{
	static const TArray<FAcWaterStampParameterNames> Names = []()
	{
		TArray<FAcWaterStampParameterNames> Built;
		for (uint32 Index = 0; Index < FAcWaterInteractionFieldV1::MaxShaderStamps; ++Index)
		{
			FAcWaterStampParameterNames& Entry = Built.AddDefaulted_GetRef();
			Entry.PosRadius = *FString::Printf(TEXT("WaterStamp%u_PosRadius"), Index);
			Entry.Radius = *FString::Printf(TEXT("WaterStamp%u_Radius"), Index);
			Entry.DirKind = *FString::Printf(TEXT("WaterStamp%u_DirKind"), Index);
			Entry.Kind = *FString::Printf(TEXT("WaterStamp%u_Kind"), Index);
		}
		return Built;
	}();
	return Names;
}

/** The surface-response material parameters last written for one dedicated region. The
 *  per-frame binding pass rewrites the components only when this changes (the weather clock is
 *  a MPC_AcWeather parameter written once per frame, not a MID parameter), so a stationary
 *  frame writes nothing per component instead of about thirty plus formatted stamp names. */
struct FAcWaterAppliedSurfaceBinding
{
	// The surface wind and the horizon tint scale are MPC_AcWeather parameters like the clock
	// (issue #1268): global values written once per frame, never per MID, so they are not here.
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> Mids;
	float RainIntensity = 0.0f;
	float Exposure = 0.0f;
	float ReducedMotion = 0.0f;
	float SpecularOverride = 0.0f;
	float RoughnessOverride = 0.0f;
	uint64 CursorEpoch = 0;
	uint64 CursorId = 0;
	FLinearColor NeighborOwners = FLinearColor::Transparent;
	float WakeGate = 0.0f;
	float RingGate = 0.0f;
	int32 StampCount = -1;
	FLinearColor StampPosRadius[FAcWaterInteractionFieldV1::MaxShaderStamps];
	FLinearColor StampDirKind[FAcWaterInteractionFieldV1::MaxShaderStamps];

	bool operator==(const FAcWaterAppliedSurfaceBinding& Other) const
	{
		if (Mids != Other.Mids || RainIntensity != Other.RainIntensity ||
			Exposure != Other.Exposure || ReducedMotion != Other.ReducedMotion ||
			SpecularOverride != Other.SpecularOverride ||
			RoughnessOverride != Other.RoughnessOverride || CursorEpoch != Other.CursorEpoch ||
			CursorId != Other.CursorId || NeighborOwners != Other.NeighborOwners ||
			WakeGate != Other.WakeGate || RingGate != Other.RingGate ||
			StampCount != Other.StampCount)
		{
			return false;
		}
		for (uint32 Index = 0; Index < FAcWaterInteractionFieldV1::MaxShaderStamps; ++Index)
		{
			if (StampPosRadius[Index] != Other.StampPosRadius[Index] ||
				StampDirKind[Index] != Other.StampDirKind[Index])
			{
				return false;
			}
		}
		return true;
	}
	bool operator!=(const FAcWaterAppliedSurfaceBinding& Other) const { return !(*this == Other); }
};

struct UAcWaterDomain::FStagedLandblock
{
	FAcWaterTileStagePlan Plan;
	FAcWaterTerrainOwnershipBindingV1 OwnershipBinding;
	TArray<uint8> PayloadBytes;
	uint64 Generation = 0;
	FString ProviderCandidateIdentity;
	bool bHasOwnershipBinding = false;
	bool bDedicatedCommitted = false;
	// Issue #1164: the region is terrain-derived (no ACWM region / ACWT tile; the binding and the
	// flat sheet come from the landblock's terrain record). Plan/PayloadBytes are empty.
	bool bTerrainDerived = false;
	// Issue #8567: sea surfaces carry both a subdivided WPO near mesh and a coarse wave-free far
	// mesh so distant sea tiles skip vertex displacement and RenderVelocities at every quality tier.
	bool bSeaMesh = false;
	bool bUsingFarSeaLod = false;
	TWeakObjectPtr<AActor> SurfaceActor;
	TArray<TWeakObjectPtr<class UAcUploadedMeshComponent>> NearComponents;
	TArray<TWeakObjectPtr<class UAcUploadedMeshComponent>> FarComponents;
	int32 ComponentCount = 0;
	// ADR 0031 section 5/7: the rain-route cursor transferred to DedicatedWater and the typed
	// surface-response handle composed over it. Both are set at commit and released on inverse.
	FWaterRainRouteHandleV1 RainRouteHandle;
	FWaterSurfaceResponseHandleV1 SurfaceResponseHandle;
	// Representative absolute-Z (cm) of this region's base surface, for the P3B wake/rain
	// surface-proximity gate. Absolute-UE Z equals AC Z, so this is a mean of the tile BaseZcm.
	float RegionBaseZcm = 0.0f;
	// ADR 0031 P4A: the [Min,Max] envelope of the region's per-vertex BaseZcm. The underwater
	// verdict drives entry/exit off this envelope (not the mean), so it provably contains the true
	// BaseSurfaceZ under the camera; a region is admitted only if the spread is small (near-level).
	float RegionBaseZMinCm = 0.0f;
	float RegionBaseZMaxCm = 0.0f;
	// ADR 0031 P4A: fail-closed underwater eligibility. True only after a successful
	// CommitDedicatedSurface; set false at the head of every fallible teardown/clear for this
	// region before the fallible work, so a failed release (stale bDedicatedCommitted) cannot
	// re-enable the pass.
	bool bUnderwaterEligible = false;
	/** Last parameter set written to SurfaceActor's components; see FAcWaterAppliedSurfaceBinding. */
	FAcWaterAppliedSurfaceBinding AppliedBinding;
};

struct UAcWaterDomain::FCompletion
{
	FAcWaterTileStagePlan Plan;
	FAcWaterTerrainOwnershipBindingV1 OwnershipBinding;
	TArray<uint8> PayloadBytes;
	FString Error;
	FString ProviderCandidateIdentity;
	uint64 Generation = 0;
	uint32 Landblock = 0;
	bool bCancelled = false;
	bool bHasOwnershipBinding = false;
	bool bSeaMesh = false;
	// Built on the worker for a completion with an ownership binding.
	bool bHasPlanes = false;
	AcWaterBuild::FPlanes Planes;
	AcWaterBuild::FSurface Surface;
	FString SurfaceError;
};

struct UAcWaterDomain::FAsyncState
{
	FCriticalSection Mutex;
	TQueue<TUniquePtr<FCompletion>, EQueueMode::Mpsc> Completed;
};

namespace AcWaterDomainInternal
{
	// ADR 0031 section 5 neutral/base WaterSurfaceResponseV1 inputs. Pure so the quality/validity
	// gating can be unit-tested without publishing a live environment state.
	struct FAcWaterResponseInputsV1
	{
		FVector2D Wind = FVector2D::ZeroVector;
		float RainIntensity = 0.0f;
		float Exposure = 0.0f;
		float Clock = 0.0f;
		float ReducedMotion = 0.0f;
		bool bRainResponse = false;
	};

	inline FAcWaterResponseInputsV1 ComputeDedicatedResponseInputs(
		const FAcEnvironmentPresentationState& Environment, bool bReduceMotion)
	{
		FAcWaterResponseInputsV1 Inputs;
		Inputs.ReducedMotion = bReduceMotion ? 1.0f : 0.0f;
		// Invalid environment removes dynamic weather response rather than inventing wind/rain.
		if (!Environment.bValid || !Environment.bWeatherValid)
		{
			return Inputs;
		}
		// Wind and clock feed wave phase (ADR 0031 section 6, P3) and are capped by reduced
		// motion, not by Weather Effects / Surface Detail. The rain response is the ADR 0016
		// shared work that Weather Effects Off or Surface Detail Off disables (ADR 0031 section 5),
		// leaving the neutral baseline surface.
		Inputs.Wind = Environment.SurfaceWind;
		Inputs.Clock = static_cast<float>(Environment.WeatherClockSeconds);
		const bool bWeatherEffectsOn =
			Environment.Quality.WeatherEffects >= EAcWeatherEffectsQualityV1::High;
		const bool bSurfaceDetailOn =
			Environment.Quality.SurfaceDetail != EAcSurfaceDetailV1::Off;
		Inputs.bRainResponse = bWeatherEffectsOn && bSurfaceDetailOn;
		if (Inputs.bRainResponse)
		{
			Inputs.Exposure = Environment.ExteriorExposure;
			Inputs.RainIntensity = Environment.RainIntensity * Environment.ExteriorExposure;
		}
		return Inputs;
	}

	/** Issue #7686: integrate freshwater wind-wavelet drift phase from instantaneous wind velocity
	 *  instead of multiplying total weather clock by wind speed (which causes surges/reversals
	 *  whenever wind strength or direction interpolates). */
	inline FVector2D AdvanceWaterWindDrift(
		FVector2D CurrentDrift, double DeltaSeconds, const FVector2D& Wind, float ReducedMotion)
	{
		if (!FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.0)
		{
			return CurrentDrift;
		}
		const double ClampedDt = FMath::Min(DeltaSeconds, 0.25);
		const double VelScale = FMath::Lerp(
			1.0, 0.4, static_cast<double>(FMath::Clamp(ReducedMotion, 0.0f, 1.0f)));
		const double WindLen = Wind.Size();
		const FVector2D WindDir = (WindLen > 1e-4)
			? (Wind / WindLen)
			: FVector2D(0.82, 0.57).GetSafeNormal();
		const double WindBoost = FMath::SmoothStep(0.35, 1.0, FMath::Clamp(WindLen, 0.0, 1.0));
		const double DriftSpeed = 1.0 + 2.4 * WindBoost + 2.6 * WindBoost * WindBoost;
		FVector2D Next = CurrentDrift + WindDir * (DriftSpeed * VelScale * ClampedDt);
		// Exact common multiple of AcWorldValueNoise2's 4096-cell period and all breeze octave
		// multipliers (each a multiple of 0.005 = 1/200), so wrapping is bit-exact.
		constexpr double WrapPeriod = 200.0 * 4096.0;
		Next.X = FMath::Fmod(Next.X, WrapPeriod);
		Next.Y = FMath::Fmod(Next.Y, WrapPeriod);
		return Next;
	}

	// Issue #8567: quality-scaled distance thresholds (cm) for swapping sea tiles to the coarse,
	// wave-free far representation, plus hysteresis (20 m half-band) and the 80 m WPO taper band
	// immediately inside the swap distance so near and far tiles join with zero step or pop.
	struct FAcFarSeaDistanceRangeCm
	{
		float EnterFarCm = 54000.0f;
		float ExitFarCm = 50000.0f;
		float FadeStartCm = 44000.0f;
		float FadeEndCm = 52000.0f;
	};

	inline FAcFarSeaDistanceRangeCm ComputeFarSeaDistanceRangeCm(
		EAcWaterQuality Quality, float OverrideMeters)
	{
		float BaseMeters = 520.0f;
		if (FMath::IsFinite(OverrideMeters) && OverrideMeters >= 0.0f)
		{
			BaseMeters = OverrideMeters;
		}
		else
		{
			switch (Quality)
			{
			case EAcWaterQuality::Low:    BaseMeters = 250.0f; break;
			case EAcWaterQuality::Medium: BaseMeters = 380.0f; break;
			case EAcWaterQuality::High:   BaseMeters = 520.0f; break;
			case EAcWaterQuality::Ultra:  BaseMeters = 700.0f; break;
			default:                      BaseMeters = 520.0f; break;
			}
		}
		constexpr float HysteresisHalfBandCm = 2000.0f;
		constexpr float TaperWidthCm = 8000.0f;
		const float BaseCm = FMath::Max(0.0f, BaseMeters) * 100.0f;
		FAcFarSeaDistanceRangeCm Range;
		if (BaseCm <= 0.0f)
		{
			Range.EnterFarCm = 0.0f;
			Range.ExitFarCm = -1.0f;
			Range.FadeStartCm = 0.0f;
			Range.FadeEndCm = 0.0f;
			return Range;
		}
		Range.EnterFarCm = BaseCm + HysteresisHalfBandCm;
		Range.ExitFarCm = FMath::Max(0.0f, BaseCm - HysteresisHalfBandCm);
		Range.FadeEndCm = BaseCm;
		Range.FadeStartCm = FMath::Max(0.0f, BaseCm - TaperWidthCm);
		return Range;
	}

	/** Nearest-point horizontal distance (cm) from an absolute UE camera position to a water
	 *  region's AC bounding rectangle (UE X = AC X, UE Y = -AC Y). Zero when inside the block. */
	inline float HorizontalDistanceToRegionBoundsCm(
		const FVector& AbsoluteCameraCm, const FAcWaterTerrainOwnershipBindingV1& Binding)
	{
		const double AcXcm = AbsoluteCameraCm.X;
		const double AcYcm = -AbsoluteCameraCm.Y;
		const double Dx = FMath::Max(0.0, FMath::Max(
			static_cast<double>(Binding.MinimumXcm) - AcXcm,
			AcXcm - static_cast<double>(Binding.MaximumXcm)));
		const double Dy = FMath::Max(0.0, FMath::Max(
			static_cast<double>(Binding.MinimumYcm) - AcYcm,
			AcYcm - static_cast<double>(Binding.MaximumYcm)));
		return static_cast<float>(FMath::Sqrt(Dx * Dx + Dy * Dy));
	}

	/** Issue #8567: wave-free far-sea material instance (WaterWaveWpoEnabled = False) and helpers
	 *  defined in AcWaterDomainSeaLod.cpp. */
	inline constexpr const TCHAR* FarSeaSurfaceMaterialPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/MI_AcWaterSurface_Far.MI_AcWaterSurface_Far");
	float GetFarSeaDistanceOverrideM();
	void ApplySeaLodVisibility(
		const TArray<TWeakObjectPtr<class UAcUploadedMeshComponent>>& NearComponents,
		const TArray<TWeakObjectPtr<class UAcUploadedMeshComponent>>& FarComponents,
		bool bUseFar);
	/** A registered water component of Root that draws Section with Material and touches nothing else. */
	class UAcUploadedMeshComponent& AddWaterMesh(
		AActor& Actor, USceneComponent& Root, UMaterialInstanceDynamic& Material, const FProcMeshSection& Section);

	constexpr int32 MaxWaterWaveBandsV1 = 3;
	// Issue #1164: the runtime-only body class of a terrain-derived water region (the open sea,
	// standing fresh water, the offline-unmanaged remainder). Outside the ACWB v1 class space
	// (1..7, 255), never serialized; it only selects the wave recipe below. Per-type depth
	// scaling (deep sea vs shallows vs standing water) rides the shore texture's B channel, not
	// separate classes, so adjacent types ramp instead of switching recipe at a hard edge.
	constexpr uint8 TerrainDerivedSeaBodyClass = 8;
	// Landblock words ascending, or with a focus (the arrival while a loading hold covers the world, #8607)
	// nearest it first (Chebyshev distance), then ascending.
	inline void SortNearestFirst(TArray<uint32>& Landblocks, uint32 Focus)
	{
		const auto Distance = [Focus](uint32 Landblock)
		{
			return Focus == 0 ? 0 : FMath::Max(FMath::Abs(int32((Landblock >> 8) & 0xFFu) - int32((Focus >> 8) & 0xFFu)),
				FMath::Abs(int32(Landblock & 0xFFu) - int32(Focus & 0xFFu)));
		};
		Landblocks.Sort([&Distance](uint32 Left, uint32 Right)
		{
			const int32 LeftDistance = Distance(Left);
			const int32 RightDistance = Distance(Right);
			return LeftDistance != RightDistance ? LeftDistance < RightDistance : Left < Right;
		});
	}

	struct FAcWaterWaveBandV1
	{
		float AmplitudeCm = 0.0f;
		float WavelengthCm = 1000.0f;
		float DirectionRad = 0.0f;
	};

	// Issue #1632: both dedicated meshes (ACWT tiles and terrain-derived sheets) carry one vertex
	// per 24 m AC landcell. That grid can only displace wavelengths above 48 m (Nyquist), so the
	// chop bands (1.8-18 m, and the ~9 m / ~3 m noise that bends their phase) shade the per-pixel
	// normal only. Vertex displacement comes from the swell alone, which must span at least four
	// cells so the piecewise-linear surface stays within ~30% of the sine.
	constexpr float DedicatedWaterVertexSpacingCm = 2400.0f;
	constexpr float MinimumGeometricWavelengthCm = 4.0f * DedicatedWaterVertexSpacingCm;

	// Issue #1632: one long open-water swell shared by Ocean/coastal and the terrain-derived sea.
	// It is the only vertex displacement: 160 m (6.7 cells), 15 cm, advancing at the deep-water
	// rate (period ~10 s). The material evaluates it without the body phase seed, wind blend or
	// noise, so ACWM ocean bodies and the derived sea meet on one continuous swell. It is kept
	// small because the client sinks a wader to the flat authored waterline; the shore fade and
	// the shallows type weight shrink it further at wading depth.
	constexpr FAcWaterWaveBandV1 OpenWaterSwellV1{15.0f, 16000.0f, 0.35f};

	struct FAcWaterWaveRecipeV1
	{
		FAcWaterWaveBandV1 Bands[MaxWaterWaveBandsV1];
		// Issue #1632: geometric swell (the WaterWaveSwell material vector). Amplitude 0 = flat
		// geometry, the normal-only chop above still moves.
		FAcWaterWaveBandV1 Swell{0.0f, MinimumGeometricWavelengthCm, 0.0f};
		float CrestTroughCm = 0.0f;
		float PhaseVelocity = 0.0f;
		float NormalStrength = 0.0f;
		float ShoreFade01 = 0.5f;
		// Issue #1119: per-class shore foam strength (the WaterFoamClassGate material scalar).
		// Ocean/coastal wants a full band, a still lake only a hint, the minimal classes none.
		float FoamStrength01 = 0.0f;
	};

	inline FAcWaterWaveRecipeV1 SelectWaterWaveRecipe(uint8 BodyClass)
	{
		FAcWaterWaveRecipeV1 Recipe;
		switch (BodyClass)
		{
		case 1: // Ocean/coastal: a few directional low-frequency chop bands over the swell.
			Recipe.Bands[0] = {40.0f, 1200.0f, 0.30f};
			Recipe.Bands[1] = {22.0f, 700.0f, 1.10f};
			Recipe.Bands[2] = {12.0f, 380.0f, -0.60f};
			Recipe.Swell = OpenWaterSwellV1;
			Recipe.CrestTroughCm = 90.0f;
			Recipe.PhaseVelocity = 120.0f;
			Recipe.NormalStrength = 0.60f;
			Recipe.ShoreFade01 = 0.50f;
			Recipe.FoamStrength01 = 1.0f;
			break;
		case 2: // Lake: fetch-limited, crisp wind ripples, no ocean surf foam (#7686).
			Recipe.Bands[0] = {5.5f, 440.0f, 0.20f};
			Recipe.Bands[1] = {3.0f, 220.0f, 1.35f};
			Recipe.Bands[2] = {1.2f, 98.0f, -0.75f};
			Recipe.CrestTroughCm = 14.0f;
			Recipe.PhaseVelocity = 40.0f;
			Recipe.NormalStrength = 0.28f;
			Recipe.ShoreFade01 = 0.60f;
			Recipe.FoamStrength01 = 0.0f;
			break;
		case 3: // River/stream: flowing ripples without ocean swash foam (#7686). Flow DIRECTION
			// binding stays deferred (ADR 0031 P4C), while the hierarchical bands and noise phase
			// offset keep the surface visibly moving without cross-hatch or beach surf bands.
			Recipe.Bands[0] = {6.0f, 640.0f, 0.20f};
			Recipe.Bands[1] = {3.0f, 270.0f, 1.05f};
			Recipe.Bands[2] = {1.4f, 115.0f, -0.70f};
			Recipe.CrestTroughCm = 12.0f;
			Recipe.PhaseVelocity = 52.0f;
			Recipe.NormalStrength = 0.30f;
			Recipe.ShoreFade01 = 0.60f;
			Recipe.FoamStrength01 = 0.0f;
			break;
		case TerrainDerivedSeaBodyClass: // Issue #1164: the open sea (terrain-derived).
			// Deep-water swell: the coastal recipe's band family with longer wavelengths, so the
			// sea reads as rolling swell rather than the channel's chop, and a slightly larger
			// crest bound. Every derived texel multiplies amplitude by its type weight (deep 1.0
			// .. standing fresh 0.3, AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight); swell and
			// shore foam additionally gate on sea types (> 0.35) in M_AcWaterSurface so standing
			// fresh ponds (0x11) get calm ripples and zero ocean surf (#7686).
			Recipe.Bands[0] = {44.0f, 1800.0f, 0.30f};
			Recipe.Bands[1] = {24.0f, 950.0f, 1.10f};
			Recipe.Bands[2] = {12.0f, 460.0f, -0.60f};
			Recipe.Swell = OpenWaterSwellV1;
			Recipe.CrestTroughCm = 100.0f;
			Recipe.PhaseVelocity = 140.0f;
			Recipe.NormalStrength = 0.60f;
			Recipe.ShoreFade01 = 0.50f;
			Recipe.FoamStrength01 = 1.0f;
			break;
		case 4: // Pond/pool: calm fine wind ripples, no seafoam (#7686).
			Recipe.Bands[0] = {2.2f, 240.0f, 0.25f};
			Recipe.Bands[1] = {1.0f, 110.0f, 1.45f};
			Recipe.CrestTroughCm = 4.0f;
			Recipe.PhaseVelocity = 24.0f;
			Recipe.NormalStrength = 0.22f;
			Recipe.ShoreFade01 = 0.70f;
			Recipe.FoamStrength01 = 0.0f;
			break;
		case 5: // Wetland/shallow: minimal calm marsh surface, no seafoam (#7686).
			Recipe.Bands[0] = {1.4f, 220.0f, 0.0f};
			Recipe.Bands[1] = {0.7f, 95.0f, 1.30f};
			Recipe.CrestTroughCm = 3.0f;
			Recipe.PhaseVelocity = 18.0f;
			Recipe.NormalStrength = 0.14f;
			Recipe.ShoreFade01 = 0.70f;
			Recipe.FoamStrength01 = 0.0f;
			break;
		default: // Interior, Special fluid, Unknown: still.
			break;
		}
		return Recipe;
	}

	// Stable per-body phase offset in [0,1) from the canonical body-id digest, so distinct bodies
	// do not share a global phase while all tiles of one body share this seed (and thus phase).
	// Mixes the full 32-byte digest (FNV-1a) so distinct ids do not collide on a few bytes.
	inline float ComputeBodyPhaseSeed(const FAcWaterDigest& BodyId)
	{
		uint32 Hash = 2166136261u;
		for (int32 Index = 0; Index < BodyId.Bytes.Num(); ++Index)
		{
			Hash = (Hash ^ static_cast<uint32>(BodyId.Bytes[Index])) * 16777619u;
		}
		return static_cast<float>(Hash) / static_cast<float>(MAX_uint32);
	}
}
