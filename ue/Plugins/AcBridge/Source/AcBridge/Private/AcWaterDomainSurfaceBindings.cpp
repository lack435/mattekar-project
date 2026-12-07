// UAcWaterDomain dedicated-surface response bindings: the per-frame pass that writes the
// WaterSurfaceResponseV1 material parameters (wind, rain, exposure, overrides, interaction
// stamps, neighbor ownership) to every committed region's MIDs, with the stationary fast path
// from issue #1269, and the one weather-clock write to MPC_AcWeather (issue #1268). Split out of
// AcWaterDomain.cpp together with the override cvars only this pass reads.

#include "AcWaterDomain.h"
#include "AcWaterDomainInternal.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcLightingController.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWorldStreamer.h"
#include "MattekarPlayerSettings.h"
#include "Util/AcFrameMath.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "ProceduralMeshComponent.h"

namespace
{
	// ADR 0041 s5 water-under-the-remaster knobs (issue #1009). The generated M_AcWaterSurface
	// carries the pre-remaster tier response: near-zero specular (the flat-SkyLight white-out
	// fix, #1043) and tiered roughness with a 0.22 boundary floor. Under Lumen the surface reads
	// via REAL scene reflections instead, so these overrides replace the tier response through
	// the dedicated-surface MIDs: physical water (F0 0.02 = UE 0.25) and a sharp roughness so
	// Lumen scene reflections carry the read. Spec/rough user-confirmed by live A/B at the 0x1DBB
	// lake (0.25/0.1 over the 0.5/0.05 crisp-mirror variant, 2026-08-31). -1 = the material's
	// own tier response (kept for A/B probes; the material defaults still encode it).
	TAutoConsoleVariable<float> CVarWaterSpecularOverride(
		TEXT("ac.water.SpecularOverride"), 0.25f,
		TEXT("Dedicated water specular (UE F0 scale, 0..1) replacing the material's tier "
			"values so Lumen reflections carry the surface. 0.25 default; -1 = tier response."));
	TAutoConsoleVariable<float> CVarWaterRoughnessOverride(
		TEXT("ac.water.RoughnessOverride"), 0.1f,
		TEXT("Dedicated water roughness (0..1) replacing the per-quality tier response (route "
			"seams stay roughened). 0.1 default; -1 = tier response."));
	// The M_AcWaterSurface Fresnel horizon tint is DAYTIME-tuned (muted overcast-lake pale); at
	// night it reads as a milky sheen because it is an unlit albedo blend, not a lighting
	// response. The day tint (scale 1) blends toward THIS by the same night blend the *Night
	// lighting anchors use (UAcLightingController::GetNightBlend), so day keeps the authored
	// pale and night water goes dark (0.1 at the night anchor, validated at the 0x1DBB lake
	// night pass). -1 = follow day.
	TAutoConsoleVariable<float> CVarWaterHorizonTintScaleNight(
		TEXT("ac.water.HorizonTintScaleNight"), 0.1f,
		TEXT("Fresnel horizon-tint scale at the authored-night anchor, blended by the night "
			"blend. 0.1 default; -1 = follow the day tint (scale 1)."));

	// Issue #1581: the wading wake reaches at most this far from the body (the oldest ring
	// around the farthest crumb at a run), so only regions within it are bound.
	/** How far from the body the wake can draw, for choosing which regions to bind. Mirrors the
	 *  early-out reach in AcWaterWake.ush (body radius, the trail, and the ring and foam spread
	 *  around its oldest crumb) with both spread shares taken at 1, their tuning ceiling, so it
	 *  stays conservative whatever the shader's shares are tuned to. */
	double WadingWakeReachCm(float RadiusCm, float MaxLiveSpeedCmPerSecond)
	{
		const double Speed = FMath::Max(MaxLiveSpeedCmPerSecond, 0.0f);
		const double Life = FAcWaterWadingWakeV1::CrumbLifeSeconds;
		const double Ring = FMath::Max(static_cast<double>(FAcWaterWadingWakeV1::RingSpeedCmPerSecond), Speed);
		return RadiusCm + Speed * Life + Ring * Life + FMath::Max(45.0, Speed) * Life + 300.0;
	}

	/** AcWaterWake.ush crumb .w: whole tens of cm/s of drop speed, plus strength * 0.99 in the
	 *  fraction (0 = empty slot). */
	float PackWakeCrumbStrengthSpeed(float Strength, float SpeedCmPerSecond)
	{
		return FMath::FloorToFloat(FMath::Max(SpeedCmPerSecond, 0.0f) / 10.0f) +
			FMath::Clamp(Strength, 0.0f, 1.0f) * 0.99f;
	}

