#include "AcCharacterScreenPresence.h"

#include "AcCharacterScreenStyle.h"

#include "Components/Widget.h"
#include "Math/UnrealMathUtility.h"

static float PresenceEaseOut(float Alpha)
{
	return FMath::InterpEaseOut(0.0f, 1.0f, FMath::Clamp(Alpha, 0.0f, 1.0f), 2.0f);
}

bool FAcCharacterScreenPresence::IsWaiting() const
{
	static constexpr float LongestHoldSeconds = 1.0f;
	return bShown && bHeld && Arrival <= 0.0f && HeldSeconds < LongestHoldSeconds;
}

void FAcCharacterScreenPresence::Show(bool bShow, bool bPassing)
{
	if (bShow != bShown)
	{
		// The shares of the darkening mirror each other: a change turned back midway goes on from where it is.
		ShadeTime = bPassing ? 1.0f - ShadeTime : bShow ? 0.0f : 1.0f;
		Arrival = HeldSeconds = Left = 0.0f;
		bPasses = bPassing;
	}
	else if (!bShow && !bPassing)
	{
		ShadeTime = 1.0f;
	}
	bShown = bShow;
	bLeaving = false;
}

void FAcCharacterScreenPresence::Tick(float DeltaSeconds)
{
	using namespace AcCharacterScreenStyle;
	// The time the figure takes to go. A slow frame leaves some of it to see.
	static constexpr float LeaveSeconds = 0.15f;
	static constexpr float LongestStep = 0.034f;
	Left = FMath::FInterpConstantTo(Left, bLeaving ? 1.0f : 0.0f, FMath::Min(DeltaSeconds, LongestStep), 1.0f / LeaveSeconds);
	if (bShown)
	{
		HeldSeconds += DeltaSeconds;
		Arrival = IsWaiting() ? 0.0f : FMath::Min(1.0f, Arrival + DeltaSeconds / InterfaceFadeSeconds);
	}
	// By itself a screen brings its darkening with its interface.
	ShadeTime = bShown && !bPasses ? Arrival : FMath::Min(1.0f, ShadeTime + DeltaSeconds / InterfaceFadeSeconds);
}

float FAcCharacterScreenPresence::GetInterfaceShare() const
{
	return bShown ? PresenceEaseOut(Arrival) * (1.0f - Left) : 0.0f;
}

float FAcCharacterScreenPresence::GetShadeShare() const
{
	// Coming runs ahead of going, so the two together are never lighter than the lighter one alone.
	return bShown ? PresenceEaseOut(ShadeTime) : 1.0f - FMath::Square(ShadeTime);
}

void FAcCharacterScreenPresence::Apply(UWidget& Interface, UWidget& Shade, float MostShown) const
{
	const auto SetShown = [](UWidget& Widget, ESlateVisibility Wanted)
	{
		if (Widget.GetVisibility() != Wanted)
		{
			Widget.SetVisibility(Wanted);
		}
	};
	// Out of sight or on its way there, nothing in it takes the pointer.
	SetShown(Interface, !bShown ? ESlateVisibility::Collapsed
		: bLeaving || IsWaiting() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::SelfHitTestInvisible);
	SetShown(Shade, bShown || GetShadeShare() > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	AcCharacterScreenStyle::ShowLayer(Interface, FMath::Min(GetInterfaceShare(), MostShown));
	Shade.SetRenderOpacity(FMath::Min(GetShadeShare(), MostShown));
}
