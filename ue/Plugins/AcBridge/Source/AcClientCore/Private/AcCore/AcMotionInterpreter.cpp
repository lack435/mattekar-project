#include "AcCore/AcMotionInterpreter.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace AcCore
{
	namespace MotionCommand
	{
		struct FAnimationEmote
		{
			std::string_view Name;
			uint32_t Command;
		};

		// The motions the installed chat-pose table resolves its emotes to.
		static constexpr FAnimationEmote AnimationEmotes[] = {
			{"afkstate", 0x4300011Bu},
			{"akimbo", 0x13000088u},
			{"akimbostate", 0x430000F2u},
			{"ateasestate", 0x43000149u},
			{"atoyot", 0x420000F9u},
			{"beckon", 0x1300007Au},
			{"beseeingyou", 0x1300007Bu},
			{"blowkiss", 0x1300007Cu},
			{"bowdeep", 0x1300007Du},
			{"bowdeepstate", BowDeepState},
			{"cheer", Cheer},
			{"claphands", 0x1300007Eu},
			{"claphandsstate", 0x430000EDu},
			{"cringe", 0x13000091u},
			{"crossarmsstate", 0x430000EEu},
			{"cry", Cry},
			{"curtseystate", 0x4300011Au},
			{"demonet", 0x120000DFu},
			{"drudgedance", 0x13000151u},
			{"drudgedancestate", 0x43000144u},
			{"flatulence", 0x120000D4u},
			{"haveaseat", 0x13000152u},
			{"haveaseatstate", 0x43000148u},
			{"heartylaugh", 0x13000089u},
			{"helper", 0x13000135u},
			{"kneel", 0x13000092u},
			{"kneelstate", 0x430000F7u},
			{"knock", 0x1300014Fu},
			{"laugh", Laugh},
			{"leanstate", 0x430000F6u},
			{"meditatestate", 0x4300011Cu},
			{"mimedrink", 0x13000082u},
			{"mimeeat", 0x13000081u},
			{"mock", 0x130000CBu},
			{"nod", Nod},
			{"nudgeleft", 0x1300014Au},
			{"nudgeright", 0x1300014Bu},
			{"plead", 0x13000093u},
			{"pleadstate", 0x430000F8u},
			{"point", 0x13000084u},
			{"pointdown", 0x1300014Eu},
			{"pointdownstate", 0x43000143u},
			{"pointleft", 0x1300014Cu},
			{"pointleftstate", 0x43000140u},
			{"pointright", 0x1300014Du},
			{"pointrightstate", 0x43000141u},
			{"pointstate", PointState},
			{"possumstate", 0x43000145u},
			{"pray", 0x130000CAu},
			{"praystate", 0x430000EBu},
			{"readstate", 0x43000146u},
			{"salute", 0x1300008Au},
			{"salutestate", 0x430000F3u},
			{"scanhorizon", 0x13000150u},
			{"scratchhead", 0x1300008Bu},
			{"scratchheadstate", 0x430000F4u},
			{"shakefist", 0x13000079u},
			{"shakefiststate", 0x430000EAu},
			{"shakehead", 0x13000085u},
			{"shiver", 0x13000094u},
			{"shiverstate", 0x430000EFu},
			{"shoo", 0x13000095u},
			{"shrug", 0x13000086u},
			{"sitbackstate", 0x4300013Fu},
			{"sitcrossleggedstate", 0x4300013Eu},
			{"sitstate", 0x4300013Du},
			{"slouch", 0x13000096u},
			{"slouchstate", 0x430000FAu},
			{"smackhead", 0x1300008Cu},
			{"snowangelstate", 0x43000118u},
			{"spit", 0x13000097u},
			{"surrender", 0x13000098u},
			{"surrenderstate", 0x430000FBu},
			{"talktothehandstate", 0x43000142u},
			{"tapfoot", 0x1300008Du},
			{"tapfootstate", 0x430000F5u},
			{"teapot", 0x130000CCu},
			{"thinkerstate", 0x43000147u},
			{"warmhands", 0x13000119u},
			{"wave", Wave},
			{"wavehigh", WaveHigh},
			{"wavelow", 0x1300008Fu},
			{"wavestate", 0x430000F1u},
			{"winded", 0x1300009Au},
			{"windedstate", 0x430000FDu},
			{"woah", 0x13000099u},
			{"woahstate", 0x430000FCu},
			{"yawnstretch", 0x13000090u},
			{"ymca", 0x1200009Bu},
		};

		uint32_t FindAnimationEmote(std::string_view MotionName)
		{
			const FAnimationEmote* Found = std::find_if(std::begin(AnimationEmotes), std::end(AnimationEmotes),
				[MotionName](const FAnimationEmote& Emote)
				{
					return std::equal(MotionName.begin(), MotionName.end(), Emote.Name.begin(), Emote.Name.end(),
						[](char Given, char Folded)
						{
							return (Given >= 'A' && Given <= 'Z' ? Given + ('a' - 'A') : Given) == Folded;
						});
				});
			return Found == std::end(AnimationEmotes) ? 0u : Found->Command;
		}

		bool AllowsJump(uint32_t Command)
		{
			const auto IsWithin = [Command](uint32_t First, uint32_t Last) { return Command >= First && Command <= Last; };
			return Command != 0x10000057u && !IsWithin(0x1000006Fu, 0x10000078u) && !IsWithin(0x1000012Bu, 0x10000134u) &&
				Command != 0x1000019Bu && Command != 0x40000008u && !IsWithin(0x40000016u, 0x40000018u) &&
				!IsWithin(0x4000001Eu, 0x40000039u);
		}

		bool IsAnimationEmote(uint32_t Command)
		{
			return std::any_of(std::begin(AnimationEmotes), std::end(AnimationEmotes),
				[Command](const FAnimationEmote& Emote) { return Emote.Command == Command; });
		}
	}

	static constexpr uint32_t InvalidHoldKey = 0;
	static constexpr uint32_t NoHoldKey = 1;
	static constexpr uint32_t RunHoldKey = 2;
	static constexpr double SidestepFactor = (static_cast<double>(3.12f) / 1.25) * 0.5;

	FVector3 GetGroundMotionVelocity(const FMotionMovement& Movement, float RunRate)
	{
		FVector3 Velocity{};
		if (Movement.Sidestep.Command == MotionCommand::SidestepRight)
		{
			Velocity.X = Movement.Sidestep.Rate * 1.25f;
		}
		if (Movement.Forward.Command == MotionCommand::WalkForward)
		{
			Velocity.Y = Movement.Forward.Rate * 3.12f;
		}
		else if (Movement.Forward.Command == MotionCommand::RunForward)
		{
			Velocity.Y = Movement.Forward.Rate * 4.0f;
		}
		const double X = Velocity.X;
		const double Y = Velocity.Y;
		const double Speed = std::sqrt(X * X + Y * Y);
		const double Limit = RunRate * 4.0;
		if (Speed > Limit)
		{
			const double Scale = Limit / Speed;
			Velocity.X = static_cast<float>(X * Scale);
			Velocity.Y = static_cast<float>(Y * Scale);
		}
		return Velocity;
	}

	float CalculateRunRate(int32_t EffectiveRunSkill, float Burden)
	{
		if (EffectiveRunSkill == 800)
		{
			return 4.5f;
		}

		float LoadModifier = 0.0f;
		if (Burden < 1.0f)
		{
			LoadModifier = 1.0f;
		}
		else if (Burden < 2.0f)
		{
			LoadModifier = 2.0f - Burden;
		}

		const double Skill = EffectiveRunSkill;
		return static_cast<float>(((Skill / (Skill + 200.0)) * 11.0 * LoadModifier + 4.0) / 4.0);
	}

	static FMotionCommandRate ApplyRun(FMotionCommandRate Motion, float RunRate)
	{
		switch (Motion.Command)
		{
		case MotionCommand::WalkForward:
			if (Motion.Rate > 0.0f)
			{
				Motion.Command = MotionCommand::RunForward;
			}
			Motion.Rate *= RunRate;
			break;
		case MotionCommand::TurnRight:
			Motion.Rate *= 1.5f;
			break;
		case MotionCommand::SidestepRight:
			Motion.Rate *= RunRate;
			if (std::abs(Motion.Rate) > 3.0f)
			{
				Motion.Rate = std::copysign(3.0f, Motion.Rate);
			}
			break;
		}
		return Motion;
	}

	static FMotionCommandRate AdjustMotion(FMotionCommandRate Motion, uint32_t HoldKey, float RunRate)
	{
		switch (Motion.Command)
		{
		case MotionCommand::WalkBackwards:
			Motion.Command = MotionCommand::WalkForward;
			Motion.Rate *= -0.65f;
			break;
		case MotionCommand::TurnLeft:
			Motion.Command = MotionCommand::TurnRight;
			Motion.Rate = -Motion.Rate;
			break;
		case MotionCommand::SidestepLeft:
			Motion.Command = MotionCommand::SidestepRight;
			Motion.Rate = -Motion.Rate;
			[[fallthrough]];
		case MotionCommand::SidestepRight:
			Motion.Rate = static_cast<float>(Motion.Rate * SidestepFactor);
			break;
		}

		return HoldKey == RunHoldKey ? ApplyRun(Motion, RunRate) : Motion;
	}

	FMotionMovement FMotionInterpreter::InterpretRawMovement(const FRawMotionState& RawState,
		const std::optional<FMotionWeenie>& Weenie)
	{
		FMotionMovement Movement{
			RawState.Style,
			{RawState.ForwardCommand, RawState.ForwardSpeed},
			{RawState.SidestepCommand, RawState.SidestepSpeed},
			{RawState.TurnCommand, RawState.TurnSpeed},
		};
		if (!Weenie || Weenie->bCanMove)
		{
			const float RunRate = Weenie ? Weenie->QueriedRunRate.value_or(FallbackRunRate) : 1.0f;
			const auto ResolveHoldKey = [&RawState](uint32_t HoldKey)
			{
				return HoldKey == InvalidHoldKey ? RawState.CurrentHoldKey : HoldKey;
			};
			Movement.Forward = AdjustMotion(Movement.Forward, ResolveHoldKey(RawState.ForwardHoldKey), RunRate);
			Movement.Sidestep = AdjustMotion(Movement.Sidestep, ResolveHoldKey(RawState.SidestepHoldKey), RunRate);
			Movement.Turn = AdjustMotion(Movement.Turn, ResolveHoldKey(RawState.TurnHoldKey), RunRate);
		}

		if (Movement.Forward.Command == MotionCommand::RunForward)
		{
			SetFallbackRunRate(Movement.Forward.Rate);
		}
		return Movement;
	}

	std::optional<FMotionMovement> FMotionInterpreter::SetHoldRun(FRawMotionState& InOutRawState,
		bool bHoldRun, const std::optional<FMotionWeenie>& Weenie)
	{
		if (bHoldRun == (InOutRawState.CurrentHoldKey == RunHoldKey))
		{
			return {};
		}

		InOutRawState.CurrentHoldKey = bHoldRun ? RunHoldKey : NoHoldKey;
		return InterpretRawMovement(InOutRawState, Weenie);
	}

	void FMotionInterpreter::SetFallbackRunRate(float RunRate)
	{
		FallbackRunRate = RunRate;
	}
}