	const TArray<FName>& WaterWakeCrumbParameterNames()
	{
		static const TArray<FName> Names = []()
		{
			TArray<FName> Built;
			for (int32 Index = 0; Index < FAcWaterWadingWakeV1::CrumbCount; ++Index)
			{
				Built.Add(*FString::Printf(TEXT("WaterWakeCrumb%d"), Index));
			}
			return Built;
		}();
		return Names;
	}

	/** Absolute UE XY within Reach of the landblock (AC X = UE X, AC Y = -UE Y). */
	bool IsNearLandblock(uint32 Word, const FVector& AbsoluteUeCm, double ReachCm)
	{
		const double BlockCm = static_cast<double>(AcUtil::AcLandblockMeters) * 100.0;
		const double MinX = static_cast<double>((Word >> 8) & 0xff) * BlockCm;
		const double MinY = static_cast<double>(Word & 0xff) * BlockCm;
		const double X = AbsoluteUeCm.X;
		const double Y = -AbsoluteUeCm.Y;
		const double Dx = FMath::Max3(MinX - X, 0.0, X - (MinX + BlockCm));
		const double Dy = FMath::Max3(MinY - Y, 0.0, Y - (MinY + BlockCm));
		return Dx * Dx + Dy * Dy <= ReachCm * ReachCm;
	}

	/** The wake's bound values in MID order -- Body, Motion, Shape, then one per crumb -- in
	 *  world-origin-relative cm like the stamps (AcWaterWake.ush). All zero (off) when inactive.
	 *  Crumb births are on the weather clock the material reads from MPC_AcWeather, so a crumb is
	 *  written once and ages on the GPU; the body moves every frame. */
	TArray<FLinearColor> MakeWadingWakeValues(const FAcWaterWadingWakeV1& Wake, bool bActive,
		double Clock, const FVector& OriginCm)
	{
		TArray<FLinearColor> Values;
		Values.Init(FLinearColor::Transparent, 3 + FAcWaterWadingWakeV1::CrumbCount);
		if (!bActive)
		{
			return Values;
		}
		const FVector Relative = Wake.GetSurfaceAbsoluteCm() - OriginCm;
		Values[0] = FLinearColor(static_cast<float>(Relative.X), static_cast<float>(Relative.Y),
			static_cast<float>(Relative.Z), Wake.GetRadiusCm());
		const FVector2D Heading = Wake.GetHeading();
		Values[1] = FLinearColor(static_cast<float>(Heading.X), static_cast<float>(Heading.Y),
			Wake.GetSpeedCmPerSecond(), Wake.GetIntensity());
		Values[2] = FLinearColor(FAcWaterWadingWakeV1::CrumbLifeSeconds,
			FAcWaterWadingWakeV1::RingSpeedCmPerSecond, Wake.GetDepth01(),
			Wake.GetMaxLiveSpeedCmPerSecond(Clock));
		const TConstArrayView<FAcWaterWakeCrumbV1> Crumbs = Wake.GetCrumbs();
		for (int32 Index = 0; Index < Crumbs.Num(); ++Index)
		{
			const FAcWaterWakeCrumbV1& Crumb = Crumbs[Index];
			if (Crumb.Strength <= 0.0f ||
				Clock - Crumb.BirthClockSeconds >= FAcWaterWadingWakeV1::CrumbLifeSeconds)
			{
				continue;
			}
			Values[3 + Index] = FLinearColor(static_cast<float>(Crumb.AbsoluteXY.X - OriginCm.X),
				static_cast<float>(Crumb.AbsoluteXY.Y - OriginCm.Y),
				static_cast<float>(Crumb.BirthClockSeconds),
				PackWakeCrumbStrengthSpeed(Crumb.Strength, Crumb.SpeedCmPerSecond));
		}
		return Values;
	}

	void SetDesiredWadingWake(FAcWaterAppliedSurfaceBinding& Desired, TConstArrayView<FLinearColor> Values)
	{
		Desired.WakeBody = Values[0];
		Desired.WakeMotion = Values[1];
		Desired.WakeShape = Values[2];
		for (int32 Index = 0; Index < FAcWaterWadingWakeV1::CrumbCount; ++Index)
		{
			Desired.WakeCrumbs[Index] = Values[3 + Index];
		}
	}

