#include "AcGamepadFocus.h"

#include "AcGamepad.h"
#include "AcGamepadCursor.h"
#include "AcGamepadFocusStops.h"
#include "AcGamepadStops.h"
#include "AcShellGamepad.h"
#include "AcUiFocusPolicy.h"
#include "Kit/AcOnScreenKeyboard.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiScrollIntoView.h"
#include "Kit/AcUiStepper.h"
#include "Kit/SAcUiItemSlot.h"
#include "Kit/SAcUiListRowButton.h"
#include "Kit/SAcUiPlateButton.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "MattekarGamepadFocus"

/** What one repeat of a held button or direction adds: held on, a hundred arrows are not a hundred steps. */
static int32 FindAmount(int32 Repeats)
{
	return Repeats >= 30 ? 100 : Repeats >= 10 ? 10 : 1;
}

static SSlider* FindSlider(const TSharedPtr<SWidget>& Widget)
{
	static const FName KitSlider(TEXT("SAcUiSlider"));
	return Widget && Widget->GetType() == KitSlider ? static_cast<SSlider*>(Widget.Get()) : nullptr;
}

const FAcGamepadFocus::FWindow* FAcGamepadFocus::FindWindow(const FScene& Scene, const void* Id)
{
	return Scene.Windows.FindByPredicate([Id](const FWindow& Window) { return Window.Id == Id; });
}

const FAcGamepadFocus::FWindow* FAcGamepadFocus::FindMainWindow(const FScene& Scene) const
{
	const FWindow* Window = FindWindow(Scene, Mark.Window);
	for (int32 Index = Scene.Windows.Num() - 1; Index >= 0 && (!Window || !Window->Offer.Main); --Index)
	{
		Window = &Scene.Windows[Index];
	}
	return Window && Window->Offer.Main ? Window : nullptr;
}

bool FAcGamepadFocus::IsAskingQuantity(const FScene& Scene) const
{
	return !Scene.Menu && !Question && Scene.Prompt && Scene.Prompt->IsAskingQuantity() && Scene.Prompt->GetQuantityStepper();
}

void FAcGamepadFocus::Ask(const FAcGamepadQuestion* Asked, bool bHandsFull, float DeltaSeconds)
{
	if (Asked && Question && Question->Id == Asked->Id && Question->Serial == Asked->Serial)
	{
		QuestionSeconds += DeltaSeconds;
		Question = *Asked;
		return;
	}
	Question.Reset();
	if (!Asked || bHandsFull || (bOn && (IsCarrying() || IsPressed())))
	{
		return;
	}
	Question = *Asked;
	QuestionSeconds = 0.0f;
	if (Layer == Question->Id)
	{
		Mark = FMark();
	}
	// A step still held was for what is under it.
	HeldWay = FIntPoint::ZeroValue;
	bWaitsForRest = true;
}

bool FAcGamepadFocus::DeclineQuestion() const
{
	if (!bOn || !Question || bInMenu)
	{
		return false;
	}
	if (!IsQuestionFresh() && Question->Decline)
	{
		Question->Decline();
	}
	return true;
}

void FAcGamepadFocus::Follow(FAcGamepadCursor& Cursor, TConstArrayView<const void*> OpenWindows, bool bTopUsesCursor)
{
	for (const void* Window : OpenWindows)
	{
		if (!KnownWindows.Contains(Window))
		{
			NewWindows.AddUnique(Window);
			CursorChosen.Reset();
			// Not painted yet, so not in the scene either.
			Arrive();
		}
	}
	KnownWindows.Reset();
	KnownWindows.Append(OpenWindows);
	NewWindows.RemoveAll([this](const void* Window) { return !KnownWindows.Contains(Window); });
	if (KnownWindows.IsEmpty())
	{
		CursorChosen.Reset();
	}
	bTopWantsCursor = bTopUsesCursor;
	const bool bNewOn = Cursor.IsOn() && (Question || (!KnownWindows.IsEmpty() && !CursorChosen.Get(bTopWantsCursor)));
	if (bNewOn == bOn)
	{
		return;
	}
	bOn = bNewOn;
	AwaitsSource = nullptr;
	LetGo(Cursor);
	ToldRow.Reset();
	if (ActionsOf)
	{
		Mark = *ActionsOf;
		ActionsOf.Reset();
	}
	// A stick still walking the character steps nothing until it has come to rest.
	bWaitsForRest = bOn;
	Stick.Reset();
	HeldWay = FIntPoint::ZeroValue;
}

