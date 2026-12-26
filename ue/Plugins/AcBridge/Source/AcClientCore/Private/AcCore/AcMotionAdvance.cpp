#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcMotionInterpreter.h"

#include "AcObjectFrame.h"
#include <cmath>

namespace AcCore
{
	static constexpr uint32_t PendingStyleBit = 0x80000000u;
	static constexpr uint32_t PendingCycleBit = 0x40000000u;
	static constexpr uint32_t PendingModifierBit = 0x20000000u;
	static constexpr uint32_t PendingActionBit = 0x10000000u;
	static constexpr float MinimumAdvanceRate = 0.0002f;

	void FMotionSequence::SetJumpPolicy(uint32_t ForwardCommand, bool bHoldsJump)
	{
		bForwardBlocksJump = !MotionCommand::AllowsJump(ForwardCommand);
		bSelectionHoldsJump = bHoldsJump;
	}

	void FMotionSequence::QueueMotion(uint32_t Command, uint32_t Transitions, bool bBlocksJump)
	{
		PendingMotions.push_back({Command, Transitions, bBlocksJump});
		size_t Latest = PendingMotions.size();
		while (Latest != 0 && !PendingMotions[Latest - 1].Transitions)
		{
			--Latest;
		}
		if (!Latest)
		{
			return;
		}

		const uint32_t LatestCommand = PendingMotions[Latest - 1].Command;
		const bool bIsCycle = (LatestCommand & (PendingCycleBit | PendingModifierBit)) == PendingCycleBit;
		if (!bIsCycle && !(LatestCommand & PendingStyleBit))
		{
			return;
		}
		const uint32_t BarrierMask = bIsCycle
			? PendingStyleBit | PendingModifierBit | PendingActionBit
			: PendingCycleBit | PendingModifierBit | PendingActionBit;
		for (size_t Index = Latest - 1; Index != 0; --Index)
		{
			const FPendingMotion& Earlier = PendingMotions[Index - 1];
			if (Earlier.Command == LatestCommand && (!bIsCycle || Earlier.Transitions))
			{
				uint32_t Removed = 0;
				for (size_t Newer = Index; Newer < PendingMotions.size(); ++Newer)
				{
					Removed += PendingMotions[Newer].Transitions;
					PendingMotions[Newer].Transitions = 0;
				}
				RemoveNewestLinks(Removed);
				return;
			}
			if (Earlier.Transitions && (Earlier.Command & BarrierMask))
			{
				return;
			}
		}
	}

	void FMotionSequence::RemoveNewestLinks(size_t Count)
	{
		while (Count && Clips.size() > 1)
		{
			const size_t Index = Clips.size() - 2;
			if (CurrentClip == Index)
			{
				Frame = InitialFrame(Clips.back().Clip);
			}
			else if (CurrentClip > Index)
			{
				--CurrentClip;
			}
			Clips.erase(Clips.end() - 2);
			--Count;
		}
	}

	FMotionDone FMotionSequence::CompleteHead(bool bSucceeded)
	{
		const uint32_t Command = PendingMotions.front().Command;
		PendingMotions.pop_front();
		if ((Command & PendingActionBit) && !Actions.empty())
		{
			Actions.pop_front();
		}
		return {Command, bSucceeded};
	}

	std::vector<FMotionDone> FMotionSequence::CompleteMotions(uint32_t& InOutLinkCredits)
	{
		std::vector<FMotionDone> Completed;
		while (!PendingMotions.empty() && PendingMotions.front().Transitions <= InOutLinkCredits)
		{
			InOutLinkCredits -= PendingMotions.front().Transitions;
			Completed.push_back(CompleteHead(true));
		}
		return Completed;
	}

	std::vector<FMotionDone> FMotionSequence::TakeImmediateCompletions()
	{
		uint32_t NoLinkCredits = 0;
		return CompleteMotions(NoLinkCredits);
	}

	std::vector<FMotionDone> FMotionSequence::CancelLinks()
	{
		if (!Clips.empty())
		{
			RemoveNewestLinks(Clips.size() - 1);
		}
		LinkCredits = 0;
		std::vector<FMotionDone> Completed;
		while (!PendingMotions.empty())
		{
			Completed.push_back(CompleteHead(false));
		}
		return Completed;
	}

	void FMotionSequence::EmitHook(const FAnimationHookEvent& Event, std::vector<FMotionAdvanceEvent>& OutEvents)
	{
		OutEvents.emplace_back(Event);
		if (Event.Hook.Type == EAnimationHookType::AnimDone && !PendingMotions.empty())
		{
			++LinkCredits;
			for (const FMotionDone& Completed : CompleteMotions(LinkCredits))
			{
				OutEvents.emplace_back(Completed);
			}
			if (PendingMotions.empty())
			{
				LinkCredits = 0;
			}
		}
	}

	void FMotionSequence::ApplyMotion(double Seconds, FDatFrame& OutMotion) const
	{
		OutMotion.Origin.X = static_cast<float>(OutMotion.Origin.X + Velocity.X * Seconds);
		OutMotion.Origin.Y += static_cast<float>(Velocity.Y * Seconds);
		OutMotion.Origin.Z += static_cast<float>(Velocity.Z * Seconds);
		const FDatVector LocalAxis{static_cast<float>(Omega.X * Seconds), static_cast<float>(Omega.Y * Seconds),
			static_cast<float>(Omega.Z * Seconds)};
		ObjectFrame::RotateWorld(OutMotion, ObjectFrame::Rotate(OutMotion, LocalAxis));
	}

