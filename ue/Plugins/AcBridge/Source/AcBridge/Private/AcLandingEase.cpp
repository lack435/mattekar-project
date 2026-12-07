#include "AcLandingEase.h"

#include "Math/UnrealMathUtility.h"

void FAcLandingEase::Reset()
{
	LastPath.Reset();
	LastVerticalSpeed.Reset();
	Drawn = FVector2D::ZeroVector;
	Offset = FVector2D::ZeroVector;
	LastSeconds = 0.0;
	EaseUntilSeconds = 0.0;
	CruiseSpeed = 0.0;
	bEasing = false;
}

FVector FAcLandingEase::Apply(const FVector& Path, double NowSeconds, const FAcLandingEaseTuning& Tuning)
{
	const double Elapsed = NowSeconds - LastSeconds;
	if (!LastPath || Elapsed < 0.0 || Elapsed > Tuning.GapSeconds ||
		FVector::Dist(Path, *LastPath) > Tuning.SnapDistance)
	{
		// A first frame, a pause or a cut starts again on the path.
		Reset();
		LastPath = Path;
		LastSeconds = NowSeconds;
		Drawn = FVector2D(Path.X, Path.Y);
		return Path;
	}
	if (Elapsed == 0.0)
	{
		return FVector(Path.X + Offset.X, Path.Y + Offset.Y, Path.Z);
	}
	const double VerticalSpeed = (Path.Z - LastPath->Z) / Elapsed;
	const double PathStep = FVector2D(Path - *LastPath).Size();
	if (LastVerticalSpeed && *LastVerticalSpeed < -Tuning.ImpactVerticalChange &&
		VerticalSpeed - *LastVerticalSpeed > Tuning.ImpactVerticalChange)
	{
		// A fall stopped or turned. A takeoff, which starts from standing or running, never counts.
		bEasing = true;
		EaseUntilSeconds = NowSeconds + Tuning.WindowSeconds;
	}
	LastVerticalSpeed = VerticalSpeed;
	LastPath = Path;
	LastSeconds = NowSeconds;

	const FVector2D Previous = Drawn;
	const FVector2D Target(Path.X, Path.Y);
	if (!bEasing)
	{
		Drawn = Target;
		Offset = FVector2D::ZeroVector;
	}
	else
	{
		// The offset left last frame decays; the path's own motion since then passes through, within the limit.
		const FVector2D Desired = Target + Offset * FMath::Exp(-Elapsed / FMath::Max(Tuning.DecaySeconds, 0.001));
		const double Limit = FMath::Max(Tuning.FloorSpeed, Tuning.SpeedScale * CruiseSpeed) * Elapsed;
		const FVector2D Limited = Previous + (Desired - Previous).GetClampedToMaxSize(Limit);
		// Where the two limits disagree, the step wins: the body never moves faster than the speed limit or the
		// path's own step, so it never lurches harder than Faithful, and the gap passes MaxOffset only as far as that
		// requires.
		const FVector2D Leashed = Target + (Limited - Target).GetClampedToMaxSize(Tuning.MaxOffset);
		Drawn = Previous + (Leashed - Previous).GetClampedToMaxSize(FMath::Max(Limit, PathStep));
		Offset = Drawn - Target;
		if (NowSeconds >= EaseUntilSeconds && Offset.Size() < 0.5)
		{
			bEasing = false;
			Drawn = Target;
			Offset = FVector2D::ZeroVector;
		}
	}
	const double DrawnSpeed = (Drawn - Previous).Size() / Elapsed;
	CruiseSpeed += (DrawnSpeed - CruiseSpeed) * (1.0 - FMath::Exp(-Elapsed / FMath::Max(Tuning.CruiseSeconds, 0.001)));
	return FVector(Drawn.X, Drawn.Y, Path.Z);
}