void FAcGamepadFocus::ToggleCursor()
{
	if (HasWindows() && !Question)
	{
		CursorChosen = bOn;
		bFromCursor = !bOn;
	}
}

void FAcGamepadFocus::LetGo(FAcGamepadCursor& Cursor)
{
	HoldSeconds.Reset();
	MainSeconds.Reset();
	Motion.Reset();
	bAdding = false;
	PutBack(Cursor);
	if (bPressing)
	{
		bPressing = false;
		Cursor.HoldNoMore();
	}
	Queue.Reset();
	ArrivesSeconds = 0.0f;
}

bool FAcGamepadFocus::Press(const FKey& Key, bool bRepeat)
{
	if (bRepeat)
	{
		return Taken.Contains(Key);
	}
	Taken.Remove(Key);
	// Start stays the System Menu's.
	if (!bOn || !Key.IsGamepadKey() || Key == EKeys::Gamepad_Special_Right)
	{
		return false;
	}
	Taken.Add(Key);
	Queue.Add({Key, true, bArriving ? 0 : Mark.ItemId});
	return true;
}

bool FAcGamepadFocus::Release(const FKey& Key)
{
	if (Taken.Remove(Key) == 0)
	{
		return false;
	}
	if (bOn)
	{
		Queue.Add({Key, false});
	}
	return true;
}

void FAcGamepadFocus::NoteStick(const FKey& Key, float Value)
{
	if (Key == EKeys::Gamepad_LeftX)
	{
		LeftStick.X = Value;
	}
	else if (Key == EKeys::Gamepad_LeftY)
	{
		LeftStick.Y = Value;
	}
}

// ---- The buttons

