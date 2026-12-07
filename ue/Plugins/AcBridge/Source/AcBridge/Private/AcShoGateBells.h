#pragma once

#include "Math/RandomStream.h"
#include "Math/Vector2D.h"

/**
 * When the Sho gate's bronze bells ring (#3452). The material draws each bell swinging in the wind with its
 * clapper lagging inside it (bell-wind.hlsl); this reads the same swing (AcWindField.ush) on the CPU and turns
 * it into strikes, so the sound follows the motion players see rather than a clock of its own.
 *
 * Two kinds of strike: a contact, when the clapper swings out to the shell (full storm wind), and a graze, an
 * occasional soft touch at the far end of a smaller swing, likelier the closer it came. A breeze gives a few
 * soft tinks a minute, calm none at all.
 */
namespace AcShoGateBells
{
	/** What MPC_AcWeather carries for the bells: BiomeWind's XY, WindPhaseOffset's XY, SnowWindBlend and
	 *  BiomeReducedMotion (1 stills the bells, and so silences them). */
	struct FWind
	{
		FVector2D Wind = FVector2D::ZeroVector;
		FVector2D PhaseOffset = FVector2D::ZeroVector;
		float SnowBlend = 0.0f;
		float Reduced = 0.0f;
	};

	/** The clapper's swing relative to its bell, radians, before the shell stops it; 0 when the bell is still.
	 *  AbsolutePivot is the bell's hanging pivot in absolute world XY (cm), Time the world's seconds. */
	float ClapperSwing(const FWind& Wind, const FVector2D& AbsolutePivot, float LengthCm, float Time);

	struct FStrike
	{
		float Strength = 0.0f; // 0..1, how hard the clapper met the shell
		bool bContact = false; // a full swing to the shell rather than a graze
	};

	/** Follows one bell's clapper from frame to frame and reports its strikes. */
	class FStrikeDetector
	{
	public:
		explicit FStrikeDetector(int32 Seed = 0);

		/** Step to Swing at Time. True with OutStrike when the clapper meets the shell this step. A step back in
		 *  time or across a long gap (a hitch, a pause, a bell coming back into range) only re-baselines. */
		bool Advance(float Swing, float Time, FStrike& OutStrike);
		void Reset();

	private:
		FRandomStream Random;
		float LastSwing = 0.0f;
		float LastTime = 0.0f;
		float LastStep = 0.0f;
		float LastStrikeTime = -1.0e9f;
		bool bHaveLast = false;
		bool bArmed = false;
	};
}
