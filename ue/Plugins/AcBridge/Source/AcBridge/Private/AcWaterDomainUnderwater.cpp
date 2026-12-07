// ADR 0031 P4A base-boundary underwater pass and Original-View fence.
// UAcWaterDomain is declared once in the public header and implemented across several
// translation units; this file carries the underwater post-process pass, its verdict, and the OV commit fence. Pure code motion split out of
// AcWaterDomain.cpp -- behavior is unchanged.

#include "AcWaterDomain.h"

#include "AcEnvironmentInteractionDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWaterUnderwaterReviewed.h"
#include "AcWeatherDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "MattekarRenditionSubsystem.h"
#include "ProceduralMeshComponent.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

#include "Async/Async.h"
#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Containers/Queue.h"
#include "Components/SceneComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeLock.h"
#include "UObject/SoftObjectPath.h"

#include "AcWaterDomainInternal.h"

namespace
{
	// ADR 0031 P4A underwater base-boundary pass (section 8). Frozen conservative centimetre
	// constants; the >= 25 cm floor is the water-contracts-v1.md requirement. Re-approvable with
	// recorded P5 evidence.
	constexpr float UnderwaterUncertaintyFloorCm = 25.0f;
	constexpr float UnderwaterRouteTaperDeltaCm = 60.0f;
	constexpr float UnderwaterPlaneFitErrorCm = 25.0f;
	constexpr float UnderwaterMarginCm =
		UnderwaterRouteTaperDeltaCm > UnderwaterPlaneFitErrorCm
			? (UnderwaterRouteTaperDeltaCm > UnderwaterUncertaintyFloorCm
				? UnderwaterRouteTaperDeltaCm : UnderwaterUncertaintyFloorCm)
			: (UnderwaterPlaneFitErrorCm > UnderwaterUncertaintyFloorCm
				? UnderwaterPlaneFitErrorCm : UnderwaterUncertaintyFloorCm);
	static_assert(UnderwaterMarginCm >= 25.0f,
		"underwater optical uncertainty cannot be configured below 25 cm (water-contracts-v1.md)");
	constexpr float UnderwaterEntryHysteresisCm = 20.0f; // dead-band below the band, anti-flicker
	constexpr float UnderwaterMaxAdmittedBaseSpreadCm = 200.0f; // only near-level regions
	constexpr float UnderwaterFullAbsorptionDepthCm = 800.0f;   // depth -> full absorption
	constexpr float UnderwaterBlendFadeCm = 60.0f;              // C0 waterline fade width
	constexpr float UnderwaterOverlapProbeCm = 200.0f;          // bounded static-overlap probe
	constexpr float UnderwaterOverheadTraceCm = 5000.0f;        // upward bridge/building ray
	constexpr float UnderwaterEdgeBand = 0.12f;                 // ownership-UV Classic-seam band
	constexpr const TCHAR* UnderwaterMaterialPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterUnderwater.M_AcWaterUnderwater");
	constexpr const TCHAR* UnderwaterReviewedBodiesPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/DA_AcWaterUnderwaterReviewedBodies.DA_AcWaterUnderwaterReviewedBodies");

	bool ParseWaterDigestHex(const FString& Hex, FAcWaterDigest& OutDigest)
	{
		if (Hex.Len() != 64)
		{
			return false;
		}
		for (int32 Index = 0; Index < 32; ++Index)
		{
			const TCHAR Hi = Hex[Index * 2];
			const TCHAR Lo = Hex[Index * 2 + 1];
			if (!FChar::IsHexDigit(Hi) || !FChar::IsHexDigit(Lo))
			{
				return false;
			}
			OutDigest.Bytes[Index] = static_cast<uint8>(
				(FParse::HexDigit(Hi) << 4) | FParse::HexDigit(Lo));
		}
		return true;
	}
}

// --- ADR 0031 P4A underwater base-boundary pass (section 8) --------------------------------

