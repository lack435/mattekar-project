#pragma once

#include "CoreMinimal.h"

/** The two Unreal-owned audio presentations in ADR 0025's certified REPLAY path. */
enum class EAcAudioPresentation : uint8
{
	Remastered,
	OriginalView,
};

enum class EAcAudioBoundaryDisposition : uint8
{
	Render,
	ModeScopedDiscard,
	BoundaryDrop,
};

/** Debounces the certified-ready signal while Original View is already active. */
struct ACBRIDGE_API FAcAudioReadinessGracePolicy
{
	static constexpr double GraceSeconds = 0.25;

	bool ShouldExit(bool bReady, double NowSeconds)
	{
		if (bReady)
		{
			Reset();
			return false;
		}
		if (NotReadySinceSeconds < 0.0)
		{
			NotReadySinceSeconds = NowSeconds;
			return false;
		}
		return NowSeconds - NotReadySinceSeconds >= GraceSeconds;
	}

	void Reset() { NotReadySinceSeconds = -1.0; }

private:
	double NotReadySinceSeconds = -1.0;
};

/** Pure ADR section-10 classifier for a late event crossing a presentation boundary. */
struct ACBRIDGE_API FAcAudioBoundaryPolicy
{
	static bool ShouldDiscardModeScoped(bool bAmbientOrInterface, bool bOriginalView)
	{
		return bAmbientOrInterface && !bOriginalView;
	}

	static bool ShouldDrop(uint64 EventFrame, uint64 CurrentFrame,
		uint32 VoiceGeneration, uint32 CommittedGeneration,
		uint64 CutoverFrame, uint32 CutoverEpoch, uint32 CurrentEpoch)
	{
		return EventFrame != 0u && CurrentFrame != 0u && CutoverFrame != 0u &&
			CutoverEpoch != 0u && CutoverEpoch == CurrentEpoch &&
			VoiceGeneration == CommittedGeneration && CurrentFrame >= CutoverFrame &&
			EventFrame < CutoverFrame;
	}

	static EAcAudioBoundaryDisposition Classify(bool bAmbientOrInterface,
		bool bOriginalView, uint64 EventFrame, uint64 CurrentFrame,
		uint32 VoiceGeneration, uint32 CommittedGeneration,
		uint64 CutoverFrame, uint32 CutoverEpoch, uint32 CurrentEpoch)
	{
		if (ShouldDiscardModeScoped(bAmbientOrInterface, bOriginalView))
		{
			return EAcAudioBoundaryDisposition::ModeScopedDiscard;
		}
		if (ShouldDrop(EventFrame, CurrentFrame, VoiceGeneration, CommittedGeneration,
			CutoverFrame, CutoverEpoch, CurrentEpoch))
		{
			return EAcAudioBoundaryDisposition::BoundaryDrop;
		}
		return EAcAudioBoundaryDisposition::Render;
	}
};

/** Serial-number allocator shared by the UE audio-mode transaction and its pure tests. */
struct ACBRIDGE_API FAcAudioModeGenerationPolicy
{
	static bool IsNewer(uint32 Candidate, uint32 Baseline)
	{
		return Candidate != 0u && (Baseline == 0u || static_cast<int32>(Candidate - Baseline) > 0);
	}

	static bool TryAllocate(uint32 CurrentRequest, uint32 CurrentAck, uint32& OutGeneration)
	{
		uint32 Base = 0u;
		if (CurrentRequest == CurrentAck)
		{
			Base = CurrentRequest;
		}
		else if (CurrentRequest == 0u)
		{
			Base = CurrentAck;
		}
		else if (CurrentAck == 0u)
		{
			Base = CurrentRequest;
		}
		else if (IsNewer(CurrentRequest, CurrentAck))
		{
			Base = CurrentRequest;
		}
		else if (IsNewer(CurrentAck, CurrentRequest))
		{
			Base = CurrentAck;
		}
		else
		{
			return false; // exactly half-range apart: no safe serial ordering
		}

		OutGeneration = Base + 1u;
		if (OutGeneration == 0u)
		{
			OutGeneration = 1u;
		}
		return (CurrentRequest == 0u || IsNewer(OutGeneration, CurrentRequest)) &&
			(CurrentAck == 0u || IsNewer(OutGeneration, CurrentAck));
	}
};