	/** Write the wake parameters that moved since the last write (all of them for a new MID set). */
	void WriteWadingWakeParameters(UMaterialInstanceDynamic& Mid,
		const FAcWaterAppliedSurfaceBinding& Applied, const FAcWaterAppliedSurfaceBinding& Desired,
		bool bAll)
	{
		static const FName WakeBodyName(TEXT("WaterWakeBody"));
		static const FName WakeMotionName(TEXT("WaterWakeMotion"));
		static const FName WakeShapeName(TEXT("WaterWakeShape"));
		if (bAll || Applied.WakeBody != Desired.WakeBody)
		{
			Mid.SetVectorParameterValue(WakeBodyName, Desired.WakeBody);
		}
		if (bAll || Applied.WakeMotion != Desired.WakeMotion)
		{
			Mid.SetVectorParameterValue(WakeMotionName, Desired.WakeMotion);
		}
		if (bAll || Applied.WakeShape != Desired.WakeShape)
		{
			Mid.SetVectorParameterValue(WakeShapeName, Desired.WakeShape);
		}
		const TArray<FName>& CrumbNames = WaterWakeCrumbParameterNames();
		for (int32 Index = 0; Index < FAcWaterWadingWakeV1::CrumbCount; ++Index)
		{
			if (bAll || Applied.WakeCrumbs[Index] != Desired.WakeCrumbs[Index])
			{
				Mid.SetVectorParameterValue(CrumbNames[Index], Desired.WakeCrumbs[Index]);
			}
		}
	}
}