void UAcWaterDomain::LoadUnderwaterReviewedBodies()
{
	UnderwaterReviewedBodies.Reset();
	// Fail-closed: an absent/empty allowlist means the pass never enables.
	const UAcWaterUnderwaterReviewed* Asset =
		LoadObject<UAcWaterUnderwaterReviewed>(nullptr, UnderwaterReviewedBodiesPath);
	if (!Asset)
	{
		return;
	}
	for (const FAcWaterUnderwaterReviewedBody& Row : Asset->ReviewedBodies)
	{
		FAcWaterDigest Digest;
		if (ParseWaterDigestHex(Row.BodyIdHex, Digest))
		{
			UnderwaterReviewedBodies.Add(Digest);
		}
	}
}

bool UAcWaterDomain::IsOriginalViewActive() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (TestOriginalViewActiveOverride.IsSet())
	{
		return TestOriginalViewActiveOverride.GetValue();
	}
#endif
	return LegacyView && LegacyView->GetNativePresentationMode() != EAcLegacyViewMode::Remastered;
}

void UAcWaterDomain::OnOriginalViewEnterBegin()
{
	// Pre-render fence (F10): a completed OV entry suppresses the pass immediately, before the
	// transition frame renders, independent of tick order or a deferred candidate-clear.
	bOvSuppressed = true;
	FenceEntryGeneration = CandidatePresentationGeneration;
	ForceUnderwaterOff();
}

void UAcWaterDomain::OnCandidatePresentationCommitted()
{
	CandidatePresentationGeneration =
		CandidatePresentationGeneration + 1u == 0u ? 1u : CandidatePresentationGeneration + 1u;
	// F3: capture the OV mode AT COMMIT TIME. Only a commit observed while Remastered can release
	// the OV fence, so a commit landing during OV never stamps the Remastered generation.
	if (!IsOriginalViewActive())
	{
		LastRemasteredCommitGeneration = CandidatePresentationGeneration;
	}
	// F12: restore eligibility for any region already committed under the now-active candidate
	// (recovers a clear-then-reflip back to the same candidate).
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		if (Pair.Value.IsValid() && Pair.Value->bDedicatedCommitted)
		{
			Pair.Value->bUnderwaterEligible = true;
		}
	}
}

void UAcWaterDomain::MarkAllRegionsUnderwaterIneligible()
{
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		if (Pair.Value.IsValid())
		{
			Pair.Value->bUnderwaterEligible = false;
		}
	}
}

void UAcWaterDomain::ForceUnderwaterOff()
{
	bUnderwaterSubmerged = false;
	UnderwaterBlendWeight = 0.0f;
	if (UnderwaterVolume && UnderwaterVolume->Settings.WeightedBlendables.Array.Num() > 0)
	{
		UnderwaterVolume->Settings.WeightedBlendables.Array[0].Weight = 0.0f;
	}
}

void UAcWaterDomain::EnsureUnderwaterVolume()
{
	if (UnderwaterVolume || !RuntimeWorld)
	{
		return;
	}
	UMaterialInterface* Master =
		LoadObject<UMaterialInterface>(nullptr, UnderwaterMaterialPath);
	if (!Master)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	APostProcessVolume* Volume = RuntimeWorld->SpawnActor<APostProcessVolume>(
		APostProcessVolume::StaticClass(), FTransform::Identity, Params);
	if (!Volume)
	{
		return;
	}
	Volume->bUnbound = true;
	Volume->bEnabled = true;
	Volume->Priority = -100.0f;
	UnderwaterMid = UMaterialInstanceDynamic::Create(Master, this);
	if (!UnderwaterMid)
	{
		Volume->Destroy();
		return;
	}
	Volume->Settings.WeightedBlendables.Array.Empty();
	Volume->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(0.0f, UnderwaterMid));
	UnderwaterVolume = Volume;
	UnderwaterBlendWeight = 0.0f;
}

