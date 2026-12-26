#pragma once

// Engine-free raw movement adjustment. See re/wire/motion-interpretation.md.
#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMotionMessages.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace AcCore
{
	namespace MotionCommand
	{
		constexpr uint32_t Ready = 0x41000003u;
		// The held stances retail's posture keys request (ACCmdInterp's emote input hash).
		constexpr uint32_t Crouch = 0x41000012u;
		constexpr uint32_t Sitting = 0x41000013u;
		constexpr uint32_t Sleeping = 0x41000014u;
		constexpr uint32_t WalkForward = 0x45000005u;
		constexpr uint32_t WalkBackwards = 0x45000006u;
		constexpr uint32_t RunForward = 0x44000007u;
		constexpr uint32_t TurnRight = 0x6500000Du;
		constexpr uint32_t TurnLeft = 0x6500000Eu;
		constexpr uint32_t SidestepRight = 0x6500000Fu;
		constexpr uint32_t SidestepLeft = 0x65000010u;
		constexpr uint32_t Dead = 0x40000011u;
		constexpr uint32_t Falling = 0x40000015u;
		constexpr uint32_t Cheer = 0x1300004Cu;
		constexpr uint32_t Cry = 0x1300007Fu;
		constexpr uint32_t Laugh = 0x13000080u;
		constexpr uint32_t Nod = 0x13000083u;
		constexpr uint32_t Wave = 0x13000087u;
		constexpr uint32_t WaveHigh = 0x1300008Eu;
		constexpr uint32_t BowDeepState = 0x430000ECu;
		constexpr uint32_t PointState = 0x430000F0u;

		AC_CORE_API uint32_t FindAnimationEmote(std::string_view MotionName);
		AC_CORE_API bool IsAnimationEmote(uint32_t Command);
		/**
		 * Whether the player can jump out of a motion: not while casting, reloading, picking something up or lying
		 * fallen. Retail refuses the crouch, sit and sleep poses too; a jump stands the player up from those here.
		 */
		AC_CORE_API bool AllowsJump(uint32_t Command);
	}

	struct FMotionCommandRate
	{
		uint32_t Command = 0;
		float Rate = 1.0f;
	};

	struct FMotionMovement
	{
		uint32_t Style = 0x8000003Du;
		FMotionCommandRate Forward{MotionCommand::Ready, 1.0f};
		FMotionCommandRate Sidestep;
		FMotionCommandRate Turn;
	};

	struct FMotionWeenie
	{
		bool bCanMove = true;
		std::optional<float> QueriedRunRate;
	};

	/** Calculate the player run multiplier from resolved skill 24 and the burden ratio. */
	float CalculateRunRate(int32_t EffectiveRunSkill, float Burden);

	/** Compute capped local horizontal velocity from the interpreted movement lanes. */
	FVector3 GetGroundMotionVelocity(const FMotionMovement& Movement, float RunRate);

	class FMotionInterpreter final
	{
	public:
		/** Interpret the three raw movement lanes and remember the rate of any RunForward. */
		FMotionMovement InterpretRawMovement(const FRawMotionState& RawState,
			const std::optional<FMotionWeenie>& Weenie = {});

		/** Update the global hold key. Return the reapplied movement only when the key changes. */
		std::optional<FMotionMovement> SetHoldRun(FRawMotionState& InOutRawState, bool bHoldRun,
			const std::optional<FMotionWeenie>& Weenie = {});

		/** Set the fallback supplied by a MoveTo update or an interpreted RunForward. */
		void SetFallbackRunRate(float RunRate);

		/** The rate InterpretRawMovement uses for a weenie with no queried rate. */
		float GetFallbackRunRate() const { return FallbackRunRate; }

	private:
		float FallbackRunRate = 1.0f;
	};
}