void UAcWaterDomain::UpdateDedicatedSurfaceResponseBindings()
{
	static const FName WaterWeatherClockName(TEXT("WaterWeatherClock"));
	if (!SurfaceResponse || StagedLandblocks.IsEmpty())
	{
		return;
	}
	const FAcEnvironmentPresentationState& Environment =
		SurfaceResponse->GetEnvironmentPresentationState();
	const AcWaterDomainInternal::FAcWaterResponseInputsV1 Inputs = AcWaterDomainInternal::ComputeDedicatedResponseInputs(
		Environment, UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion());
	// ADR 0031 section 7 interaction stamps, converted to world-origin-relative for shader
	// precision (rebase no-op) and filtered per body so a ring/wake never bleeds onto another.
	TArray<FAcWaterFieldStampV1> AllStamps;
	InteractionField.GetShaderStamps(AllStamps);
	const FVector OriginCm = RuntimeWorld
		? FVector(RuntimeWorld->OriginLocation) : FVector::ZeroVector;
	// Remaster reflection overrides + the night horizon-tint blend (see the cvar comments at the
	// top of this file). Computed once per tick; a -1 sentinel leaves the parameter at its
	// material default (the tier response).
	const float SpecularOverride = CVarWaterSpecularOverride.GetValueOnGameThread();
	const float RoughnessOverride = CVarWaterRoughnessOverride.GetValueOnGameThread();
	// Sanitize before the sentinel test: NaN fails '< 0', survives Clamp, and Lerp would carry
	// it straight into the MID (the NaN-into-render-state defect class). A non-finite cvar
	// degrades to the sentinel (follow the day tint). SpecularOverride/RoughnessOverride pass
	// through raw by design: their shader consumers gate on >= 0, which NaN fails closed.
	const float HorizonTintNightRaw = CVarWaterHorizonTintScaleNight.GetValueOnGameThread();
	const float HorizonTintNight =
		FMath::IsFinite(HorizonTintNightRaw) ? HorizonTintNightRaw : -1.0f;
	const float HorizonTintScale = (HorizonTintNight < 0.0f)
		? 1.0f
		: FMath::Lerp(1.0f, FMath::Clamp(HorizonTintNight, 0.0f, 1.0f),
			UAcLightingController::GetNightBlend());
	// Issue #1268: the weather clock, the surface wind and the horizon tint scale are global
	// values every dedicated surface shares, and each moves continuously (the clock every frame,
	// the wind while the weather domain interpolates it, the tint through dusk and dawn). They are
	// written once per frame to MPC_AcWeather (M_AcWaterSurface reads them through
	// CollectionParameters) instead of once per water MID -- at the volcanic corner each was 169
	// regions' worth of render commands per frame for a value they all shared.
	static const FName WaterSurfaceWindName(TEXT("WaterSurfaceWind"));
	static const FName WaterHorizonTintScaleName(TEXT("WaterHorizonTintScale"));
	UMaterialParameterCollectionInstance* WeatherCollection =
		RuntimeWorld && AssetLibrary && AssetLibrary->WeatherMPC
			? RuntimeWorld->GetParameterCollectionInstance(AssetLibrary->WeatherMPC) : nullptr;
	if (WeatherCollection)
	{
		const bool bClock = WeatherCollection->SetScalarParameterValue(WaterWeatherClockName, Inputs.Clock);
		const bool bWind = WeatherCollection->SetVectorParameterValue(WaterSurfaceWindName, FLinearColor(
			static_cast<float>(Inputs.Wind.X), static_cast<float>(Inputs.Wind.Y), 0.0f, 0.0f));
		const bool bTint = WeatherCollection->SetScalarParameterValue(
			WaterHorizonTintScaleName, HorizonTintScale);
		if ((!bClock || !bWind || !bTint) && !bWarnedNoWeatherClockParameter)
		{
			bWarnedNoWeatherClockParameter = true;
			UE_LOG(LogAcWeather, Warning,
				TEXT("AC water: MPC_AcWeather lacks %s%s%s; the dedicated water surface will not "
					 "animate or steer with the weather (rebuild the runtime content: "
					 "build_water_surface_only.py)"),
				bClock ? TEXT("") : TEXT("WaterWeatherClock "),
				bWind ? TEXT("") : TEXT("WaterSurfaceWind "),
				bTint ? TEXT("") : TEXT("WaterHorizonTintScale "));
		}
	}
	// Issue #1269 fast path. Every per-region parameter derives from the inputs recorded below
	// plus the region's rain-ring cursor window and the live stamps (with none, every stamp slot
	// is transparent), so while they repeat every region's desired binding equals its applied one
	// and the full pass would compute and compare thirty-odd values per region to write nothing.
	// Issue #1268: the fast path used to walk every region anyway, re-validating its MIDs and
	// querying its cursor window (0.23 ms for 169 regions at the volcanic view). Both are now
	// covered by revisions: StagedSurfaceRevision moves at every MID lifecycle site (prepare,
	// commit, release), so the MIDs the last full pass gathered are still the components' while
	// it repeats, and SurfaceResponse's cursor-window revision moves whenever any region's
	// window or registration does. A rebuilt component still takes the full pass and is bound.
	const uint64 OwnershipRevision = Streamer ? Streamer->GetWaterOwnershipRevision() : 0;
	const uint64 CursorRevision = SurfaceResponse->GetWaterRainCursorWindowRevision();
	// Issue #1581: the player's wading wake. It takes a pass only when a bound value moved (a
	// standing wake with its rings done writes nothing), and a pass forced by the wake alone
	// visits only the regions it can reach or that still carry an earlier wake to clear.
	const double WakeClock = Environment.WeatherClockSeconds;
	const bool bWadingWake = PlayerWadingWake.IsActive(WakeClock);
	const FVector WakeSurfaceCm = PlayerWadingWake.GetSurfaceAbsoluteCm();
	const double WakeReachCm = WadingWakeReachCm(PlayerWadingWake.GetRadiusCm(),
		PlayerWadingWake.GetMaxLiveSpeedCmPerSecond(WakeClock));
	const TArray<FLinearColor> WakeValues =
		MakeWadingWakeValues(PlayerWadingWake, bWadingWake, WakeClock, OriginCm);
	const bool bWakeChanged = bWadingWake != bLastBindHadWadingWake ||
		LastBindWakeValues != WakeValues;
	// One bit per input so the profile line can say WHICH input keeps forcing the full pass.
	uint32 Mismatch = 0;
	if (!bBindInputsValid) { Mismatch |= 1u << 0; }
	if (!AllStamps.IsEmpty() || bLastBindHadStamps) { Mismatch |= 1u << 1; }
	if (LastBindRainIntensity != Inputs.RainIntensity) { Mismatch |= 1u << 2; }
	if (LastBindExposure != Inputs.Exposure) { Mismatch |= 1u << 3; }
	if (LastBindReducedMotion != Inputs.ReducedMotion) { Mismatch |= 1u << 4; }
	if (LastBindSpecularOverride != SpecularOverride) { Mismatch |= 1u << 5; }
	if (LastBindRoughnessOverride != RoughnessOverride) { Mismatch |= 1u << 6; }
	if (LastBindWakeGate != WaterWakeGate || LastBindRingGate != WaterRingGate) { Mismatch |= 1u << 7; }
	if (LastBindOriginCm != OriginCm) { Mismatch |= 1u << 8; }
	if (LastBindWaterOwnershipRevision != OwnershipRevision) { Mismatch |= 1u << 9; }
	if (LastBindStagedSurfaceRevision != StagedSurfaceRevision) { Mismatch |= 1u << 10; }
	if (LastBindStagedCount != StagedLandblocks.Num()) { Mismatch |= 1u << 11; }
	if (LastBindRainCursorRevision != CursorRevision) { Mismatch |= 1u << 12; }
	if (bLastBindRainResponse != Inputs.bRainResponse) { Mismatch |= 1u << 13; }
	if (bWakeChanged) { Mismatch |= 1u << 14; }
	LastBindMismatchMask = Mismatch;
	const bool bWakeOnlyPass = Mismatch == (1u << 14);
	if (Mismatch == 0)
	{
		RefreshSteadySurfaceResponseHandles(Environment);
		return;
	}
	bBindInputsValid = true;
	LastBindRainCursorRevision = CursorRevision;
	bLastBindRainResponse = Inputs.bRainResponse;
	LastBindEnvironmentStateGeneration = Environment.EnvironmentStateGeneration;
	LastBindPresentationGeneration = static_cast<uint64>(Environment.PresentationGeneration);
	bLastBindHadStamps = !AllStamps.IsEmpty();
	bLastBindHadWadingWake = bWadingWake;
	LastBindWakeValues = WakeValues;
	TSet<uint32> NextWakeBoundLandblocks;
	LastBindRainIntensity = Inputs.RainIntensity;
	LastBindExposure = Inputs.Exposure;
	LastBindReducedMotion = Inputs.ReducedMotion;
	LastBindSpecularOverride = SpecularOverride;
	LastBindRoughnessOverride = RoughnessOverride;
	LastBindWakeGate = WaterWakeGate;
	LastBindRingGate = WaterRingGate;
	LastBindOriginCm = OriginCm;
	LastBindWaterOwnershipRevision = OwnershipRevision;
	LastBindStagedSurfaceRevision = StagedSurfaceRevision;
	LastBindStagedCount = StagedLandblocks.Num();
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		FStagedLandblock* Staged = Pair.Value.Get();
		if (!Staged || !Staged->bDedicatedCommitted ||
			!Staged->SurfaceResponseHandle.IsValid())
		{
			continue;
		}
		AActor* Actor = Staged->SurfaceActor.Get();
		if (!Actor)
		{
			continue;
		}
		const bool bNearWake = bWadingWake && IsNearLandblock(
			Staged->OwnershipBinding.BoundLandblock, WakeSurfaceCm, WakeReachCm);
		if (bWakeOnlyPass && !bNearWake && !WakeBoundLandblocks.Contains(Pair.Key))
		{
			// Nothing else changed, so this region's applied binding is still its desired one.
			Staged->SurfaceResponseHandle.EnvironmentStateGeneration =
				Environment.EnvironmentStateGeneration;
			Staged->SurfaceResponseHandle.PresentationGeneration =
				static_cast<uint64>(Environment.PresentationGeneration);
			continue;
		}
		BindDedicatedSurfaceRegion(Pair.Key, *Staged, *Actor, bNearWake, Environment, Inputs,
			AllStamps, OriginCm, SpecularOverride, RoughnessOverride, WakeValues,
			NextWakeBoundLandblocks);
	}
	WakeBoundLandblocks = MoveTemp(NextWakeBoundLandblocks);
}

