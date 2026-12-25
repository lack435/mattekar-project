#include "AcGamepadStops.h"

#include "AcGamepadRepeat.h"
#include "Kit/AcUiScrollIntoView.h"

#include "Layout/ArrangedChildren.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"

static void GatherUnder(SWidget& Parent, const FGeometry& Geometry, bool bEnabled, AcGamepadStops::FIsStop IsStop,
	AcGamepadStops::FEnters Enters, const SWidget* Held, TArray<FArrangedWidget>& Out, bool bOffToo)
{
	FArrangedChildren Children(EVisibility::Visible);
	Parent.ArrangeChildren(Geometry, Children);
	for (int32 Index = 0; Index < Children.Num(); ++Index)
	{
		const FArrangedWidget& Child = Children[Index];
		if (!Enters(*Child.Widget))
		{
			continue;
		}
		const bool bChildEnabled = bEnabled && Child.Widget->IsEnabled();
		const int32 Before = Out.Num();
		GatherUnder(*Child.Widget, Child.Geometry, bChildEnabled, IsStop, Enters, Held, Out, bOffToo);
		if (((bChildEnabled || bOffToo) && Out.Num() == Before && IsStop(*Child.Widget)) || &*Child.Widget == Held)
		{
			Out.Add(Child);
		}
	}
}

void AcGamepadStops::Gather(SWidget& Root, FIsStop IsStop, FEnters Enters, const SWidget* Held, TArray<FArrangedWidget>& Out,
	bool bOffToo)
{
	GatherUnder(Root, Root.GetTickSpaceGeometry(), true, IsStop, Enters, Held, Out, bOffToo);
}

FBox2D AcGamepadStops::FindRect(const FGeometry& Geometry)
{
	return FBox2D(FVector2D(Geometry.LocalToAbsolute(FVector2D::ZeroVector)),
		FVector2D(Geometry.LocalToAbsolute(Geometry.GetLocalSize())));
}

static void NarrowRoom(SWidget& Parent, const FGeometry& Geometry, const SWidget& Widget, const FBox2D& Rect, float Reach, FMargin& Room)
{
	static const FName TextType(TEXT("STextBlock"));
	FArrangedChildren Children(EVisibility::Visible);
	Parent.ArrangeChildren(Geometry, Children);
	for (int32 Index = 0; Index < Children.Num(); ++Index)
	{
		const FArrangedWidget& Child = Children[Index];
		const FBox2D Place = AcGamepadStops::FindRect(Child.Geometry);
		if (&*Child.Widget == &Widget || !Place.Intersect(Rect.ExpandBy(Reach)))
		{
			continue;
		}
		const bool bText = Child.Widget->GetType() == TextType;
		if (!bText && !Child.Widget->IsInteractable())
		{
			NarrowRoom(*Child.Widget, Child.Geometry, Widget, Rect, Reach, Room);
			continue;
		}
		if (Place.GetArea() <= 0.0 || (bText && static_cast<const STextBlock&>(*Child.Widget).GetText().IsEmpty()))
		{
			continue;
		}
		const float Left = static_cast<float>(Rect.Min.X - Place.Max.X);
		const float Top = static_cast<float>(Rect.Min.Y - Place.Max.Y);
		const float Right = static_cast<float>(Place.Min.X - Rect.Max.X);
		const float Bottom = static_cast<float>(Place.Min.Y - Rect.Max.Y);
		// It lies on the side it is farthest out on; what is over the place itself is not beside it.
		const float Farthest = FMath::Max(FMath::Max(Left, Right), FMath::Max(Top, Bottom));
		constexpr float Touching = -1.0f;
		if (Farthest >= Touching)
		{
			float& Side = Farthest == Top ? Room.Top : Farthest == Bottom ? Room.Bottom : Farthest == Left ? Room.Left : Room.Right;
			Side = FMath::Min(Side, FMath::Max(Farthest, 0.0f));
		}
	}
}

FMargin AcGamepadStops::FindRoom(SWidget& Root, const SWidget& Widget, const FBox2D& Rect, float Reach)
{
	FMargin Room(Reach);
	NarrowRoom(Root, Root.GetTickSpaceGeometry(), Widget, Rect, Reach, Room);
	return Room;
}

bool AcGamepadStops::IsInView(const TSharedRef<SWidget>& Widget, const FBox2D& Rect)
{
	const TSharedPtr<SScrollBox> Scroll = AcUiScrollIntoView::FindScrollBox(Widget);
	return !Scroll || FindRect(Scroll->GetTickSpaceGeometry()).ExpandBy(1.0).IsInside(Rect.GetCenter());
}

