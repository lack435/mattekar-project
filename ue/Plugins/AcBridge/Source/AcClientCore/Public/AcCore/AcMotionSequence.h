#pragma once

#include "AcCore/AcDatAnimation.h"
#include "AcCore/AcDatMotionTable.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <variant>
#include <vector>

namespace AcCore
{
	/** Return the available animation's frame count or zero if unavailable. */
	using FAnimationFrameCount = std::function<uint32_t(uint32_t)>;
	using FAnimationLookup = std::function<const FDatAnimation*(uint32_t)>;

	struct FMotionSelection
	{
		bool bAccepted = false;
		uint32_t TransitionCount = 0;
	};

	struct FMotionCursor
	{
		FDatMotionClip Clip;
		double Frame = 0.0;
		bool bCyclic = false;
		// The authored motion that appended this clip, even while another motion is queued.
		uint32_t Command = 0;
	};

	struct FAnimationHookEvent
	{
		uint32_t AnimationId = 0;
		int32_t Frame = 0;
		int32_t PlaybackDirection = 0;
		FDatAnimationHook Hook;
		bool bSynthetic = false;
	};

	struct FMotionDone
	{
		uint32_t Command = 0;
		bool bSucceeded = false;
	};

	using FMotionAdvanceEvent = std::variant<FAnimationHookEvent, FMotionDone>;

	class FMotionSequence final
	{
	public:
		FMotionSelection Initialize(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount,
			uint32_t SetupAnimationId = 0);
		FMotionSelection Select(const FDatMotionTable& Table, uint32_t Command, float Rate,
			const FAnimationFrameCount& FindFrameCount);
		FMotionSelection Stop(const FDatMotionTable& Table, uint32_t Command,
			const FAnimationFrameCount& FindFrameCount);
		void StopCompletely(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount);
		/** Optionally return the local frame increment from root frames and sequence vectors. */
		std::vector<FMotionAdvanceEvent> Advance(double Seconds, const FAnimationLookup& FindAnimation,
			FDatFrame* OutMotion = nullptr);
		std::vector<FMotionDone> TakeImmediateCompletions();
		std::vector<FMotionDone> CancelLinks();
		/**
		 * Whether a change of cycle plays the table's transition link first (retail always does). A presentation-only
		 * sequence that changes gait with the drawn speed turns them off: a link is an in-place clip whose feet do not
		 * travel, so a creature changing gait often skated through them; the drawn clip cross-fades instead.
		 */
		void SetCycleLinks(bool bInCycleLinks) { bCycleLinks = bInCycleLinks; }

		std::optional<FMotionCursor> GetCursor() const;
		std::vector<FMotionCursor> CopyQueuedClips() const;
		bool SeedMatchingCursor(const FMotionCursor& Cursor);
		size_t GetClipCount() const { return Clips.size(); }
		const FDatMotionClip* FindClip(size_t Index) const;
		uint32_t GetStyle() const { return Style; }
		uint32_t GetSubstate() const { return Substate; }
		float GetSubstateRate() const { return SubstateRate; }
		size_t GetPendingActionCount() const { return Actions.size(); }
		bool HasPendingMotions() const { return !PendingMotions.empty(); }
		/**
		 * What the motions selected from here on say about jumping while they are the oldest one unfinished: each by its
		 * own command and, unless it is an action, by the forward command; or, with bHoldsJump, none allows it.
		 */
		void SetJumpPolicy(uint32_t ForwardCommand, bool bHoldsJump);
		bool IsJumpBlocked() const { return !PendingMotions.empty() && PendingMotions.front().bBlocksJump; }
		FDatVector GetVelocity() const { return Velocity; }
		FDatVector GetOmega() const { return Omega; }

	private:
		struct FModifier
		{
			uint32_t Command = 0;
			float Rate = 1.0f;
		};

		struct FPendingMotion
		{
			uint32_t Command = 0;
			uint32_t Transitions = 0;
			bool bBlocksJump = false;
		};

		struct FSequenceClip
		{
			FDatMotionClip Clip;
			uint32_t Command = 0;
		};

		FMotionSelection SelectInternal(const FDatMotionTable& Table, uint32_t Command, float Rate,
			const FAnimationFrameCount& FindFrameCount, bool bForceCycle);
		FMotionSelection SelectStyle(const FDatMotionTable& Table, uint32_t Command, float Rate,
			const FAnimationFrameCount& FindFrameCount);
		FMotionSelection SelectCycle(const FDatMotionTable& Table, uint32_t Command, float Rate,
			const FAnimationFrameCount& FindFrameCount);
		FMotionSelection SelectAction(const FDatMotionTable& Table, uint32_t Command, float Rate,
			const FAnimationFrameCount& FindFrameCount);
		FMotionSelection SelectModifier(const FDatMotionTable& Table, uint32_t Command, float Rate,
			const FAnimationFrameCount& FindFrameCount);
		FMotionSelection StopInternal(const FDatMotionTable& Table, uint32_t Command,
			const FAnimationFrameCount& FindFrameCount);
		void ReapplyModifiers(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount);
		void AddPhysics(const FDatMotion& Motion, float Rate);
		void SubtractPhysics(const FDatMotion& Motion, float Rate);
		void AppendClip(FDatMotionClip Clip, const FAnimationFrameCount& FindFrameCount, uint32_t Command = 0);
		uint32_t Append(const FDatMotion* Motion, float Rate, const FAnimationFrameCount& FindFrameCount,
			uint32_t Command = 0);
		void ReplaceCycle();
		void QueueMotion(uint32_t Command, uint32_t Transitions, bool bBlocksJump = false);
		void RemoveNewestLinks(size_t Count);
		std::vector<FMotionDone> CompleteMotions(uint32_t& InOutLinkCredits);
		FMotionDone CompleteHead(bool bSucceeded);
		void EmitHook(const FAnimationHookEvent& Event, std::vector<FMotionAdvanceEvent>& OutEvents);
		void ApplyMotion(double Seconds, FDatFrame& OutMotion) const;
		void ApplyMotionFrame(const FDatMotionClip& Clip, const FDatAnimation* Animation,
			int32_t Index, int32_t Direction, double Seconds, FDatFrame& OutMotion) const;
		static double InitialFrame(const FDatMotionClip& Clip);
		static double TerminalFrame(const FDatMotionClip& Clip);

		uint32_t Style = 0;
		uint32_t Substate = 0;
		float SubstateRate = 1.0f;
		std::deque<FModifier> Modifiers;
		std::deque<uint32_t> Actions;
		std::deque<FPendingMotion> PendingMotions;
		uint32_t LinkCredits = 0;
		bool bCycleLinks = true;
		bool bForwardBlocksJump = false;
		bool bSelectionHoldsJump = false;
		std::vector<FSequenceClip> Clips;
		size_t CurrentClip = 0;
		double Frame = 0.0;
		FDatVector Velocity;
		FDatVector Omega;
	};
}