void UAcWaterDomain::RefreshSteadySurfaceResponseHandles(
	const FAcEnvironmentPresentationState& Environment)
{
	// The handle generations are diagnostics that mirror the environment state; rewrite
	// them only when it moved, not on every steady frame.
	const uint64 PresentationGeneration =
		static_cast<uint64>(Environment.PresentationGeneration);
	if (LastBindEnvironmentStateGeneration != Environment.EnvironmentStateGeneration ||
		LastBindPresentationGeneration != PresentationGeneration)
	{
		LastBindEnvironmentStateGeneration = Environment.EnvironmentStateGeneration;
		LastBindPresentationGeneration = PresentationGeneration;
		for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
		{
			FStagedLandblock* Staged = Pair.Value.Get();
			if (!Staged || !Staged->bDedicatedCommitted ||
				!Staged->SurfaceResponseHandle.IsValid() || !Staged->SurfaceActor.IsValid())
			{
				continue;
			}
			Staged->SurfaceResponseHandle.EnvironmentStateGeneration =
				Environment.EnvironmentStateGeneration;
			Staged->SurfaceResponseHandle.PresentationGeneration = PresentationGeneration;
		}
	}
}

void UAcWaterDomain::BindDedicatedSurfaceRegion(
	uint32 Landblock, FStagedLandblock& Staged, AActor& Actor, bool bNearWake,
	const FAcEnvironmentPresentationState& Environment,
	const AcWaterDomainInternal::FAcWaterResponseInputsV1& Inputs,
	const TArray<FAcWaterFieldStampV1>& AllStamps, const FVector& OriginCm,
	float SpecularOverride, float RoughnessOverride, const TArray<FLinearColor>& WakeValues,
	TSet<uint32>& OutNextWakeBoundLandblocks)
{
	TArray<const FAcWaterFieldStampV1*> BodyStamps;
	for (const FAcWaterFieldStampV1& Stamp : AllStamps)
	{
		if (Stamp.BodyId == Staged.OwnershipBinding.BodyId)
		{
			BodyStamps.Add(&Stamp);
		}
	}
	// Rain rings are part of the ADR 0016 shared work; do not advance the cursor window
	// when Weather Effects / Surface Detail Off or the environment is invalid.
	uint64 CursorEpoch = 0;
	uint64 CursorId = 0;
	if (Inputs.bRainResponse)
	{
		SurfaceResponse->GetWaterSurfaceRainCursorWindow(
			Staged.SurfaceResponseHandle, CursorEpoch, CursorId);
	}
	const FLinearColor NeighborOwners = ComputeSameBodyNeighborOwners(Staged);
	// Every parameter is compared against the last write and skipped while unchanged (the
	// weather clock is no longer a MID parameter; see the MPC write above). The component
	// gather is itself per-frame work, so the last write's still-valid MIDs are reused.
	FAcWaterAppliedSurfaceBinding Desired;
	bool bReuseMids = !Staged.AppliedBinding.Mids.IsEmpty() &&
		Staged.AppliedBinding.Mids.Num() == Staged.ComponentCount;
	for (int32 Index = 0; bReuseMids && Index < Staged.AppliedBinding.Mids.Num(); ++Index)
	{
		bReuseMids = Staged.AppliedBinding.Mids[Index].IsValid();
	}
	if (bReuseMids)
	{
		Desired.Mids = Staged.AppliedBinding.Mids;
	}
	else
	{
		TArray<UProceduralMeshComponent*> Components;
		Actor.GetComponents(Components);
		for (UProceduralMeshComponent* Component : Components)
		{
			UMaterialInstanceDynamic* Mid = Component
				? Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)) : nullptr;
			if (Mid) { Desired.Mids.Add(Mid); }
		}
	}
	Desired.RainIntensity = Inputs.RainIntensity;
	Desired.Exposure = Inputs.Exposure;
	Desired.ReducedMotion = Inputs.ReducedMotion;
	Desired.SpecularOverride = SpecularOverride;
	Desired.RoughnessOverride = RoughnessOverride;
	Desired.CursorEpoch = CursorEpoch;
	Desired.CursorId = CursorId;
	Desired.NeighborOwners = NeighborOwners;
	Desired.WakeGate = WaterWakeGate;
	Desired.RingGate = WaterRingGate;
	Desired.StampCount = FMath::Min(BodyStamps.Num(),
		static_cast<int32>(FAcWaterInteractionFieldV1::MaxShaderStamps));
	for (int32 StampIndex = 0;
		StampIndex < static_cast<int32>(FAcWaterInteractionFieldV1::MaxShaderStamps);
		++StampIndex)
	{
		FLinearColor PosRadius = FLinearColor::Transparent;
		FLinearColor DirKind = FLinearColor::Transparent;
		if (StampIndex < Desired.StampCount)
		{
			const FAcWaterFieldStampV1& Stamp = *BodyStamps[StampIndex];
			const FVector Relative = Stamp.CenterAbsoluteCm - OriginCm;
			PosRadius = FLinearColor(static_cast<float>(Relative.X),
				static_cast<float>(Relative.Y), static_cast<float>(Relative.Z),
				Stamp.RadiusCm);
			DirKind = FLinearColor(static_cast<float>(Stamp.Direction.X),
				static_cast<float>(Stamp.Direction.Y), Stamp.Strength01,
				Stamp.Kind == EAcWaterFieldStampKindV1::Wake ? 1.0f : 0.0f);
		}
		Desired.StampPosRadius[StampIndex] = PosRadius;
		Desired.StampDirKind[StampIndex] = DirKind;
	}
	if (bNearWake)
	{
		OutNextWakeBoundLandblocks.Add(Landblock);
		SetDesiredWadingWake(Desired, WakeValues);
	}
	const FAcWaterAppliedSurfaceBinding& Applied = Staged.AppliedBinding;
	WriteDedicatedSurfaceBindingParameters(Applied, Desired, Inputs, SpecularOverride,
		RoughnessOverride, CursorEpoch, CursorId, NeighborOwners);
	if (Applied != Desired)
	{
		Staged.AppliedBinding = MoveTemp(Desired);
	}
	// Validity is owner epoch + serial; refresh the per-frame diagnostics (StreamGeneration
	// stays the registration-time binding value).
	Staged.SurfaceResponseHandle.EnvironmentStateGeneration =
		Environment.EnvironmentStateGeneration;
	Staged.SurfaceResponseHandle.PresentationGeneration =
		static_cast<uint64>(Environment.PresentationGeneration);
}