/**
 * World-free, generation-tagged ADR 0025 P5 crossfade policy.
 *
 * Prepare() reserves a newer generation without changing routing or gain. CommitPrepared()
 * changes the destination stamp atomically at the visual cut; voices already started stay on
 * their original bus. Advance() then moves the two root gains through a bounded 100 ms
 * equal-power crossfade. A newer reversal starts from the current blend, so rapid toggles
 * cannot apply a stale target or jump in level.
 */
struct ACBRIDGE_API FAcAudioPresentationPolicy
{
	static constexpr float CrossfadeSeconds = 0.1f;

	bool Prepare(EAcAudioPresentation InTarget, uint32 InGeneration)
	{
		if (!IsNewerGeneration(InGeneration, CommittedGeneration) ||
			(PreparedGeneration != 0u && !IsNewerGeneration(InGeneration, PreparedGeneration)))
		{
			return false;
		}
		PreparedTarget = InTarget;
		PreparedGeneration = InGeneration;
		return true;
	}

	bool CommitPrepared(uint32 InGeneration)
	{
		if (InGeneration == 0u || InGeneration != PreparedGeneration)
		{
			return false;
		}
		const EAcAudioPresentation TargetToCommit = PreparedTarget;
		PreparedGeneration = 0u;
		return Commit(TargetToCommit, InGeneration);
	}

	bool CancelPrepared(uint32 InGeneration)
	{
		if (InGeneration == 0u || InGeneration != PreparedGeneration)
		{
			return false;
		}
		PreparedGeneration = 0u;
		return true;
	}

	bool Commit(EAcAudioPresentation InTarget, uint32 InGeneration)
	{
		if (!IsNewerGeneration(InGeneration, CommittedGeneration))
		{
			return false;
		}
		if (PreparedGeneration != 0u && !IsNewerGeneration(PreparedGeneration, InGeneration))
		{
			PreparedGeneration = 0u;
		}
		Target = InTarget;
		CommittedGeneration = InGeneration;
		return true;
	}

	/** Loss/teardown fail-safe. Does not invent a generation; the next normal commit must still be newer. */
	void ForceEndpoint(EAcAudioPresentation InTarget)
	{
		Target = InTarget;
		PreparedGeneration = 0u;
		Blend = InTarget == EAcAudioPresentation::OriginalView ? 1.0f : 0.0f;
	}

	void Advance(float DeltaSeconds)
	{
		const float TargetBlend = Target == EAcAudioPresentation::OriginalView ? 1.0f : 0.0f;
		const float Step = FMath::Max(0.0f, DeltaSeconds) / CrossfadeSeconds;
		Blend = FMath::Clamp(FMath::FInterpConstantTo(Blend, TargetBlend, 1.0f, Step), 0.0f, 1.0f);
	}

	EAcAudioPresentation GetTarget() const { return Target; }
	uint32 GetCommittedGeneration() const { return CommittedGeneration; }
	uint32 GetPreparedGeneration() const { return PreparedGeneration; }
	bool IsPrepared(uint32 InGeneration) const
	{
		return InGeneration != 0u && InGeneration == PreparedGeneration;
	}
	bool IsTransitioning() const
	{
		return Target == EAcAudioPresentation::OriginalView ? Blend < 1.0f : Blend > 0.0f;
	}
	float GetBlend() const { return Blend; }
	float GetRemasteredGain() const
	{
		if (Blend <= 0.0f) return 1.0f;
		if (Blend >= 1.0f) return 0.0f;
		return FMath::Cos(Blend * UE_HALF_PI);
	}
	float GetOriginalViewGain() const
	{
		if (Blend <= 0.0f) return 0.0f;
		if (Blend >= 1.0f) return 1.0f;
		return FMath::Sin(Blend * UE_HALF_PI);
	}

	static bool IsNewerGeneration(uint32 Candidate, uint32 Baseline)
	{
		return FAcAudioModeGenerationPolicy::IsNewer(Candidate, Baseline);
	}

private:
	EAcAudioPresentation Target = EAcAudioPresentation::Remastered;
	EAcAudioPresentation PreparedTarget = EAcAudioPresentation::Remastered;
	uint32 CommittedGeneration = 0u;
	uint32 PreparedGeneration = 0u;
	float Blend = 0.0f;
};
