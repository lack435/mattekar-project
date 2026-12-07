#include "AcRemoteErrorSmoother.h"

#include "Math/UnrealMathUtility.h"

void FAcRemoteErrorSmoother::Reset()
{
	Drawn.Reset();
	Offset = FVector::ZeroVector;
	LastSeconds = 0.0;
	CruiseSpeed = 0.0;
}

FVector FAcRemoteErrorSmoother::Apply(const FVector& Simulated, double NowSeconds,
	const FAcRemoteErrorSmootherTuning& Tuning)
{
	const double Elapsed = NowSeconds - LastSeconds;
	if (!Drawn || Elapsed < 0.0 || Elapsed > Tuning.GapSeconds)
	{
		Reset();
		Drawn = Simulated;
		LastSeconds = NowSeconds;
		LastResult = EAcRemoteSmootherResult::Restarted;
		return Simulated;
	}
	if (Elapsed == 0.0)
	{
		return FVector(Simulated.X + Offset.X, Simulated.Y + Offset.Y, Simulated.Z);
	}
	LastSeconds = NowSeconds;
	const FVector2D Previous(Drawn->X, Drawn->Y);
	const FVector2D Target(Simulated.X, Simulated.Y);
	FVector2D Gap = Previous - Target;
	FVector2D Next = Target;
	bool bSnapped = true;
	if (Gap.Size() <= Tuning.SnapDistance)
	{
		// The offset left last frame decays; the simulation's own motion since then passes straight through.
		const FVector2D Carried(Offset.X, Offset.Y);
		const FVector2D Desired = Target + Carried * FMath::Exp(-Elapsed / FMath::Max(Tuning.DecaySeconds, 0.001));
		const double Limit = FMath::Max(Tuning.FloorSpeed, Tuning.SpeedScale * CruiseSpeed) * Elapsed;
		Next = Previous + (Desired - Previous).GetClampedToMaxSize(Limit);
		bSnapped = (Next - Target).Size() > Tuning.SnapDistance;
		if (bSnapped)
		{
			Next = Target;
		}
	}
	if (!bSnapped)
	{
		// A cut is not motion: it must not raise the speed the next glides may use.
		const double DrawnSpeed = (Next - Previous).Size() / Elapsed;
		CruiseSpeed += (DrawnSpeed - CruiseSpeed) * (1.0 - FMath::Exp(-Elapsed / FMath::Max(Tuning.CruiseSeconds, 0.001)));
	}
	LastResult = bSnapped ? EAcRemoteSmootherResult::Cut : EAcRemoteSmootherResult::Glided;
	Drawn = FVector(Next.X, Next.Y, Simulated.Z);
	Offset = *Drawn - Simulated;
	return *Drawn;
}
