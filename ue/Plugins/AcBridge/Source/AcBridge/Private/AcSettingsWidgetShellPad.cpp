// The System Menu and Settings by gamepad (#9506). Settings has two levels: the categories, and the page beside them with
// one stop per option (AcSettingsPadPane.h). A or right goes in, B comes back out, and B on the categories closes.
// Everything here waits for ac.Gamepad (AcShellGamepad.h).

#include "AcSettingsWidget.h"

#include "AcBrightnessCalibrationLayer.h"
#include "AcGamepad.h"
#include "AcSettingsModel.h"
#include "AcSettingsPadPane.h"
#include "AcSettingsPageBox.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcShellGamepad.h"
#include "AcUiThemePickerLayer.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTextField.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "MattekarSettings"

class FAcSettingsPadShell final : public IAcGamepadShell
{
public:
	explicit FAcSettingsPadShell(UAcSettingsWidget& InMenu) : Menu(InMenu) {}

	UUserWidget& GetShellWidget() override { return Menu; }
	bool TakesGamepad() const override { return !Menu.IsCapturingBinding(); }
	bool IsOverOtherShells() const override { return true; }

	void RestoreGamepadFocus() override
	{
		if ((Menu.BrightnessCalibration && Menu.BrightnessCalibration->RestoreFocus()) ||
			(Menu.ThemePicker && Menu.ThemePicker->RestoreFocus()))
		{
			return;
		}
		Menu.FocusInitialControl();
	}

	/** From the categories and the buttons under the page as well. */
	TSharedPtr<SScrollBox> FindScrolled() const override
	{
		const UScrollBox* const Page = Menu.Shell.bShowingCredits ? Menu.CreditsScroll : IsOnPages() ? Menu.SettingsScroll : nullptr;
		return Page ? StaticCastSharedPtr<SScrollBox>(Page->GetCachedWidget()) : nullptr;
	}

	void FinishGamepadTyping() override
	{
		if (Menu.IsSearchFieldFocused())
		{
			Menu.FocusFirstSearchResult();
		}
	}