void UAcWaterDomain::DestroyUnderwaterVolume()
{
	if (UnderwaterVolume)
	{
		AcWorldTeardown::DestroyActorUnlessTearingDown(UnderwaterVolume);
		UnderwaterVolume = nullptr;
	}
	UnderwaterMid = nullptr;
	UnderwaterBlendWeight = 0.0f;
}

bool UAcWaterDomain::ComputeUnderwaterVerdict(
	const FVector& AbsoluteCameraCm, float& OutBaseLowZ, float& OutBaseHighZ,
	FAcWaterDigest& OutRegionId, FAcWaterDigest& OutBodyId) const
{
	OutBaseLowZ = 0.0f;
	OutBaseHighZ = 0.0f;
	OutRegionId = {};
	OutBodyId = {};
	if (bOvSuppressed || !Candidate)
	{
		return false;
	}
	// Declared only at High/Ultra (section 4). Fail-closed allowlist (F5).
	if (WaterQuality != EAcWaterQuality::High && WaterQuality != EAcWaterQuality::Ultra)
	{
		return false;
	}
	if (UnderwaterReviewedBodies.Num() == 0)
	{
		return false;
	}
	const FAcWaterMaskArtifact& Mask = Candidate->Artifacts->GetMask();
	FAcWaterDigest RegionId;
	if (!Mask.ResolveOwnershipRegion(AbsoluteCameraCm, RegionId))
	{
		return false;
	}
	// Resolve to a currently committed + eligible region of the active candidate identity.
	const FStagedLandblock* Region = nullptr;
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		const FStagedLandblock* Candidate2 = Pair.Value.Get();
		if (Candidate2 && Candidate2->bDedicatedCommitted && Candidate2->bUnderwaterEligible &&
			Candidate2->OwnershipBinding.RegionId == RegionId)
		{
			Region = Candidate2;
			break;
		}
	}
	if (!Region)
	{
		return false;
	}
	// Reviewed bridge/building-free body (F5).
	if (!UnderwaterReviewedBodies.Contains(Region->OwnershipBinding.BodyId))
	{
		return false;
	}
	// Approved near-level ordinary-water class: Ocean(1)/Lake(2)/Pond(4). River/wetland/interior/
	// special/unknown are deferred (section 8).
	const FAcWaterOwnershipRegionV1* OwnershipRegion =
		Candidate->Artifacts->GetIndexAndTiles().FindOwnershipRegion(RegionId);
	const uint8 BodyClass = OwnershipRegion ? OwnershipRegion->BodyClass : 0;
	if (BodyClass != 1 && BodyClass != 2 && BodyClass != 4)
	{
		return false;
	}
	// Measured flatness (F1): only near-level regions admitted; the envelope + margin bounds the
	// mean-to-sample error.
	const float SpreadCm = Region->RegionBaseZMaxCm - Region->RegionBaseZMinCm;
	if (SpreadCm > UnderwaterMaxAdmittedBaseSpreadCm)
	{
		return false;
	}
	// Clean fully-interior open water, off the bank band (F4/F8): conservative two-triangle sample.
	uint8 Coverage = 0;
	uint8 Validity = 0;
	uint8 Bank = 1;
	if (!Mask.SampleRegion(RegionId, AbsoluteCameraCm, Coverage, Validity, Bank) ||
		Coverage != 255 || Validity == 0 || Bank != 0)
	{
		return false;
	}
	// Runtime mixed-route exclusion (f6): disable only when the camera is within a fixed
	// ownership-UV edge band of a region edge whose RUNTIME neighbor is Classic (from the
	// neighbor-owner bits, not the static route-boundary plane). Interior samples pass even if a
	// distant edge borders Classic, so single-region bodies still show underwater in their middle.
	if (Streamer)
	{
		const FAcWaterMaskRegionV1* MaskRegion = Mask.FindRegion(RegionId);
		if (MaskRegion && MaskRegion->MaximumXcm > MaskRegion->MinimumXcm &&
			MaskRegion->MaximumYcm > MaskRegion->MinimumYcm)
		{
			const FLinearColor Neighbors =
				Streamer->GetWaterNeighborOwners(Region->OwnershipBinding.BoundLandblock);
			const float U = static_cast<float>(
				(AbsoluteCameraCm.X - MaskRegion->MinimumXcm) /
				static_cast<double>(MaskRegion->MaximumXcm - MaskRegion->MinimumXcm));
			const float V = static_cast<float>(
				(-AbsoluteCameraCm.Y - MaskRegion->MinimumYcm) /
				static_cast<double>(MaskRegion->MaximumYcm - MaskRegion->MinimumYcm));
			if ((Neighbors.R < 0.5f && U < UnderwaterEdgeBand) ||
				(Neighbors.G < 0.5f && U > 1.0f - UnderwaterEdgeBand) ||
				(Neighbors.B < 0.5f && V < UnderwaterEdgeBand) ||
				(Neighbors.A < 0.5f && V > 1.0f - UnderwaterEdgeBand))
			{
				return false;
			}
		}
	}
	OutBaseLowZ = Region->RegionBaseZMinCm;
	OutBaseHighZ = Region->RegionBaseZMaxCm;
	OutRegionId = RegionId;
	OutBodyId = Region->OwnershipBinding.BodyId;
	return true;
}

