#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcMotionInterpreter.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace AcCore
{
	static constexpr uint32_t MotionStyleBit = 0x80000000u;
	static constexpr uint32_t MotionCycleBit = 0x40000000u;
	static constexpr uint32_t MotionModifierBit = 0x20000000u;
	static constexpr uint32_t MotionActionBit = 0x10000000u;
	static constexpr uint8_t DiscardModifiersBit = 1;
	static constexpr uint8_t RequireDefaultCycleBit = 2;
	static constexpr float MotionEpsilon = 0.0002f;

	static uint32_t MotionKey(uint32_t Style, uint32_t Command)
	{
		return (Style << 16) | (Command & 0xFFFFFFu);
	}

	static uint32_t FindStyleDefault(const FDatMotionTable& Table, uint32_t Style)
	{
		const auto Found = Table.StyleDefaults.find(Style);
		return Found == Table.StyleDefaults.end() ? 0 : Found->second;
	}

	static const FDatMotion* FindMotion(const FDatMotionMap& Motions, uint32_t Key)
	{
		const auto Found = Motions.find(Key);
		return Found == Motions.end() ? nullptr : &Found->second;
	}

	/** A style's cycle for a command, or else the table's default style's. */
	static const FDatMotion* FindMotionCycle(const FDatMotionTable& Table, uint32_t Style, uint32_t Command)
	{
		if (const FDatMotion* Cycle = FindMotion(Table.Cycles, MotionKey(Style, Command)))
		{
			return Cycle;
		}
		return FindMotion(Table.Cycles, MotionKey(Table.DefaultStyle, Command));
	}

	/** A modifier whose cycle may start from any substate. */
	static bool IsFreeModifierCycle(const FDatMotionTable& Table, uint32_t Style, uint32_t Command)
	{
		const FDatMotion* Cycle = (Command & MotionCycleBit) && (Command & MotionModifierBit)
			? FindMotionCycle(Table, Style, Command) : nullptr;
		return Cycle && !(Cycle->Behavior & RequireDefaultCycleBit);
	}

	static const FDatMotion* FindMotionModifier(const FDatMotionTable& Table, uint32_t Style, uint32_t Command)
	{
		if (const FDatMotion* Modifier = FindMotion(Table.Modifiers, MotionKey(Style, Command)))
		{
			return Modifier;
		}
		return FindMotion(Table.Modifiers, MotionKey(0, Command));
	}

	static const FDatMotion* FindLinkEntry(const FDatMotionTable& Table, uint32_t Key, uint32_t Command)
	{
		const auto Found = Table.Links.find(Key);
		return Found == Table.Links.end() ? nullptr : FindMotion(Found->second, Command);
	}

	static const FDatMotion* FindLink(const FDatMotionTable& Table, uint32_t Style,
		uint32_t From, float FromRate, uint32_t To, float ToRate)
	{
		if (FromRate < 0.0f || ToRate < 0.0f)
		{
			if (const FDatMotion* Direct = FindLinkEntry(Table, MotionKey(Style, To), From))
			{
				return Direct;
			}
			const uint32_t Default = FindStyleDefault(Table, Style);
			return Default ? FindLinkEntry(Table, MotionKey(Style, From), Default) : nullptr;
		}
		if (const FDatMotion* Direct = FindLinkEntry(Table, MotionKey(Style, From), To))
		{
			return Direct;
		}
		return FindLinkEntry(Table, MotionKey(Style, 0), To);
	}

	static bool HasSameMotionSign(float NewRate, float OldRate)
	{
		return NewRate < 0.0f ? OldRate < 0.0f : OldRate >= 0.0f;
	}

	double FMotionSequence::InitialFrame(const FDatMotionClip& Clip)
	{
		return Clip.FrameRate >= 0.0f ? Clip.LowFrame : Clip.HighFrame + 1.0 - MotionEpsilon;
	}

	double FMotionSequence::TerminalFrame(const FDatMotionClip& Clip)
	{
		return Clip.FrameRate >= 0.0f ? Clip.HighFrame + 1.0 - MotionEpsilon : Clip.LowFrame;
	}

	static FDatVector ScaleMotionVector(const FDatVector& Vector, float Rate)
	{
		return {Vector.X * Rate, Vector.Y * Rate, Vector.Z * Rate};
	}

	static void AddMotionVector(FDatVector& InOutVector, const FDatVector& Addend)
	{
		InOutVector.X += Addend.X;
		InOutVector.Y += Addend.Y;
		InOutVector.Z += Addend.Z;
	}

	void FMotionSequence::AddPhysics(const FDatMotion& Motion, float Rate)
	{
		AddMotionVector(Velocity, ScaleMotionVector(Motion.Velocity, Rate));
		AddMotionVector(Omega, ScaleMotionVector(Motion.Omega, Rate));
	}

	void FMotionSequence::SubtractPhysics(const FDatMotion& Motion, float Rate)
	{
		AddPhysics(Motion, -Rate);
	}

	void FMotionSequence::AppendClip(FDatMotionClip Clip, const FAnimationFrameCount& FindFrameCount, uint32_t Command)
	{
		const uint32_t Count = Clip.AnimationId && FindFrameCount ? FindFrameCount(Clip.AnimationId) : 0;
		if (Count == 0 || Count > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
		{
			return;
		}
		const int32_t Last = static_cast<int32_t>(Count) - 1;
		Clip.LowFrame = Clip.LowFrame < 0 ? Last : std::min(Clip.LowFrame, Last);
		Clip.HighFrame = Clip.HighFrame < 0 ? Last : std::clamp(Clip.HighFrame, Clip.LowFrame, Last);
		if (Clips.empty())
		{
			Frame = InitialFrame(Clip);
		}
		Clips.push_back({Clip, Command});
	}

	uint32_t FMotionSequence::Append(const FDatMotion* Motion, float Rate, const FAnimationFrameCount& FindFrameCount,
		uint32_t Command)
	{
		if (!Motion)
		{
			return 0;
		}
		Velocity = ScaleMotionVector(Motion->Velocity, Rate);
		Omega = ScaleMotionVector(Motion->Omega, Rate);
		for (FDatMotionClip Clip : Motion->Clips)
		{
			Clip.FrameRate *= Rate;
			AppendClip(Clip, FindFrameCount, Command);
		}
		return static_cast<uint32_t>(Motion->Clips.size());
	}

	void FMotionSequence::ReplaceCycle()
	{
		Velocity = {};
		Omega = {};
		if (!Clips.empty())
		{
			Clips.pop_back();
			if (CurrentClip == Clips.size())
			{
				CurrentClip = Clips.empty() ? 0 : Clips.size() - 1;
				Frame = Clips.empty() ? 0.0 : TerminalFrame(Clips.back().Clip);
			}
		}
	}

	FMotionSelection FMotionSequence::Initialize(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount,
		uint32_t SetupAnimationId)
	{
		*this = {};
		const uint32_t Default = FindStyleDefault(Table, Table.DefaultStyle);
		const FDatMotion* Cycle = FindMotion(Table.Cycles, MotionKey(Table.DefaultStyle, Default));
		if (!Table.DefaultStyle || !Default || !Cycle)
		{
			AppendClip({SetupAnimationId, 0, -1, 30.0f}, FindFrameCount);
			return {};
		}
		Style = Table.DefaultStyle;
		Substate = Default;
		const uint32_t AuthoredClips = Append(Cycle, 1.0f, FindFrameCount, Default);
		uint32_t TransitionCount = AuthoredClips ? AuthoredClips - 1u : 0u;
		if (Clips.empty())
		{
			AppendClip({SetupAnimationId, 0, -1, 30.0f}, FindFrameCount);
			if (!Clips.empty())
			{
				TransitionCount = 0;
			}
		}
		QueueMotion(MotionCommand::Ready, TransitionCount);
		return {true, TransitionCount};
	}

	FMotionSelection FMotionSequence::Select(const FDatMotionTable& Table, uint32_t Command, float Rate,
		const FAnimationFrameCount& FindFrameCount)
	{
		const FMotionSelection Result = SelectInternal(Table, Command, Rate, FindFrameCount, false);
		if (Result.bAccepted)
		{
			QueueMotion(Command, Result.TransitionCount, bSelectionHoldsJump || !MotionCommand::AllowsJump(Command) ||
				(bForwardBlocksJump && !(Command & MotionActionBit)));
		}
		return Result;
	}

	FMotionSelection FMotionSequence::SelectInternal(const FDatMotionTable& Table, uint32_t Command, float Rate,
		const FAnimationFrameCount& FindFrameCount, bool bForceCycle)
	{
		if (!Style || !Substate)
		{
			return {};
		}
		if (!bForceCycle && (Substate & MotionModifierBit) && Command == FindStyleDefault(Table, Style))
		{
			return {true, 0};
		}
		if (Command & MotionStyleBit)
		{
			if (const FMotionSelection Result = SelectStyle(Table, Command, Rate, FindFrameCount); Result.bAccepted)
			{
				return Result;
			}
		}
		if (Command & MotionCycleBit)
		{
			if (const FMotionSelection Result = SelectCycle(Table, Command, Rate, FindFrameCount); Result.bAccepted)
			{
				return Result;
			}
		}
		if (Command & MotionActionBit)
		{
			if (const FMotionSelection Result = SelectAction(Table, Command, Rate, FindFrameCount); Result.bAccepted)
			{
				return Result;
			}
		}
		return Command & MotionModifierBit ? SelectModifier(Table, Command, Rate, FindFrameCount) : FMotionSelection{};
	}

	FMotionSelection FMotionSequence::SelectStyle(const FDatMotionTable& Table, uint32_t Command, float Rate,
		const FAnimationFrameCount& FindFrameCount)
	{
		if (Command == Style)
		{
			return {true, 0};
		}
		const uint32_t NewDefault = FindStyleDefault(Table, Command);
		const FDatMotion* Cycle = FindMotion(Table.Cycles, MotionKey(Command, NewDefault));
		if (!NewDefault || !Cycle)
		{
			return {};
		}
		const uint32_t OldDefault = FindStyleDefault(Table, Style);
		const FDatMotion* ToDefault = Substate == OldDefault
			? nullptr : FindLink(Table, Style, Substate, SubstateRate, OldDefault, Rate);
		const FDatMotion* ToStyle = FindLink(Table, Style, OldDefault, SubstateRate, Command, Rate);
		const FDatMotion* ThroughDefault = nullptr;
		if (!ToStyle)
		{
			ToStyle = FindLink(Table, Style, OldDefault, 1.0f, Table.DefaultStyle, 1.0f);
			ThroughDefault = FindLink(Table, Table.DefaultStyle, FindStyleDefault(Table, Table.DefaultStyle), 1.0f, Command, 1.0f);
		}

		if (Cycle->Behavior & DiscardModifiersBit)
		{
			Modifiers.clear();
		}
		ReplaceCycle();
		uint32_t Count = Append(ToDefault, Rate, FindFrameCount, OldDefault);
		Count += Append(ToStyle, Rate, FindFrameCount);
		Count += Append(ThroughDefault, Rate, FindFrameCount);
		Count += Append(Cycle, Rate, FindFrameCount, NewDefault);
		Style = Command;
		Substate = NewDefault;
		SubstateRate = Rate;
		ReapplyModifiers(Table, FindFrameCount);
		return {true, Count - 1u};
	}

	FMotionSelection FMotionSequence::SelectCycle(const FDatMotionTable& Table, uint32_t Command, float Rate,
		const FAnimationFrameCount& FindFrameCount)
	{
		const FDatMotion* Cycle = FindMotionCycle(Table, Style, Command);
		const uint32_t Default = FindStyleDefault(Table, Style);
		if (!Cycle || ((Cycle->Behavior & RequireDefaultCycleBit) && Command != Substate && Substate != Default))
		{
			return {};
		}
		const bool bSameSign = HasSameMotionSign(Rate, SubstateRate);
		if (Command == Substate && bSameSign && !Clips.empty())
		{
			if (std::abs(SubstateRate) > MotionEpsilon)
			{
				const float Ratio = Rate / SubstateRate;
				Clips.back().Clip.FrameRate *= Ratio;
			}
			else if (std::abs(Rate) < MotionEpsilon)
			{
				Clips.back().Clip.FrameRate *= 0.0f;
			}
			SubtractPhysics(*Cycle, SubstateRate);
			AddPhysics(*Cycle, Rate);
			SubstateRate = Rate;
			return {true, 0};
		}

		const FDatMotion* Link = FindLink(Table, Style, Substate, SubstateRate, Command, Rate);
		const FDatMotion* ThroughDefault = nullptr;
		const bool bDirectLink = Link && bSameSign;
		if (!bDirectLink)
		{
			Link = FindLink(Table, Style, Substate, SubstateRate, Default, 1.0f);
			ThroughDefault = FindLink(Table, Style, Default, 1.0f, Command, Rate);
		}
		if (!bCycleLinks)
		{
			Link = nullptr;
			ThroughDefault = nullptr;
		}
		if (Cycle->Behavior & DiscardModifiersBit)
		{
			Modifiers.clear();
		}
		ReplaceCycle();
		const float LinkRate = ThroughDefault ? SubstateRate : (SubstateRate < 0.0f && Rate > 0.0f ? -Rate : Rate);
		uint32_t Count = Append(Link, LinkRate, FindFrameCount, bDirectLink ? Command : Default);
		Count += Append(ThroughDefault, Rate, FindFrameCount, Command);
		Count += Append(Cycle, Rate, FindFrameCount, Command);
		if (Command != Substate && (Substate & MotionModifierBit) && Command != Default)
		{
			Modifiers.push_front({Substate, SubstateRate});
		}
		Substate = Command;
		SubstateRate = Rate;
		ReapplyModifiers(Table, FindFrameCount);
		return {true, Count - 1u};
	}

	FMotionSelection FMotionSequence::SelectAction(const FDatMotionTable& Table, uint32_t Command, float Rate,
		const FAnimationFrameCount& FindFrameCount)
	{
		const FDatMotion* Cycle = FindMotion(Table.Cycles, MotionKey(Style, Substate));
		if (!Cycle)
		{
			return {};
		}
		const FDatMotion* Action = FindLink(Table, Style, Substate, SubstateRate, Command, Rate);
		const FDatMotion* ToDefault = nullptr;
		const FDatMotion* FromDefault = nullptr;
		if (!Action)
		{
			const uint32_t Default = FindStyleDefault(Table, Style);
			ToDefault = FindLink(Table, Style, Substate, SubstateRate, Default, 1.0f);
			Action = FindLink(Table, Style, Default, 1.0f, Command, Rate);
			if (!ToDefault || !Action)
			{
				return {};
			}
			FromDefault = FindLink(Table, Style, Default, 1.0f, Substate, SubstateRate);
		}
		Actions.push_back(Command);
		ReplaceCycle();
		uint32_t Count = Append(ToDefault, 1.0f, FindFrameCount, FindStyleDefault(Table, Style));
		Count += Append(Action, Rate, FindFrameCount, Command);
		Count += Append(FromDefault, 1.0f, FindFrameCount, Substate);
		Append(Cycle, SubstateRate, FindFrameCount, Substate);
		ReapplyModifiers(Table, FindFrameCount);
		return {true, Count};
	}

	FMotionSelection FMotionSequence::SelectModifier(const FDatMotionTable& Table, uint32_t Command, float Rate,
		const FAnimationFrameCount& FindFrameCount)
	{
		const FDatMotion* Cycle = FindMotion(Table.Cycles, MotionKey(Style, Substate));
		const FDatMotion* Modifier = FindMotionModifier(Table, Style, Command);
		if (!Cycle || (Cycle->Behavior & DiscardModifiersBit) || !Modifier)
		{
			return {};
		}
		FMotionSelection Result{true, 0};
		if (Command == Substate || std::any_of(Modifiers.begin(), Modifiers.end(),
			[Command](const FModifier& Candidate) { return Candidate.Command == Command; }))
		{
			Result = StopInternal(Table, Command, FindFrameCount);
			if (Command == Substate)
			{
				return {};
			}
		}
		Modifiers.push_front({Command, Rate});
		AddPhysics(*Modifier, Rate);
		return {true, Result.TransitionCount};
	}

	void FMotionSequence::ReapplyModifiers(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount)
	{
		// Each iteration takes the live head. An accepted modifier can re-enter at that head.
		const size_t Count = Modifiers.size();
		for (size_t Index = 0; Index < Count && !Modifiers.empty(); ++Index)
		{
			const FModifier Head = Modifiers.front();
			Modifiers.pop_front();
			if (Head.Command != Substate && IsFreeModifierCycle(Table, Style, Head.Command) &&
				IsFreeModifierCycle(Table, Style, Substate))
			{
				// Each of the two would take the cycle from the other and put it back on the list, without end: retail
				// has no guard here (#10665). The one just chosen keeps the cycle, as where a table asks for the default
				// cycle first, and the other only adds its motion.
				SelectModifier(Table, Head.Command, Head.Rate, FindFrameCount);
				continue;
			}
			SelectInternal(Table, Head.Command, Head.Rate, FindFrameCount, false);
		}
	}

	FMotionSelection FMotionSequence::Stop(const FDatMotionTable& Table, uint32_t Command,
		const FAnimationFrameCount& FindFrameCount)
	{
		const FMotionSelection Result = StopInternal(Table, Command, FindFrameCount);
		if (Result.bAccepted)
		{
			// Retail queues a stop as free to jump whatever it ends, even in a change of control.
			QueueMotion(MotionCommand::Ready, Result.TransitionCount);
		}
		return Result;
	}

	void FMotionSequence::StopCompletely(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount)
	{
		if (!Style || !Substate)
		{
			return;
		}
		while (!Modifiers.empty())
		{
			if (!StopInternal(Table, Modifiers.front().Command, FindFrameCount).bAccepted)
			{
				Modifiers.pop_front();
			}
		}
		const FMotionSelection Result = StopInternal(Table, Substate, FindFrameCount);
		QueueMotion(MotionCommand::Ready, Result.TransitionCount, bForwardBlocksJump);
	}

	FMotionSelection FMotionSequence::StopInternal(const FDatMotionTable& Table, uint32_t Command,
		const FAnimationFrameCount& FindFrameCount)
	{
		if ((Command & MotionCycleBit) && Command == Substate)
		{
			const uint32_t Default = FindStyleDefault(Table, Style);
			if (Default)
			{
				return {true, SelectInternal(Table, Default, 1.0f, FindFrameCount, true).TransitionCount};
			}
			return {};
		}
		if (!(Command & MotionModifierBit))
		{
			return {};
		}
		const auto Existing = std::find_if(Modifiers.begin(), Modifiers.end(),
			[Command](const FModifier& Candidate) { return Candidate.Command == Command; });
		if (Existing == Modifiers.end())
		{
			return {};
		}
		if (const FDatMotion* Modifier = FindMotionModifier(Table, Style, Command))
		{
			SubtractPhysics(*Modifier, Existing->Rate);
			Modifiers.erase(Existing);
			return {true, 0};
		}
		return {};
	}

	const FDatMotionClip* FMotionSequence::FindClip(size_t Index) const
	{
		return Index < Clips.size() ? &Clips[Index].Clip : nullptr;
	}

	bool FMotionSequence::SeedMatchingCursor(const FMotionCursor& Cursor)
	{
		const std::optional<FMotionCursor> Current = GetCursor();
		if (Current && Current->Clip.AnimationId == Cursor.Clip.AnimationId &&
			Current->Clip.LowFrame == Cursor.Clip.LowFrame && Current->Clip.HighFrame == Cursor.Clip.HighFrame &&
			Current->Clip.FrameRate == Cursor.Clip.FrameRate && Current->bCyclic == Cursor.bCyclic &&
			Cursor.Frame >= Cursor.Clip.LowFrame && Cursor.Frame < Cursor.Clip.HighFrame + 1.0)
		{
			Frame = Cursor.Frame;
			return true;
		}
		return false;
	}

	std::optional<FMotionCursor> FMotionSequence::GetCursor() const
	{
		if (const FDatMotionClip* Clip = FindClip(CurrentClip))
		{
			return FMotionCursor{*Clip, Frame, CurrentClip == Clips.size() - 1, Clips[CurrentClip].Command};
		}
		return {};
	}

	std::vector<FMotionCursor> FMotionSequence::CopyQueuedClips() const
	{
		std::vector<FMotionCursor> Queued;
		for (size_t Index = CurrentClip + 1; Index < Clips.size(); ++Index)
		{
			const FSequenceClip& Entry = Clips[Index];
			Queued.push_back({Entry.Clip, InitialFrame(Entry.Clip), Index == Clips.size() - 1, Entry.Command});
		}
		return Queued;
	}
}
