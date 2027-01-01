// The gamepad's layer over the shells (#9506): AcShellGamepad.h.

#include "AcShellGamepad.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcGamepadControls.h"
#include "AcGamepadStops.h"
#include "AcUiFocusPolicy.h"
#include "AcUiZBands.h"
#include "Kit/AcOnScreenKeyboard.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiScrollIntoView.h"
#include "Kit/SAcGamepadHintBar.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/UserWidget.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SViewport.h"

static TArray<IAcGamepadShell*> GGamepadShells;
static bool bGPadLeads = false;
/** MayFocus: bGPadLeads, but true from the pad's first press and false from the mouse's or keyboard's, before the next Tick. */
static bool bGPadMayFocus = false;
static FSimpleMulticastDelegate GLeadingChanged;
static FVector2D GFigureStick{FVector2D::ZeroVector};
/** The layer that keeps the two above: with several play sessions in one editor, the one played. */
static const FAcShellGamepad* GActiveLayer = nullptr;

/** A stick silent this long is at rest: a pad pulled out mid-push says nothing more. */
static constexpr float StickSilenceSeconds = 0.25f;

static void SetPadLeads(bool bLeads)
{
	bGPadMayFocus = bLeads;
	if (bGPadLeads != bLeads)
	{
		bGPadLeads = bLeads;
		GLeadingChanged.Broadcast();
		// Its mark depends on it (ShowsFocus).
		const TSharedPtr<SWidget> Focused = FSlateApplication::IsInitialized()
			? FSlateApplication::Get().GetKeyboardFocusedWidget() : nullptr;
		if (Focused)
		{
			Focused->Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
}

void AcShellGamepad::Register(IAcGamepadShell& Shell)
{
	Unregister(Shell);
	GGamepadShells.Add(&Shell);
}

void AcShellGamepad::Unregister(IAcGamepadShell& Shell)
{
	GGamepadShells.Remove(&Shell);
}

bool AcShellGamepad::IsLeading()
{
	return bGPadLeads && AcGamepad::IsEnabled();
}

bool AcShellGamepad::MayFocus()
{
	return bGPadMayFocus && AcGamepad::IsEnabled();
}

bool AcShellGamepad::ShowsFocus(const SWidget& Widget)
{
	const TOptional<EFocusCause> Focus = Widget.HasAnyUserFocus();
	return Focus && (IsLeading() || *Focus == EFocusCause::Navigation);
}

FText AcShellGamepad::ForDevice(const FText& Mouse, const FText& Pad)
{
	return IsLeading() ? Pad : Mouse;
}

void AcShellGamepad::FollowDevice(UObject& Listener, TFunction<void()> Changed)
{
	GLeadingChanged.RemoveAll(&Listener);
	GLeadingChanged.AddWeakLambda(&Listener, MoveTemp(Changed));
}

FVector2D AcShellGamepad::GetFigureStick()
{
	return IsLeading() ? GFigureStick : FVector2D::ZeroVector;
}

bool AcShellGamepad::IsPadKey(const FKey& Key)
{
	return Key.IsGamepadKey() && AcGamepad::IsEnabled();
}

FIntPoint AcShellGamepad::FindDirection(const FKey& Key)
{
	return Key == EKeys::Gamepad_DPad_Left ? FIntPoint(-1, 0) : Key == EKeys::Gamepad_DPad_Right ? FIntPoint(1, 0)
		: Key == EKeys::Gamepad_DPad_Up ? FIntPoint(0, -1) : Key == EKeys::Gamepad_DPad_Down ? FIntPoint(0, 1)
		: FIntPoint::ZeroValue;
}

bool AcShellGamepad::IsUnder(const TSharedPtr<SWidget>& Widget, const SWidget& Root)
{
	for (TSharedPtr<SWidget> Each = Widget; Each; Each = Each->GetParentWidget())
	{
		if (Each.Get() == &Root)
		{
			return true;
		}
	}
	return false;
}

TSharedPtr<SWidget> AcShellGamepad::FindBeside(SWidget& Root, const TSharedRef<SWidget>& Held, const FIntPoint& Direction)
{
	static const FName ScrollBoxType(TEXT("SScrollBox"));
	static const FName UserWidgetType(TEXT("SObjectWidget"));
	TArray<FArrangedWidget> Controls;
	// Held stays among them while it is off, a request in flight.
	AcGamepadStops::Gather(Root, [](const SWidget& Widget)
	{
		return Widget.SupportsKeyboardFocus() && Widget.GetType() != ScrollBoxType && Widget.GetType() != UserWidgetType;
	}, [](const SWidget&) { return true; }, &*Held, Controls);
	const FArrangedWidget* const HeldPlace = Controls.FindByPredicate(
		[&Held](const FArrangedWidget& Each) { return Each.Widget == Held; });
	const FArrangedWidget* const Beside = HeldPlace
		? AcGamepadStops::FindBeside(Controls, AcGamepadStops::FindRect(HeldPlace->Geometry), Held, Direction) : nullptr;
	return Beside ? Beside->Widget.ToSharedPtr() : nullptr;
}

TSharedPtr<SWidget> AcShellGamepad::FindRound(SWidget& Root, const TSharedRef<SWidget>& Held, int32 Way)
{
	/** Buttons of one column share their left edge, give or take the rounding. */
	static constexpr double Aligned = 3.0;
	if (Way == 0 || AcUiScrollIntoView::FindScrollBox(Held))
	{
		return nullptr;
	}
	const double Left = Held->GetTickSpaceGeometry().GetAbsolutePosition().X;
	TSharedRef<SWidget> Last = Held;
	/** More than this is no short column. */
	static constexpr int32 MostSteps = 12;
	for (int32 Step = 0; Step < MostSteps; ++Step)
	{
		const TSharedPtr<SWidget> Next = FindBeside(Root, Last, FIntPoint(0, -Way));
		if (!Next || Next->GetType() != Held->GetType() || AcUiScrollIntoView::FindScrollBox(Next.ToSharedRef()) ||
			FMath::Abs(Next->GetTickSpaceGeometry().GetAbsolutePosition().X - Left) > Aligned)
		{
			break;
		}
		Last = Next.ToSharedRef();
	}
	return Last == Held ? nullptr : Last.ToSharedPtr();
}

int32 AcShellGamepad::StepInColumn(int32 Current, int32 Count, int32 Way, bool bRepeat)
{
	const int32 Next = Current + Way;
	return Next >= 0 && Next < Count ? Next : bRepeat || Count <= 0 ? Current : (Next + Count) % Count;
}

void AcShellGamepad::PressInOpenList(FSlateApplication& Slate, const FKey& Key, bool bRepeat)
{
	// Its list takes Enter, not a pad's A, and B only shuts it.
	if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		const TSharedPtr<SWidget> Focused = Slate.GetKeyboardFocusedWidget();
		if (Focused && !bRepeat)
		{
			Focused->OnKeyDown(Focused->GetCachedGeometry(),
				FKeyEvent(EKeys::Enter, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0));
		}
	}
	else if (Key == EKeys::Gamepad_FaceButton_Right)
	{
		Slate.DismissAllMenus();
	}
	else if (const int32 Rows = FindDirection(Key).Y; Rows != 0)
	{
		UAcUiDropdown::MoveInOpenList(Rows, !bRepeat);
	}
}

void AcShellGamepad::FocusWidget(const TSharedRef<SWidget>& Widget)
{
	FSlateApplication& Slate = FSlateApplication::Get();
	Slate.SetUserFocus(Slate.GetUserIndexForKeyboard(), Widget, EFocusCause::Navigation);
	if (const TSharedPtr<SScrollBox> Scroll = AcUiScrollIntoView::FindScrollBox(Widget))
	{
		AcUiScrollIntoView::BringIntoView(*Scroll, Widget);
		AcUiScrollIntoView::ClampToEnd(*Scroll);
	}
}

FKey FAcStickDirection::Update(const FVector2D& Stick, float DeltaSeconds, bool& bOutRepeat)
{
	static constexpr double Engage = 0.55;
	static constexpr double Release = 0.4;
	bOutRepeat = false;
	/** A thumb's push is never quite straight: the way held stays until the stick is well past the diagonal, and the first
	 *  push is up or down unless it is clearly sideways, as nearly every list here runs down. */
	static constexpr double LeaveHeld = 1.5;
	static constexpr double FirstAcross = 1.2;
	const FVector2D Size = Stick.GetAbs();
	const bool bHeldAcross = Held == EKeys::Gamepad_DPad_Left || Held == EKeys::Gamepad_DPad_Right;
	const bool bAcross = !Held.IsValid() ? Size.X > Size.Y * FirstAcross : bHeldAcross ? Size.X * LeaveHeld > Size.Y
		: Size.X > Size.Y * LeaveHeld;
	const double Push = bAcross ? Stick.X : Stick.Y;
	const FKey Way = bAcross ? (Push > 0.0 ? EKeys::Gamepad_DPad_Right : EKeys::Gamepad_DPad_Left)
		: (Push > 0.0 ? EKeys::Gamepad_DPad_Up : EKeys::Gamepad_DPad_Down);
	if (FMath::Abs(Push) < (Held.IsValid() ? Release : Engage))
	{
		Held = FKey();
		return FKey();
	}
	if (Way != Held)
	{
		// Rolling round to another way takes a push as firm as the first.
		if (FMath::Abs(Push) < Engage)
		{
			return FKey();
		}
		Held = Way;
		Repeat.Start();
		return Way;
	}
	bOutRepeat = Repeat.Advance(DeltaSeconds);
	return bOutRepeat ? Way : FKey();
}

FVector2D FAcStickAxis::Update(const FVector2D& Stick)
{
	static constexpr double LeaveHeld = 1.5;
	static constexpr double FirstClear = 1.2;
	const FVector2D Size = Stick.GetAbs();
	if (Stick.IsNearlyZero())
	{
		Held = EHeld::None;
	}
	else if (Size.X > Size.Y * (Held == EHeld::None ? FirstClear : LeaveHeld))
	{
		Held = EHeld::Across;
	}
	else if (Size.Y > Size.X * (Held == EHeld::None ? FirstClear : LeaveHeld))
	{
		Held = EHeld::Upright;
	}
	return FVector2D(Held == EHeld::Across ? Stick.X : 0.0, Held == EHeld::Upright ? Stick.Y : 0.0);
}

FAcShellGamepad::FAcShellGamepad(UMattekarSettingsSubsystem* InOwner)
	: Owner(InOwner)
{
}

FAcShellGamepad::~FAcShellGamepad()
{
	if (GActiveLayer == this)
	{
		GActiveLayer = nullptr;
		SetPadLeads(false);
		GFigureStick = FVector2D::ZeroVector;
		AcOnScreenKeyboard::Close();
		AcGamepadControls::Close();
	}
	if (HintBar)
	{
		HintBar->Remove();
	}
}

static UAcBridgeInput* FindShellInput(const UMattekarSettingsSubsystem* Owner)
{
	const UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetInputSource() : nullptr;
}

EAcInputDevice FAcShellGamepad::GetDevice() const
{
	const UAcBridgeInput* Input = FindShellInput(Owner.Get());
	return Input ? Input->GetLastInputDevice() : EAcInputDevice::MouseKeyboard;
}

float FAcShellGamepad::GetStickDeadZone() const
{
	const UAcBridgeInput* Input = FindShellInput(Owner.Get());
	return Input ? Input->GetGamepadSettings().StickDeadZone : FAcGamepadSettings::DefaultStickDeadZone;
}

bool FAcShellGamepad::MayTakeFocus() const
{
	return Owner.IsValid() && AcUiFocusPolicy::IsFocusInGameOrNowhere(*Owner);
}

bool FAcShellGamepad::HoldsKeyboard(FSlateApplication& Slate) const
{
	const UGameInstance* Game = Owner.IsValid() ? Owner->GetGameInstance() : nullptr;
	const UGameViewportClient* Viewport = Game ? Game->GetGameViewportClient() : nullptr;
	const TSharedPtr<SViewport> Root = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
	return Root && AcShellGamepad::IsUnder(Slate.GetKeyboardFocusedWidget(), *Root);
}

IAcGamepadShell* FAcShellGamepad::FindShell() const
{
	const UGameInstance* Game = Owner.IsValid() ? Owner->GetGameInstance() : nullptr;
	IAcGamepadShell* Found = nullptr;
	for (int32 Index = GGamepadShells.Num() - 1; Index >= 0; --Index)
	{
		IAcGamepadShell* Shell = GGamepadShells[Index];
		const UUserWidget& Widget = Shell->GetShellWidget();
		if ((Game && Widget.GetGameInstance() != Game) || !Widget.GetCachedWidget() || !Widget.IsVisible())
		{
			continue;
		}
		if (Shell->IsOverOtherShells())
		{
			return Shell;
		}
		Found = Found ? Found : Shell;
	}
	return Found;
}

void FAcShellGamepad::NoteFocusChanging(EFocusCause Cause)
{
	bFocusFromPointer = Cause == EFocusCause::Mouse;
}

bool FAcShellGamepad::FocusLast(FSlateApplication& Slate, const SWidget& Root, int32 Page)
{
	while (!LastFocuses.IsEmpty())
	{
		const FLastFocus Popped = LastFocuses.Pop();
		const TSharedPtr<SWidget> Last = Popped.Page == Page ? Popped.Widget.Pin() : nullptr;
		if (Last && AcGamepadStops::IsShownUnder(Last, Root) && AcGamepadStops::IsEnabledUnder(Last, Root))
		{
			Slate.SetUserFocus(Slate.GetUserIndexForKeyboard(), Last, EFocusCause::Navigation);
			if (Slate.GetKeyboardFocusedWidget() == Last)
			{
				return true;
			}
		}
	}
	return false;
}

bool FAcShellGamepad::RevealFocus(FSlateApplication& Slate, IAcGamepadShell& Shell)
{
	const TSharedPtr<SWidget> Focused = Slate.GetKeyboardFocusedWidget();
	const TSharedPtr<SWidget> Root = Shell.GetShellWidget().GetCachedWidget();
	if (!Root || !MayTakeFocus())
	{
		return false;
	}
	// The shell itself holding the keyboard shows nowhere.
	if (Focused != Root && AcShellGamepad::IsUnder(Focused, *Root) && AcGamepadStops::IsShownUnder(Focused, *Root))
	{
		if (!bFocusFromPointer || AcUiFocusPolicy::IsTextEntryWidget(*Focused))
		{
			return false;
		}
		Shell.NotePadTakesOver();
		// Slate leaves a control that already has the focus alone, whatever the new cause.
		const uint32 User = Slate.GetUserIndexForKeyboard();
		Slate.ClearUserFocus(User, EFocusCause::SetDirectly);
		Slate.SetUserFocus(User, Focused, EFocusCause::Navigation);
		return true;
	}
	if (!FocusLast(Slate, *Root, Shell.GetGamepadPage()))
	{
		Shell.RestoreGamepadFocus();
	}
	return Slate.GetKeyboardFocusedWidget() != Focused;
}

void FAcShellGamepad::RememberFocus(const TSharedRef<SWidget>& Widget, int32 Page)
{
	static constexpr int32 KeptFocuses = 6;
	if (!LastFocuses.IsEmpty() && LastFocuses.Last().Widget == Widget && LastFocuses.Last().Page == Page)
	{
		return;
	}
	LastFocuses.RemoveAll([&Widget](const FLastFocus& Each) { return !Each.Widget.IsValid() || Each.Widget == Widget; });
	LastFocuses.Add({Widget, Page});
	if (LastFocuses.Num() > KeptFocuses)
	{
		LastFocuses.RemoveAt(0);
	}
}

void FAcShellGamepad::RememberClicked(const FWidgetPath& Path)
{
	IAcGamepadShell* const Shell = FindShell();
	const TSharedPtr<SWidget> Root = Shell ? Shell->GetShellWidget().GetCachedWidget() : nullptr;
	if (!Root)
	{
		return;
	}
	// Asked as the pad would: to the mouse the control does not take the focus.
	const TGuardValue<bool> AsPad(bGPadMayFocus, true);
	for (int32 Index = Path.Widgets.Num() - 1; Index >= 0; --Index)
	{
		const TSharedRef<SWidget> Widget = Path.Widgets[Index].Widget;
		if (Widget == Root)
		{
			return;
		}
		if (Widget->SupportsKeyboardFocus() && AcShellGamepad::IsUnder(Widget, *Root))
		{
			RememberFocus(Widget, Shell->GetGamepadPage());
			return;
		}
	}
}

void FAcShellGamepad::KeepFocus(FSlateApplication& Slate, IAcGamepadShell& Shell, float DeltaSeconds)
{
	/** A control off for a moment (a request in flight) keeps the focus it will want back. */
	static constexpr float DisabledSeconds = 0.6f;
	const TSharedPtr<SWidget> Root = Shell.GetShellWidget().GetCachedWidget();
	if (!Root || Slate.AnyMenusVisible() || Slate.IsDragDropping() || RevealFocus(Slate, Shell))
	{
		SecondsDisabled = 0.0f;
		return;
	}
	const TSharedPtr<SWidget> Focused = Slate.GetKeyboardFocusedWidget();
	if (Focused == Root || !AcShellGamepad::IsUnder(Focused, *Root))
	{
		return;
	}
	if (AcGamepadStops::IsEnabledUnder(Focused, *Root))
	{
		SecondsDisabled = 0.0f;
		RememberFocus(Focused.ToSharedRef(), Shell.GetGamepadPage());
		return;
	}
	SecondsDisabled += DeltaSeconds;
	if (SecondsDisabled > DisabledSeconds && MayTakeFocus())
	{
		SecondsDisabled = 0.0f;
		if (!FocusLast(Slate, *Root, Shell.GetGamepadPage()))
		{
			Slate.ClearUserFocus(Slate.GetUserIndexForKeyboard(), EFocusCause::SetDirectly);
			Shell.RestoreGamepadFocus();
		}
	}
}

void FAcShellGamepad::ShowHints(IAcGamepadShell* Shell)
{
	const UGameInstance* Game = Owner.IsValid() ? Owner->GetGameInstance() : nullptr;
	UGameViewportClient* Viewport = Game ? Game->GetGameViewportClient() : nullptr;
	const bool bShow = Shell && Viewport && bGPadLeads && !AcOnScreenKeyboard::IsOpen() && !AcGamepadControls::IsOpen();
	if (!bShow)
	{
		if (HintBar)
		{
			HintBar->Remove();
		}
		return;
	}
	if (!HintBar)
	{
		HintBar = SNew(SAcGamepadHintBar);
	}
	HintBar->Show(*Viewport, Shell->GetGamepadHints());
}

void FAcShellGamepad::Scroll(FSlateApplication& Slate, const IAcGamepadShell& Shell, float DeltaSeconds) const
{
	static constexpr float ViewsPerSecond = 2.5f;
	const float Push = static_cast<float>(AcGamepad::ApplyDeadZone(Right.Value, GetStickDeadZone()).Y);
	if (Push == 0.0f || Shell.TurnsFigure() || Slate.AnyMenusVisible() || AcOnScreenKeyboard::IsOpen())
	{
		return;
	}
	TSharedPtr<SScrollBox> Box = Shell.FindScrolled();
	Box = Box ? Box : AcUiScrollIntoView::FindScrollBox(Slate.GetKeyboardFocusedWidget());
	if (Box)
	{
		const float Move = Push * FMath::Abs(Push) * ViewsPerSecond * static_cast<float>(Box->GetTickSpaceGeometry().GetLocalSize().Y) * DeltaSeconds;
		Box->SetScrollOffset(FMath::Clamp(Box->GetScrollOffset() - Move, 0.0f, Box->GetScrollOffsetOfEnd()));
	}
}

void FAcShellGamepad::Tick(const float DeltaSeconds, FSlateApplication& Slate, TSharedRef<ICursor>)
{
	if (!AcGamepad::IsEnabled())
	{
		AcGamepadControls::Close();
		if (bGPadLeads || AcOnScreenKeyboard::IsOpen())
		{
			AcOnScreenKeyboard::Close();
			ShowHints(nullptr);
		}
		SetPadLeads(false);
		GFigureStick = FVector2D::ZeroVector;
		return;
	}
	IAcGamepadShell* Shell = FindShell();
	if (!GActiveLayer || (Shell && GActiveLayer != this && (HoldsKeyboard(Slate) || !GActiveLayer->FindShell())))
	{
		GActiveLayer = this;
		AcOnScreenKeyboard::Close();
	}
	if (GActiveLayer != this)
	{
		ShowHints(nullptr);
		Direction.Reset();
		return;
	}
	AcOnScreenKeyboard::Tick(Slate);
	if (AcGamepadControls::IsOverMenu() && !Shell)
	{
		// Its menu closed under it.
		AcGamepadControls::Close();
	}
	SetPadLeads(GetDevice() == EAcInputDevice::Gamepad);
	for (FStick* Stick : {&Left, &Right})
	{
		Stick->Age += DeltaSeconds;
		if (Stick->Age > StickSilenceSeconds)
		{
			Stick->Value = FVector2D::ZeroVector;
		}
	}
	AcOnScreenKeyboard::Scroll(static_cast<float>(AcGamepad::ApplyDeadZone(Right.Value, GetStickDeadZone()).Y), DeltaSeconds);
	const bool bPlays = Shell && Shell->TakesGamepad() && !AcGamepadControls::IsOpen();
	GFigureStick = FigureAxis.Update(bPlays && Shell->TurnsFigure()
		? AcGamepad::ApplyDeadZone(Right.Value, GetStickDeadZone()) : FVector2D::ZeroVector);
	if (bPlays && bGPadLeads)
	{
		KeepFocus(Slate, *Shell, DeltaSeconds);
		Scroll(Slate, *Shell, DeltaSeconds);
	}
	ShowHints(Shell);
	if (!bPlays && !AcOnScreenKeyboard::IsOpen())
	{
		Direction.Reset();
		return;
	}
	bool bRepeat = false;
	if (const FKey Key = Direction.Update(Left.Value, DeltaSeconds, bRepeat); Key.IsValid())
	{
		const FKeyEvent Press(Key, FModifierKeysState(), StickDevice, bRepeat, 0, 0);
		Slate.ProcessKeyDownEvent(Press);
		Slate.ProcessKeyUpEvent(Press);
	}
}

bool FAcShellGamepad::HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event)
{
	const bool bOtherLeads = GActiveLayer && GActiveLayer != this;
	if (!bOtherLeads)
	{
		bGPadMayFocus = Event.GetKey().IsGamepadKey();
	}
	if (!AcGamepad::IsEnabled() || bOtherLeads || !TakeKeyDown(Slate, Event))
	{
		TakenKeys.Remove(Event.GetKey());
		return false;
	}
	TakenKeys.Add(Event.GetKey());
	return true;
}

