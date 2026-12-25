#pragma once

#include "AcGamepadRepeat.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

/**
 * How a gamepad moves a picture under a ring in its middle, as a map (#9506): with the stick, a step at a time from place
 * to place, and gently onto the place the stick was let go just short of. Every distance is in absolute pixels, X right
 * and Y down.
 */
class ACBRIDGE_API FAcGamepadView final
{
public:
	/** How far off the place is that lies this way, no nearer than Least and inside Within to either side of the ring. */
	using FFindPlace = TFunctionRef<TOptional<FVector2D>(const FVector2D& Way, double Least, const FVector2D& Within)>;

	/** How far off that place is now; none when it no longer shows. */
	using FFindKept = TFunctionRef<TOptional<FVector2D>(const FString& Place)>;

	/** How far the ring goes over the picture this frame. Push is the stick past its dead zone, Y up. */
	FVector2D Move(const FVector2D& Push, double ViewHeight, double Scale, FFindPlace FindPlace, FFindKept FindKept, float DeltaSeconds);
	/** Goes that far by itself, unless the stick is pushed. */
	void StepBy(const FVector2D& Way);
	/** The place in the ring stays in it for a moment though the picture changes, as closer or farther, if it is still there. */
	void StayOn(const FString& Place);
	/** For a frame in which the picture goes its own way. */
	void Wait() { StillSeconds = 0.0; }
	/** At rest long enough to read what is in the ring. */
	bool IsStill() const { return StillSeconds >= 0.1; }
	/** Closer (1) or farther (-1), again and again until told 0. */
	void HoldZoom(int32 Way);
	int32 TakeZoom(float DeltaSeconds);
	void Reset() { *this = FAcGamepadView(); }

	/** How near a place draws the ring, how fast at most, and how far the stick may be pushed for it. */
	static constexpr double PullReach = 44.0;
	static constexpr double PullSpeed = 110.0;
	static constexpr double PullPush = 0.7;
	static constexpr double LongestStay = 0.6;
	/** How often a held zoom goes on at most: a step is twice as close. */
	static constexpr float ZoomSeconds = 0.22f;

private:
	FVector2D FindMove(const FVector2D& Push, double ViewHeight, double Scale, FFindPlace FindPlace, FFindKept FindKept, double Seconds);

	/** The way the stick was last pushed, until there is nothing more to be drawn to. */
	FVector2D Way{FVector2D::ZeroVector};
	double FullSeconds = 0.0;
	double StaySeconds = 0.0;
	FString Kept;
	double StillSeconds = 0.0;
	FVector2D StepLeft{FVector2D::ZeroVector};
	int32 ZoomWay = 0;
	bool bZoomNow = false;
	FAcGamepadRepeat ZoomRepeat;
};

/** Of the places offered to it, the one FAcGamepadView::FFindPlace asks for. */
class FAcGamepadPlaceChoice final
{
public:
	FAcGamepadPlaceChoice(const FVector2D& InWay, double InLeast, const FVector2D& InWithin)
		: Way(InWay.GetSafeNormal()), Least(InLeast), Within(InWithin)
	{
	}
	/** Off is how far the place is from the ring. */
	void Consider(const FVector2D& Off);
	const TOptional<FVector2D>& Get() const { return Best; }

private:
	FVector2D Way;
	double Least;
	FVector2D Within;
	double BestCost = 0.0;
	TOptional<FVector2D> Best;
};