void FAcGamepadFocus::Tick(FFindScene FindScene, FAcGamepadCursor& Cursor, float StickDeadZone, float DeltaSeconds)
{
	if (!bOn || !FSlateApplication::IsInitialized())
	{
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	if (AcOnScreenKeyboard::IsOpen())
	{
		Queue.Reset();
		HeldWay = FIntPoint::ZeroValue;
		bWaitsForRest = true;
		return;
	}
	if (bTyping)
	{
		// The field keeps what was typed; the keyboard is the game's again.
		bTyping = false;
		Slate.SetAllUserFocusToGameViewport();
	}
	if (Carried && !Slate.IsDragDropping())
	{
		Carried.Reset();
		Cursor.Hold(false);
	}
	FScene Scene = FindScene();
	KeepMark(Scene, DeltaSeconds);
	if (bFromCursor)
	{
		bFromCursor = false;
		if (const FWindow* Window = Layer ? nullptr : FindWindow(Scene, Mark.Window))
		{
			const FAcGamepadStopList Stops = Gather(Scene, *Window);
			const int32 Index = AcGamepadFocusStops::FindNearest(Stops.Places, Cursor.GetPosition(), [](const FArrangedWidget& Place)
			{
				return AcGamepadStops::IsInView(Place.Widget, AcGamepadStops::FindRect(Place.Geometry));
			});
			if (Index != INDEX_NONE)
			{
				bOpening = false;
				SetMark(Scene, Stops, Index);
			}
		}
	}

	if (bArriving && !HasArrived(Scene, DeltaSeconds))
	{
		TellRow(Scene);
		return;
	}
	if (AwaitsLayout == 0)
	{
		// What a press opens takes the next one, once it is there.
		while (!Queue.IsEmpty() && !bArriving)
		{
			const FButton Button = Queue[0];
			Queue.RemoveAt(0);
			Act(Scene, Cursor, Button);
			Scene = FindScene();
			KeepMark(Scene, 0.0f);
		}
		if (bArriving)
		{
			return;
		}
	}
	const FVector2D Push = AcGamepad::ApplyDeadZone(LeftStick, StickDeadZone);
	bWaitsForRest &= !Push.IsZero();
	bool bStickRepeat = false;
	const FIntPoint StickWay = AcShellGamepad::FindDirection(
		Stick.Update(bWaitsForRest || FindMarkedView(Scene) ? FVector2D::ZeroVector : Push, DeltaSeconds, bStickRepeat));
	StepRepeats = bStickRepeat ? Stick.GetRepeats() : 0;
	if (StickWay != FIntPoint::ZeroValue && !bPressing)
	{
		if (HoldSeconds)
		{
			ReleaseAccept(Cursor);
			Scene = FindScene();
			KeepMark(Scene, 0.0f);
		}
		Step(Scene, Cursor, StickWay);
	}
	else if (HeldWay != FIntPoint::ZeroValue && !bPressing && Repeat.Advance(DeltaSeconds))
	{
		StepRepeats = Repeat.GetCount();
		Step(Scene, Cursor, HeldWay);
	}
	StepRepeats = 0;
	if (HoldSeconds && !IsOnPressed())
	{
		HoldSeconds.Reset();
	}
	if (HoldSeconds && !Pressed.bNoClick)
	{
		*HoldSeconds += DeltaSeconds;
		if (*HoldSeconds >= PickUpSeconds)
		{
			HoldSeconds.Reset();
			PickUp(Scene, Cursor);
		}
	}
	// By ones as a step repeats, by more slowly enough to stop where it should.
	constexpr float TensSeconds = 0.15f;
	if (bAdding && AddRepeat.Advance(DeltaSeconds, FindAmount(AddRepeat.GetCount()) > 1 ? TensSeconds : 0.05f))
	{
		const FAcGamepadWindow::FItemPress Press = FindItemPress(Scene);
		bAdding = !Layer && IsOnPressed() && Press.Add;
		if (bAdding)
		{
			Press.Add(FindAmount(AddRepeat.GetCount() - 1));
		}
	}
	if (MainSeconds)
	{
		const FWindow* Window = Layer || Carried ? nullptr : FindMainWindow(Scene);
		// A frame held up is not the player's finger.
		*MainSeconds += FMath::Min(DeltaSeconds, 0.1f);
		if (!Window || !Window->Offer.bMainHeld)
		{
			MainSeconds.Reset();
		}
		else if (*MainSeconds >= MainHoldSeconds)
		{
			MainSeconds.Reset();
			Window->Offer.Main();
		}
	}
	MoveOnView(Scene, Cursor, bWaitsForRest ? FVector2D::ZeroVector : Push, DeltaSeconds);
	TellRow(Scene);
	if (Mark.IsSet() && AwaitsLayout == 0 && !bPressing)
	{
		Cursor.PlaceAt(FindAim());
	}
	const FWindow* Marked = Layer || !bMarkIsRow ? nullptr : FindWindow(Scene, Mark.Window);
	const TSharedPtr<SWidget> Detail = Marked ? Marked->Offer.Detail : nullptr;
	bScrolled = Cursor.Scroll(StickDeadZone, DeltaSeconds,
		Detail ? AcGamepadStops::FindRect(Detail->GetTickSpaceGeometry()).GetCenter() : TOptional<FVector2D>()) && !Detail;
	if (bScrolled && !Layer)
	{
		const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
		const FWindow* Window = FindWindow(Scene, Mark.Window);
		const TSharedPtr<SScrollBox> Scroll = Widget ? AcUiScrollIntoView::FindScrollBox(Widget) : nullptr;
		if (Scroll && Window && !AcGamepadStops::IsInView(Widget.ToSharedRef(), Mark.Rect))
		{
			// Scrolled away: on to what is in sight nearest to it.
			const FAcGamepadStopList Stops = Gather(Scene, *Window);
			const int32 Index = AcGamepadFocusStops::FindNearest(Stops.Places, Mark.Rect.GetCenter(), [&Scroll](const FArrangedWidget& Place)
			{
				return AcUiScrollIntoView::FindScrollBox(Place.Widget) == Scroll &&
					AcGamepadStops::IsInView(Place.Widget, AcGamepadStops::FindRect(Place.Geometry));
			});
			if (Index != INDEX_NONE)
			{
				SetMark(Scene, Stops, Index);
			}
		}
	}
}

bool FAcGamepadFocus::IsStepping(float StickDeadZone) const
{
	return !AcGamepad::ApplyDeadZone(LeftStick, StickDeadZone).IsZero();
}

void FAcGamepadFocus::Act(const FScene& Scene, FAcGamepadCursor& Cursor, const FButton& Button)
{
	const FKey& Key = Button.Key;
	const FIntPoint Way = AcShellGamepad::FindDirection(Key);
	if (!Button.bDown)
	{
		if (Key == EKeys::Gamepad_FaceButton_Bottom)
		{
			ReleaseAccept(Cursor);
		}
		else if (Key == EKeys::Gamepad_FaceButton_Top)
		{
			MainSeconds.Reset();
		}
		else if (Key == EKeys::Gamepad_LeftTrigger || Key == EKeys::Gamepad_RightTrigger)
		{
			Motion.HoldZoom(0);
		}
		else if (Way != FIntPoint::ZeroValue && Way == HeldWay)
		{
			HeldWay = FIntPoint::ZeroValue;
		}
		return;
	}
	bOpening = false;
	AwaitsSource = nullptr;
	if (bPressing)
	{
		return;
	}
	if (UAcUiDropdown::IsAnyListOpen())
	{
		HeldWay = Way;
		Repeat.Start();
		AcShellGamepad::PressInOpenList(FSlateApplication::Get(), Key, false);
		return;
	}
	if (Way != FIntPoint::ZeroValue)
	{
		// A quick player steps on before the button is quite up.
		ReleaseAccept(Cursor);
		HeldWay = Way;
		Repeat.Start();
		Step(Scene, Cursor, Way);
	}
	else if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder)
	{
		StepShoulder(Scene, Key == EKeys::Gamepad_LeftShoulder ? -1 : 1);
	}
	else if (Key == EKeys::Gamepad_LeftTrigger || Key == EKeys::Gamepad_RightTrigger)
	{
		const int32 Side = Key == EKeys::Gamepad_LeftTrigger ? -1 : 1;
		if (FindMarkedView(Scene))
		{
			Motion.HoldZoom(Side);
		}
		else
		{
			StepPane(Scene, Side);
		}
	}
	else if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		PressAccept(Scene, Cursor, Button.SeenId);
	}
	else if (Key == EKeys::Gamepad_RightThumbstick)
	{
		const FWindow* Window = Layer || Carried ? nullptr : FindWindow(Scene, Mark.Window);
		if (Window && Window->Offer.Other)
		{
			Window->Offer.Other();
		}
		else
		{
			bDetail = !bDetail;
		}
	}
	else if (!Layer && !Carried && Key == EKeys::Gamepad_FaceButton_Left && Mark.IsSet() && !bLost && !FindMarkedLine(Scene))
	{
		Remember(Scene);
		Cursor.PlaceAt(FindAim());
		const FAcGamepadWindow::FItemPress Marked = FindItemPress(Scene);
		if (Marked.Options)
		{
			Marked.Options();
		}
		else if (Marked.bNoClick)
		{
			Marked.Act();
		}
		else if (!Marked.bNoMenu && !Marked.bOnlyPress)
		{
			Cursor.Click(EKeys::RightMouseButton);
		}
	}
	else if (!Layer && !Carried && Key == EKeys::Gamepad_FaceButton_Top && !IsOnActions(Scene))
	{
		const FAcGamepadWindow::FItemPress Marked = FindItemPress(Scene);
		const FWindow* Window = FindMainWindow(Scene);
		if (Marked.Main)
		{
			Marked.Main();
		}
		else if (Window && Window->Offer.bMainHeld)
		{
			MainSeconds = 0.0f;
		}
		else if (Window)
		{
			Window->Offer.Main();
		}
	}
}