	TArray<FAcGamepadHint> GetGamepadHints() const override
	{
		if (Menu.IsCapturingBinding())
		{
			// A key's own prompt names Escape; a pad button's names Start, as B is one to bind.
			return !Menu.IsGamepadCapture()
				? TArray<FAcGamepadHint>{{EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadCancelCapture", "Cancel")}} : TArray<FAcGamepadHint>();
		}
		const FKey A = EKeys::Gamepad_FaceButton_Bottom;
		const FAcGamepadHint Back{EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadBack", "Back")};
		const FAcGamepadHint Select{A, LOCTEXT("PadSelect", "Select")};
		if (Menu.Shell.bShowingCredits)
		{
			return {{EKeys::Gamepad_Right2D, LOCTEXT("PadScroll", "Scroll")}, Back};
		}
		if (!IsOnPages())
		{
			return {Select, Back};
		}
		TArray<FAcGamepadHint> Hints;
		if (FSlateApplication::Get().AnyMenusVisible())
		{
			return {Select, Back};
		}
		if (Menu.PadPane->IsEntered())
		{
			AddOptionHints(Hints);
		}
		else
		{
			Hints.Add(Menu.IsSearchFieldFocused() ? FAcGamepadHint{A, LOCTEXT("PadType", "Type")} : Select);
		}
		if (CanApply())
		{
			Hints.Add({EKeys::Gamepad_FaceButton_Top, LOCTEXT("PadApply", "Apply")});
		}
		Hints.Add(Back);
		Hints.Add({EKeys::Gamepad_LeftShoulder, LOCTEXT("PadCategory", "Category"), EKeys::Gamepad_RightShoulder});
		return Hints;
	}

	bool IsOnPages() const
	{
		return Menu.Shell.bShowingSettings && !Menu.bAsksBeforeLeaving && Menu.PadPane && !Menu.IsBrightnessCalibrationOpen() && !Menu.IsThemePickerOpen() &&
			!Menu.BindingCapture.PendingConflictChord.IsValid() &&
			!(Menu.SettingsSubsystem && Menu.SettingsSubsystem->IsDisplayConfirmationPending());
	}

	bool CanApply() const { return Menu.ApplyButton && Menu.ApplyButton->GetIsEnabled() && Menu.ApplyButton->IsVisible(); }

private:
	void AddOptionHints(TArray<FAcGamepadHint>& Hints) const
	{
		using EKind = FAcSettingsPadPane::EKind;
		const FKey A = EKeys::Gamepad_FaceButton_Bottom;
		const UWidget* const Control = Menu.PadPane->GetControl();
		if (!Control || !Control->GetIsEnabled())
		{
			return;
		}
		const FAcGamepadHint Change{EKeys::Gamepad_DPad_Left, LOCTEXT("PadChange", "Change"), EKeys::Gamepad_DPad_Right};
		switch (Menu.PadPane->GetKind())
		{
		case EKind::Slider:
		case EKind::Choice:
			Hints.Add(Change);
			break;
		case EKind::Toggle:
			Hints.Add({A, LOCTEXT("PadToggle", "Toggle")});
			break;
		case EKind::List:
			Hints.Append({{A, LOCTEXT("PadOpenList", "Open")}, Change});
			break;
		case EKind::Text:
			Hints.Add({A, LOCTEXT("PadType", "Type")});
			break;
		case EKind::Binding:
			Hints.Append({{A, LOCTEXT("PadRebind", "Change")}, {EKeys::Gamepad_FaceButton_Left, LOCTEXT("PadClearBinding", "Clear")}});
			break;
		default:
			Hints.Add({A, LOCTEXT("PadSelect", "Select")});
			break;
		}
	}

	UAcSettingsWidget& Menu;
};

void UAcSettingsWidget::StartPad()
{
	PadShell = MakeShared<FAcSettingsPadShell>(*this);
	PadPane = MakeShared<FAcSettingsPadPane>(*this);
	AcShellGamepad::Register(*PadShell);
}

void UAcSettingsWidget::StopPad()
{
	if (PadShell)
	{
		AcShellGamepad::Unregister(*PadShell);
		PadShell.Reset();
		PadPane.Reset();
	}
}

bool UAcSettingsWidget::IsPadOnPages() const
{
	return PadShell && static_cast<const FAcSettingsPadShell&>(*PadShell).IsOnPages();
}

void UAcSettingsWidget::TickPad()
{
	if (!PadPane)
	{
		return;
	}
	const bool bLeads = AcShellGamepad::IsLeading();
	PadPane->ShowStepButtons(!bLeads);
	if (bMarksCategory != bLeads)
	{
		bMarksCategory = bLeads;
		ApplyCategorySelection();
	}
	if (!bLeads)
	{
		PadPane->Leave();
	}
	else if (IsPadOnPages())
	{
		PadPane->Follow();
	}
}

int32 UAcSettingsWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
		bParentEnabled);
	return PadPane && IsPadOnPages() ? PadPane->Paint(AllottedGeometry, OutDrawElements, Layer) : Layer;
}

void UAcSettingsWidget::BuildLeaveQuestion(UVerticalBox& Panel)
{
	LeaveQuestion = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LeaveSettingsQuestion"));
	UTextBlock* const Question = AcSettingsWidgetPrivate::MakeBody(WidgetTree, TEXT("LeaveSettingsText"),
		LOCTEXT("LeaveSettingsPrompt", "Apply your changes?"));
	Question->SetJustification(ETextJustify::Center);
	AcSettingsWidgetPrivate::AddVertical(LeaveQuestion, Question, FMargin(40.0f, 18.0f));
	UHorizontalBox* const Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("LeaveSettingsActions"));
	AcSettingsWidgetPrivate::AddVertical(LeaveQuestion, Actions, FMargin(120.0f, 8.0f));
	LeaveApplyButton = MakeActionButton(TEXT("LeaveSettingsApply"), LOCTEXT("LeaveSettingsApply", "Apply"), true);
	UAcUiButton* const Discard = MakeActionButton(TEXT("LeaveSettingsDiscard"), LOCTEXT("LeaveSettingsDiscard", "Discard"), false, true);
	for (UAcUiButton* const Button : {LeaveApplyButton.Get(), Discard})
	{
		UHorizontalBoxSlot* const ButtonSlot = Actions->AddChildToHorizontalBox(Button);
		ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		ButtonSlot->SetPadding(FMargin(5.0f));
	}
	LeaveApplyButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLeaveApply);
	Discard->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLeaveDiscard);
	LeaveQuestion->SetVisibility(ESlateVisibility::Collapsed);
	AcSettingsWidgetPrivate::AddVertical(&Panel, LeaveQuestion);
}

