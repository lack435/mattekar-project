#include "AcGamepadFocus.h"

#include "AcGamepadFocusStops.h"
#include "AcGamepadStops.h"
#include "AcShellGamepad.h"
#include "AcUiFocusPolicy.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiScrollIntoView.h"
#include "Kit/AcUiStepper.h"
#include "Kit/SAcUiItemSlot.h"
#include "Kit/SAcUiListRowButton.h"

#include "Widgets/Layout/SScrollBox.h"

// FAcGamepadFocus's mark: what it can stop at, and how it keeps to what it was on.

static const FAcGamepadWindow::FLine* FindLine(const FAcGamepadFocus::FWindow* Window, const SWidget* Widget)
{
	return Window && Widget ? Window->Offer.Lines.FindByPredicate(
		[Widget](const FAcGamepadWindow::FLine& Line) { return Line.Root.Get() == Widget; }) : nullptr;
}

int64 AcGamepadFocusStops::FindStopId(const FAcGamepadFocus::FWindow* Window, const SWidget& Widget)
{
	if (const FAcGamepadWindow::FLine* Line = FindLine(Window, &Widget))
	{
		return Line->Id;
	}
	if (const SAcUiItemSlot* Slot = SAcUiItemSlot::Cast(Widget))
	{
		return Slot->GetOwner() && !Slot->GetPaint().bEmpty ? Slot->GetOwner()->GetPayload().Id : 0;
	}
	const SAcUiListRowButton* Row = SAcUiListRowButton::Cast(Widget);
	const FAcUiPayload Payload = Row && Row->GetRow() ? Row->GetRow()->GetPayload() : FAcUiPayload();
	// A list of several kinds numbers each kind on its own.
	return Payload.Id != 0 ? Payload.Id ^ (static_cast<int64>(Payload.Aux) << 40) : 0;
}

static bool IsStop(const FAcGamepadFocus::FWindow* Window, const SWidget& Widget, bool bCarrying)
{
	if (FindLine(Window, &Widget))
	{
		return !bCarrying;
	}
	if (!Widget.GetVisibility().IsHitTestVisible())
	{
		return false;
	}
	if (Window && Window->Offer.View && Window->Offer.View->Root.Get() == &Widget)
	{
		return !bCarrying;
	}
	if (const SAcUiItemSlot* Slot = SAcUiItemSlot::Cast(Widget))
	{
		// An empty place is only somewhere to put something.
		return bCarrying || !Slot->GetPaint().bEmpty;
	}
	if (const SAcUiListRowButton* Row = SAcUiListRowButton::Cast(Widget); Row && Row->GetRow() && Row->GetRow()->IsHeader())
	{
		// Its columns' names.
		return false;
	}
	return !bCarrying && Widget.IsInteractable();
}

/** A menu's entry or a row's action that is off, which is stopped on to read why. */
static bool IsOffEntry(const SWidget& Widget)
{
	static const FName KitButton(TEXT("SAcUiPlateButton"));
	return !Widget.IsEnabled() && Widget.GetType() == KitButton;
}

int32 AcGamepadFocusStops::FindPane(const FAcGamepadFocus::FWindow& Window, const TSharedPtr<SWidget>& Widget)
{
	for (TSharedPtr<SWidget> Each = Widget; Each && Each != Window.Root; Each = Each->GetParentWidget())
	{
		for (int32 Pane = 0; Pane < Window.Offer.Panes.Num(); ++Pane)
		{
			if (Window.Offer.Panes[Pane].Root == Each)
			{
				return Pane;
			}
		}
	}
	return INDEX_NONE;
}

static bool IsAmongActions(const FAcGamepadFocus::FWindow& Window, const TSharedPtr<SWidget>& Widget)
{
	return Window.Offer.Actions && Widget && AcShellGamepad::IsUnder(Widget.ToSharedRef(), *Window.Offer.Actions);
}

static int64 FindPaneKey(const FAcGamepadFocus::FWindow& Window, int32 Pane)
{
	return Window.Offer.Panes.IsValidIndex(Pane) ? Window.Offer.Panes[Pane].Key : Window.Tab + (static_cast<int64>(Window.Offer.Page) << 32);
}

static bool IsBefore(const FArrangedWidget& Left, const FArrangedWidget& Right)
{
	const FBox2D A = AcGamepadStops::FindRect(Left.Geometry);
	const FBox2D B = AcGamepadStops::FindRect(Right.Geometry);
	// One row, unless one ends before the other's middle.
	const bool bSameRow = A.Max.Y > B.GetCenter().Y && B.Max.Y > A.GetCenter().Y;
	return bSameRow ? A.Min.X < B.Min.X : A.Min.Y < B.Min.Y;
}

