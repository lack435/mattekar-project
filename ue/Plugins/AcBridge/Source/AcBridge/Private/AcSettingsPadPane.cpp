#include "AcSettingsPadPane.h"

#include "AcSettingsBindingButton.h"
#include "AcSettingsPageBox.h"
#include "AcSettingsSearch.h"
#include "AcSettingsWidget.h"
#include "AcShellGamepad.h"
#include "AcUiFocusPolicy.h"
#include "AcUiPresentation.h"
#include "Kit/AcOnScreenKeyboard.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiScrollIntoView.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"

#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Clipping.h"
#include "Layout/WidgetPath.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Layout/SScrollBox.h"

static FAcSettingsPadPane::EKind FindKind(const UWidget* Control)
{
	using EKind = FAcSettingsPadPane::EKind;
	return !Control ? EKind::Unavailable : Control->IsA<UAcUiSlider>() ? EKind::Slider : Control->IsA<UAcUiCheckBox>() ? EKind::Toggle
		: Control->IsA<UAcUiStepper>() || Control->IsA<UAcUiTabStrip>() ? EKind::Choice : Control->IsA<UAcUiDropdown>() ? EKind::List
		: Control->IsA<UAcUiTextField>() ? EKind::Text : Control->IsA<UAcSettingsBindingButton>() ? EKind::Binding : EKind::Button;
}

static bool IsButton(const UWidget* Control)
{
	const FAcSettingsPadPane::EKind Kind = FindKind(Control);
	return Kind == FAcSettingsPadPane::EKind::Button || Kind == FAcSettingsPadPane::EKind::Binding;
}

static bool IsLaidOut(const UWidget& Widget)
{
	return Widget.GetVisibility() != ESlateVisibility::Collapsed && Widget.GetVisibility() != ESlateVisibility::Hidden;
}

TSharedPtr<SWidget> FAcSettingsPadPane::GetPage() const
{
	return Menu.SettingsPages ? Menu.SettingsPages->GetCachedWidget() : nullptr;
}

bool FAcSettingsPadPane::IsEntered() const
{
	const TSharedPtr<SWidget> Page = GetPage();
	return Page && FSlateApplication::Get().GetKeyboardFocusedWidget() == Page;
}

void FAcSettingsPadPane::GatherControls(UWidget& Widget, TArray<UWidget*>& OutControls) const
{
	if (!IsLaidOut(Widget) || Menu.StepButtons.Contains(&Widget))
	{
		return;
	}
	if (const UAcUiConfirmation* Question = Cast<UAcUiConfirmation>(&Widget); Question && Question->IsPending())
	{
		// The question stands in its content's place.
		OutControls.Append({Question->GetConfirmButton(), Question->GetCancelButton()});
		return;
	}
	if (Widget.IsA<UAcUiButton>() || FindKind(&Widget) != EKind::Button)
	{
		OutControls.Add(&Widget);
		return;
	}
	if (const UPanelWidget* Panel = Cast<UPanelWidget>(&Widget))
	{
		for (UWidget* Child : Panel->GetAllChildren())
		{
			if (Child)
			{
				GatherControls(*Child, OutControls);
			}
		}
	}
}

