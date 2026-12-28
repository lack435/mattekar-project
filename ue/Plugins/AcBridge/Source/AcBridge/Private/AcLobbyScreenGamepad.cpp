// The server lobby by gamepad (#9506): A chooses, B goes back, the bumpers change page, and the D-pad goes to what lies
// that way. Everything here waits for ac.Gamepad (AcShellGamepad.h).

#include "AcLobbyScreen.h"

#include "AcCharacterSceneDomain.h"
#include "AcShellGamepad.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"

#include "Components/ScrollBox.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "MattekarLobby"

class FAcLobbyPadShell final : public IAcGamepadShell
{
public:
	explicit FAcLobbyPadShell(UAcLobbyScreen& InScreen) : Screen(InScreen) {}

	UUserWidget& GetShellWidget() override { return Screen; }
	void RestoreGamepadFocus() override { Screen.FocusPadPage(); }
	/** The other pages' lists keep the stick. */
	bool TurnsFigure() const override { return Screen.GetPage() == EAcLobbyPage::Play && Screen.FindSceneToTurn(); }

	TArray<FAcGamepadHint> GetGamepadHints() const override
	{
		TArray<FAcGamepadHint> Hints;
		Hints.Add({EKeys::Gamepad_FaceButton_Bottom,
			Screen.IsTextFieldFocused() || (Screen.BrowseSearch && Screen.BrowseSearch->HasKeyboardFocus())
				? LOCTEXT("PadType", "Type") : LOCTEXT("PadSelect", "Select")});
		if (Screen.GetPage() != EAcLobbyPage::Play)
		{
			Hints.Add({EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadBack", "Back")});
		}
		Hints.Add({EKeys::Gamepad_LeftShoulder, LOCTEXT("PadPage", "Page"), EKeys::Gamepad_RightShoulder});
		if (TurnsFigure())
		{
			Hints.Add({EKeys::Gamepad_Right2D, LOCTEXT("PadTurn", "Turn")});
		}
		Hints.Add({EKeys::Gamepad_Special_Right, LOCTEXT("PadMenu", "Menu")});
		return Hints;
	}

	/** The page's list and the row it has selected, if any. */
	UScrollBox* FindList(UAcUiListRow*& OutSelected) const
	{
		const TArray<TObjectPtr<UAcUiListRow>>* Rows = nullptr;
		UScrollBox* List = nullptr;
		switch (Screen.GetPage())
		{
		case EAcLobbyPage::Play: List = Screen.PlayList; Rows = &Screen.PlayRows; break;
		case EAcLobbyPage::Browse: List = Screen.BrowseList; Rows = &Screen.BrowseRows; break;
		case EAcLobbyPage::Servers: List = Screen.ServersList; Rows = &Screen.ServersRows; break;
		default: List = Screen.AccountsList; Rows = &Screen.AccountsRows; break;
		}
		const TObjectPtr<UAcUiListRow>* const Selected = Rows->FindByPredicate(
			[](const UAcUiListRow* Row) { return Row && Row->IsVisible() && Row->IsSelected(); });
		OutSelected = Selected ? Selected->Get() : nullptr;
		return List;
	}

private:
	UAcLobbyScreen& Screen;
};

void UAcLobbyScreen::StartPad()
{
	PadShell = MakeShared<FAcLobbyPadShell>(*this);
	AcShellGamepad::Register(*PadShell);
}

void UAcLobbyScreen::StopPad()
{
	if (PadShell)
	{
		AcShellGamepad::Unregister(*PadShell);
		PadShell.Reset();
	}
}

void UAcLobbyScreen::TickPad(float DeltaSeconds)
{
	const float Stick = PadShell && PadShell->TurnsFigure() ? static_cast<float>(AcShellGamepad::GetFigureStick().X) : 0.0f;
	if (UAcCharacterSceneDomain* Scene = Stick != 0.0f ? FindSceneToTurn() : nullptr)
	{
		Scene->TurnFigure(FAcCharacterFigureTurn::FindStickDegrees(Stick, DeltaSeconds));
	}
}

void UAcLobbyScreen::FocusPadPage()
{
	UAcUiListRow* Selected = nullptr;
	static_cast<FAcLobbyPadShell&>(*PadShell).FindList(Selected);
	if (Selected && (Page != EAcLobbyPage::Play || !PlayButton || !PlayButton->GetIsEnabled()))
	{
		FocusControl(Selected);
		return;
	}
	FocusPage();
}

bool UAcLobbyScreen::HandlePadKey(const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	const TSharedPtr<SWidget> Root = GetCachedWidget();
	if (!AcShellGamepad::IsPadKey(Key) || !PadShell || !Root)
	{
		return false;
	}
	if (Key == EKeys::Gamepad_FaceButton_Right)
	{
		// From the first page there is nowhere back to; Start opens the menu.
		DismissForEscape();
		return true;
	}
	const FIntPoint Direction = AcShellGamepad::FindDirection(Key);
	const bool bAlongTabs = Direction.X != 0 && Tabs && Tabs->HasFocusedDescendants();
	if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder || bAlongTabs)
	{
		const int32 Count = static_cast<int32>(EAcLobbyPage::Count);
		const int32 Step = Key == EKeys::Gamepad_LeftShoulder || Direction.X < 0 ? Count - 1 : 1;
		ShowPage(static_cast<EAcLobbyPage>((static_cast<int32>(Page) + Step) % Count));
		UWidget* const Tab = bAlongTabs ? Tabs->GetTabButton(static_cast<int32>(Page)) : nullptr;
		if (Tab)
		{
			// Along the tabs, so on to the next one.
			FocusControl(Tab);
		}
		else
		{
			FocusPadPage();
		}
		return true;
	}
	UAcUiListRow* Selected = nullptr;
	const UScrollBox* const List = static_cast<FAcLobbyPadShell&>(*PadShell).FindList(Selected);
	const TSharedPtr<SWidget> ListWidget = List ? List->GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	const bool bOnSelected = Selected && Selected->HasKeyboardFocus();
	if (Key == EKeys::Gamepad_FaceButton_Bottom && bOnSelected)
	{
		// The selected row's own action, as a double click's: play it, add it, or edit it.
		if (!KeyEvent.IsRepeat())
		{
			if (Page == EAcLobbyPage::Play && PlayButton->GetIsEnabled())
			{
				HandlePlay();
			}
			else if (Page != EAcLobbyPage::Play)
			{
				FocusControl(Page == EAcLobbyPage::Browse ? static_cast<UWidget*>(BrowseAddButton)
					: Page == EAcLobbyPage::Servers ? ServerNameField : AccountNameField);
			}
		}
		return true;
	}
	if (Direction == FIntPoint::ZeroValue)
	{
		return false;
	}
	if (!Focused || Focused == Root || !AcShellGamepad::IsUnder(Focused, *Root))
	{
		FocusPadPage();
		return true;
	}
	for (const UAcUiDropdown* Dropdown : {PlayAccount.Get(), ServerEmulator.Get(), ServerDataFolder.Get()})
	{
		if (Direction.X != 0 && Dropdown && Dropdown->HasKeyboardFocus())
		{
			// The box chooses with them.
			return false;
		}
	}
	if (Direction.Y != 0 && bOnSelected && MoveSelection(Direction.Y))
	{
		UAcUiListRow* Now = nullptr;
		static_cast<FAcLobbyPadShell&>(*PadShell).FindList(Now);
		if (Now && Now != Selected)
		{
			FocusControl(Now);
			return true;
		}
	}
	TSharedPtr<SWidget> Beside = AcShellGamepad::FindBeside(*Root, Focused.ToSharedRef(), Direction);
	if (!Beside && !KeyEvent.IsRepeat())
	{
		Beside = AcShellGamepad::FindRound(*Root, Focused.ToSharedRef(), Direction.Y);
	}
	if (Beside && Selected && ListWidget && AcShellGamepad::IsUnder(Beside, *ListWidget) &&
		!AcShellGamepad::IsUnder(Focused, *ListWidget))
	{
		// A list is entered at its selection.
		Beside = Selected->GetCachedWidget();
	}
	const TSharedPtr<SWidget> TabLine = Tabs ? Tabs->GetCachedWidget() : nullptr;
	if (Beside && TabLine && AcShellGamepad::IsUnder(Beside, *TabLine))
	{
		// The tabs are entered at the page on show.
		if (UWidget* const Tab = Tabs->GetTabButton(static_cast<int32>(Page)))
		{
			FocusControl(Tab);
			return true;
		}
	}
	if (Beside)
	{
		AcShellGamepad::FocusWidget(Beside.ToSharedRef());
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