/** What the mark goes around: a text field and not only the text in it. */
static TSharedRef<SWidget> FindFrame(const TSharedRef<SWidget>& Widget)
{
	TSharedRef<SWidget> Frame = Widget;
	if (AcUiFocusPolicy::IsTextEntryWidget(*Widget))
	{
		constexpr int32 MaxParents = 8;
		TSharedPtr<SWidget> Each = Widget->GetParentWidget();
		for (int32 Parent = 0; Each && Parent < MaxParents; ++Parent, Each = Each->GetParentWidget())
		{
			if (AcUiFocusPolicy::IsTextEntryWidget(*Each))
			{
				Frame = Each.ToSharedRef();
			}
		}
	}
	return Frame;
}

static void UseFrames(TArray<FArrangedWidget>& Places)
{
	for (FArrangedWidget& Place : Places)
	{
		if (const TSharedRef<SWidget> Frame = FindFrame(Place.Widget); Frame != Place.Widget)
		{
			Place.Geometry = Frame->GetTickSpaceGeometry();
		}
	}
}

static bool HasArea(const FArrangedWidget& Place)
{
	return Place.Geometry.GetLocalSize().GetMin() > 0.0;
}

static FAcGamepadStopList GatherActions(const FAcGamepadFocus::FWindow& Window)
{
	FAcGamepadStopList Stops;
	Stops.Window = &Window;
	AcGamepadStops::Gather(*Window.Offer.Actions, [](const SWidget& Widget) { return IsStop(nullptr, Widget, false) || IsOffEntry(Widget); },
		[](const SWidget& Widget) { return Widget.GetVisibility().AreChildrenHitTestVisible(); }, nullptr, Stops.Places, true);
	Stops.Places.RemoveAll([](const FArrangedWidget& Place) { return !HasArea(Place); });
	return Stops;
}

const FAcGamepadWindow::FLine* FAcGamepadFocus::FindMarkedLine(const FScene& Scene) const
{
	return Layer ? nullptr : FindLine(FindWindow(Scene, Mark.Window), Mark.Widget.Pin().Get());
}

bool FAcGamepadFocus::IsMarkOff(const FScene& Scene) const
{
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	const TSharedPtr<SWidget> Root = Scene.Menu ? Scene.Menu : IsOnActions(Scene) ? FindWindow(Scene, Mark.Window)->Offer.Actions : nullptr;
	return Root && Widget && !AcGamepadStops::IsEnabledUnder(Widget, *Root);
}

bool FAcGamepadFocus::IsOnActions(const FScene& Scene) const
{
	const FWindow* Window = Layer ? nullptr : FindWindow(Scene, Mark.Window);
	return Window && ActionsOf && IsAmongActions(*Window, Mark.Widget.Pin());
}

bool FAcGamepadFocus::IsActedRowThere(const FWindow& Window) const
{
	const auto IsIt = [this](const SWidget& Widget)
	{
		const SAcUiListRowButton* Row = SAcUiListRowButton::Cast(Widget);
		const FAcUiPayload Payload = Row && Row->GetRow() ? Row->GetRow()->GetPayload() : FAcUiPayload();
		return Row && Payload.Id == ToldPayload.Id && Payload.Key == ToldPayload.Key && (Payload.Id != 0 || Payload.Text == ToldPayload.Text);
	};
	const TSharedPtr<SWidget> Was = ActionsOf->Widget.Pin();
	if (!Was || !SAcUiListRowButton::Cast(*Was) || (IsIt(*Was) && AcGamepadStops::IsShownUnder(Was, *Window.Root)))
	{
		return true;
	}
	TArray<FArrangedWidget> Rows;
	AcGamepadStops::Gather(*Window.Root, IsIt, [](const SWidget& Widget) { return Widget.GetVisibility().AreChildrenHitTestVisible(); }, nullptr, Rows);
	return !Rows.IsEmpty();
}

FAcGamepadStopList FAcGamepadFocus::Gather(const FScene& Scene, const FWindow& Window) const
{
	FAcGamepadStopList Stops;
	Stops.Window = &Window;
	const bool bCarrying = Carried.IsSet();
	const TSharedPtr<SWidget> Held = Mark.Widget.Pin();
	if (ActionsOf && Mark.Window == Window.Id && IsAmongActions(Window, Held))
	{
		return GatherActions(Window);
	}
	AcGamepadStops::Gather(*Window.Root, [&Window, bCarrying](const SWidget& Widget) { return IsStop(&Window, Widget, bCarrying); },
		[&Window](const SWidget& Widget)
		{
			// A line's own controls are the line's.
			return !FindLine(&Window, Widget.GetParentWidget().Get()) && Widget.GetVisibility().AreChildrenHitTestVisible() &&
				Window.Offer.Actions.Get() != &Widget && !Window.Skipped.ContainsByPredicate(
				[&Widget](const TSharedPtr<SWidget>& Skipped) { return Skipped.Get() == &Widget; });
		}, Mark.Window == Window.Id ? Held.Get() : nullptr, Stops.Places);
	UseFrames(Stops.Places);
	Stops.Places.RemoveAll([](const FArrangedWidget& Place) { return !HasArea(Place); });
	return Stops;
}