TArray<FAcSettingsPadPane::FStop> FAcSettingsPadPane::Gather() const
{
	TArray<FStop> Stops;
	if (!Menu.SettingsPages)
	{
		return Stops;
	}
	const auto AddRow = [this, &Stops](UWidget& Row, TArray<TWeakObjectPtr<UWidget>> Over, UWidget* Lead)
	{
		TArray<UWidget*> Controls;
		GatherControls(Row, Controls);
		if (Controls.IsEmpty() && !Menu.CopyColumns.Contains(&Row))
		{
			return false;
		}
		const int32 First = Stops.Num();
		const auto AddStop = [&Stops, &Row, First]() -> FStop&
		{
			FStop& Stop = Stops.AddDefaulted_GetRef();
			Stop.Row = &Row;
			Stop.Frame.Add(&Row);
			Stop.Part = Stops.Num() - 1 - First;
			return Stop;
		};
		for (int32 Index = 0; Index < Controls.Num(); ++Index)
		{
			const bool bBeside = Index > 0 && IsButton(Controls[Index]) && IsButton(Controls[Index - 1]);
			FStop& Stop = bBeside ? Stops.Last() : AddStop();
			Stop.Controls.Add(Controls[Index]);
			const UAcUiConfirmation* const Question = Controls[Index]->GetTypedOuter<UAcUiConfirmation>();
			Stop.bAsks |= Question && Question->GetCancelButton() == Controls[Index] && Stop.Controls.Num() == 2;
		}
		if (Controls.IsEmpty())
		{
			AddStop();
		}
		Stops[First].Lead = Lead;
		const bool bShares = Stops.Num() - First > 1;
		for (int32 Index = First; Index < Stops.Num(); ++Index)
		{
			Stops[Index].bSharesRow = bShares;
		}
		if (!bShares)
		{
			Over.Add(&Row);
			Stops[First].Frame = MoveTemp(Over);
		}
		return true;
	};
	for (UWidget* const Shown : Menu.SettingsPages->GetShownChildren())
	{
		const UAcSettingsPageBox* const Page = IsLaidOut(*Shown) ? Cast<UAcSettingsPageBox>(Shown) : nullptr;
		if (!Page)
		{
			// The way back out of a search that found nothing.
			if (Shown == Menu.SearchState && IsLaidOut(*Shown))
			{
				FStop& Stop = Stops.AddDefaulted_GetRef();
				Stop.Row = Shown;
				Stop.bSharesRow = true;
				Stop.Controls.Add(Menu.SearchState->GetActionButton());
			}
			continue;
		}
		TArray<TWeakObjectPtr<UWidget>> Over;
		UWidget* Lead = nullptr;
		int32 Joined = 0;
		for (UWidget* const Row : Page->GetShownChildren())
		{
			const FAcSettingsSearchIndex::FRowNote* const Note = Menu.SearchIndex ? Menu.SearchIndex->Notes.Find(Row) : nullptr;
			const bool bJoins = Joined > 0;
			Joined = Note && Note->RowCount > 0 ? Note->RowCount : Joined;
			if (!bJoins)
			{
				Over.Reset();
			}
			const bool bNames = Joined > 0;
			Joined = FMath::Max(0, Joined - 1);
			if (!IsLaidOut(*Row))
			{
				continue;
			}
			if (AddRow(*Row, Over, Lead))
			{
				Over.Reset();
				Lead = nullptr;
				continue;
			}
			Lead = Lead ? Lead : Row;
			if (bNames)
			{
				Over.Add(Row);
			}
		}
	}
	return Stops;
}

int32 FAcSettingsPadPane::FindCurrent(const TArray<FStop>& Stops) const
{
	const auto Find = [&Stops, this](TFunctionRef<bool(const FStop&)> IsRow)
	{
		const int32 Same = Stops.IndexOfByPredicate([&IsRow, this](const FStop& Stop) { return IsRow(Stop) && Stop.Part == Current.Part; });
		return Same != INDEX_NONE ? Same : Stops.IndexOfByPredicate(IsRow);
	};
	const UWidget* const Row = Current.Row.Get();
	int32 Found = Row ? Find([Row](const FStop& Stop) { return Stop.Row == Row; }) : INDEX_NONE;
	if (Found == INDEX_NONE)
	{
		Found = Find([this](const FStop& Stop) { return Stop.Row.IsValid() && Stop.Row->GetFName() == CurrentRow; });
	}
	// A row that is gone, such as a question answered, leaves the one before it, which asked.
	return Found != INDEX_NONE ? Found : FMath::Clamp(CurrentIndex - Current.Part - 1, 0, FMath::Max(0, Stops.Num() - 1));
}

void FAcSettingsPadPane::GoTo(const TArray<FStop>& Stops, int32 Index, int32 InControl)
{
	if (!Stops.IsValidIndex(Index))
	{
		return;
	}
	Current = Stops[Index];
	CurrentRow = Current.Row.IsValid() ? Current.Row->GetFName() : NAME_None;
	CurrentIndex = Index;
	Control = FMath::Clamp(InControl, 0, FMath::Max(0, Current.Controls.Num() - 1));
	TakeKeyboard();
	Reveal(Current, Index == 0, Index == Stops.Num() - 1);
	ShownAt = Menu.SettingsScroll ? Menu.SettingsScroll->GetScrollOffset() : 0.0f;
	Announce();
}

void FAcSettingsPadPane::TakeKeyboard() const
{
	if (const TSharedPtr<SWidget> Page = GetPage(); Page && !IsEntered())
	{
		Menu.SettingsPages->SetTakesKeyboard(true);
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.SetUserFocus(Slate.GetUserIndexForKeyboard(), Page, EFocusCause::Navigation);
	}
}