const FArrangedWidget* AcGamepadStops::FindBeside(const TArray<FArrangedWidget>& Stops, const FBox2D& From,
	const TSharedPtr<SWidget>& Held, const FIntPoint& Direction, double* OutCost)
{
	const TSharedPtr<SScrollBox> HeldScroll = Held ? AcUiScrollIntoView::FindScrollBox(Held) : nullptr;
	const bool bAcross = Direction.X != 0;
	const double Sign = bAcross ? Direction.X : Direction.Y;
	const FArrangedWidget* Best = nullptr;
	double BestCost = 0.0;
	bool bBestLeavesList = false;
	for (const FArrangedWidget& Place : Stops)
	{
		const TSharedRef<SWidget>& Candidate = Place.Widget;
		const FBox2D To = FindRect(Place.Geometry);
		if (Candidate == Held || To.GetArea() <= 0.0)
		{
			continue;
		}
		if ((!HeldScroll || AcUiScrollIntoView::FindScrollBox(Candidate) != HeldScroll) && !IsInView(Candidate, To))
		{
			continue;
		}
		const FVector2D Between = To.GetCenter() - From.GetCenter();
		// Edge to edge along the way, so a wide control is as near as a narrow one.
		const double Ahead = bAcross ? (Sign > 0.0 ? To.Min.X - From.Max.X : From.Min.X - To.Max.X)
			: (Sign > 0.0 ? To.Min.Y - From.Max.Y : From.Min.Y - To.Max.Y);
		const double Reach = (bAcross ? FMath::Min(From.GetExtent().X, To.GetExtent().X)
			: FMath::Min(From.GetExtent().Y, To.GetExtent().Y)) * 0.5;
		if (Ahead < -Reach || (bAcross ? Between.X : Between.Y) * Sign <= 0.0)
		{
			continue;
		}
		// Across, the end of a short row is not followed by the row over it, which only touches it. Up and down a little
		// to the side is still ahead: places are not all set in one grid.
		const double Aside = bAcross
			? FMath::Max(0.0, 0.5 * FMath::Min(From.GetExtent().Y, To.GetExtent().Y) -
				(FMath::Min(From.Max.Y, To.Max.Y) - FMath::Max(From.Min.Y, To.Min.Y)))
			: FMath::Max3(0.0, To.Min.X - From.Max.X, From.Min.X - To.Max.X);
		const bool bAside = Aside > (bAcross ? 0.0 : From.GetExtent().X * 0.5);
		const double Cost = FMath::Max(0.0, Ahead) + 3.0 * Aside + (bAside ? AsideCost : 0.0) +
			0.05 * FMath::Abs(bAcross ? Between.Y : Between.X);
		// Up and down a scrolled list go on through the rest of it first, in sight or not.
		const bool bLeavesList = !bAcross && HeldScroll && AcUiScrollIntoView::FindScrollBox(Candidate) != HeldScroll;
		if (!Best || (bLeavesList != bBestLeavesList ? bBestLeavesList : Cost < BestCost))
		{
			Best = &Place;
			BestCost = Cost;
			bBestLeavesList = bLeavesList;
		}
	}
	if (OutCost)
	{
		// Nothing elsewhere comes before the rest of the list.
		*OutCost = !bAcross && HeldScroll && !bBestLeavesList ? 0.0 : BestCost;
	}
	return Best;
}

bool AcGamepadStops::IsShownUnder(const TSharedPtr<SWidget>& Widget, const SWidget& Root)
{
	static const FName SwitcherType(TEXT("SWidgetSwitcher"));
	TSharedPtr<SWidget> Child;
	for (TSharedPtr<SWidget> Each = Widget; Each; Child = Each, Each = Each->GetParentWidget())
	{
		if (!Each->GetVisibility().IsVisible() || (Each->GetType() == SwitcherType &&
			StaticCastSharedPtr<SWidgetSwitcher>(Each)->GetActiveWidget() != Child))
		{
			return false;
		}
		if (Each.Get() == &Root)
		{
			return true;
		}
	}
	return false;
}

bool AcGamepadStops::IsEnabledUnder(const TSharedPtr<SWidget>& Widget, const SWidget& Root)
{
	for (TSharedPtr<SWidget> Each = Widget; Each; Each = Each->GetParentWidget())
	{
		if (!Each->IsEnabled())
		{
			return false;
		}
		if (Each.Get() == &Root)
		{
			return true;
		}
	}
	return false;
}

void FAcGamepadRepeat::Start()
{
	static constexpr float FirstSeconds = 0.35f;
	UntilNext = FirstSeconds;
	Count = 0;
}

bool FAcGamepadRepeat::Advance(float DeltaSeconds, float ShortestSeconds)
{
	static constexpr float SlowSeconds = 0.12f;
	static constexpr float GainSeconds = 0.01f;
	UntilNext -= DeltaSeconds;
	if (UntilNext > 0.0f)
	{
		return false;
	}
	UntilNext = FMath::Max(SlowSeconds - GainSeconds * Count, ShortestSeconds);
	++Count;
	return true;
}
