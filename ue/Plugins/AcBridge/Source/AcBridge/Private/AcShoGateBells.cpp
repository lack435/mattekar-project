#include "AcShoGateBells.h"

#include "Math/UnrealMathUtility.h"
#include <cmath>
#include "AcWindField.ush"

// The clapper must fall back this far inside the contact angle before it can strike again.
static constexpr float BellRearmShare = 0.6f;
// The clapper speed (rad/s) of the hardest strike; full storm gusts reach it.
static constexpr float BellFullStrikeSpeed = 1.5f;
static constexpr float BellSoftestContact = 0.35f;
// A swing that turns back within this of rest never touches the shell.
static constexpr float BellGrazeFloor = 0.004f;
// No strike within this of the bell's last, however it moved.
static constexpr float BellCooldownSeconds = 0.12f;
// Longer than any frame: a step across more than this is a gap, not motion.
static constexpr float BellMaxStepSeconds = 0.25f;

namespace AcShoGateBells
{
	float ClapperSwing(const FWind& Wind, const FVector2D& AbsolutePivot, float LengthCm, float Time)
	{
		// bell-wind.hlsl: still when reduced motion is on or in calm.
		const double Size = Wind.Wind.Size();
		if (Wind.Reduced > 0.999f || !FMath::IsFinite(Size) || Size < 0.0001 || AbsolutePivot.ContainsNaN() ||
			!FMath::IsFinite(Time))
		{
			return 0.0f;
		}
		const float Strength = AcWindClamp(static_cast<float>(Size));
		const FVector2D Direction = Wind.Wind / Size;
		const FVector2D CrossWind{-Direction.Y, Direction.X};
		const float Along = static_cast<float>(FVector2D::DotProduct(AbsolutePivot, Direction) + Wind.PhaseOffset.X);
		const float Across = static_cast<float>(FVector2D::DotProduct(AbsolutePivot, CrossWind) + Wind.PhaseOffset.Y);
		const float Angle = AcWindBellAngle(Strength, Along, Across, Time, Wind.SnowBlend, Wind.Reduced, LengthCm);
		return AcWindClapperSwing(Strength, Along, Across, Time, Wind.Reduced, Angle);
	}

	FStrikeDetector::FStrikeDetector(int32 Seed)
		: Random(Seed)
	{
	}

	void FStrikeDetector::Reset()
	{
		bHaveLast = false;
		LastStep = 0.0f;
	}

	bool FStrikeDetector::Advance(float Swing, float Time, FStrike& OutStrike)
	{
		const float Contact = AcWindClapperContact();
		if (!FMath::IsFinite(Swing) || !FMath::IsFinite(Time))
		{
			Reset();
			return false;
		}
		const float Step = Time - LastTime;
		if (!bHaveLast || Step <= 0.0f || Step > BellMaxStepSeconds)
		{
			// Start at rest relative to the shell: a clapper already against it has not just struck it.
			bHaveLast = true;
			if (Time < LastStrikeTime)
			{
				// The clock went back (a new session): the last strike is not in this timeline.
				LastStrikeTime = -1.0e9f;
			}
			bArmed = FMath::Abs(Swing) < Contact * BellRearmShare;
			LastSwing = Swing;
			LastTime = Time;
			LastStep = 0.0f;
			return false;
		}
		const float Delta = Swing - LastSwing;
		bool bStrike = false;
		if (bArmed && FMath::Abs(Swing) >= Contact)
		{
			bArmed = false;
			OutStrike.bContact = true;
			OutStrike.Strength = FMath::Clamp(FMath::Abs(Delta) / Step / BellFullStrikeSpeed, BellSoftestContact, 1.0f);
			bStrike = true;
		}
		else if (LastStep * Delta < 0.0f && FMath::Abs(LastSwing) < Contact && FMath::Abs(LastSwing) > BellGrazeFloor)
		{
			// The clapper just turned back at LastSwing, its nearest approach this half swing.
			const float Reach = FMath::Abs(LastSwing);
			if (Random.FRand() < (Reach - BellGrazeFloor) / (Contact - BellGrazeFloor))
			{
				OutStrike.bContact = false;
				OutStrike.Strength = 0.12f + 0.33f * Reach / Contact;
				bStrike = true;
			}
		}
		if (FMath::Abs(Swing) < Contact * BellRearmShare)
		{
			bArmed = true;
		}
		if (Delta != 0.0f)
		{
			LastStep = Delta;
		}
		LastSwing = Swing;
		LastTime = Time;
		if (bStrike && Time - LastStrikeTime < BellCooldownSeconds)
		{
			bStrike = false;
		}
		if (bStrike)
		{
			LastStrikeTime = Time;
		}
		return bStrike;
	}
}