bool FAcShellGamepad::TakeKeyDown(FSlateApplication& Slate, const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	if (AcGamepadControls::IsOpen())
	{
		return AcGamepadControls::HandlePress(Key, Event.IsRepeat());
	}
	const bool bLeftStick = Key == EKeys::Gamepad_LeftStick_Up || Key == EKeys::Gamepad_LeftStick_Down ||
		Key == EKeys::Gamepad_LeftStick_Left || Key == EKeys::Gamepad_LeftStick_Right;
	if (AcOnScreenKeyboard::IsOpen())
	{
		if (!Key.IsGamepadKey())
		{
			// Typing at the real one.
			AcOnScreenKeyboard::Close();
			return false;
		}
		if (!bLeftStick)
		{
			AcOnScreenKeyboard::HandlePadKey(Slate, Event);
		}
		return true;
	}
	IAcGamepadShell* Shell = FindShell();
	if (!Shell || !Shell->TakesGamepad() || !Key.IsGamepadKey() || !MayTakeFocus())
	{
		return false;
	}
	if (bLeftStick)
	{
		// The stick's direction buttons repeat what Tick makes of its axes.
		return true;
	}
	const bool bAccept = Key == EKeys::Gamepad_FaceButton_Bottom;
	const TSharedPtr<SWidget> Focused = Slate.GetKeyboardFocusedWidget();
	if (Slate.AnyMenusVisible())
	{
		// The shell under the list would take these for its own.
		AcShellGamepad::PressInOpenList(Slate, Key, Event.IsRepeat());
		return true;
	}
	// The first press after the mouse only shows where the pad is.
	if (RevealFocus(Slate, *Shell) && (bAccept || AcShellGamepad::FindDirection(Key) != FIntPoint::ZeroValue))
	{
		return true;
	}
	if (bAccept && Focused && AcUiFocusPolicy::IsTextEntryWidget(*Focused))
	{
		if (!Event.IsRepeat())
		{
			AcOnScreenKeyboard::FOptions Options;
			Options.bCapitalizeNames = Shell->TakesName(*Focused);
			Options.OnDone = [WeakWidget = TWeakObjectPtr<UUserWidget>(&Shell->GetShellWidget())]()
			{
				for (IAcGamepadShell* Each : TArray<IAcGamepadShell*>(GGamepadShells))
				{
					if (WeakWidget.IsValid() && &Each->GetShellWidget() == WeakWidget.Get())
					{
						Each->FinishGamepadTyping();
						return;
					}
				}
			};
			const UGameInstance* Game = Shell->GetShellWidget().GetGameInstance();
			AcOnScreenKeyboard::Open(Focused.ToSharedRef(), Game ? Game->GetGameViewportClient() : nullptr,
				MoveTemp(Options));
		}
		return true;
	}
	return false;
}

