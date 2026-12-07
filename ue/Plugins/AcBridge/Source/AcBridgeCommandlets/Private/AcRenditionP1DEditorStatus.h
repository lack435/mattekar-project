#pragma once

#include "HAL/PlatformTime.h"
#include "MattekarRenditionSubsystem.h"

/**
 * The family-resolution contract the P1D editor proofs check a committed generation against.
 *
 * P1D ran on built-in no-op participants only, so every family resolved Classic with
 * SyntheticClassicNoOp. Since then World Art, Environment and Water resolve globally from their
 * availability masks (MattekarRenditionCoordinator SetFamilyStatus): the best available choice
 * at or below the request, with no reason when it is the request, RequestedUnavailableDownward
 * Fallback when it is lower, and QualityOff (Classic) when Environment's or Water's quality
 * tier is off (World Art is always demanded). An owner that fails to prepare a global family's
 * candidate moves it to a lower available choice with CandidatePrepareFailedDownwardFallback
 * (for example a Remastered route missing from this machine's Local set). The other families
 * resolve per object and stay Classic here. Which choices are available and preparable depends on the installed
 * content, so the proofs check the rule, not the outcome.
 */
namespace AcRenditionP1DEditorStatus
{
	inline bool IsGlobalPresentationFamily(EMattekarRenditionFamily Family)
	{
		return Family == EMattekarRenditionFamily::WorldArt ||
			Family == EMattekarRenditionFamily::Environment ||
			Family == EMattekarRenditionFamily::Water;
	}

	inline bool IsFamilyResolutionConsistent(const FMattekarRenditionFamilyStatus& Status)
	{
		if (!IsGlobalPresentationFamily(Status.Family))
		{
			return Status.Effective == EMattekarRenditionChoiceV1::Classic &&
				Status.FallbackReason == FName(TEXT("SyntheticClassicNoOp"));
		}
		if (Status.FallbackReason == FName(TEXT("QualityOff")))
		{
			return Status.Family != EMattekarRenditionFamily::WorldArt &&
				Status.Effective == EMattekarRenditionChoiceV1::Classic;
		}
		const int32 Requested = static_cast<int32>(Status.Requested);
		const int32 Effective = static_cast<int32>(Status.Effective);
		if (Effective > Requested || (Status.AvailableMask & (1u << Effective)) == 0)
		{
			return false;
		}
		// Choices above the effective one, up to the request, that were available.
		bool bSkippedAvailable = false;
		for (int32 Choice = Effective + 1; Choice <= Requested; ++Choice)
		{
			bSkippedAvailable |= (Status.AvailableMask & (1u << Choice)) != 0;
		}
		if (Status.FallbackReason == FName(TEXT("CandidatePrepareFailedDownwardFallback")))
		{
			// Only a higher candidate that was available can have failed to prepare.
			return bSkippedAvailable;
		}
		// Plain downward fallback never skips an available choice.
		return !bSkippedAvailable && Status.FallbackReason == (Effective == Requested
			? FName(NAME_None) : FName(TEXT("RequestedUnavailableDownwardFallback")));
	}

	/** The requested generation has committed and no other transition is in flight. */
	inline bool IsRequestedGenerationCommitted(const FMattekarRenditionStatusSnapshot& Snapshot)
	{
		return Snapshot.CommittedGeneration == Snapshot.RequestedGeneration &&
			Snapshot.State != EMattekarRenditionTransitionState::Preparing &&
			Snapshot.State != EMattekarRenditionTransitionState::ReadyToCommit &&
			Snapshot.State != EMattekarRenditionTransitionState::WaitingForAbort;
	}

	/**
	 * How long one latent step of a P1D editor proof may wait: PIE starting or ending, or a
	 * transition settling or committing. A frame count is no bound. Editor frames take from a few
	 * milliseconds to tens of them, so 1800 frames lasted about 14 s late in a full suite. That is
	 * shorter than a slow prepare the coordinator still finishes on its own clock (#4523). The
	 * coordinator settles every transition within two transactions (a timed-out prepare retries
	 * once). Each transaction is its prepare deadline plus an abort acknowledgement for each
	 * fallback attempt. The margin covers PIE start and the commit frame.
	 */
	constexpr double LatentWaitSeconds = 2.0 * (FMattekarRenditionP1Limits::PrepareDeadlineSeconds +
		FMattekarRenditionP1Limits::MaxFallbackAttempts *
			FMattekarRenditionP1Limits::AbortAckDeadlineSeconds) + 15.0;

	/** A wall-clock bound on one latent wait, started by its first poll after construction or Reset. */
	struct FLatentWait
	{
		/** Polled each frame the awaited condition is not met yet; true once LatentWaitSeconds passed. */
		bool HasExpired()
		{
			const double NowSeconds = FPlatformTime::Seconds();
			if (StartSeconds < 0.0)
			{
				StartSeconds = NowSeconds;
			}
			return NowSeconds - StartSeconds >= LatentWaitSeconds;
		}

		void Reset()
		{
			StartSeconds = -1.0;
		}

	private:
		double StartSeconds = -1.0;
	};

	/**
	 * The coordinator has given up on the requested generation: it kept the previous one, or an
	 * owner stopped answering or blocked it. A wait for that generation to commit cannot succeed.
	 */
	inline bool HasTransitionFailed(const FMattekarRenditionStatusSnapshot& Snapshot)
	{
		return Snapshot.State == EMattekarRenditionTransitionState::RetainedPreviousGeneration ||
			Snapshot.State == EMattekarRenditionTransitionState::AbortUnresponsive ||
			Snapshot.State == EMattekarRenditionTransitionState::OwnerBlocked;
	}

	/** The transition's state, attempt, generations and failure, for failure messages. */
	inline FString DescribeTransition(const FMattekarRenditionStatusSnapshot& Snapshot)
	{
		return FString::Printf(TEXT("state=%d attempt=%d requested_gen=%lld committed_gen=%lld failure='%s'"),
			static_cast<int32>(Snapshot.State), Snapshot.AttemptIndex, Snapshot.RequestedGeneration,
			Snapshot.CommittedGeneration, *Snapshot.FailureReason);
	}

	/** "family:requested/effective/mask/reason" for each family, for failure messages. */
	inline FString DescribeFamilies(const FMattekarRenditionStatusSnapshot& Snapshot)
	{
		TArray<FString> Parts;
		for (const FMattekarRenditionFamilyStatus& Family : Snapshot.Families)
		{
			Parts.Add(FString::Printf(TEXT("%d:%d/%d/0x%02x/%s%s"), static_cast<int32>(Family.Family),
				static_cast<int32>(Family.Requested), static_cast<int32>(Family.Effective),
				Family.AvailableMask, *Family.FallbackReason.ToString(),
				IsFamilyResolutionConsistent(Family) ? TEXT("") : TEXT("!")));
		}
		return FString::Join(Parts, TEXT(" "));
	}

	/** Families whose resolution follows the contract; a whole snapshot is consistent at 8. */
	inline int32 CountConsistentFamilies(const FMattekarRenditionStatusSnapshot& Snapshot)
	{
		int32 Consistent = 0;
		for (const FMattekarRenditionFamilyStatus& Family : Snapshot.Families)
		{
			Consistent += IsFamilyResolutionConsistent(Family) ? 1 : 0;
		}
		return Consistent;
	}
}