	void FMotionSequence::ApplyMotionFrame(const FDatMotionClip& Clip, const FDatAnimation* Animation,
		int32_t Index, int32_t Direction, double Seconds, FDatFrame& OutMotion) const
	{
		if (Animation && static_cast<size_t>(Index) < Animation->RootFrames.size())
		{
			const FDatFrame& Root = Animation->RootFrames[Index];
			OutMotion = Direction > 0 ? ObjectFrame::Combine(OutMotion, Root) : ObjectFrame::Remove(OutMotion, Root);
		}
		if (std::abs(Clip.FrameRate) > MinimumAdvanceRate)
		{
			ApplyMotion(std::copysign(1.0 / std::abs(Clip.FrameRate), Seconds), OutMotion);
		}
	}

	std::vector<FMotionAdvanceEvent> FMotionSequence::Advance(double Seconds, const FAnimationLookup& FindAnimation,
		FDatFrame* OutMotion)
	{
		std::vector<FMotionAdvanceEvent> Events;
		if (OutMotion)
		{
			*OutMotion = ObjectFrame::Identity;
			if (Clips.empty() && std::isfinite(Seconds))
			{
				ApplyMotion(Seconds, *OutMotion);
			}
		}
		while (CurrentClip < Clips.size() && std::isfinite(Seconds))
		{
			const size_t PreviousClip = CurrentClip;
			const double PreviousFrame = Frame;
			const FDatMotionClip& Clip = Clips[CurrentClip].Clip;
			const double Step = Seconds * Clip.FrameRate;
			if (Step == 0.0 || !std::isfinite(Step))
			{
				if (OutMotion && Step == 0.0 && std::abs(Seconds) > ObjectFrame::Epsilon)
				{
					ApplyMotion(Seconds, *OutMotion);
				}
				break;
			}

			const int32_t Direction = Step > 0.0 ? 1 : -1;
			const int32_t Start = static_cast<int32_t>(std::floor(Frame));
			Frame += Step;
			const int32_t Bound = Direction > 0 ? Clip.HighFrame : Clip.LowFrame;
			const bool bCrossedBoundary = Direction > 0 ? Frame >= Bound + 1.0 : Frame < Bound;
			const int32_t StopFrame = bCrossedBoundary ? Bound : static_cast<int32_t>(std::floor(Frame));
			const FDatAnimation* Animation = FindAnimation ? FindAnimation(Clip.AnimationId) : nullptr;
			if ((Animation || OutMotion) && (Direction > 0 ? Start < StopFrame : Start > StopFrame))
			{
				for (int32_t Index = Start; Index != StopFrame; Index += Direction)
				{
					if (OutMotion)
					{
						ApplyMotionFrame(Clip, Animation, Index, Direction, Seconds, *OutMotion);
					}
					if (!Animation || static_cast<size_t>(Index) >= Animation->Frames.size())
					{
						continue;
					}
					for (const FDatAnimationHook& Hook : Animation->Frames[Index].Hooks)
					{
						if (Hook.Type != EAnimationHookType::AnimDone && (Hook.Direction == 0 || Hook.Direction == Direction))
						{
							EmitHook({Clip.AnimationId, Index, Direction, Hook, false}, Events);
						}
					}
				}
			}
			if (!bCrossedBoundary)
			{
				break;
			}
			if (Clips.size() > 1)
			{
				FDatAnimationHook Hook{};
				Hook.Type = EAnimationHookType::AnimDone;
				EmitHook({Clip.AnimationId, Bound, Direction, Hook, true}, Events);
			}

			const double Overrun = Frame - Bound - (Direction > 0 ? 1.0 : 0.0);
			const double Remaining = std::abs(Clip.FrameRate) > MinimumAdvanceRate ? Overrun / Clip.FrameRate : 0.0;
			const int32_t TimeDirection = Seconds >= 0.0 ? 1 : -1;
			if (OutMotion && Direction < 0)
			{
				ApplyMotionFrame(Clip, Animation, Bound, -1, Seconds, *OutMotion);
			}
			if (Seconds >= 0.0)
			{
				CurrentClip = CurrentClip + 1 < Clips.size() ? CurrentClip + 1 : Clips.size() - 1;
				Frame = InitialFrame(Clips[CurrentClip].Clip);
			}
			else
			{
				CurrentClip = CurrentClip > 0 ? CurrentClip - 1 : Clips.size() - 1;
				Frame = TerminalFrame(Clips[CurrentClip].Clip);
			}
			const FDatMotionClip& Next = Clips[CurrentClip].Clip;
			if (OutMotion && Next.FrameRate * TimeDirection > 0)
			{
				const FDatAnimation* NextAnimation = FindAnimation ? FindAnimation(Next.AnimationId) : nullptr;
				ApplyMotionFrame(Next, NextAnimation, static_cast<int32_t>(std::floor(Frame)), 1, Seconds, *OutMotion);
			}
			if (Remaining == Seconds && CurrentClip == PreviousClip && Frame == PreviousFrame)
			{
				break; // The time step is too large for this boundary to consume representable time.
			}
			Seconds = Remaining;
		}
		if (CurrentClip)
		{
			Clips.erase(Clips.begin(), Clips.begin() + static_cast<std::ptrdiff_t>(CurrentClip));
			CurrentClip = 0;
		}
		return Events;
	}
}