void FAcSettingsPadPane::Announce() const
{
#if WITH_ACCESSIBILITY
	const UWidget* const On = GetControl();
	if (const TSharedPtr<SWidget> Slate = On ? On->GetCachedWidget() : nullptr)
	{
		if (const FText Words = Slate->GetAccessibleText(); !Words.IsEmpty())
		{
			Menu.AnnounceAccessibility(Words);
		}
	}
#endif
}

UWidget* FAcSettingsPadPane::GetControl() const
{
	return Current.Controls.IsValidIndex(Control) ? Current.Controls[Control].Get() : nullptr;
}

FAcSettingsPadPane::EKind FAcSettingsPadPane::GetKind() const
{
	return FindKind(GetControl());
}

bool FAcSettingsPadPane::EnterFirst()
{
	const TArray<FStop> Stops = Gather();
	GoTo(Stops, 0);
	return !Stops.IsEmpty();
}

bool FAcSettingsPadPane::EnterLast()
{
	const TArray<FStop> Stops = Gather();
	GoTo(Stops, Stops.Num() - 1);
	return !Stops.IsEmpty();
}

bool FAcSettingsPadPane::Step(int32 Way)
{
	const TArray<FStop> Stops = Gather();
	int32 Next = FindCurrent(Stops) + Way;
	if (Stops.IsValidIndex(Next - Way) && Menu.SettingsScroll && !FMath::IsNearlyEqual(Menu.SettingsScroll->GetScrollOffset(), ShownAt, 1.0f) &&
		!IsInView(Stops[Next - Way]))
	{
		// The right stick scrolled on: go on from what is in view.
		const int32 First = Stops.IndexOfByPredicate([this](const FStop& Stop) { return IsInView(Stop); });
		const int32 Last = Stops.FindLastByPredicate([this](const FStop& Stop) { return IsInView(Stop); });
		Next = First == INDEX_NONE ? Next : Way > 0 ? First : Last;
	}
	if (!Stops.IsValidIndex(Next))
	{
		return false;
	}
	GoTo(Stops, Next);
	return true;
}

void FAcSettingsPadPane::Change(int32 Way, bool bRepeat)
{
	UWidget* const On = GetControl();
	if (!On)
	{
		return;
	}
	if (IsButton(On))
	{
		Control = FMath::Clamp(Control + Way, 0, Current.Controls.Num() - 1);
		Announce();
		return;
	}
	if (!On->GetIsEnabled())
	{
		return;
	}
	if (On->IsA<UAcUiSlider>())
	{
		// The value the -/+ buttons beside it give, whatever the slider's own step.
		const FString Name = Current.Row.IsValid() ? Current.Row->GetName() + (Way > 0 ? TEXT("Up") : TEXT("Down")) : FString();
		for (const TWeakObjectPtr<UWidget>& Each : Menu.StepButtons)
		{
			UAcUiButton* const Button = Cast<UAcUiButton>(Each.Get());
			if (Button && Button->GetName() == Name)
			{
				Button->OnClicked.Broadcast();
				return;
			}
		}
	}
	else if (UAcUiStepper* const Stepper = Cast<UAcUiStepper>(On))
	{
		const UAcUiButton* const Arrow = Way > 0 ? Stepper->GetIncreaseButton() : Stepper->GetDecreaseButton();
		if (Arrow && Arrow->GetIsEnabled())
		{
			Stepper->Step(Way);
		}
	}
	else if (UAcUiTabStrip* const Strip = Cast<UAcUiTabStrip>(On))
	{
		for (int32 Tab = Strip->GetSelectedIndex() + Way; Tab >= 0 && Tab < Strip->GetTabCount(); Tab += Way)
		{
			if (Strip->IsTabEnabled(Tab))
			{
				Strip->SelectTab(Tab);
				break;
			}
		}
	}
	else if (UAcUiDropdown* const List = Cast<UAcUiDropdown>(On))
	{
		List->Step(Way);
	}
	else if (On->IsA<UAcUiCheckBox>() && !bRepeat)
	{
		Press();
	}
}