bool UAcSettingsWidget::AskBeforeLeaving()
{
	const UAcSettingsModel* const Model = GetSettingsModel();
	if (!AcGamepad::IsEnabled() || !LeaveQuestion || !Model || !Model->IsDirty() || Model->IsGameplayApplyPending() ||
		SettingsSubsystem->IsDisplayConfirmationPending())
	{
		return false;
	}
	ShowLeaveQuestion(true);
	LeaveApplyButton->SetKeyboardFocus();
	AnnounceAccessibility(LOCTEXT("LeaveSettingsPrompt", "Apply your changes?"));
	return true;
}

void UAcSettingsWidget::ShowLeaveQuestion(bool bShow)
{
	if (bAsksBeforeLeaving == bShow)
	{
		return;
	}
	bAsksBeforeLeaving = bShow;
	LeaveQuestion->SetVisibility(bShow ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	RefreshFromModel();
}

void UAcSettingsWidget::HandleLeaveApply()
{
	UAcSettingsModel* const Model = GetSettingsModel();
	const bool bApplied = Model && SettingsSubsystem->ApplyDraft();
	if (bApplied && !SettingsSubsystem->IsDisplayConfirmationPending() && (!Model->IsDirty() || Model->IsGameplayApplyPending()))
	{
		LeaveSettings();
		return;
	}
	// Something is left to answer or to read: a new display mode's own question, or why it was not saved.
	ShowLeaveQuestion(false);
	if (!Model || !SettingsSubsystem->IsDisplayConfirmationPending())
	{
		FocusActiveCategoryButton();
	}
	else
	{
		KeepDisplayButton->SetKeyboardFocus();
	}
}

void UAcSettingsWidget::HandleLeaveDiscard()
{
	LeaveSettings();
}

/** The buttons a press can go to, in order. */
static TArray<UWidget*> FindUsable(TConstArrayView<UWidget*> Buttons)
{
	return TArray<UWidget*>(Buttons).FilterByPredicate([](const UWidget* Button)
	{
		return Button && Button->GetIsEnabled() && Button->GetVisibility() != ESlateVisibility::Collapsed &&
			(!Button->GetParent() || Button->GetParent()->GetVisibility() != ESlateVisibility::Collapsed);
	});
}

static int32 FindFocused(TConstArrayView<UWidget*> Buttons)
{
	return Buttons.IndexOfByPredicate([](const UWidget* Button) { return Button->HasKeyboardFocus(); });
}

/** One up or down in a short column of buttons: a new press goes round its ends, a held one stops there. */
static bool StepInColumn(TConstArrayView<UWidget*> Buttons, int32 Way, bool bRepeat)
{
	const int32 Current = FindFocused(Buttons);
	if (Current == INDEX_NONE)
	{
		return false;
	}
	const int32 Next = AcShellGamepad::StepInColumn(Current, Buttons.Num(), Way, bRepeat);
	if (const TSharedPtr<SWidget> Slate = Buttons[Next]->GetCachedWidget(); Slate && Next != Current)
	{
		AcShellGamepad::FocusWidget(Slate.ToSharedRef());
	}
	return true;
}

/** The rail's order. */
static TArray<TPair<FName, UWidget*>> ListCategories(TConstArrayView<UWidget*> Buttons)
{
	static const FName Names[] = {TEXT("Interface"), TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"),
		TEXT("Gamepad"), TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay")};
	const TArray<UWidget*> Usable = FindUsable(Buttons);
	TArray<TPair<FName, UWidget*>> Categories;
	for (int32 Index = 0; Index < Buttons.Num(); ++Index)
	{
		if (Usable.Contains(Buttons[Index]))
		{
			Categories.Add({Names[Index], Buttons[Index]});
		}
	}
	return Categories;
}

bool UAcSettingsWidget::HandlePadKey(const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	if (!AcShellGamepad::IsPadKey(Key) || !PadShell)
	{
		return false;
	}
	const FIntPoint Way = AcShellGamepad::FindDirection(Key);
	if (!Shell.bShowingSettings && !Shell.bShowingCredits && Way.Y != 0)
	{
		TArray<UWidget*> Column;
		for (UPanelWidget* const Panel : {static_cast<UPanelWidget*>(RootPanel.Get()), static_cast<UPanelWidget*>(QuitRecoveryPanel.Get())})
		{
			for (UWidget* const Child : Panel && Panel->GetVisibility() != ESlateVisibility::Collapsed ? Panel->GetAllChildren() : TArray<UWidget*>())
			{
				if (Child->IsA<UAcUiButton>())
				{
					Column.Add(Child);
				}
			}
		}
		return StepInColumn(FindUsable(Column), Way.Y, KeyEvent.IsRepeat());
	}
	return IsPadOnPages() ? HandlePadKeyOnPages(KeyEvent) : HandlePadKeyElsewhere(Way);
}

bool UAcSettingsWidget::HandlePadKeyElsewhere(const FIntPoint& Way)
{
	// A question over the pages, or one of their pickers.
	const TSharedPtr<SWidget> Root = Shell.bShowingSettings && Way != FIntPoint::ZeroValue && !IsBrightnessCalibrationOpen() &&
		!IsThemePickerOpen() ? GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	const TSharedPtr<SWidget> Next = Root && AcShellGamepad::IsUnder(Focused, *Root)
		? AcShellGamepad::FindBeside(*Root, Focused.ToSharedRef(), Way) : nullptr;
	if (Next)
	{
		AcShellGamepad::FocusWidget(Next.ToSharedRef());
	}
	return Next.IsValid();
}

bool UAcSettingsWidget::HandlePadKeyOnPages(const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	const bool bRepeat = KeyEvent.IsRepeat();
	PadPane->Follow();
	const bool bEntered = PadPane->IsEntered();
	const TArray<TPair<FName, UWidget*>> Categories = ListCategories({InterfaceButton, PresentationButton, GraphicsButton, ControlsButton,
		GamepadButton, AccessibilityButton, AudioButton, GameplayButton});
	const auto Enter = [this](FName Category)
	{
		if (IsSearching() || Shell.ActiveCategory != Category)
		{
			SetCategory(Category);
		}
		if (!PadPane->EnterFirst())
		{
			FocusActiveCategoryButton();
		}
	};

	if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder)
	{
		const int32 Current = FMath::Max(0, Categories.IndexOfByPredicate(
			[this](const TPair<FName, UWidget*>& Each) { return Each.Key == Shell.ActiveCategory; }));
		const FName Next = Categories[AcShellGamepad::StepInColumn(Current, Categories.Num(),
			Key == EKeys::Gamepad_LeftShoulder ? -1 : 1, bRepeat)].Key;
		if (bEntered)
		{
			Enter(Next);
		}
		else
		{
			SetCategory(Next);
			FocusActiveCategoryButton();
		}
		return true;
	}
	if (Key == EKeys::Gamepad_FaceButton_Top)
	{
		if (!bRepeat && static_cast<FAcSettingsPadShell&>(*PadShell).CanApply())
		{
			ApplyButton->OnClicked.Broadcast();
		}
		return true;
	}
	if (bEntered)
	{
		return HandlePadKeyInPane(KeyEvent);
	}

	const FIntPoint Way = AcShellGamepad::FindDirection(Key);
	TArray<UWidget*> Rail;
	for (const TPair<FName, UWidget*>& Each : Categories)
	{
		Rail.Add(Each.Value);
	}
	if (const int32 Category = FindFocused(Rail); Category != INDEX_NONE)
	{
		if ((Key == EKeys::Gamepad_FaceButton_Bottom && !bRepeat) || Way.X > 0)
		{
			Enter(Categories[Category].Key);
			return true;
		}
		return Way.Y != 0 ? StepInColumn(Rail, Way.Y, bRepeat) : Way.X != 0 || Key == EKeys::Gamepad_FaceButton_Bottom;
	}
	const TArray<UWidget*> Actions = FindUsable({DefaultsButton, CancelButton, ApplyButton});
	if (const int32 Action = FindFocused(Actions); Action != INDEX_NONE)
	{
		if (Way.X != 0)
		{
			const int32 Next = FMath::Clamp(Action + Way.X, 0, Actions.Num() - 1);
			AcShellGamepad::FocusWidget(Actions[Next]->TakeWidget());
		}
		else if (Way.Y < 0 && !PadPane->EnterLast())
		{
			FocusActiveCategoryButton();
		}
		else if (Key == EKeys::Gamepad_FaceButton_Right)
		{
			FocusActiveCategoryButton();
			return true;
		}
		return Way != FIntPoint::ZeroValue;
	}
	if (IsSearchFieldFocused())
	{
		if (Way.Y > 0 || Way.X < 0 || (Key == EKeys::Gamepad_FaceButton_Right && !IsSearching()))
		{
			if (Way.Y <= 0 || !PadPane->EnterFirst())
			{
				FocusActiveCategoryButton();
			}
			return true;
		}
		return Way != FIntPoint::ZeroValue;
	}
	return HandlePadKeyElsewhere(Way);
}

bool UAcSettingsWidget::HandlePadKeyInPane(const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	const bool bRepeat = KeyEvent.IsRepeat();
	const FIntPoint Way = AcShellGamepad::FindDirection(Key);
	if (Way.X != 0)
	{
		PadPane->Change(Way.X, bRepeat);
	}
	else if (Way.Y != 0)
	{
		// Held, it stops at the list's ends; a new press goes on to the search field or the buttons under the page.
		if (!PadPane->Step(Way.Y) && !bRepeat)
		{
			const TArray<UWidget*> Actions = FindUsable({ApplyButton, CancelButton, DefaultsButton});
			if (Way.Y < 0)
			{
				FocusSearchField();
			}
			else if (!Actions.IsEmpty())
			{
				AcShellGamepad::FocusWidget(Actions[0]->TakeWidget());
			}
			PadPane->LetGo();
		}
	}
	else if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		if (!bRepeat)
		{
			PadPane->Press();
		}
	}
	else if (Key == EKeys::Gamepad_FaceButton_Left)
	{
		if (!bRepeat)
		{
			ClearFocusedBinding();
		}
	}
	else if (Key == EKeys::Gamepad_FaceButton_Right)
	{
		// A question in the page is answered no, and a search is cleared, before the page is left.
		if (IsSearching())
		{
			return false;
		}
		if (DismissLayoutPrompts() || DismissBindingProfileName())
		{
			PadPane->Follow();
			return true;
		}
		FocusActiveCategoryButton();
		PadPane->LetGo();
	}
	else
	{
		return false;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