TSharedPtr<SWidget> FAcGamepadFocus::FindLayerRoot(const FScene& Scene) const
{
	return Scene.Menu ? Scene.Menu : Question ? Question->Root : Scene.Prompt ? Scene.Prompt->GetCachedWidget() : nullptr;
}

FAcGamepadStopList FAcGamepadFocus::GatherLayer(const FScene& Scene) const
{
	FAcGamepadStopList Stops;
	if (IsAskingQuantity(Scene))
	{
		if (const TSharedPtr<SWidget> Stepper = Scene.Prompt->GetQuantityStepper()->GetCachedWidget())
		{
			Stops.Places.Add(FArrangedWidget(Stepper.ToSharedRef(), Stepper->GetTickSpaceGeometry()));
		}
	}
	else if (const TSharedPtr<SWidget> Root = FindLayerRoot(Scene))
	{
		const bool bMenu = Scene.Menu.IsValid();
		AcGamepadStops::Gather(*Root, [bMenu](const SWidget& Widget)
			{
				return IsStop(nullptr, Widget, false) || (bMenu && IsOffEntry(Widget));
			}, [](const SWidget& Widget) { return Widget.GetVisibility().AreChildrenHitTestVisible(); }, nullptr, Stops.Places, bMenu);
	}
	Stops.Places.RemoveAll([](const FArrangedWidget& Place) { return !HasArea(Place); });
	return Stops;
}

void FAcGamepadFocus::SetMark(const FScene& Scene, const FAcGamepadStopList& Stops, int32 Index)
{
	const FArrangedWidget& Place = Stops.Places[Index];
	const bool bSame = Mark.Widget == Place.Widget;
	Mark.Widget = Place.Widget;
	Mark.Rect = AcGamepadStops::FindRect(Place.Geometry);
	Mark.ItemId = AcGamepadFocusStops::FindStopId(Stops.Window, *Place.Widget);
	Mark.Window = Stops.Window ? Stops.Window->Id : nullptr;
	Mark.Pane = Stops.Window ? AcGamepadFocusStops::FindPane(*Stops.Window, Place.Widget) : INDEX_NONE;
	Mark.PaneKey = Stops.Window ? FindPaneKey(*Stops.Window, Mark.Pane) : 0;
	OverShown = Stops.Window ? Stops.Window->Offer.Over.Get() : OverShown;
	const bool bWasView = Mark.bView;
	Mark.bView = Stops.Window && Stops.Window->Offer.View && Stops.Window->Offer.View->Root == Place.Widget;
	if (Mark.bView != bWasView || (Mark.bView && !bSame))
	{
		// What stepped onto a picture doesn't go on to move it, and what moved one doesn't go on to move another.
		Motion.Reset();
		HeldWay = FIntPoint::ZeroValue;
		bWaitsForRest = true;
	}
	LostSeconds = 0.0f;
	bLost = false;
	AwaitsLayout = 0;
	if (Carried && Stops.Window)
	{
		// The carried item takes the marked one's place, whichever side it comes from.
		const int32 Source = Stops.Places.IndexOfByPredicate([this, &Stops](const FArrangedWidget& Each)
		{
			return AcGamepadFocusStops::FindStopId(Stops.Window, *Each.Widget) == Carried->ItemId;
		});
		bAimAfter = Source != INDEX_NONE && Source < Index && Carried->Window == Mark.Window && Carried->Pane == Mark.Pane;
	}
	if (const TSharedPtr<SScrollBox> Scroll = AcUiScrollIntoView::FindScrollBox(Place.Widget))
	{
		const FBox2D View = AcGamepadStops::FindRect(Scroll->GetTickSpaceGeometry()).ExpandBy(1.0);
		if ((!View.IsInside(Mark.Rect.Min) || !View.IsInside(Mark.Rect.Max)) &&
			AcUiScrollIntoView::BringIntoView(*Scroll, Place.Widget))
		{
			AwaitsLayout = 2;
		}
	}
	if (AwaitsLayout == 0)
	{
		Shown = Mark.Rect;
		ShownOn = &*Place.Widget;
	}
	Remember(Scene);
}