bool FAcGamepadFocus::StepValue(const FScene& Scene, const FIntPoint& Way)
{
	if (IsAskingQuantity(Scene))
	{
		Scene.Prompt->GetQuantityStepper()->Step((Way.X != 0 ? Way.X : -Way.Y * 10) * FindAmount(StepRepeats));
		return true;
	}
	if (const FAcGamepadWindow::FLine* Line = Way.X != 0 ? FindMarkedLine(Scene) : nullptr; Line && Line->Step)
	{
		Line->Step(Way.X * FindAmount(StepRepeats));
		return true;
	}
	SSlider* Slider = Way.X != 0 ? FindSlider(Mark.Widget.Pin()) : nullptr;
	if (!Slider)
	{
		return false;
	}
	Slider->SetRequiresControllerLock(false);
	Slider->OnNavigation(Slider->GetTickSpaceGeometry(), FNavigationEvent(FModifierKeysState(),
		FSlateApplication::CursorUserIndex, Way.X > 0 ? EUINavigation::Right : EUINavigation::Left, ENavigationGenesis::Controller));
	return true;
}

void FAcGamepadFocus::Step(const FScene& Scene, FAcGamepadCursor& Cursor, const FIntPoint& Way)
{
	ON_SCOPE_EXIT { TellStepped(Scene); };
	bOpening = false;
	AwaitsSource = nullptr;
	LeftSeconds = 0.0f;
	if (UAcUiDropdown::IsAnyListOpen())
	{
		UAcUiDropdown::MoveInOpenList(Way.Y);
		return;
	}
	if (StepValue(Scene, Way) || StepOnView(Scene, Way))
	{
		return;
	}
	const TSharedPtr<SWidget> Held = Mark.Widget.Pin();
	const auto FindFrom = [this, &Held](const FAcGamepadStopList& Stops)
	{
		const FArrangedWidget* Place = Stops.Places.FindByPredicate(
			[&Held](const FArrangedWidget& Each) { return Each.Widget == Held; });
		return Place ? AcGamepadStops::FindRect(Place->Geometry) : Mark.Rect;
	};
	if (Layer)
	{
		const FAcGamepadStopList Stops = GatherLayer(Scene);
		const FArrangedWidget* To = Mark.IsSet()
			? AcGamepadStops::FindBeside(Stops.Places, FindFrom(Stops), Held, Way) : nullptr;
		if (!To && Scene.Menu && Way.Y != 0 && Stops.Places.Num() > 1 && StepRepeats == 0)
		{
			// Round from one end of the menu to the other.
			To = Way.Y > 0 ? &Stops.Places[0] : &Stops.Places.Last();
		}
		if (To)
		{
			SetMark(Scene, Stops, static_cast<int32>(To - Stops.Places.GetData()));
		}
		return;
	}
	const FWindow* Window = FindWindow(Scene, Mark.Window);
	if (!Window)
	{
		return;
	}
	if (!Mark.IsSet())
	{
		GoToPane(Scene, *Window, INDEX_NONE);
		return;
	}
	const FAcGamepadStopList Own = Gather(Scene, *Window);
	const FBox2D From = FindFrom(Own);
	double OwnCost = 0.0;
	const FArrangedWidget* OwnTo = AcGamepadStops::FindBeside(Own.Places, From, Held, Way, &OwnCost);
	if (StepRepeats > 0 && Mark.Pane != INDEX_NONE && (!OwnTo || AcGamepadFocusStops::FindPane(*Window, OwnTo->Widget) != Mark.Pane))
	{
		// Held on, it stops at the end of the list: only a new press leaves it.
		return;
	}
	const auto GoOn = [this, &Scene](const FAcGamepadStopList& Stops, const FArrangedWidget& To)
	{
		if (Stops.Window->Id != Mark.Window && Stops.Window->Raise)
		{
			Stops.Window->Raise();
		}
		SetMark(Scene, Stops, static_cast<int32>(&To - Stops.Places.GetData()));
	};
	if (IsOnActions(Scene))
	{
		// Only the cancel button leaves them.
		if (OwnTo)
		{
			GoOn(Own, *OwnTo);
		}
		return;
	}
	// Straight on in the window, then into the pane beside this one, before the window beside this one.
	if (OwnTo && (OwnCost < AcGamepadStops::AsideCost ||
		(Way.X != 0 && AcGamepadFocusStops::FindPane(*Window, OwnTo->Widget) != INDEX_NONE && AcGamepadFocusStops::FindPane(*Window, OwnTo->Widget) != Mark.Pane)))
	{
		GoOn(Own, *OwnTo);
		return;
	}
	FAcGamepadStopList Best;
	int32 BestIndex = INDEX_NONE;
	double BestCost = 0.0;
	for (const FWindow& Other : Scene.Windows)
	{
		if (Other.Id == Window->Id)
		{
			continue;
		}
		FAcGamepadStopList Stops = Gather(Scene, Other);
		double Cost = 0.0;
		const FArrangedWidget* To = AcGamepadStops::FindBeside(Stops.Places, From, nullptr, Way, &Cost);
		if (To && (BestIndex == INDEX_NONE || Cost < BestCost))
		{
			BestIndex = static_cast<int32>(To - Stops.Places.GetData());
			BestCost = Cost;
			Best = MoveTemp(Stops);
		}
	}
	if (BestIndex != INDEX_NONE && (!OwnTo || BestCost < AcGamepadStops::AsideCost))
	{
		GoOn(Best, Best.Places[BestIndex]);
	}
	else if (OwnTo)
	{
		GoOn(Own, *OwnTo);
	}
}

