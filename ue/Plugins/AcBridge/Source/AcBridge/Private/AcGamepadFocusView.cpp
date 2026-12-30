#include "AcGamepadFocus.h"

#include "AcGamepadCursor.h"
#include "AcGamepadStops.h"
#include "Widgets/SWidget.h"

// FAcGamepadFocus on a picture it looks at through a ring (FAcGamepadWindow::FView), and between the parts of its window.

const FAcGamepadWindow::FView* FAcGamepadFocus::FindMarkedView(const FScene& Scene) const
{
	const FWindow* Window = Layer || bLost || !Mark.bView ? nullptr : FindWindow(Scene, Mark.Window);
	return Window && Window->Offer.View && Window->Offer.View->Root == Mark.Widget.Pin() ? &*Window->Offer.View : nullptr;
}

TOptional<FAcGamepadRing> FAcGamepadFocus::FindRing(const FScene& Scene) const
{
	const FAcGamepadWindow::FView* View = GetMark() ? FindMarkedView(Scene) : nullptr;
	return View ? TOptional<FAcGamepadRing>({FindAim(), !View->Place.IsEmpty(), Motion.IsStill() ? View->PlaceName : FText::GetEmpty(),
		View->bOnPlayer}) : TOptional<FAcGamepadRing>();
}

bool FAcGamepadFocus::StepOnView(const FScene& Scene, const FIntPoint& Way)
{
	const FAcGamepadWindow::FView* View = FindMarkedView(Scene);
	if (!View)
	{
		return false;
	}
	if (Way.Y != 0 && View->StepFloor)
	{
		// A step still on its way was for the floor it began on.
		Motion.Reset();
		View->StepFloor(Way.Y);
		return true;
	}
	// The next place in sight that way, else on by a part of the picture.
	constexpr double Margin = 16.0;
	constexpr double OnBy = 0.3;
	const double Scale = Mark.Widget.Pin()->GetTickSpaceGeometry().Scale;
	const FVector2D Ahead(Way.X, Way.Y);
	const FVector2D Half = Mark.Rect.GetSize() * 0.5 - FVector2D(Margin * Scale);
	const TOptional<FVector2D> To = View->FindPlace ? View->FindPlace(Ahead, 3.0 * Scale, Half) : TOptional<FVector2D>();
	Motion.StepBy(To.Get(Ahead * Mark.Rect.GetSize().GetMin() * OnBy));
	return true;
}

void FAcGamepadFocus::MoveOnView(const FScene& Scene, FAcGamepadCursor& Cursor, const FVector2D& Push, float DeltaSeconds)
{
	const FAcGamepadWindow::FView* View = FindMarkedView(Scene);
	if (!View || !View->Move || !View->FindPlace)
	{
		Motion.Reset();
		return;
	}
	FVector2D By{FVector2D::ZeroVector};
	if (View->bMoving && Push.IsZero())
	{
		Motion.Wait();
	}
	else
	{
		By = Motion.Move(Push, Mark.Rect.GetSize().Y, Mark.Widget.Pin()->GetTickSpaceGeometry().Scale,
			[View](const FVector2D& Way, double Least, const FVector2D& Within) { return View->FindPlace(Way, Least, Within); },
			[View](const FString& Place) { return View->FindKept ? View->FindKept(Place) : TOptional<FVector2D>(); }, DeltaSeconds);
	}
	if (!By.IsZero())
	{
		View->Move(By);
	}
	if (const int32 Closer = Motion.TakeZoom(DeltaSeconds))
	{
		Cursor.PlaceAt(FindAim());
		Cursor.Wheel(static_cast<float>(Closer));
		Motion.StayOn(View->Place);
	}
}

void FAcGamepadFocus::StepPart(const FWindow& Window, int32 Way)
{
	const int32 Count = Window.Offer.Panes.Num();
	const int32 From = Mark.Pane != INDEX_NONE ? Mark.Pane : Window.Offer.StartPane;
	OpeningPane = (From + Way + Count) % Count;
	OpenSeconds = 0.0f;
	bOpening = true;
	if (const TFunction<void()>& Show = Window.Offer.Panes[OpeningPane].Show)
	{
		Show();
	}
}