void FAcGamepadFocus::Remember(const FScene& Scene)
{
	const FWindow* Window = FindWindow(Scene, Mark.Window);
	// A list is come back to at an item, not at a button over it.
	if (!Window || Window->Offer.Over || Carried || ActionsOf || (Mark.Pane != INDEX_NONE && Mark.ItemId == 0))
	{
		return;
	}
	const auto IsHere = [this, Window](const FPlace& Place)
	{
		return Place.Window == Window->Name && Place.Pane == Mark.Pane && Place.PaneKey == Mark.PaneKey;
	};
	// The latest last; a world of corpses is not kept.
	constexpr int32 MaxPlaces = 32;
	FPlace* Known = bPassing ? Places.FindByPredicate(IsHere) : nullptr;
	if (!Known)
	{
		Places.RemoveAll(IsHere);
		if (Places.Num() >= MaxPlaces)
		{
			Places.RemoveAt(0);
		}
		Known = &Places.AddDefaulted_GetRef();
		Known->bPassed = bPassing;
	}
	FPlace& Place = *Known;
	Place.Window = Window->Name;
	Place.Pane = Mark.Pane;
	Place.PaneKey = Mark.PaneKey;
	Place.ItemId = Mark.ItemId;
	Place.Widget = Mark.Widget;
	Place.At = Mark.Rect.GetCenter() - AcGamepadStops::FindRect(Window->Root->GetTickSpaceGeometry()).Min;
}

int32 AcGamepadFocusStops::FindNearest(const TArray<FArrangedWidget>& Places, const FVector2D& At, TFunctionRef<bool(const FArrangedWidget&)> Fits)
{
	int32 Best = INDEX_NONE;
	double BestDistance = 0.0;
	for (int32 Index = 0; Index < Places.Num(); ++Index)
	{
		const FBox2D Rect = AcGamepadStops::FindRect(Places[Index].Geometry);
		if (!Fits(Places[Index]))
		{
			continue;
		}
		// The one beside it before the one over it.
		const FVector2D Off = (Rect.GetClosestPointTo(At) - At) * FVector2D(1.0, 1.25);
		const double Distance = Off.SizeSquared() + 0.001 * FVector2D::DistSquared(Rect.GetCenter(), At);
		if (Best == INDEX_NONE || Distance < BestDistance)
		{
			Best = Index;
			BestDistance = Distance;
		}
	}
	return Best;
}

bool FAcGamepadFocus::GoToPane(const FScene& Scene, const FWindow& Window, int32 Pane)
{
	FAcGamepadStopList Stops = Gather(Scene, Window);
	if (Window.Offer.Panes.IsValidIndex(Pane))
	{
		Stops.Places.RemoveAll([&Window, Pane](const FArrangedWidget& Place) { return AcGamepadFocusStops::FindPane(Window, Place.Widget) != Pane; });
	}
	if (Stops.Places.IsEmpty())
	{
		return false;
	}
	const int64 Key = FindPaneKey(Window, Pane);
	const FPlace* Last = Places.FindByPredicate([&Window, Pane, Key](const FPlace& Place)
	{
		return Place.Window == Window.Name && Place.Pane == Pane && Place.PaneKey == Key;
	});
	int32 Index = INDEX_NONE;
	if (Last)
	{
		Index = Stops.Places.IndexOfByPredicate([Last, &Window](const FArrangedWidget& Place)
		{
			return Last->ItemId != 0 ? AcGamepadFocusStops::FindStopId(&Window, *Place.Widget) == Last->ItemId : Place.Widget == Last->Widget.Pin();
		});
		if (Index == INDEX_NONE)
		{
			const FVector2D Corner = AcGamepadStops::FindRect(Window.Root->GetTickSpaceGeometry()).Min;
			Index = AcGamepadFocusStops::FindNearest(Stops.Places, Corner + Last->At, [](const FArrangedWidget&) { return true; });
		}
	}
	if (Index == INDEX_NONE)
	{
		// Its first item, before any button over the list.
		const auto IsItem = [&Stops, &Window](int32 Each) { return AcGamepadFocusStops::FindStopId(&Window, *Stops.Places[Each].Widget) != 0; };
		Index = 0;
		for (int32 Each = 1; Each < Stops.Places.Num(); ++Each)
		{
			if (IsItem(Each) != IsItem(Index) ? IsItem(Each) : IsBefore(Stops.Places[Each], Stops.Places[Index]))
			{
				Index = Each;
			}
		}
	}
	SetMark(Scene, Stops, Index);
	return true;
}

/** The window that one is filled from, while it is open. */
static const FAcGamepadFocus::FWindow* FindSource(const FAcGamepadFocus::FScene& Scene, const FAcGamepadFocus::FWindow& Window)
{
	const FName Source = Window.Offer.OpensOn;
	return Source.IsNone() ? nullptr : Scene.Windows.FindByPredicate([Source](const FAcGamepadFocus::FWindow& Each) { return Each.Name == Source; });
}