void FAcGamepadFocus::TellStepped(const FScene& Scene)
{
	if (Layer)
	{
		return;
	}
	// The player went to it, so what else was pressed is for it.
	for (FButton& Button : Queue)
	{
		Button.SeenId = Mark.ItemId;
	}
	for (const FWindow& Window : Scene.Windows)
	{
		if (Window.Offer.Stepped)
		{
			Window.Offer.Stepped();
		}
	}
}

void FAcGamepadFocus::StepPane(const FScene& Scene, int32 Way)
{
	if (IsAskingQuantity(Scene))
	{
		UAcUiStepper& Stepper = *Scene.Prompt->GetQuantityStepper();
		Stepper.Step((Way < 0 ? Stepper.GetMinimum() : Stepper.GetMaximum()) - Stepper.GetValue());
		return;
	}
	if (Layer || IsOnActions(Scene))
	{
		return;
	}
	ON_SCOPE_EXIT { TellStepped(Scene); };
	struct FStop
	{
		const FWindow* Window = nullptr;
		int32 Pane = INDEX_NONE;
	};
	TArray<const FWindow*> Windows;
	for (const FWindow& Window : Scene.Windows)
	{
		Windows.Add(&Window);
	}
	Windows.StableSort([](const FWindow& A, const FWindow& B)
	{
		return AcGamepadStops::FindRect(A.Root->GetTickSpaceGeometry()).Min.X <
			AcGamepadStops::FindRect(B.Root->GetTickSpaceGeometry()).Min.X;
	});
	TArray<FStop> All;
	int32 At = INDEX_NONE;
	for (const FWindow* Window : Windows)
	{
		const int32 Panes = Window->Offer.bShouldersTakePanes ? 0 : Window->Offer.Panes.Num();
		if (Panes == 0)
		{
			All.Add({Window, INDEX_NONE});
		}
		for (int32 Pane = 0; Pane < Panes; ++Pane)
		{
			All.Add({Window, Pane});
		}
		if (Window->Id == Mark.Window)
		{
			// From a toolbar or a footer, on from the pane the window opens on.
			const int32 Pane = Mark.Pane != INDEX_NONE ? Mark.Pane : Window->Offer.StartPane;
			At = All.Num() - FMath::Max(Panes, 1) + (Panes == 0 ? 0 : Pane);
		}
	}
	const auto GoTo = [this, &Scene, FromWindow = Mark.Window](const FWindow& Window, int32 Pane)
	{
		const bool bOutside = Window.Offer.Panes.IsValidIndex(Pane) && Window.Offer.Panes[Pane].Enter;
		TGuardValue<bool> Passing(bPassing, true);
		if (bOutside)
		{
			Window.Offer.Panes[Pane].Enter();
		}
		else if (!GoToPane(Scene, Window, Pane))
		{
			return false;
		}
		if (Window.Id != FromWindow && Window.Raise)
		{
			Window.Raise();
		}
		return true;
	};
	const FWindow* Entered = nullptr;
	for (int32 Tried = 1; At != INDEX_NONE && Tried < All.Num(); ++Tried)
	{
		const FStop& To = All[(At + Way * Tried + All.Num() * Tried) % All.Num()];
		if (To.Window->Id != Mark.Window && To.Window != Entered)
		{
			// Another window is entered where it opens: from a vendor's goods to the items, not to what is worn.
			Entered = To.Window;
			if (!Entered->Offer.Panes.IsEmpty() && GoTo(*Entered, Entered->Offer.StartPane))
			{
				return;
			}
		}
		if (GoTo(*To.Window, To.Pane))
		{
			return;
		}
	}
}