FLinearColor UAcWaterDomain::ComputeSameBodyNeighborOwners(const FStagedLandblock& Staged) const
{
	// Runtime cardinal neighbor ownership (1=Dedicated / 0=Classic) drives the section-6
	// route-motion taper. It is dynamic as adjacent regions commit/evict, so refresh it here.
	FLinearColor NeighborOwners = Streamer
		? Streamer->GetWaterNeighborOwners(Staged.OwnershipBinding.BoundLandblock)
		: FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	// A dedicated neighbor of a DIFFERENT body carries a different wave recipe/seed, so
	// treating it as a same-plane continuation leaves a hard wave discontinuity along the
	// shared edge (the 'hard lines between water sections' artifact). Only a same-body
	// committed neighbor keeps full waves at the seam; anything else takes the section-6
	// edge taper so the recipes meet at zero displacement.
	{
		const uint32 Word = Staged.OwnershipBinding.BoundLandblock;
		const int32 LbX = static_cast<int32>((Word >> 8) & 0xff);
		const int32 LbY = static_cast<int32>(Word & 0xff);
		auto SameBodyDedicated = [this, &Staged](int32 X, int32 Y)
		{
			if (X < 0 || X > 0xff || Y < 0 || Y > 0xff)
			{
				return 0.0f;
			}
			const uint32 NeighborWord =
				(static_cast<uint32>(X) << 8) | static_cast<uint32>(Y);
			const TSharedPtr<FStagedLandblock>* Neighbor =
				StagedLandblocks.Find(NeighborWord);
			return Neighbor && Neighbor->IsValid() && (*Neighbor)->bDedicatedCommitted &&
				(*Neighbor)->OwnershipBinding.BodyId == Staged.OwnershipBinding.BodyId
				? 1.0f : 0.0f;
		};
		NeighborOwners.R *= SameBodyDedicated(LbX - 1, LbY);
		NeighborOwners.G *= SameBodyDedicated(LbX + 1, LbY);
		NeighborOwners.B *= SameBodyDedicated(LbX, LbY - 1);
		NeighborOwners.A *= SameBodyDedicated(LbX, LbY + 1);
	}
	return NeighborOwners;
}