void FAcGamepadFocus::OpenOn(const FScene& Scene, const FWindow& Window)
{
	Arrive();
	bOpening = true;
	OpenSeconds = 0.0f;
	OpeningPane = Window.Offer.Panes.IsEmpty() ? INDEX_NONE : Window.Offer.StartPane;
	OverShown = Window.Offer.Over.Get();
	const int32 Last = Places.FindLastByPredicate([&Window](const FPlace& Place)
	{
		return Place.Window == Window.Name && !Place.bPassed && Place.PaneKey == FindPaneKey(Window, Place.Pane) &&
			(Place.Pane != INDEX_NONE || Window.Offer.Panes.IsEmpty());
	});
	if (Last != INDEX_NONE)
	{
		OpeningPane = Places[Last].Pane;
	}
	Mark = FMark();
	Mark.Window = Window.Id;
}

bool FAcGamepadFocus::ReplaceMark(const FScene& Scene, const FWindow& Window)
{
	if (Mark.bView)
	{
		// The window shows another picture, or will in a moment.
		return !bOpening && GoToPane(Scene, Window, Window.Offer.StartPane);
	}
	FAcGamepadStopList Stops = Gather(Scene, Window);
	// The place itself, emptied, is no longer one.
	Stops.Places.RemoveAll([this, &Window](const FArrangedWidget& Place) { return !IsStop(&Window, *Place.Widget, Carried.IsSet()); });
	const FVector2D At = Mark.Rect.GetCenter();
	const int32 Pane = Mark.Pane;
	const int64 ItemId = Mark.ItemId;
	const auto IsInPane = [&Window, Pane](const FArrangedWidget& Place) { return AcGamepadFocusStops::FindPane(Window, Place.Widget) == Pane; };
	int32 Index = ItemId == 0 ? INDEX_NONE : AcGamepadFocusStops::FindNearest(Stops.Places, At,
		[&IsInPane, &Window, ItemId](const FArrangedWidget& Place) { return AcGamepadFocusStops::FindStopId(&Window, *Place.Widget) == ItemId && IsInPane(Place); });
	// A row on its way to another section of its list is not laid out there yet.
	constexpr float MoveSeconds = 0.15f;
	if (Index == INDEX_NONE && bMarkIsRow && LostSeconds < MoveSeconds)
	{
		return false;
	}
	if (Index == INDEX_NONE)
	{
		Index = AcGamepadFocusStops::FindNearest(Stops.Places, At, IsInPane);
	}
	// A list being filled anew is empty for a moment.
	constexpr float RefillSeconds = 0.3f;
	if (Index == INDEX_NONE && LostSeconds >= RefillSeconds)
	{
		if (const FWindow* From = Carried || Pane == INDEX_NONE ? nullptr : FindSource(Scene, Window))
		{
			// The last of it is out: more comes from there.
			OpenOn(Scene, *From);
			return true;
		}
		Index = AcGamepadFocusStops::FindNearest(Stops.Places, At, [](const FArrangedWidget&) { return true; });
	}
	if (Index == INDEX_NONE)
	{
		return false;
	}
	SetMark(Scene, Stops, Index);
	return true;
}

void FAcGamepadFocus::ReadRect()
{
	if (AwaitsLayout > 0)
	{
		--AwaitsLayout;
		return;
	}
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	const FBox2D Rect = Widget ? AcGamepadStops::FindRect(FindFrame(Widget.ToSharedRef())->GetTickSpaceGeometry())
		: FBox2D(ForceInit);
	if (Rect.bIsValid && Rect.GetSize().GetMin() > 1.0)
	{
		Mark.Rect = Rect;
		// Of a place half scrolled away, the half in sight.
		const TSharedPtr<SScrollBox> Scroll = AcUiScrollIntoView::FindScrollBox(Widget);
		const FBox2D InList = Scroll ? Rect.Overlap(AcGamepadStops::FindRect(Scroll->GetTickSpaceGeometry())) : Rect;
		Shown = InList.bIsValid && InList.GetSize().GetMin() > 1.0 ? InList : Rect;
		ShownOn = Widget.Get();
	}
}

void FAcGamepadFocus::Arrive()
{
	bArriving = true;
	ArrivingSeconds = 0.0f;
	ArrivingPlace = FBox2D(ForceInit);
	ArrivingMark = FBox2D(ForceInit);
}

bool FAcGamepadFocus::HasArrived(const FScene& Scene, float DeltaSeconds)
{
	// A window with nothing to stop at still says what its buttons do, and one that never comes to rest is used as it is.
	constexpr float NothingSeconds = 0.3f;
	constexpr float LongestSeconds = 0.6f;
	// A frame held up by the opening is not time to lay it out.
	ArrivingSeconds += FMath::Min(DeltaSeconds, 0.05f);
	const FWindow* Window = Layer ? nullptr : FindWindow(Scene, Mark.Window);
	const FBox2D Place = Window ? Window->Place : FBox2D(ForceInit);
	// The first frame's geometry is from when it was last open, or none.
	const bool bStill = Place == ArrivingPlace && Mark.Rect == ArrivingMark;
	ArrivingPlace = Place;
	ArrivingMark = Mark.Rect;
	bArriving = ArrivingSeconds < LongestSeconds &&
		!(bStill && (Mark.IsSet() ? AwaitsLayout == 0 : ArrivingSeconds >= NothingSeconds));
	return !bArriving;
}

