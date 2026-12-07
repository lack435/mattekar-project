#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMotionMessages.h"
#include "AcCore/AcMotionSequence.h"

#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

// The server's sounds on an object (#5819): a SoundEvent names a sound type and a volume; the object's 0x20
// SoundTable picks the wave, and the player's distance and heading give its loudness and pan, as retail's
// SoundManager does (re/wire/physics-messages.md).
namespace AcCore
{
	/** One weighted sound of a sound table's set (retail SoundData). */
	struct FDatSound
	{
		uint32_t WaveId = 0;
		float Priority = 0.0f;
		float Probability = 1.0f;
		float Volume = 1.0f;
	};

	/** How a positional sound reaches the player: retail's DirectSound pan (-15..15) and level in dB (floored at
	 *  -50), and whether it is loud enough to play at all. */
	struct FSoundPlacement
	{
		int32_t Pan = 0;
		int32_t Decibels = -50;
		bool bAudible = false;
	};

	struct FTerrainAmbientPlay
	{
		FDatSound Sound{};
		FSoundPlacement Placement{};
		uint32_t SoundType = 0;
		float Volume = 0.0f;
		bool bCentered = false;
	};

	/** Retail's GetSound: the set for SoundType in a SoundTable's bytes, and its entry trunc((n - 1) * Roll) for a
	 *  Roll in [0, 1]. False when the table has no sounds of that type. */
	AC_CORE_API bool SelectDatSound(const uint8_t* Bytes, size_t Size, uint32_t SoundType, float Roll,
		FDatSound& OutSound);

	/** Retail's PlayProbability: a sound plays when a 15-bit rand() draw (0..32767), scaled just under 1, is under its
	 *  probability, so a probability of 1 always plays. */
	AC_CORE_API bool PassesSoundProbability(float Probability, uint16_t Draw);

	/** Retail's Position::distance: the straight-line distance between two positions, across landblocks (also what
	 *  HearRangedSpeech's range is measured with, #5868). */
	AC_CORE_API float PositionDistance(const FObjectPosition& From, const FObjectPosition& To);

	/** Retail's positional sound: full Volume within 5 m, inverse-square beyond; the level in dB; the pan from the
	 *  Source's bearing against the Listener's heading, beyond 5 m. */
	AC_CORE_API FSoundPlacement PlaceSound(const FObjectPosition& Listener, const FObjectPosition& Source, float Volume);

	/** A sound an animation frame or physics script hook plays on its object: a wave (Sound and SoundTweaked), or a
	 *  sound type the object's SoundTable picks (the SoundTable hook), with the probability and volume retail plays it
	 *  at. A table sound's probability and volume are its table entry's. */
	struct FHookSound
	{
		uint32_t ObjectId = 0;
		uint32_t WaveId = 0;
		uint32_t SoundType = 0;
		float Priority = 0.0f;
		float Probability = 1.0f;
		float Volume = 1.0f;
		// A wave rolls against Probability only from a SoundTweaked hook; a Sound hook plays without a roll.
		bool bRollsProbability = false;
	};

	struct FDatSoundScriptCall
	{
		uint32_t ScriptId = 0;
		float Pause = 0.0f;
	};

	struct FDatTimedSound
	{
		double Time = 0.0;
		std::variant<FHookSound, FDatSoundScriptCall> Operation;
	};

	struct FDatSoundScript
	{
		double Length = 0.0;
		std::vector<FDatTimedSound> Hooks;
	};

	/** A client-local static placement. The key combines its DAT record id and row index. */
	struct FDatPlacedSound
	{
		uint64_t Key = 0;
		uint32_t ScriptId = 0;
		uint32_t SoundTableId = 0;
		FObjectPosition Position{};
	};

	/** The sounds in an advance's hook events, appended to Out up to a bound (a caller that never takes them keeps
	 *  only the oldest): retail's SoundHook, SoundTableHook and SoundTweakedHook Execute. */
	AC_CORE_API void CollectHookSounds(uint32_t ObjectId, const std::vector<FMotionAdvanceEvent>& Events,
		std::vector<FHookSound>& Out);
}
