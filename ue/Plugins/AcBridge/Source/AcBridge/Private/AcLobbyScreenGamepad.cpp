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
	int32 GetGamepadPage() const override { return static_cast<int32>(Screen.GetPage()); }
	/** The other pages' lists keep the stick. */
	bool TurnsFigure() const override { return Screen.GetPage() == EAcLobbyPage::Play && !Screen.FolderWaitShown && Screen.FindSceneToTurn(); }

	TArray<FAcGamepadHint> GetGamepadHints() const override
	{
		TArray<FAcGamepadHint> Hints;
		if (Screen.FolderWaitShown)
		{
			Hints.Add({EKeys::Gamepad_FaceButton_Bottom, LOCTEXT("PadSelect", "Select")});
			Hints.Add({EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadBack", "Back")});
			return Hints;
		}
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

	/** The page's list and the row the pad enters it at: the selected one, else the first. Null without rows. */
	UScrollBox* FindList(UAcUiListRow*& OutEntry) const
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
		const TObjectPtr<UAcUiListRow>* const Entry = Selected ? Selected
			: Rows->FindByPredicate([](const UAcUiListRow* Row) { return Row && Row->IsVisible(); });
		OutEntry = Entry ? Entry->Get() : nullptr;
		return List;
	}

	UWidget* FindTab() const { return Screen.Tabs ? Screen.Tabs->GetTabButton(static_cast<int32>(Screen.GetPage())) : nullptr; }
	/** Where the pad starts on the page: its row, else its first control that takes the focus, else its tab. */
	UWidget* FindEntry() const
	{
		UAcUiListRow* Row = nullptr;
		FindList(Row);
		// Without rows the tab keeps the pad that came along the tabs, so that it can go on along them.
		if (Row || bAlongTabs)
		{
			return Row ? Row : FindTab();
		}
		switch (Screen.GetPage())
		{
		case EAcLobbyPage::Play: return Screen.PlayButton && Screen.PlayButton->GetIsEnabled() ? Screen.PlayButton.Get() : FindTab();
		case EAcLobbyPage::Browse:
			return Screen.BrowseRefreshButton && Screen.BrowseRefreshButton->GetIsEnabled() ? Screen.BrowseRefreshButton.Get() : FindTab();
		case EAcLobbyPage::Servers: return Screen.ServerNameField;
		default: return Screen.AccountNameField;
		}
	}

	/** Frames since the page took the focus; unset once its entry has it for good, or the player pressed on. */
	TOptional<int32> EntryFrames;
	/** The page came by left or right on the tabs or in a list. */
	bool bAlongTabs = false;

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
	if (!PadShell)
	{
		return;
	}
	FAcLobbyPadShell& Pad = static_cast<FAcLobbyPadShell&>(*PadShell);
	TOptional<int32>& EntryFrames = Pad.EntryFrames;
	if (!EntryFrames || !AcShellGamepad::IsLeading() || FolderWaitShown)
	{
		EntryFrames.Reset();
		return;
	}
	// A list just shown is laid out in the next frame, and the community list may still be on its way.
	static constexpr int32 LaidOut = 2;
	const UWidget* const Entry = Pad.FindEntry();
	const TSharedPtr<SWidget> Slate = Entry && Entry != Pad.FindTab() ? Entry->GetCachedWidget() : nullptr;
	if (++EntryFrames.GetValue() >= LaidOut && Slate)
	{
		AcShellGamepad::FocusWidget(Slate.ToSharedRef());
		EntryFrames.Reset();
	}
}

void UAcLobbyScreen::FocusPage(EFocusCause Cause)
{
	if (AcShellGamepad::IsLeading() && PadShell)
	{
		FocusPadPage();
		return;
	}
	if (FocusFolderWait())
	{
		return;
	}
	if (Page == EAcLobbyPage::Play && PlayButton && PlayButton->GetIsEnabled())
	{
		FocusControl(PlayButton, Cause);
		return;
	}
	FocusControl(Tabs ? Tabs->GetTabButton(static_cast<int32>(Page)) : nullptr, Cause);
}

void UAcLobbyScreen::FocusPadPage(bool bAlongTabs)
{
	if (FocusFolderWait())
	{
		return;
	}
	FAcLobbyPadShell& Pad = static_cast<FAcLobbyPadShell&>(*PadShell);
	Pad.EntryFrames = 0;
	Pad.bAlongTabs = bAlongTabs;
	FocusControl(Pad.FindEntry());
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
	FAcLobbyPadShell& Pad = static_cast<FAcLobbyPadShell&>(*PadShell);
	Pad.EntryFrames.Reset();
	const FIntPoint Direction = AcShellGamepad::FindDirection(Key);
	const bool bOnTabs = Tabs && Tabs->HasFocusedDescendants();
	if (Direction != FIntPoint::ZeroValue && !AcShellGamepad::IsLeading() &&
		(bOnTabs || (PlayButton && PlayButton->HasKeyboardFocus())))
	{
		// The pad's first press, with the focus where the page put it for the keyboard: on to the pad's own place.
		FocusPadPage();
		return true;
	}
	UAcUiListRow* Entry = nullptr;
	const UScrollBox* const List = Pad.FindList(Entry);
	const TSharedPtr<SWidget> ListWidget = List ? List->GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	const bool bInList = ListWidget && AcShellGamepad::IsUnder(Focused, *ListWidget);
	// The tabs and the page's list are one place for left and right: each press is another page, with its own list.
	const bool bAlongTabs = Direction.X != 0 && (bOnTabs || bInList);
	if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder || bAlongTabs)
	{
		const int32 Count = static_cast<int32>(EAcLobbyPage::Count);
		const int32 Step = Key == EKeys::Gamepad_LeftShoulder || Direction.X < 0 ? Count - 1 : 1;
		ShowPage(static_cast<EAcLobbyPage>((static_cast<int32>(Page) + Step) % Count));
		FocusPadPage(bAlongTabs);
		return true;
	}
	const bool bOnSelected = Entry && Entry->IsSelected() && Entry->HasKeyboardFocus();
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
		Pad.FindList(Now);
		if (Now && Now != Entry)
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
	const TSharedPtr<SWidget> TabLine = Tabs ? Tabs->GetCachedWidget() : nullptr;
	const bool bToTabs = Beside && TabLine && AcShellGamepad::IsUnder(Beside, *TabLine);
	if (Page == EAcLobbyPage::Play && Entry && Direction.Y != 0)
	{
		// On Play the servers stand between the tabs and the account, wherever the layout puts them.
		if (bInList && Direction.Y > 0 && !AcShellGamepad::IsUnder(Beside, *ListWidget))
		{
			UWidget* const Below = PlayAccount && PlayAccount->GetIsEnabled() ? static_cast<UWidget*>(PlayAccount) : PlayButton;
			FocusControl(Below);
			return true;
		}
		if (!bInList && (bOnTabs ? Direction.Y > 0 : bToTabs))
		{
			FocusControl(Entry);
			return true;
		}
	}
	if (Beside && Entry && ListWidget && !bInList && AcShellGamepad::IsUnder(Beside, *ListWidget))
	{
		// A list is entered at its selection.
		Beside = Entry->GetCachedWidget();
	}
	if (bToTabs)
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