void FAcGamepadFocus::KeepLayerMark(const FScene& Scene)
{
	const TSharedPtr<SWidget> Root = FindLayerRoot(Scene);
	if (const TSharedPtr<SWidget> Widget = Mark.Widget.Pin(); Widget && Root && AcGamepadStops::IsShownUnder(Widget, *Root))
	{
		ReadRect();
		return;
	}
	const FAcGamepadStopList Stops = GatherLayer(Scene);
	if (Stops.Places.IsEmpty())
	{
		Mark = FMark();
		return;
	}
	int32 Index = 0;
	if (Scene.Menu)
	{
		Index = FMath::Max(Stops.Places.IndexOfByPredicate([&Root](const FArrangedWidget& Place)
		{
			return AcGamepadStops::IsEnabledUnder(Place.Widget, *Root);
		}), 0);
	}
	else if (!IsAskingQuantity(Scene))
	{
		// What can't be undone starts on the safe answer, and so does what the player did not ask for.
		const UAcUiButton* First = Question ? nullptr
			: Scene.bPromptOnCancel || Scene.Prompt->GetConfirmRole() == EAcUiButtonRole::Destructive ? Scene.Prompt->GetCancelButton() : Scene.Prompt->GetConfirmButton();
		const TSharedPtr<SWidget> Button = Question ? Question->Safe : First ? First->GetCachedWidget() : nullptr;
		Index = FMath::Max(Stops.Places.IndexOfByPredicate([&Button](const FArrangedWidget& Place)
		{
			return Button && AcShellGamepad::IsUnder(Place.Widget, *Button);
		}), 0);
	}
	SetMark(Scene, Stops, Index);
}

