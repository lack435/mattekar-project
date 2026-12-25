#include "AcGamepadView.h"

#include "AcGamepadCursor.h"

FVector2D FAcGamepadView::Move(const FVector2D& Push, double ViewHeight, double Scale, FFindPlace FindPlace, FFindKept FindKept,
	float DeltaSeconds)
{
	// A frame held up is not the player's stick.
	const double Seconds = FMath::Min(DeltaSeconds, 0.1f);
	const FVector2D Moved = FindMove(Push, ViewHeight, Scale, FindPlace, FindKept, Seconds);
	StillSeconds = Moved.IsZero() ? StillSeconds + Seconds : 0.0;
	return Moved;
}

FVector2D FAcGamepadView::FindMove(const FVector2D& Push, double ViewHeight, double Scale, FFindPlace FindPlace, FFindKept FindKept,
	double Seconds)
{
	constexpr double NearestShare = 7.0;
	const double Far = Push.Size();
	FVector2D Moved{FVector2D::ZeroVector};
	if (Far > 0.0)
	{
		StepLeft = FVector2D::ZeroVector;
		StaySeconds = 0.0;
		FullSeconds = Far > 0.95 ? FullSeconds + Seconds : 0.0;
		Way = FVector2D(Push.X, -Push.Y) / Far;
		Moved = Way * (FAcGamepadCursor::Speed(Far, FullSeconds, ViewHeight, false) * Seconds);
	}
	else
	{
		FullSeconds = 0.0;
	}
	if (!StepLeft.IsZero())
	{
		constexpr double GlideSeconds = 0.05;
		Moved = StepLeft.Size() < Scale ? StepLeft : StepLeft * (1.0 - FMath::Exp(-Seconds / GlideSeconds));
		StepLeft -= Moved;
		return Moved;
	}
	if (StaySeconds > 0.0)
	{
		StaySeconds -= Seconds;
		Way = FVector2D::ZeroVector;
		const TOptional<FVector2D> To = FindKept(Kept);
		return To && To->Size() > 0.5 ? *To * FMath::Min(2.0 * NearestShare * Seconds, 1.0) : FVector2D::ZeroVector;
	}
	if (Way.IsZero() || Far > PullPush)
	{
		return Moved;
	}
	// Only onto what is ahead: nudged off a place, the ring is let go of at once.
	const TOptional<FVector2D> To = FindPlace(Way, 0.5, FVector2D(PullReach * Scale));
	if (!To || To->Size() > PullReach * Scale)
	{
		if (Far == 0.0)
		{
			Way = FVector2D::ZeroVector;
		}
		return Moved;
	}
	const double Distance = To->Size();
	const double Drawn = FMath::Min(FMath::Min(Distance * NearestShare, PullSpeed * Scale) * Seconds, Distance);
	return Moved + *To / Distance * (Distance < Scale ? Distance : Drawn);
}

void FAcGamepadView::StepBy(const FVector2D& NewWay)
{
	Way = FVector2D::ZeroVector;
	StaySeconds = 0.0;
	StepLeft = NewWay;
}

void FAcGamepadView::StayOn(const FString& Place)
{
	if (StaySeconds <= 0.0)
	{
		Kept = Place;
	}
	StaySeconds = Kept.IsEmpty() ? 0.0 : LongestStay;
}

void FAcGamepadView::HoldZoom(int32 NewWay)
{
	ZoomWay = NewWay;
	bZoomNow = NewWay != 0;
	ZoomRepeat.Start();
}

int32 FAcGamepadView::TakeZoom(float DeltaSeconds)
{
	if (ZoomWay == 0)
	{
		return 0;
	}
	const bool bZoom = bZoomNow || ZoomRepeat.Advance(DeltaSeconds, ZoomSeconds);
	bZoomNow = false;
	return bZoom ? ZoomWay : 0;
}

void FAcGamepadPlaceChoice::Consider(const FVector2D& Off)
{
	// As far to the side as ahead at most; what is more nearly straight on goes before what is nearer.
	constexpr double LeastAhead = 0.6;
	constexpr double AsideWeight = 3.0;
	const double Distance = Off.Size();
	const double Ahead = Distance > 0.0 ? FVector2D::DotProduct(Off, Way) / Distance : 0.0;
	if (Distance < Least || Ahead < LeastAhead || FMath::Abs(Off.X) > Within.X || FMath::Abs(Off.Y) > Within.Y)
	{
		return;
	}
	const double Cost = Distance * (1.0 + AsideWeight * (1.0 - Ahead));
	if (!Best || Cost < BestCost)
	{
		Best = Off;
		BestCost = Cost;
	}
}