void UAcWaterDomain::WriteDedicatedSurfaceBindingParameters(
	const FAcWaterAppliedSurfaceBinding& Applied, const FAcWaterAppliedSurfaceBinding& Desired,
	const AcWaterDomainInternal::FAcWaterResponseInputsV1& Inputs, float SpecularOverride,
	float RoughnessOverride, uint64 CursorEpoch, uint64 CursorId,
	const FLinearColor& NeighborOwners) const
{
	// Issue #1269: write only the parameters whose value moved since the last write. The
	// all-or-nothing rewrite this replaces re-sent thirty-odd parameters per MID whenever ANY
	// input differed. A MID set that changed (first commit, component rebuild) still receives
	// everything. The continuously moving globals (clock, wind, horizon tint) are collection
	// parameters written once per frame above, never here.
	static const FName RainIntensityName(TEXT("WaterRainIntensity"));
	static const FName ExposureName(TEXT("WaterExposure"));
	static const FName ReducedMotionName(TEXT("WaterReducedMotion"));
	static const FName SpecularOverrideName(TEXT("WaterSpecularOverride"));
	static const FName RoughnessOverrideName(TEXT("WaterRoughnessOverride"));
	static const FName RainCursorEpochName(TEXT("WaterRainCursorEpoch"));
	static const FName RainCursorIdName(TEXT("WaterRainCursorId"));
	static const FName NeighborNegXName(TEXT("WaterNeighborNegX"));
	static const FName NeighborPosXName(TEXT("WaterNeighborPosX"));
	static const FName NeighborNegYName(TEXT("WaterNeighborNegY"));
	static const FName NeighborPosYName(TEXT("WaterNeighborPosY"));
	static const FName WakeGateName(TEXT("WaterWakeGate"));
	static const FName RingGateName(TEXT("WaterRingGate"));
	static const FName StampCountName(TEXT("WaterStampCount"));
	const bool bAll = Applied.Mids != Desired.Mids;
	const bool bRain = bAll || Applied.RainIntensity != Desired.RainIntensity;
	const bool bExposure = bAll || Applied.Exposure != Desired.Exposure;
	const bool bReducedMotion = bAll || Applied.ReducedMotion != Desired.ReducedMotion;
	const bool bSpecular = bAll || Applied.SpecularOverride != Desired.SpecularOverride;
	const bool bRoughness = bAll || Applied.RoughnessOverride != Desired.RoughnessOverride;
	const bool bCursor = bAll || Applied.CursorEpoch != Desired.CursorEpoch ||
		Applied.CursorId != Desired.CursorId;
	const bool bNeighbors = bAll || Applied.NeighborOwners != Desired.NeighborOwners;
	const bool bGates = bAll || Applied.WakeGate != Desired.WakeGate ||
		Applied.RingGate != Desired.RingGate;
	const bool bStampCount = bAll || Applied.StampCount != Desired.StampCount;
	const TArray<FAcWaterStampParameterNames>& StampNames = WaterStampParameterNames();
	for (const TWeakObjectPtr<UMaterialInstanceDynamic>& WeakMid : Desired.Mids)
	{
		UMaterialInstanceDynamic* Mid = WeakMid.Get();
		if (!Mid)
		{
			continue;
		}
		if (bRain) { Mid->SetScalarParameterValue(RainIntensityName, Inputs.RainIntensity); }
		if (bExposure) { Mid->SetScalarParameterValue(ExposureName, Inputs.Exposure); }
		if (bReducedMotion) { Mid->SetScalarParameterValue(ReducedMotionName, Inputs.ReducedMotion); }
		if (bSpecular) { Mid->SetScalarParameterValue(SpecularOverrideName, SpecularOverride); }
		if (bRoughness) { Mid->SetScalarParameterValue(RoughnessOverrideName, RoughnessOverride); }
		if (bCursor)
		{
			Mid->SetScalarParameterValue(RainCursorEpochName, static_cast<float>(CursorEpoch));
			Mid->SetScalarParameterValue(RainCursorIdName, static_cast<float>(CursorId));
		}
		if (bNeighbors)
		{
			Mid->SetScalarParameterValue(NeighborNegXName, NeighborOwners.R);
			Mid->SetScalarParameterValue(NeighborPosXName, NeighborOwners.G);
			Mid->SetScalarParameterValue(NeighborNegYName, NeighborOwners.B);
			Mid->SetScalarParameterValue(NeighborPosYName, NeighborOwners.A);
		}
		// Interaction stamps (rain rings + wakes) for THIS body, plus the wake/ring gates
		// that immediately mask leftover stamps when a feature toggles off.
		if (bGates)
		{
			Mid->SetScalarParameterValue(WakeGateName, WaterWakeGate);
			Mid->SetScalarParameterValue(RingGateName, WaterRingGate);
		}
		if (bStampCount)
		{
			Mid->SetScalarParameterValue(StampCountName, static_cast<float>(Desired.StampCount));
		}
		for (int32 StampIndex = 0;
			StampIndex < static_cast<int32>(FAcWaterInteractionFieldV1::MaxShaderStamps);
			++StampIndex)
		{
			const FAcWaterStampParameterNames& Names = StampNames[StampIndex];
			if (bAll || Applied.StampPosRadius[StampIndex] != Desired.StampPosRadius[StampIndex])
			{
				Mid->SetVectorParameterValue(Names.PosRadius, Desired.StampPosRadius[StampIndex]);
				Mid->SetScalarParameterValue(Names.Radius, Desired.StampPosRadius[StampIndex].A);
			}
			if (bAll || Applied.StampDirKind[StampIndex] != Desired.StampDirKind[StampIndex])
			{
				Mid->SetVectorParameterValue(Names.DirKind, Desired.StampDirKind[StampIndex]);
				Mid->SetScalarParameterValue(Names.Kind, Desired.StampDirKind[StampIndex].A);
			}
		}
		WriteWadingWakeParameters(*Mid, Applied, Desired, bAll);
	}
}