void FAcGamepadFocus::StepShoulder(const FScene& Scene, int32 Way)
{
	if (IsAskingQuantity(Scene))
	{
		Scene.Prompt->GetQuantityStepper()->Step(Way * 10);
		return;
	}
	const FWindow* Window = Layer ? nullptr : FindWindow(Scene, Mark.Window);
	if (const FAcGamepadWindow::FLine* Line = FindMarkedLine(Scene); Line && Line->Step)
	{
		Line->Step(Way * 10);
	}
	else if (Window && Window->Offer.bShouldersTakePanes)
	{
		StepPart(*Window, Way);
	}
	else if (Window && Window->Offer.Shoulder)
	{
		Window->Offer.Shoulder(Way);
	}
	else if (Window && Window->StepTab)
	{
		Window->StepTab(Way);
	}
}

FAcGamepadWindow::FItemPress FAcGamepadFocus::FindItemPress(const FScene& Scene) const
{
	FAcGamepadWindow::FItemPress Press;
	Press.Label = LOCTEXT("Use", "Use");
	const TSharedPtr<SWidget> Widget = bLost ? nullptr : Mark.Widget.Pin();
	const FWindow* Window = Widget ? FindWindow(Scene, Mark.Window) : nullptr;
	if (!Window)
	{
		return Press;
	}
	if (const SAcUiItemSlot* Slot = SAcUiItemSlot::Cast(*Widget))
	{
		return Slot->GetOwner() && Window->Offer.ItemPress ? Window->Offer.ItemPress(*Slot->GetOwner()) : Press;
	}
	const SAcUiListRowButton* Row = SAcUiListRowButton::Cast(*Widget);
	return Row && Row->GetRow() && Window->Offer.RowPress ? Window->Offer.RowPress(*Row->GetRow()) : Press;
}