void FAcGamepadFocus::KeepMark(const FScene& Scene, float DeltaSeconds)
{
	// Only the player's own step or press uses a part.
	TGuardValue<bool> Passing(bPassing, true);
	LeftSeconds = FMath::Max(LeftSeconds - DeltaSeconds, 0.0f);
	const void* const NewLayer = Scene.Menu ? static_cast<const void*>(Scene.Menu.Get())
		: Question ? Question->Id : Scene.Prompt;
	const bool bLeavesQuestion = Layer && !NewLayer && !bInMenu;
	bInMenu = Scene.Menu.IsValid();
	if (NewLayer != Layer)
	{
		if (!Layer)
		{
			Under = Mark;
		}
		Layer = NewLayer;
		Mark = Layer ? FMark() : Under;
		AwaitsLayout = 0;
		if (Layer)
		{
			Arrive();
		}
	}
	if (Layer)
	{
		bLost = false;
		KeepLayerMark(Scene);
		return;
	}
	const bool bOpensAnother = NewWindows.ContainsByPredicate([&Scene](const void* Each)
	{
		const FWindow* const New = FindWindow(Scene, Each);
		return !New || !New->bCameAlong;
	});
	if (const FWindow* Asked = bLeavesQuestion && !bOpensAnother ? FindWindow(Scene, Mark.Window) : nullptr; Asked && Asked->Raise)
	{
		// A vendor asks how many in its own window, which came up over the items the mark goes back to.
		Asked->Raise();
	}
	if (!NewWindows.IsEmpty() && !Carried)
	{
		const int32 Opened = Scene.Windows.FindLastByPredicate([this](const FWindow& Each) { return NewWindows.Contains(Each.Id) && !Each.bCameAlong; });
		if (Opened != INDEX_NONE)
		{
			const FWindow* From = FindSource(Scene, Scene.Windows[Opened]);
			OpenOn(Scene, From ? *From : Scene.Windows[Opened]);
			AwaitsSource = From || Scene.Windows[Opened].Offer.OpensOn.IsNone() ? nullptr : Scene.Windows[Opened].Id;
			NewWindows.Reset();
			if (const TOptional<FAcGamepadWindow::FView>& View = Scene.Windows[Opened].Offer.View; View && View->Start)
			{
				View->Start();
			}
		}
	}
	if (const FWindow* Waiting = AwaitsSource && AwaitsSource == Mark.Window ? FindWindow(Scene, Mark.Window) : nullptr)
	{
		// It may come along a frame after the window that brings it.
		if (const FWindow* From = FindSource(Scene, *Waiting))
		{
			OpenOn(Scene, *From);
			AwaitsSource = nullptr;
		}
	}
	const FWindow* Window = FindWindow(Scene, Mark.Window);
	if (!Window)
	{
		if (Scene.Windows.IsEmpty())
		{
			Mark = FMark();
			return;
		}
		Window = &Scene.Windows.Last();
		OpenOn(Scene, *Window);
	}
	if (Window->Offer.Over.Get() != OverShown)
	{
		// A form came over the window, or went.
		OpenOn(Scene, *Window);
	}
	if (IsOnActions(Scene) && !IsActedRowThere(*Window))
	{
		// Kicked, removed: what is left of the list is there to go on with, not the button that did it.
		LeaveActions();
	}
	if (Mark.IsSet() && FindPaneKey(*Window, Mark.Pane) != Mark.PaneKey)
	{
		// Another pack, container or tab: its own place, once it is filled.
		if (IsOnActions(Scene))
		{
			Mark = *ActionsOf;
			ActionsOf.Reset();
		}
		if (Mark.Pane != INDEX_NONE && !Window->Offer.Panes.IsValidIndex(Mark.Pane))
		{
			// There are fewer now.
			Mark.Pane = Window->Offer.Panes.IsEmpty() ? INDEX_NONE : Window->Offer.StartPane;
		}
		Mark.PaneKey = FindPaneKey(*Window, Mark.Pane);
		bOpening = true;
		OpenSeconds = 0.0f;
		OpeningPane = Mark.Pane != INDEX_NONE || Window->Offer.Panes.IsEmpty() ? Mark.Pane : Window->Offer.StartPane;
	}
	if (bOpening)
	{
		constexpr float AnywhereSeconds = 0.25f;
		constexpr float FillSeconds = 3.0f;
		OpenSeconds += DeltaSeconds;
		if (GoToPane(Scene, *Window, OpeningPane))
		{
			bOpening = false;
		}
		else if (!Mark.IsSet() && OpenSeconds >= AnywhereSeconds)
		{
			GoToPane(Scene, *Window, INDEX_NONE);
		}
		bOpening &= OpenSeconds < FillSeconds;
	}
	if (!Mark.IsSet())
	{
		return;
	}
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	bool bKept = Widget && AcGamepadStops::IsShownUnder(Widget, *Window->Root);
	const int64 ItemId = bKept ? AcGamepadFocusStops::FindStopId(Window, *Widget) : 0;
	if (ArrivesSeconds > 0.0f)
	{
		ArrivesSeconds -= DeltaSeconds;
		if (ItemId == Mark.ItemId)
		{
			ArrivesSeconds = 0.0f;
		}
		else
		{
			const FAcGamepadStopList Stops = Gather(Scene, *Window);
			const int32 Index = Stops.Places.IndexOfByPredicate([this, Window](const FArrangedWidget& Place)
			{
				return AcGamepadFocusStops::FindStopId(Window, *Place.Widget) == Mark.ItemId;
			});
			if (Index != INDEX_NONE)
			{
				SetMark(Scene, Stops, Index);
				ArrivesSeconds = 0.0f;
				return;
			}
			if (ArrivesSeconds > 0.0f && bKept)
			{
				ReadRect();
				return;
			}
			// It went into a stack, or was refused.
			Mark.ItemId = ItemId;
		}
	}
	const bool bSlot = Widget && SAcUiItemSlot::Cast(*Widget);
	if (bKept && Mark.ItemId == 0)
	{
		Mark.ItemId = ItemId;
	}
	bKept &= Mark.ItemId == ItemId && (!bSlot || ItemId != 0 || Carried);
	if (!bKept)
	{
		LostSeconds += DeltaSeconds;
		bLost = !ReplaceMark(Scene, *Window);
		return;
	}
	LostSeconds = 0.0f;
	bLost = false;
	bMarkIsRow = SAcUiListRowButton::Cast(*Widget) != nullptr;
	ReadRect();
	if (!LeaveOffMark(Scene, *Window, DeltaSeconds))
	{
		KeepInSight(Scene, *Window);
	}
}

bool FAcGamepadFocus::LeaveOffMark(const FScene& Scene, const FWindow& Window, float DeltaSeconds)
{
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	const bool bOff = !AcGamepadStops::IsEnabledUnder(Widget, *Window.Root);
	if (!bOff)
	{
		SeenOn = Widget;
	}
	// An item or a row stays the one the player is on, and what was off when it was stepped to says why.
	if (!bOff || SeenOn != Widget || Mark.ItemId != 0 || bMarkIsRow || Mark.bView || Carried || IsPressed() || Window.Offer.bBusy)
	{
		OffSeconds = 0.0f;
		return false;
	}
	// A request the window doesn't tell of turns it off for a moment.
	constexpr float AwhileSeconds = 0.3f;
	OffSeconds += DeltaSeconds;
	if (OffSeconds < AwhileSeconds)
	{
		return false;
	}
	if (!IsOnActions(Scene))
	{
		FAcGamepadStopList Stops = Gather(Scene, Window);
		Stops.Places.RemoveAll([&Widget](const FArrangedWidget& Place) { return Place.Widget == Widget; });
		const FVector2D At = Mark.Rect.GetCenter();
		const int32 Pane = Mark.Pane;
		int32 Index = Pane == INDEX_NONE ? INDEX_NONE : AcGamepadFocusStops::FindNearest(Stops.Places, At,
			[&Window, Pane](const FArrangedWidget& Place) { return AcGamepadFocusStops::FindPane(Window, Place.Widget) == Pane; });
		if (Index == INDEX_NONE)
		{
			Index = AcGamepadFocusStops::FindNearest(Stops.Places, At, [](const FArrangedWidget&) { return true; });
		}
		if (Index == INDEX_NONE)
		{
			return false;
		}
		SetMark(Scene, Stops, Index);
	}
	else
	{
		// The button beside it does something else to them.
		LeaveActions();
	}
	SeenOn.Reset();
	OffSeconds = 0.0f;
	LeftSeconds = FreshSeconds;
	return true;
}