void UAcWaterDomain::UpdateUnderwaterPass(const FAcFrameContextV2& Ctx, float Dt)
{
	// Release the OV fence only on a candidate commit observed while Remastered, strictly after
	// entry (F3/F14) -- never on the IsEnabled cvar (F11).
	if (bOvSuppressed && !IsOriginalViewActive() &&
		LastRemasteredCommitGeneration > FenceEntryGeneration)
	{
		bOvSuppressed = false;
	}

	float TargetBlend = 0.0f;
	float SubmergedDepth01 = 0.0f;
	bool bSubmergedThisFrame = false;
	if (Ctx.bInWorld)
	{
		// Rendered camera in absolute-UE cm (relative camera + accumulated world origin), matching
		// the frame the ACWM resolver and mover contacts use (F2).
		bool bHaveCamera = false;
		FVector AbsoluteCameraCm = FVector::ZeroVector;
		FVector RelativeCameraCm = FVector::ZeroVector;
#if WITH_DEV_AUTOMATION_TESTS
		if (bUseTestCameraSample)
		{
			AbsoluteCameraCm = TestCameraSampleCm;
			RelativeCameraCm = TestCameraSampleCm;
			bHaveCamera = true;
		}
#endif
		if (!bHaveCamera && RuntimeWorld)
		{
			if (APlayerController* PC = RuntimeWorld->GetFirstPlayerController())
			{
				if (APlayerCameraManager* Cam = PC->PlayerCameraManager)
				{
					RelativeCameraCm = Cam->GetCameraLocation();
					AbsoluteCameraCm =
						RelativeCameraCm + FVector(RuntimeWorld->OriginLocation);
					bHaveCamera = true;
				}
			}
		}
		if (bHaveCamera)
		{
			float BaseLowZ = 0.0f;
			float BaseHighZ = 0.0f;
			FAcWaterDigest RegionId;
			FAcWaterDigest BodyId;
			if (ComputeUnderwaterVerdict(AbsoluteCameraCm, BaseLowZ, BaseHighZ, RegionId, BodyId))
			{
				// Identity-keyed hysteresis (f1): a region/body/candidate change drops the hold, so
				// moving from a submerged region into another valid region requires a fresh entry.
				const FString CandidateIdentity =
					Candidate.IsValid() ? Candidate->ProviderCandidateIdentity : FString();
				if (bUnderwaterSubmerged &&
					(!(RegionId == ActiveUnderwaterRegionId) ||
					 !(BodyId == ActiveUnderwaterBodyId) ||
					 ActiveUnderwaterCandidateIdentity != CandidateIdentity))
				{
					bUnderwaterSubmerged = false;
				}
				const float CameraZ = static_cast<float>(AbsoluteCameraCm.Z);
				const float BandBottom = BaseLowZ - UnderwaterMarginCm;
				// Any sample inside [Min-Margin, Max+Margin] disables (F8); hysteresis only below.
				const bool bWouldSubmerge = bUnderwaterSubmerged
					? CameraZ < BandBottom
					: CameraZ < BandBottom - UnderwaterEntryHysteresisCm;
				// The bounded overhead trace runs only for a frame that would actually be submerged
				// (f7), not on every eligible above-water tick.
				if (bWouldSubmerge && !IsUnderwaterOverheadBlocked(RelativeCameraCm))
				{
					bSubmergedThisFrame = true;
					ActiveUnderwaterRegionId = RegionId;
					ActiveUnderwaterBodyId = BodyId;
					ActiveUnderwaterCandidateIdentity = CandidateIdentity;
					TargetBlend = FMath::Clamp(
						(BandBottom - CameraZ) / UnderwaterBlendFadeCm, 0.0f, 1.0f);
					// Absorption depth scales over the full 800 cm, independent of the waterline
					// blend fade (f5).
					SubmergedDepth01 = FMath::Clamp(
						(BaseLowZ - CameraZ) / UnderwaterFullAbsorptionDepthCm, 0.0f, 1.0f);
				}
			}
		}
	}
	bUnderwaterSubmerged = bSubmergedThisFrame;

	if (TargetBlend <= 0.0f && UnderwaterBlendWeight <= 0.0f)
	{
		return; // fully off; no need to create/touch the volume
	}
	EnsureUnderwaterVolume();
	if (!UnderwaterVolume || UnderwaterVolume->Settings.WeightedBlendables.Array.Num() == 0)
	{
		return;
	}
	UnderwaterBlendWeight = FMath::FInterpTo(UnderwaterBlendWeight, TargetBlend, Dt, 8.0f);
	if (UnderwaterBlendWeight < 0.001f)
	{
		UnderwaterBlendWeight = 0.0f;
	}
	UnderwaterVolume->Settings.WeightedBlendables.Array[0].Weight = UnderwaterBlendWeight;
	if (UnderwaterMid)
	{
		const float ReducedMotion =
			UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion() ? 1.0f : 0.0f;
		UnderwaterMid->SetScalarParameterValue(
			TEXT("WaterUnderwaterQuality"), static_cast<float>(WaterQuality));
		UnderwaterMid->SetScalarParameterValue(TEXT("WaterUnderwaterReduced"), ReducedMotion);
		UnderwaterMid->SetScalarParameterValue(TEXT("WaterUnderwaterDepth"), SubmergedDepth01);
	}
}

bool UAcWaterDomain::IsUnderwaterOverheadBlocked(const FVector& RelativeCameraCm) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bUseTestCameraSample)
	{
		return false; // unit tests exercise the data verdict; the trace is a live-world gate
	}
#endif
	if (!RuntimeWorld)
	{
		return false;
	}
	// Conservative bridge/building suppression (F5): a bounded overlap around the camera plus a
	// short upward ray against static + dynamic world geometry. Dedicated water is NoCollision and
	// is not hit. Runs only on submerged-eligible frames (rare).
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
	ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams QueryParams(TEXT("AcWaterUnderwaterOverhead"), false);
	if (RuntimeWorld->OverlapAnyTestByObjectType(
			RelativeCameraCm, FQuat::Identity, ObjectParams,
			FCollisionShape::MakeSphere(UnderwaterOverlapProbeCm), QueryParams))
	{
		return true;
	}
	const FVector Up = RelativeCameraCm + FVector(0.0f, 0.0f, UnderwaterOverheadTraceCm);
	return RuntimeWorld->LineTraceTestByObjectType(
		RelativeCameraCm, Up, ObjectParams, QueryParams);
}