void FAcSettingsPadPane::Press()
{
	UWidget* const On = GetControl();
	if (!On || !On->GetIsEnabled())
	{
		return;
	}
	if (UAcUiCheckBox* const CheckBox = Cast<UAcUiCheckBox>(On))
	{
		const bool bChecked = !CheckBox->IsChecked();
		CheckBox->SetIsChecked(bChecked);
		CheckBox->OnCheckStateChanged.Broadcast(bChecked);
	}
	else if (UAcUiButton* const Button = Cast<UAcUiButton>(On))
	{
		Button->OnClicked.Broadcast();
	}
	else if (On->IsA<UAcUiTextField>())
	{
		On->SetKeyboardFocus();
		const TSharedPtr<SWidget> Field = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (Field && AcUiFocusPolicy::IsTextEntryWidget(*Field))
		{
			AcOnScreenKeyboard::FOptions Options;
			Options.OnDone = [WeakMenu = TWeakObjectPtr<UAcSettingsWidget>(&Menu)]()
			{
				if (WeakMenu.IsValid() && WeakMenu->PadPane)
				{
					// On to what the text is for, such as Save.
					WeakMenu->PadPane->Follow();
					WeakMenu->PadPane->Step(1);
				}
			};
			const UGameInstance* const Game = Menu.GetGameInstance();
			AcOnScreenKeyboard::Open(Field.ToSharedRef(), Game ? Game->GetGameViewportClient() : nullptr, MoveTemp(Options));
		}
	}
	else if (On->IsA<UAcUiDropdown>())
	{
		// Its list takes the keyboard while it is open, and gives it back to the box.
		FSlateApplication& Slate = FSlateApplication::Get();
		On->SetKeyboardFocus();
		if (const TSharedPtr<SWidget> Box = Slate.GetKeyboardFocusedWidget(); Box && Box != GetPage())
		{
			const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0);
			const FReply Reply = Box->OnKeyDown(Box->GetCachedGeometry(), Enter);
			// The reply puts the keyboard on the list, which is what takes a choice.
			FWidgetPath Path;
			if (Slate.GeneratePathToWidgetUnchecked(Box.ToSharedRef(), Path))
			{
				Slate.ProcessExternalReply(Path, Reply, Slate.GetUserIndexForKeyboard());
			}
			Box->OnKeyUp(Box->GetCachedGeometry(), Enter);
		}
	}
}

void FAcSettingsPadPane::Follow()
{
	const TSharedPtr<SWidget> Page = GetPage();
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Page || !AcShellGamepad::IsUnder(Focused, *Page) || AcOnScreenKeyboard::IsOpen() || FSlateApplication::Get().AnyMenusVisible())
	{
		return;
	}
	const TArray<FStop> Stops = Gather();
	if (Focused == Page)
	{
		// A choice may have taken its row's control, or the page may have been built anew.
		const int32 Index = FindCurrent(Stops);
		const bool bSame = Stops.IsValidIndex(Index) && Stops[Index].Row == Current.Row && Stops[Index].Controls == Current.Controls;
		if (!bSame)
		{
			GoTo(Stops, Index, Control);
		}
		return;
	}
	const auto Holds = [&Focused](const TWeakObjectPtr<UWidget>& Each)
	{
		const TSharedPtr<SWidget> Slate = Each.IsValid() ? Each->GetCachedWidget() : nullptr;
		return Slate && AcShellGamepad::IsUnder(Focused, *Slate);
	};
	for (int32 Index = 0; Index < Stops.Num(); ++Index)
	{
		if (const int32 Found = Stops[Index].Controls.IndexOfByPredicate(Holds); Found != INDEX_NONE)
		{
			GoTo(Stops, Index, Found);
			return;
		}
	}
	// A question takes the keyboard for itself; it starts on the answer that changes nothing.
	const int32 Asking = Stops.IndexOfByPredicate([&Holds](const FStop& Stop) { return Stop.bAsks && Holds(Stop.Row); });
	// Or such as a slider's own -/+ button, which the mouse was on.
	const int32 InRow = Stops.IndexOfByPredicate([&Holds](const FStop& Stop) { return Holds(Stop.Row); });
	GoTo(Stops, Asking != INDEX_NONE ? Asking : FMath::Max(0, InRow), Asking != INDEX_NONE ? 1 : 0);
}

