#pragma once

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
	// Issue #1581: the player's wading wake (AcWaterWake.ush); all zero (off) on a region the
	// player is not near.
	FLinearColor WakeBody = FLinearColor::Transparent;
	FLinearColor WakeMotion = FLinearColor::Transparent;
	FLinearColor WakeShape = FLinearColor::Transparent;
	FLinearColor WakeCrumbs[FAcWaterWadingWakeV1::CrumbCount] = {};

	bool operator==(const FAcWaterAppliedSurfaceBinding& Other) const
	{
		if (WakeBody != Other.WakeBody || WakeMotion != Other.WakeMotion ||
			WakeShape != Other.WakeShape)
		{
			return false;
		}
		for (int32 Index = 0; Index < FAcWaterWadingWakeV1::CrumbCount; ++Index)
		{
			if (WakeCrumbs[Index] != Other.WakeCrumbs[Index])
			{
				return false;
			}
		}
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
	TWeakObjectPtr<AActor> SurfaceActor;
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

	constexpr int32 MaxWaterWaveBandsV1 = 3;
	// Issue #1164: the runtime-only body class of a terrain-derived water region (the open sea,
	// standing fresh water, the offline-unmanaged remainder). Outside the ACWB v1 class space
	// (1..7, 255), never serialized; it only selects the wave recipe below. Per-type depth
	// scaling (deep sea vs shallows vs standing water) rides the shore texture's B channel, not
	// separate classes, so adjacent types ramp instead of switching recipe at a hard edge.
	constexpr uint8 TerrainDerivedSeaBodyClass = 8;
	// Issue #1164: game-thread bound on how many terrain-derived regions one staging pump builds
	// (planes + sheet + MID each); a cold region crossing has ~225 resident landblocks.
	constexpr int32 MaximumTerrainDerivedStagesPerPump = 4;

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
		case 2: // Lake: fetch-limited, lower amplitude, near-isotropic.
			Recipe.Bands[0] = {8.0f, 520.0f, 0.20f};
			Recipe.Bands[1] = {4.0f, 280.0f, 1.40f};
			Recipe.CrestTroughCm = 18.0f;
			Recipe.PhaseVelocity = 45.0f;
			Recipe.NormalStrength = 0.35f;
			Recipe.ShoreFade01 = 0.60f;
			Recipe.FoamStrength01 = 0.45f;
			break;
		case 3: // River/stream: flowing water. Flow DIRECTION binding stays deferred (ADR 0031
			// P4C), but a still glass surface read as unfinished under the remaster (issue #1009
			// night water recert, 2026-09-01), so the class carries a lake-scale recipe with a
			// shorter third band and a faster phase so the surface visibly moves. Crest stays
			// below the lake bound. Bands are hierarchical (amplitude halves per band) and their
			// directions sit ~50 deg apart: two similar bands ~70 deg apart read as a moving
			// cross-hatch (user-flagged), near-parallel ones as plain stripes; this spread plus
			// the shader's noise phase offset was the live-accepted look. Wavelengths were then
			// roughly doubled (5.2/2.3/0.95 m read "unrealistically close" -- user) with the
			// amplitudes raised so the crest SLOPE (amp * k) stays about the same.
			Recipe.Bands[0] = {9.0f, 1100.0f, 0.20f};
			Recipe.Bands[1] = {4.0f, 480.0f, 1.05f};
			Recipe.Bands[2] = {1.5f, 190.0f, -0.70f};
			Recipe.CrestTroughCm = 16.0f;
			Recipe.PhaseVelocity = 60.0f;
			Recipe.NormalStrength = 0.40f;
			Recipe.ShoreFade01 = 0.60f;
			Recipe.FoamStrength01 = 0.60f;
			break;
		case TerrainDerivedSeaBodyClass: // Issue #1164: the open sea (terrain-derived).
			// Deep-water swell: the coastal recipe's band family with longer wavelengths, so the
			// sea reads as rolling swell rather than the channel's chop, and a slightly larger
			// crest bound. Every derived texel multiplies amplitude and foam by its type weight
			// (deep 1.0 .. standing fresh 0.3, UAcWorldStreamer::TerrainDerivedWaterTypeWeight),
			// which is what turns this one recipe into the depth ramp the issue asks for.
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
		case 4: // Pond/pool and
		case 5: // Wetland/shallow: minimal restrained motion.
			Recipe.Bands[0] = {2.0f, 180.0f, 0.0f};
			Recipe.CrestTroughCm = 4.0f;
			Recipe.PhaseVelocity = 25.0f;
			Recipe.NormalStrength = 0.20f;
			Recipe.ShoreFade01 = 0.70f;
			Recipe.FoamStrength01 = (BodyClass == 4) ? 0.25f : 0.0f;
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
