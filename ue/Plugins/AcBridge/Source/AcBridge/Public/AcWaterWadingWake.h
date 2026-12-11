#pragma once

#include "CoreMinimal.h"

/**
 * Issue #1581 / #7739 wading wake: what the player's body does to the water it wades through, as
 * the state shaded by M_AcWaterSurface and M_AcTerrainSplat (AcWaterWake.ush: bow churn at the
 * body, rings and churned foam from "crumbs" dropped along its path, and swamp-mat parting). Pure:
 * UAcWaterDomain samples the body and waterline each frame and writes the result into
 * MPC_AcWeather; Effects reads depth and churn for its spray and submerged footfalls.
 * Presentation only; times are on the water clock (the weather clock the surface animates on).
 */
struct FAcWaterWadingSampleV1
{
	/** The player body is in the contact frame this frame. */
	bool bBodyValid = false;
	/** Mirrored body origin (absolute UE cm): the feet, which the client sinks below the terrain
	 *  by the cell's water depth, so the waterline above them is the wading depth. */
	FVector BodyAbsoluteCm = FVector::ZeroVector;
	/** Dev override only (ac.WadeForceSpeed). Otherwise the wake derives its own, smoothed
	 *  velocity from the body positions it is given: the mirrored object position steps at the
	 *  client's rate, so a per-frame velocity from it reads 0 on every frame it did not move. */
	bool bOverrideVelocity = false;
	FVector VelocityCmPerSecond = FVector::ZeroVector;
	float RadiusCm = 0.0f;
	/** The authored (flat) water surface over the body's cell, absolute UE Z. */
	bool bWaterlineValid = false;
	float WaterlineAbsoluteCm = 0.0f;
	double ClockSeconds = 0.0;
	float Dt = 0.0f;
};

struct FAcWaterWakeCrumbV1
{
	FVector2D AbsoluteXY = FVector2D::ZeroVector;
	double BirthClockSeconds = 0.0;
	/** 0 = empty slot. */
	float Strength = 0.0f;
	/** Body speed when dropped: a faster body throws a wider wake (the shader spreads the foam
	 *  and the ring by it, so the V holds its angle at any speed). */
	float SpeedCmPerSecond = 0.0f;
};

class ACBRIDGE_API FAcWaterWadingWakeV1 final
{
public:
	/** Must match WATER_WAKE_CRUMBS (import_assets_water.py) and AC_WATER_WAKE_CRUMBS. */
	static constexpr int32 CrumbCount = 12;
	/** A crumb's rings, foam, and displaced duckweed settle smoothly over this window. Moving,
	 *  one crumb is dropped every CrumbLifeSeconds / CrumbCount so recycled slots are finished. */
	static constexpr float CrumbLifeSeconds = 2.6f;
	/** How fast a crumb's ring spreads, cm/s (short capillary-gravity ripples). */
	static constexpr float RingSpeedCmPerSecond = 75.0f;
	/** Minimum waterline depth above the feet before surface ripples and duckweed parting begin
	 *  (just above dry-bank heightfield jitter so shallow ankle-deep water responds cleanly). */
	static constexpr float WadeMinDepthCm = 4.0f;
	/** Waist on the human rig; the client blocks fully flooded cells, so deeper is rare. */
	static constexpr float WaistDepthCm = 85.0f;
	static constexpr float StandingSpeedCmPerSecond = 15.0f;
	static constexpr float RunSpeedCmPerSecond = 330.0f;
	/** Standing in the water: one gentle ring this often. */
	static constexpr float IdleRingIntervalSeconds = 1.6f;
	/** Smoothing time constant for the derived body velocity (a run's stride is ~0.35 s). */
	static constexpr float VelocitySmoothingSeconds = 0.2f;
	/** A body step faster than this between frames is a teleport, not motion. */
	static constexpr float MaxBodySpeedCmPerSecond = 3000.0f;
	/** The body can drop out of the contact frame for a frame or two; hold this long. */
	static constexpr float BodyLostSeconds = 0.35f;

	void Update(const FAcWaterWadingSampleV1& Sample);
	void Reset();

	/** Waterline above the feet, cm (0 when dry / unknown). */
	float GetDepthCm() const { return DepthCm; }
	/** 0 at WadeMinDepthCm and below, 1 at WaistDepthCm. */
	float GetDepth01() const { return Depth01; }
	/** Smoothed churn, 0..1: depth x body speed. */
	float GetIntensity() const { return Intensity; }
	float GetSpeedCmPerSecond() const { return SpeedCmPerSecond; }
	/** Unit heading in UE XY (last direction of travel). */
	FVector2D GetHeading() const { return Heading; }
	float GetRadiusCm() const { return RadiusCm; }
	/** Body XY at its measured waterline (absolute UE cm). */
	FVector GetSurfaceAbsoluteCm() const { return SurfaceAbsoluteCm; }
	bool IsWading() const { return Depth01 > 0.0f; }
	/** Anything to draw at ClockSeconds: churn, or a crumb still alive. */
	bool IsActive(double ClockSeconds) const;
	TConstArrayView<FAcWaterWakeCrumbV1> GetCrumbs() const { return MakeArrayView(Crumbs); }
	/** The fastest of the body now and every crumb still alive: how far the wake can reach, since
	 *  a crumb dropped during a run keeps its run-sized ring and trail after the body stops. */
	float GetMaxLiveSpeedCmPerSecond(double ClockSeconds) const;

	static float ResolveDepth01(float DepthCm);
	static float ResolveTargetIntensity(float Depth01, float SpeedCmPerSecond);

private:
	void DropCrumb(const FVector& AbsoluteCm, double ClockSeconds, float Strength);

	FAcWaterWakeCrumbV1 Crumbs[CrumbCount];
	int32 NextCrumb = 0;
	double LastDropClockSeconds = -1.0;
	double LastBodyClockSeconds = -1.0;
	double LastClockSeconds = -1.0;
	FVector SurfaceAbsoluteCm = FVector::ZeroVector;
	FVector2D LastBodyXY = FVector2D::ZeroVector;
	FVector2D SmoothedVelocity = FVector2D::ZeroVector;
	bool bHaveLastBody = false;
	FVector2D Heading = FVector2D(1.0, 0.0);
	float DepthCm = 0.0f;
	float Depth01 = 0.0f;
	float Intensity = 0.0f;
	float SpeedCmPerSecond = 0.0f;
	float RadiusCm = 0.0f;
	bool bHaveSurface = false;
};