void FAcGamepadFocus::PressAccept(const FScene& Scene, FAcGamepadCursor& Cursor, int64 SeenId)
{
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	if (bLost)
	{
		return;
	}
	if (Carried)
	{
		PutDown(Cursor);
		return;
	}
	if ((IsQuestionFresh() && !Scene.Menu) || (LeftSeconds > 0.0f && !Layer))
	{
		return;
	}
	if (IsAskingQuantity(Scene))
	{
		Scene.Prompt->Confirm();
		return;
	}
	if (!Mark.IsSet() || !Widget || FindSlider(Widget) || IsMarkOff(Scene))
	{
		return;
	}
	ArrivesSeconds = 0.0f;
	if (const FAcGamepadWindow::FView* View = FindMarkedView(Scene))
	{
		if (!View->PressLabel.IsEmpty())
		{
			// Where the press takes the picture is not moved on from.
			Motion.Reset();
			Cursor.PlaceAt(FindAim());
			Cursor.Click(EKeys::LeftMouseButton);
			Motion.StayOn(View->Place);
		}
		return;
	}
	Remember(Scene);
	if (const FAcGamepadWindow::FLine* Line = FindMarkedLine(Scene))
	{
		Line->Press();
		return;
	}
	PressedId = Mark.ItemId;
	PressedWindow = Mark.Window;
	Pressed = Layer ? FAcGamepadWindow::FItemPress() : FindItemPress(Scene);
	if (Pressed.bOnlyIfSeen && SeenId != Mark.ItemId)
	{
		// It was meant for the item that was here when the button went down.
		return;
	}
	if (Pressed.bToActions)
	{
		GoToActions(Scene, Pressed.FirstAction);
		return;
	}
	Cursor.PlaceAt(FindAim());
	const SAcUiListRowButton* Row = SAcUiListRowButton::Cast(*Widget);
	if (SAcUiItemSlot::Cast(*Widget))
	{
		HoldSeconds = 0.0f;
	}
	else if (Pressed.Add)
	{
		Cursor.Click(EKeys::LeftMouseButton);
		Pressed.Add(1);
		bAdding = true;
		AddRepeat.Start();
	}
	else if (Row && Pressed.Act)
	{
		if (!Pressed.bNoClick)
		{
			Cursor.Click(EKeys::LeftMouseButton);
		}
		Pressed.Act();
	}
	else if (Row && Row->GetRow() && Row->GetRow()->TakesDoubleClick())
	{
		Cursor.DoubleClick();
	}
	else if (AcUiFocusPolicy::IsTextEntryWidget(*Widget))
	{
		Cursor.Click(EKeys::LeftMouseButton);
		const TSharedPtr<SWidget> Field = FSlateApplication::Get().GetUserFocusedWidget(0);
		if (Field && AcUiFocusPolicy::IsTextEntryWidget(*Field))
		{
			bTyping = true;
			AcOnScreenKeyboard::Open(Field.ToSharedRef(), Scene.Viewport);
		}
	}
	else
	{
		bPressing = true;
		Cursor.Hold(true);
	}
}