void FAcSettingsPadPane::Leave()
{
	if (IsEntered())
	{
		UWidget* On = GetControl();
		const UAcUiStepper* const Stepper = Cast<UAcUiStepper>(On);
		const UAcUiTabStrip* const Strip = Cast<UAcUiTabStrip>(On);
		On = Strip ? Strip->GetTabButton(FMath::Max(0, Strip->GetSelectedIndex())) : !Stepper ? On
			: Stepper->GetIncreaseButton()->GetIsEnabled() ? Stepper->GetIncreaseButton() : Stepper->GetDecreaseButton();
		if (On && On->GetIsEnabled())
		{
			On->SetKeyboardFocus();
		}
		if (IsEntered())
		{
			Menu.FocusActiveCategoryButton();
		}
	}
	LetGo();
}

void FAcSettingsPadPane::LetGo()
{
	if (Menu.SettingsPages)
	{
		Menu.SettingsPages->SetTakesKeyboard(false);
	}
}

void FAcSettingsPadPane::ShowStepButtons(bool bShow)
{
	if (bShow && !bStepButtonsHidden)
	{
		return;
	}
	bStepButtonsHidden = !bShow;
	const ESlateVisibility Wanted = bShow ? ESlateVisibility::Visible : ESlateVisibility::Hidden;
	Menu.StepButtons.RemoveAll([](const TWeakObjectPtr<UWidget>& Each) { return !Each.IsValid(); });
	for (const TWeakObjectPtr<UWidget>& Each : Menu.StepButtons)
	{
		// Hidden, not collapsed: the slider keeps its place and length.
		if (Each->GetVisibility() != Wanted)
		{
			Each->SetVisibility(Wanted);
		}
	}
}

static bool FindRows(const SScrollBox& Box, const UWidget* First, const UWidget* Last, float& OutTop, float& OutBottom)
{
	const FGeometry& View = Box.GetCachedGeometry();
	const TSharedPtr<SWidget> Top = First ? First->GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> Bottom = Last ? Last->GetCachedWidget() : nullptr;
	FGeometry TopPlace;
	FGeometry BottomPlace;
	if (!Top || !Bottom || View.GetLocalSize().Y <= 0.0 ||
		!AcUiScrollIntoView::FindArrangedGeometry(Box, View, *Top, TopPlace) ||
		!AcUiScrollIntoView::FindArrangedGeometry(Box, View, *Bottom, BottomPlace))
	{
		return false;
	}
	OutTop = static_cast<float>(View.AbsoluteToLocal(TopPlace.GetAbsolutePosition()).Y);
	OutBottom = static_cast<float>(View.AbsoluteToLocal(BottomPlace.LocalToAbsolute(BottomPlace.GetLocalSize())).Y);
	return OutBottom > OutTop;
}

bool FAcSettingsPadPane::IsInView(const FStop& Stop) const
{
	const TSharedPtr<SScrollBox> Box = StaticCastSharedPtr<SScrollBox>(Menu.SettingsScroll->GetCachedWidget());
	float Top = 0.0f;
	float Bottom = 0.0f;
	return !Box || !FindRows(*Box, Stop.Frame.IsEmpty() ? Stop.Row.Get() : Stop.Frame[0].Get(), Stop.Row.Get(), Top, Bottom) ||
		(Bottom > 0.0f && Top < Box->GetCachedGeometry().GetLocalSize().Y);
}

void FAcSettingsPadPane::Reveal(const FStop& Stop, bool bFirst, bool bLast) const
{
	/** Room for the outline, and to see that the list goes on. */
	static constexpr float Margin = 14.0f;
	const TSharedPtr<SScrollBox> Box = StaticCastSharedPtr<SScrollBox>(Menu.SettingsScroll->GetCachedWidget());
	if (!Box)
	{
		return;
	}
	if (bFirst)
	{
		// With the page's own head.
		Box->SetScrollOffset(0.0f);
		return;
	}
	const UWidget* const First = Stop.Frame.IsEmpty() ? Stop.Row.Get() : Stop.Frame[0].Get();
	const float Height = static_cast<float>(Box->GetCachedGeometry().GetLocalSize().Y);
	float Top = 0.0f;
	float Bottom = 0.0f;
	float LeadTop = 0.0f;
	float LeadBottom = 0.0f;
	if (!FindRows(*Box, First, Stop.Row.Get(), Top, Bottom))
	{
		Menu.SettingsScroll->ScrollWidgetIntoView(Stop.Row.Get(), false, EDescendantScrollDestination::Center);
		return;
	}
	if (Stop.Lead.IsValid() && FindRows(*Box, Stop.Lead.Get(), Stop.Lead.Get(), LeadTop, LeadBottom) &&
		LeadTop < Top && Bottom - LeadTop < Height - 2.0f * Margin)
	{
		Top = LeadTop;
	}
	const float Offset = Box->GetScrollOffset();
	if (Top < Margin)
	{
		Box->SetScrollOffset(FMath::Max(0.0f, Offset + Top - Margin));
	}
	else if (Bottom > Height - Margin)
	{
		Box->SetScrollOffset(FMath::Min(Box->GetScrollOffsetOfEnd(), Offset + FMath::Min(Bottom - Height + Margin, Top - Margin)));
	}
	if (bLast)
	{
		Box->SetScrollOffset(FMath::Max(Box->GetScrollOffset(), FMath::Min(Offset + Top - Margin, Box->GetScrollOffsetOfEnd())));
	}
}