FMargin FAcGamepadFocus::FindMarkRoom(const FScene& Scene, float Reach) const
{
	const FWindow* Window = Layer ? nullptr : FindWindow(Scene, Mark.Window);
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	// Items and rows are laid out to touch, and the mark is seen over their neighbours' edges.
	if (!Window || !Widget || Mark.ItemId != 0 || bMarkIsRow || Mark.bView || Carried)
	{
		return FMargin(Reach);
	}
	return AcGamepadStops::FindRoom(*Window->Root, *FindFrame(Widget.ToSharedRef()), Shown, Reach);
}

void FAcGamepadFocus::KeepInSight(const FScene& Scene, const FWindow& Window)
{
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	if (!Widget || AwaitsLayout > 0)
	{
		return;
	}
	const bool bInSight = AcGamepadStops::IsInView(Widget.ToSharedRef(), Mark.Rect);
	if (bWasInSight && !bInSight && !bScrolled)
	{
		const FAcGamepadStopList Stops = Gather(Scene, Window);
		const int32 Index = Stops.Places.IndexOfByPredicate([&Widget](const FArrangedWidget& Place) { return Place.Widget == Widget; });
		if (Index != INDEX_NONE)
		{
			SetMark(Scene, Stops, Index);
			return;
		}
	}
	bWasInSight = bInSight;
}

void FAcGamepadFocus::TellRow(const FScene& Scene)
{
	if (ActionsOf && !Layer && !IsOnActions(Scene))
	{
		// Another window opened, or the menu's.
		ActionsOf.Reset();
	}
	const TSharedPtr<SWidget> Widget = Layer || bLost ? nullptr : Mark.Widget.Pin();
	const SAcUiListRowButton* Row = Widget ? SAcUiListRowButton::Cast(*Widget) : nullptr;
	const FAcUiPayload Payload = Row && Row->GetRow() ? Row->GetRow()->GetPayload() : FAcUiPayload();
	const bool bTold = Widget == ToldRow.Pin() && Payload.Id == ToldPayload.Id && Payload.Key == ToldPayload.Key &&
		Payload.Aux == ToldPayload.Aux && Payload.Text == ToldPayload.Text;
	const FWindow* Window = Row && !bTold ? FindWindow(Scene, Mark.Window) : nullptr;
	if (!Window || !Row->GetRow())
	{
		return;
	}
	ToldRow = Widget;
	ToldPayload = Payload;
	if (Window->Offer.RowMarked)
	{
		Window->Offer.RowMarked(*Row->GetRow());
	}
}

void FAcGamepadFocus::GoToActions(const FScene& Scene, const TSharedPtr<SWidget>& To)
{
	const FWindow* Window = FindWindow(Scene, Mark.Window);
	if (!Window || !Window->Offer.Actions)
	{
		return;
	}
	// The row is the selected one before anything acts on it.
	ToldRow.Reset();
	TellRow(Scene);
	const FAcGamepadStopList Stops = GatherActions(*Window);
	int32 First = Stops.Places.IsEmpty() ? INDEX_NONE : 0;
	for (int32 Index = 1; Index < Stops.Places.Num(); ++Index)
	{
		First = IsBefore(Stops.Places[Index], Stops.Places[First]) ? Index : First;
	}
	const int32 Asked = To ? Stops.Places.IndexOfByPredicate([&To](const FArrangedWidget& Place) { return AcShellGamepad::IsUnder(Place.Widget, *To); }) : INDEX_NONE;
	First = Asked != INDEX_NONE ? Asked : First;
	if (First != INDEX_NONE)
	{
		ActionsOf = Mark;
		SetMark(Scene, Stops, First);
	}
}

bool FAcGamepadFocus::LeaveActions()
{
	if (!bOn || !ActionsOf || Layer)
	{
		return false;
	}
	Mark = *ActionsOf;
	ActionsOf.Reset();
	AwaitsLayout = 0;
	return true;
}