void FAcGamepadFocus::ReleaseAccept(FAcGamepadCursor& Cursor)
{
	bAdding = false;
	if (HoldSeconds)
	{
		HoldSeconds.Reset();
		if (!IsOnPressed())
		{
			return;
		}
		if (!Pressed.bNoClick && (Pressed.bClick || Pressed.Act))
		{
			Cursor.Click(EKeys::LeftMouseButton);
		}
		else if (!Pressed.bNoClick)
		{
			Cursor.DoubleClick();
		}
		if (Pressed.Act)
		{
			Pressed.Act();
		}
	}
	else if (bPressing)
	{
		bPressing = false;
		Cursor.Hold(false);
	}
}

FVector2D FAcGamepadFocus::FindAim() const
{
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	const SAcUiItemSlot* Slot = Carried && Widget ? SAcUiItemSlot::Cast(*Widget) : nullptr;
	if (!Slot || Slot->GetPaint().bEmpty)
	{
		return Mark.Rect.GetCenter();
	}
	return FVector2D(FMath::Lerp(Mark.Rect.Min.X, Mark.Rect.Max.X, bAimAfter ? 0.75 : 0.25), Mark.Rect.GetCenter().Y);
}

bool FAcGamepadFocus::PickUp(const FScene& Scene, FAcGamepadCursor& Cursor)
{
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	if (!Widget || Mark.ItemId == 0)
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	Cursor.PlaceAt(Mark.Rect.GetCenter());
	Cursor.Hold(true);
	Cursor.PlaceAt(Mark.Rect.GetCenter() + FVector2D(Slate.GetDragTriggerDistance() + 2.0, 0.0));
	if (!Slate.IsDragDropping())
	{
		Cursor.HoldNoMore();
		return false;
	}
	Carried = Mark;
	bAimAfter = false;
	return true;
}

void FAcGamepadFocus::PutDown(FAcGamepadCursor& Cursor)
{
	if (Mark.Widget == Carried->Widget)
	{
		PutBack(Cursor);
		return;
	}
	const int64 ItemId = Carried->ItemId;
	Cursor.PlaceAt(FindAim());
	Cursor.Hold(false);
	Carried.Reset();
	constexpr float ArriveSeconds = 1.5f;
	Mark.ItemId = ItemId;
	ArrivesSeconds = ArriveSeconds;
}

void FAcGamepadFocus::PutBack(FAcGamepadCursor& Cursor)
{
	if (!Carried)
	{
		return;
	}
	FSlateApplication::Get().CancelDragDrop();
	Cursor.HoldNoMore();
	Mark = *Carried;
	Carried.Reset();
	AwaitsLayout = 0;
}

// ---- What is shown of it

TOptional<FBox2D> FAcGamepadFocus::GetMark() const
{
	return bOn && !bArriving && Mark.IsSet() && Shown.bIsValid ? TOptional<FBox2D>(Shown) : TOptional<FBox2D>();
}

TOptional<FBox2D> FAcGamepadFocus::GetCarriedFrom(const FScene& Scene) const
{
	const FWindow* Window = Carried ? FindWindow(Scene, Carried->Window) : nullptr;
	const TSharedPtr<SWidget> Widget = Window ? Carried->Widget.Pin() : nullptr;
	if (!Widget || AcGamepadFocusStops::FindStopId(Window, *Widget) != Carried->ItemId || !AcGamepadStops::IsShownUnder(Widget, *Window->Root))
	{
		return {};
	}
	const FBox2D Rect = AcGamepadStops::FindRect(Widget->GetTickSpaceGeometry());
	return AcGamepadStops::IsInView(Widget.ToSharedRef(), Rect) ? TOptional<FBox2D>(Rect) : TOptional<FBox2D>();
}

#undef LOCTEXT_NAMESPACE
