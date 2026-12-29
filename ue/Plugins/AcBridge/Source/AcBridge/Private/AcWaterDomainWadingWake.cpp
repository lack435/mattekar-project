// Issue #1581 / #7739: UAcWaterDomain's player wading wake. Samples the player body from the
// ADR 0029 contact frame and the authored waterline over it from the spatial service each frame
// into FAcWaterWadingWakeV1; UpdateDedicatedSurfaceResponseBindings writes it into MPC_AcWeather
// so M_AcWaterSurface and M_AcTerrainSplat share it (AcWaterWake.ush). Split out of AcWaterDomain.cpp.

#include "AcWaterDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcEnvironmentPresentationState.h"
#include "AcEnvironmentSpatialService.h"
#include "AcSurfaceResponseDomain.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

#include "AcWaterDomainInternal.h"

namespace
{
	const FName WadingWakeSpatialOwner(TEXT("Water.WadingWake"));
	// Under a roof the terrain sample describes the ground outside: no wake indoors or under
	// cover (the footfall rule).
	constexpr float WadeShelteredSkyExposure = 0.5f;
	constexpr double WadeDebugIntervalSeconds = 0.5;

	TAutoConsoleVariable<int32> CVarWadeDebug(
		TEXT("ac.WadeDebug"), 0,
		TEXT("Log the player's wading depth, speed and wake intensity twice a second."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarWadeForceDepthCm(
		TEXT("ac.WadeForceDepthCm"), -1.0f,
		TEXT("Dev: pretend the player wades this deep (cm) wherever they stand, for tuning the wake; negative = off. The wake only draws on dedicated water."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarWadeForceSpeed(
		TEXT("ac.WadeForceSpeed"), -1.0f,
		TEXT("Dev: pretend the player wades at this body speed (cm/s) along the camera heading, for tuning the churn standing still; negative = off."),
		ECVF_Default);
	TAutoConsoleVariable<int32> CVarWadeForceMoves(
		TEXT("ac.WadeForceMoves"), 0,
		TEXT("Dev: with ac.WadeForceSpeed, also move the wake's body away along the camera heading (1) or across the view (2), looping every 8 m, so the trail and V can be judged standing still."),
		ECVF_Default);
	constexpr double WadeForceLoopCm = 800.0;
	// A drawn skeleton farther than this from the object is a teleport or a stale pose.
	constexpr double DrawnBodyMaxOffsetCm = 300.0;
}

void UAcWaterDomain::GatherCreatureWakes(const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentContactFrame& Contacts, TArray<FAcWaterWakeInputV1>& OutWakes) const
{
	const FAcEnvironmentMoverContactV1* Player = Contacts.Movers.FindByPredicate(
		[](const FAcEnvironmentMoverContactV1& Mover) { return Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody; });
	if (!Player || !RuntimeWorld || !Subsystem)
	{
		return;
	}
	const UAcCharacterPresentationDomain* Characters = Subsystem->GetDomain<UAcCharacterPresentationDomain>();
	if (!Characters)
	{
		return;
	}
	static const FName Owner(TEXT("Water.CreatureWakes"));
	const FVector Origin(RuntimeWorld->OriginLocation);
	const FAcWaterMaskArtifact& Mask = Candidate->Artifacts->GetMask();
	for (const FAcEnvironmentMoverContactV1& Mover : Contacts.Movers)
	{
		if (Mover.MoverClass != EAcEnvironmentMoverClassV1::CreatureBody || !Mover.bHasSweep ||
			Mover.Confidence == EAcEnvironmentContactConfidenceV1::Invalid)
		{
			continue;
		}
		const float Distance = static_cast<float>(FVector::Dist2D(Player->EndAbsoluteCm, Mover.EndAbsoluteCm));
		if (Distance >= 6000.0f)
		{
			continue;
		}
		// Network updates advance in steps. Anchor the surface response to the
		// rendered root, keeping the client's sunken foot Z for the depth.
		FCharacterEffectBindingV1 Binding;
		if (!Characters->GetEffectBinding(Mover.SourceObjectId, Binding) || Binding.ObjectEpoch != Mover.ObjectEpoch)
		{
			continue;
		}
		const AActor* Actor = Binding.Root.Get();
		if (!Actor || Actor->IsHidden())
		{
			continue;
		}
		FVector Body = Actor->GetActorLocation() + Origin;
		Body.Z = Mover.EndAbsoluteCm.Z;
		if (Body.ContainsNaN() || FVector::DistSquared2D(Body, Mover.EndAbsoluteCm) > FMath::Square(DrawnBodyMaxOffsetCm))
		{
			continue;
		}
		FAcEnvironmentSpatialSampleV1 Spatial;
		if (!SurfaceResponse->QueryEnvironmentSpatialSample(Owner, Environment.EnvironmentStateGeneration, Body, Spatial)
			|| !Spatial.bWaterSurfaceValid || Spatial.SkyExposure < WadeShelteredSkyExposure ||
			(!Spatial.bWaterPaintedOnTerrain && !IsSheetDrawnAt(FVector2D(Body))))
		{
			continue;
		}
		const float Depth = Spatial.WaterSurfaceAbsoluteCm - static_cast<float>(Body.Z);
		const float Depth01 = FAcWaterWadingWakeV1::ResolveDepth01(Depth);
		if (Depth01 <= 0.0f || Depth > 250.0f)
		{
			continue;
		}

		// A binding owns both the sheet and its wet terrain fringe. Even a
		// terrain-derived pond has an explicit (synthetic) body. Do not
		// broadcast a wake while its landblock has no water owner.
		const TSharedPtr<FStagedLandblock>* Found = StagedLandblocks.Find(Spatial.LandblockWord);
		if (!Found || !Found->IsValid() || !(*Found)->bHasOwnershipBinding ||
			(*Found)->Generation != CandidateGeneration)
		{
			continue;
		}
		const FStagedLandblock& Staged = **Found;
		const FAcWaterTerrainOwnershipBindingV1& Water = Staged.OwnershipBinding;
		FAcWaterDigest RegionId{};
		if (Mask.ResolveOwnershipRegion(Body, RegionId) &&
			(!(Water.RegionId == RegionId) ||
				(Staged.bDedicatedCommitted && FMath::Abs(Body.Z - Staged.RegionBaseZcm) > 400.0)))
		{
			continue;
		}
		FAcWaterWakeInputV1& Wake = OutWakes.AddDefaulted_GetRef();
		Wake.BodyId = Water.BodyId;
		Wake.WakeOwner = Water.WakeOwner;
		Wake.SourceObjectId = Mover.SourceObjectId;
		Wake.ObjectEpoch = Mover.ObjectEpoch;
		Wake.StartAbsoluteCm = Body - (Mover.EndAbsoluteCm - Mover.StartAbsoluteCm);
		Wake.EndAbsoluteCm = FVector(Body.X, Body.Y, Spatial.WaterSurfaceAbsoluteCm);
		Wake.RadiusCm = Mover.RadiusCm * 0.72f;
		Wake.Depth01 = Depth01;
		Wake.DistanceCm = Distance;
	}
}

void UAcWaterDomain::UpdatePlayerWadingWake(const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentContactFrame& Contacts, float Dt, bool bEnabled)
{
	if (!bEnabled || !SurfaceResponse || !Environment.bValid ||
		!Environment.bSpatialServicesValid || Environment.bIndoors)
	{
		PlayerWadingWake.Reset();
		return;
	}
	FAcWaterWadingSampleV1 Sample;
	Sample.ClockSeconds = Environment.WeatherClockSeconds;
	Sample.Dt = Dt;
	const FAcEnvironmentMoverContactV1* Body = nullptr;
	if (Contacts.bValid)
	{
		for (const FAcEnvironmentMoverContactV1& Mover : Contacts.Movers)
		{
			if (Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody &&
				Mover.Confidence != EAcEnvironmentContactConfidenceV1::Invalid)
			{
				Body = &Mover;
				break;
			}
		}
	}
	if (Body)
	{
		Sample.bBodyValid = true;
		Sample.BodyAbsoluteCm = Body->EndAbsoluteCm;
		// The mirrored object position runs ahead of the character the renderer draws (the
		// actor is smoothed toward it), which put the churn a stride in front of a runner. Take
		// XY from the drawn skeleton -- the average of both feet and knees, which sways less than
		// the feet alone -- and keep the object's Z, the client's sunken height the depth needs.
		FVector Joints = FVector::ZeroVector;
		int32 JointCount = 0;
		for (const FAcEnvironmentFootContactV1& Foot : Contacts.PlayerFeet)
		{
			if (Foot.SourceObjectId == Body->SourceObjectId &&
				Foot.Confidence != EAcEnvironmentContactConfidenceV1::Invalid &&
				!Foot.FootAbsoluteCm.ContainsNaN() && !Foot.KneeAbsoluteCm.ContainsNaN())
			{
				Joints += Foot.FootAbsoluteCm + Foot.KneeAbsoluteCm;
				JointCount += 2;
			}
		}
		if (JointCount == 4)
		{
			const FVector Drawn = Joints / JointCount;
			if (FVector::DistSquared2D(Drawn, Body->EndAbsoluteCm) <= FMath::Square(DrawnBodyMaxOffsetCm))
			{
				Sample.BodyAbsoluteCm.X = Drawn.X;
				Sample.BodyAbsoluteCm.Y = Drawn.Y;
			}
		}
		Sample.RadiusCm = Body->RadiusCm;
		// Under the drawn body, like the rest of the wake, so the wake does not appear or change
		// depth a stride early at a wet/dry cell edge.
		FAcEnvironmentSpatialSampleV1 Spatial;
		if (SurfaceResponse->QueryEnvironmentSpatialSample(WadingWakeSpatialOwner,
				Environment.EnvironmentStateGeneration, Sample.BodyAbsoluteCm, Spatial) &&
			Spatial.SkyExposure >= WadeShelteredSkyExposure)
		{
			// The authored (flat) surface the client sinks the walker by. The wake is shaded on
			// the displaced surface's own pixels, so it needs no swell height here.
			// Only where water shows: its cell has a surface under the dry bank too (#10251).
			Sample.bWaterlineValid = Spatial.bWaterSurfaceValid &&
				(Spatial.bWaterPaintedOnTerrain || IsSheetDrawnAt(FVector2D(Sample.BodyAbsoluteCm)));
			Sample.WaterlineAbsoluteCm = Spatial.WaterSurfaceAbsoluteCm;
		}
		const float ForcedDepthCm = CVarWadeForceDepthCm.GetValueOnGameThread();
		if (ForcedDepthCm >= 0.0f)
		{
			Sample.bWaterlineValid = true;
			Sample.WaterlineAbsoluteCm = static_cast<float>(Body->EndAbsoluteCm.Z) + ForcedDepthCm;
		}
		const float ForcedSpeed = CVarWadeForceSpeed.GetValueOnGameThread();
		// Dev: the wake of a virtual body walking away from the player along the camera heading,
		// restarting every WadeForceLoopCm, so the trail can be judged without driving input.
		static FVector ForcedOffsetCm = FVector::ZeroVector;
		if (ForcedSpeed >= 0.0f)
		{
			FVector Forward = FVector::ForwardVector;
			APlayerController* Controller = RuntimeWorld ? RuntimeWorld->GetFirstPlayerController() : nullptr;
			if (Controller && Controller->PlayerCameraManager)
			{
				// ac.WadeForceMoves 2 walks across the view (camera right) so the trail is not
				// hidden behind the player.
				const float SideYaw = CVarWadeForceMoves.GetValueOnGameThread() == 2 ? 90.0f : 0.0f;
				Forward = FRotator(0.0f,
					Controller->PlayerCameraManager->GetCameraRotation().Yaw + SideYaw, 0.0f).Vector();
			}
			Sample.bOverrideVelocity = true;
			Sample.VelocityCmPerSecond = Forward * ForcedSpeed;
			if (CVarWadeForceMoves.GetValueOnGameThread() > 0)
			{
				ForcedOffsetCm += Forward * ForcedSpeed * FMath::Clamp(Dt, 0.0f, 0.1f);
				if (ForcedOffsetCm.Size2D() > WadeForceLoopCm)
				{
					ForcedOffsetCm = FVector::ZeroVector;
				}
				Sample.BodyAbsoluteCm += ForcedOffsetCm;
			}
		}
		else
		{
			ForcedOffsetCm = FVector::ZeroVector;
		}
	}
	PlayerWadingWake.Update(Sample);

	if (CVarWadeDebug.GetValueOnGameThread() > 0 && RuntimeWorld)
	{
		static double LastLogSeconds = -1.0;
		const double Now = RuntimeWorld->GetTimeSeconds();
		if (LastLogSeconds < 0.0 || Now - LastLogSeconds >= WadeDebugIntervalSeconds || Now < LastLogSeconds)
		{
			LastLogSeconds = Now;
			TArray<FAcWaterFieldStampV1> Stamps;
			InteractionField.GetShaderStamps(Stamps);
			for (const FAcWaterFieldStampV1& Stamp : Stamps)
			{
				if (Stamp.Kind == EAcWaterFieldStampKindV1::Wake)
				{
					UE_LOG(LogAcWaterDomain, Log, TEXT("AC_WADE_MOVER id=%08X speed=%.0f strength=%.2f radius=%.0f distance=%.0f"),
						Stamp.SourceObjectId, Stamp.SpeedCmPerSecond, Stamp.Strength01, Stamp.RadiusCm, Stamp.DistanceCm);
				}
			}
			UE_LOG(LogAcWaterDomain, Log,
				TEXT("AC_WADE body=%d waterline=%d depth=%.1f depth01=%.2f speed=%.0f intensity=%.2f active=%d drawn=%d"),
				Sample.bBodyValid ? 1 : 0, Sample.bWaterlineValid ? 1 : 0,
				PlayerWadingWake.GetDepthCm(), PlayerWadingWake.GetDepth01(),
				PlayerWadingWake.GetSpeedCmPerSecond(), PlayerWadingWake.GetIntensity(),
				PlayerWadingWake.IsActive(Sample.ClockSeconds) ? 1 : 0, bPlayerWadingWakeDrawn ? 1 : 0);
		}
	}
}