bool FAcShellGamepad::HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event)
{
	return TakenKeys.Remove(Event.GetKey()) > 0;
}

bool FAcShellGamepad::HandleAnalogInputEvent(FSlateApplication&, const FAnalogInputEvent& Event)
{
	if (!AcGamepad::IsEnabled())
	{
		return false;
	}
	const FKey Key = Event.GetKey();
	const bool bLeft = Key == EKeys::Gamepad_LeftX || Key == EKeys::Gamepad_LeftY;
	if (!bLeft && Key != EKeys::Gamepad_RightX && Key != EKeys::Gamepad_RightY)
	{
		return false;
	}
	FStick& Stick = bLeft ? Left : Right;
	(Key == EKeys::Gamepad_LeftX || Key == EKeys::Gamepad_RightX ? Stick.Value.X : Stick.Value.Y) = Event.GetAnalogValue();
	Stick.Age = 0.0f;
	StickDevice = Event.GetInputDeviceId();
	if (AcOnScreenKeyboard::IsOpen())
	{
		return true;
	}
	const IAcGamepadShell* Shell = FindShell();
	// Slate would make its own moves of the left stick; Tick scrolls with the right.
	return Shell && Shell->TakesGamepad() && MayTakeFocus();
}

bool FAcShellGamepad::HandleMouseButtonDownEvent(FSlateApplication& Slate, const FPointerEvent& Event)
{
	if (AcGamepad::IsEnabled() && (!GActiveLayer || GActiveLayer == this))
	{
		// The pad's own cursor clicks as a mouse does.
		bGPadMayFocus = GetDevice() == EAcInputDevice::Gamepad;
		if (!bGPadMayFocus && Event.GetEffectingButton() == EKeys::LeftMouseButton && FindShell())
		{
			RememberClicked(Slate.LocateWindowUnderMouse(Event.GetScreenSpacePosition(), Slate.GetInteractiveTopLevelWindows()));
		}
	}
	if (AcGamepadControls::IsOpen() && (!GActiveLayer || GActiveLayer == this))
	{
		return AcGamepadControls::HandlePress(Event.GetEffectingButton(), false);
	}
	AcOnScreenKeyboard::Close();
	return false;
}