int32 FAcSettingsPadPane::Paint(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 LayerId) const
{
	const TSharedPtr<SWidget> Page = GetPage();
	const TSharedPtr<SWidget> Scroll = Menu.SettingsScroll ? Menu.SettingsScroll->GetCachedWidget() : nullptr;
	const bool bListOpen = FSlateApplication::Get().AnyMenusVisible() || AcOnScreenKeyboard::IsOpen();
	if (!Page || !Scroll || !AcShellGamepad::IsLeading() || !(IsEntered() || (bListOpen && Current.Row.IsValid() &&
		AcShellGamepad::IsUnder(FSlateApplication::Get().GetKeyboardFocusedWidget(), *Page))))
	{
		return LayerId;
	}
	/** Beyond the text's own edge, over the rail's gutter: the page's box ends where its text begins. */
	static constexpr float Beside = 9.0f;
	static constexpr float Above = 2.0f;
	const auto Place = [&Geometry](const UWidget* Widget)
	{
		const TSharedPtr<SWidget> Slate = Widget ? Widget->GetCachedWidget() : nullptr;
		if (!Slate)
		{
			return FSlateRect();
		}
		const FGeometry& Painted = Slate->GetPaintSpaceGeometry();
		const FVector2D TopLeft(Geometry.AbsoluteToLocal(Painted.GetAbsolutePosition()));
		const FVector2D BottomRight(Geometry.AbsoluteToLocal(Painted.LocalToAbsolute(Painted.GetLocalSize())));
		return FSlateRect(TopLeft.X, TopLeft.Y, BottomRight.X, BottomRight.Y);
	};
	const auto Around = [&Place](const TArray<TWeakObjectPtr<UWidget>>& Widgets)
	{
		FSlateRect Rect;
		for (const TWeakObjectPtr<UWidget>& Each : Widgets)
		{
			const FSlateRect One = Place(Each.Get());
			Rect = Rect.IsEmpty() ? One : One.IsEmpty() ? Rect : Rect.Expand(One);
		}
		return Rect;
	};
	FSlateRect Row = Around(Current.bSharesRow ? Current.Controls : Current.Frame);
	const FSlateRect View = Place(Menu.SettingsScroll);
	if (Row.IsEmpty() || View.IsEmpty())
	{
		return LayerId;
	}
	if (!Current.bSharesRow)
	{
		const FSlateRect Whole = Place(Menu.SettingsPages);
		Row.Left = Whole.Left;
		Row.Right = Whole.Right;
	}
	const auto Draw = [&Geometry, &OutDrawElements](const FSlateRect& Rect, const FSlateBrush& Brush, int32 Layer)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, Geometry.ToPaintGeometry(Rect.GetSize(), FSlateLayoutTransform(Rect.GetTopLeft())),
			&Brush, ESlateDrawEffect::None, Brush.TintColor.GetSpecifiedColor());
	};
	Outline = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
	OutDrawElements.PushClip(FSlateClippingZone(Geometry.ToPaintGeometry(
		FVector2D(View.GetSize()) + FVector2D(2.0 * Beside, 0.0), FSlateLayoutTransform(FVector2D(View.Left - Beside, View.Top)))));
	Draw(Row.ExtendBy(FMargin(Beside, Above)), Outline, LayerId + 1);
	if (Current.Controls.Num() > 1 && GetControl())
	{
		// Which of the buttons in the row A presses.
		Draw(Place(GetControl()).ExtendBy(FMargin(2.0f)), Outline, LayerId + 1);
	}
	OutDrawElements.PopClip();
	return LayerId + 1;
}
