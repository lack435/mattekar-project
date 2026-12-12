#include "AcChatDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChat.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiKitConformance.h"
#include "AcUiModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P3: Chat's tabs on the kit. The domain follows the layout profile's tab list and each tab's
// detached state, counts unread lines per tab, and records the player's edits (never tooling's); the
// windows show its strip, the tab menu, the filter menu and the rename menu.

namespace AcChatWindowTests
{
	constexpr uint32 Gid = 0x50000007u;

	/** A Chat domain on a test viewport, its window manager on a profile under a transient root. */
	struct FChatFixture
	{
		FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ChatTabs"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		UAcChatDomain* Domain = NewObject<UAcChatDomain>();
		UAcUiModel* Model = NewObject<UAcUiModel>();

		static FAcLocalAccountScope Scope()
		{
			FAcLocalAccountScope Result;
			Result.Token = TEXT("v1-00000000000000c7");
			Result.bWritable = true;
			return Result;
		}

		FString CharacterPath() const
		{
			return FPaths::Combine(Root, TEXT("Accounts"), Scope().Token, TEXT("Layout"), FString::Printf(TEXT("%08X.json"), Gid));
		}

		/** Open with a character file holding PanelsJson (the body of "panels"), or none. */
		void Open(const FString& PanelsJson = FString())
		{
			if (!PanelsJson.IsEmpty())
			{
				FFileHelper::SaveStringToFile(FString::Printf(
					TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":true,\"panels\":{%s}}"), *PanelsJson),
					*CharacterPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			}
			Manager->GetLayoutProfiles().SetRoot(Root);
			Manager->ActivateLayoutProfile(Scope(), Gid);
			Domain->BindUiModel(Model);
			Domain->BindForTesting(Viewport.World, Manager);
			Domain->EnsureWindowsForTesting();
		}

		~FChatFixture()
		{
			UAcUiContextMenu::CloseOpenMenu();
			Domain->OnBridgeLost();
			Domain->BindUiModel(nullptr);
			Manager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		UAcChatWidget* Chat() const { return Domain->GetPrimaryWindow(); }

		UAcUiTabStrip* Strip(const UAcChatWidget& Window) const
		{
			return Cast<UAcUiTabStrip>(Window.WidgetTree->FindWidget(TEXT("ChatTabs")));
		}

		TArray<FString> Labels(const UAcChatWidget& Window) const
		{
			TArray<FString> Result;
			if (const UAcUiTabStrip* Tabs = Strip(Window))
			{
				for (const FText& Label : Tabs->GetLabels())
				{
					Result.Add(Label.ToString());
				}
			}
			return Result;
		}

		UAcUiContextMenu* Menu(const UAcChatWidget& Window, const TCHAR* Name) const
		{
			return Cast<UAcUiContextMenu>(Window.WidgetTree->FindWidget(Name));
		}

		UWidget* Control(const UAcChatWidget& Window, const TCHAR* QualifiedName) const
		{
			return AcUiKitChrome::Resolve(*Window.WidgetTree, nullptr, QualifiedName);
		}

		FString LogText(const UAcChatWidget& Window) const
		{
			return Window.GetShownLogText();
		}

		/** Choose the open tab menu's entry Key, as a click on it does. */
		static bool Choose(UAcUiContextMenu& TabMenu, FName Key)
		{
			for (const FAcUiMenuItem& Item : TabMenu.GetItems())
			{
				if (Item.Payload.Key == Key && Item.bEnabled)
				{
					TabMenu.Close();
					TabMenu.OnItemChosen().Broadcast(TabMenu, Item.Payload);
					return true;
				}
			}
			return false;
		}

		static const FAcUiMenuItem* Item(const UAcUiContextMenu& TabMenu, FName Key)
		{
			return TabMenu.GetItems().FindByPredicate([Key](const FAcUiMenuItem& Candidate)
			{
				return Candidate.Payload.Key == Key;
			});
		}
	};

	FAcUiChatMessage Speech(const TCHAR* Text, bool bTell = false)
	{
		FAcUiChatMessage Message;
		Message.SenderName = TEXT("Ann");
		Message.Text = Text;
		Message.bDirect = bTell;
		return Message;
	}

	FAcUiSystemMessage System(const TCHAR* Text, int32 ChatType = 0x1A)
	{
		FAcUiSystemMessage Message;
		Message.Text = Text;
		Message.ChatType = ChatType;
		return Message;
	}

	FAcUiCombatHit Hit(int32 Amount)
	{
		FAcUiCombatHit Result;
		Result.bOutgoing = true;
		Result.Name = TEXT("Drudge");
		Result.Amount = Amount;
		return Result;
	}
}

// The strip shows the profile's tabs in its order (else the defaults); a tab whose Chat.<id> entry is
// detached is its own window, the legacy Chat.Combat entry included; a reset brings the defaults back
// and closes the tab windows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabsFollowProfileTest,
	"Mattekar.UI.Chat.TabsFollowProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabsFollowProfileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	{
		FChatFixture Fixture;
		Fixture.Open();
		if (!TestNotNull(TEXT("the Chat window"), Fixture.Chat()))
		{
			return false;
		}
		TestEqual(TEXT("no tab list: the defaults"), Fixture.Labels(*Fixture.Chat()), TArray<FString>{TEXT("Chat"), TEXT("Combat")});
		TestFalse(TEXT("and no tab window"), Fixture.Domain->IsCombatWindowPresent());
	}
	{
		FChatFixture Fixture;
		Fixture.Open(TEXT(R"("Chat.Combat":{"detached":true,"anchor":[0.5,0.5]})"));
		TestTrue(TEXT("a legacy detached Chat.Combat is the Combat tab's window"), Fixture.Domain->IsCombatWindowPresent());
		TestEqual(TEXT("and the strip shows Chat alone"), Fixture.Labels(*Fixture.Chat()), TArray<FString>{TEXT("Chat")});
	}
	FChatFixture Fixture;
	Fixture.Open(TEXT(R"("Chat":{"tabs":[{"id":"t0000000a","name":"Tells","filters":["chat.tell"]},)")
		TEXT(R"({"id":"Main","name":"Chat","filters":["chat"]},{"id":"Combat","name":"Combat","filters":["combat"]}]},)")
		TEXT(R"("Chat.t0000000a":{"detached":true,"anchor":[0.4,0.4]})"));
	UAcChatWidget* Tells = Fixture.Domain->FindTabWindow(TEXT("t0000000a"));
	TestTrue(TEXT("a detached player tab is its own window"), Tells != nullptr && Tells->GetHudPanelId() == FName(TEXT("Chat.t0000000a")));
	TestEqual(TEXT("the strip shows the attached tabs in the list's order"), Fixture.Labels(*Fixture.Chat()),
		TArray<FString>{TEXT("Chat"), TEXT("Combat")});
	if (Tells != nullptr)
	{
		TestEqual(TEXT("the tab's window shows its own tab"), Fixture.Labels(*Tells), TArray<FString>{TEXT("Tells")});
	}
	FString Message;
	TestTrue(TEXT("a reset"), Fixture.Manager->RunLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault, 0u, Message));
	TestNull(TEXT("closes the tab's window"), Fixture.Domain->FindTabWindow(TEXT("t0000000a")));
	TestEqual(TEXT("and shows the defaults"), Fixture.Labels(*Fixture.Chat()), TArray<FString>{TEXT("Chat"), TEXT("Combat")});
	return true;
}

// Unread: a line counts on every attached tab that shows it and is not on view (the strip shows the
// count); a tab's own window counts nothing (the P0 rule); a system line counts on Main while Combat is
// on view and never on Combat. (Combat counts here by the player's choice: #2621 makes it off by default.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatUnreadCountsTest,
	"Mattekar.UI.Chat.UnreadCounts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatUnreadCountsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	FChatFixture Fixture;
	Fixture.Open();
	UAcUiTabStrip* Strip = Fixture.Chat() != nullptr ? Fixture.Strip(*Fixture.Chat()) : nullptr;
	if (!TestNotNull(TEXT("the Chat window's strip"), Strip))
	{
		return false;
	}
	Fixture.Domain->SetTabCountsUnread(AcChatTabs::CombatTabId, true);
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("hail")));
	Fixture.Model->OnCombatHit.Broadcast(Hit(5));
	Fixture.Model->OnCombatHit.Broadcast(Hit(6));
	TestEqual(TEXT("the tab on view counts nothing"), Fixture.Domain->GetUnreadCount(AcChatTabs::MainTabId), 0);
	TestEqual(TEXT("Combat counts its two hits"), Fixture.Domain->GetUnreadCount(AcChatTabs::CombatTabId), 2);
	TestEqual(TEXT("and shows them on its tab"), Strip->GetTabItemCount(1), 2);
	TestEqual(TEXT("Chat's tab shows none"), Strip->GetTabItemCount(0), -1);
	TestFalse(TEXT("no tell, no alert on Combat"), Strip->IsTabAlerted(1));

	Fixture.Domain->SelectTab(AcChatTabs::CombatTabId);
	TestEqual(TEXT("showing Combat clears its count"), Strip->GetTabItemCount(1), -1);
	Fixture.Model->OnSystemMessage.Broadcast(System(TEXT("Re is already at full health!")));
	TestEqual(TEXT("a system line counts on Chat"), Fixture.Domain->GetUnreadCount(AcChatTabs::MainTabId), 1);
	TestEqual(TEXT("never on Combat"), Fixture.Domain->GetUnreadCount(AcChatTabs::CombatTabId), 0);
	TestFalse(TEXT("nor shows there"), Fixture.LogText(*Fixture.Chat()).Contains(TEXT("full health")));
	TestFalse(TEXT("a system line does not mark Chat"), Strip->IsTabAlerted(0));
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("psst"), true));
	TestTrue(TEXT("an unread tell marks Chat's tab"), Fixture.Domain->HasTellAlert(AcChatTabs::MainTabId) &&
		Strip->IsTabAlerted(0));
	TestFalse(TEXT("never the tab on view"), Strip->IsTabAlerted(1));
	Fixture.Domain->SelectTab(AcChatTabs::MainTabId);
	TestFalse(TEXT("viewing Chat clears the mark"), Fixture.Domain->HasTellAlert(AcChatTabs::MainTabId) ||
		Strip->IsTabAlerted(0));
	Fixture.Domain->SelectTab(AcChatTabs::CombatTabId);
	Fixture.Model->OnSystemMessage.Broadcast(System(TEXT("You tell Ann, \"hi\""), 0x04));
	TestTrue(TEXT("a sent tell is a tell too"), Strip->IsTabAlerted(0));

	Fixture.Domain->SelectTab(AcChatTabs::MainTabId);
	TestTrue(TEXT("Combat pops out"), Fixture.Domain->DetachTab(AcChatTabs::CombatTabId, nullptr));
	Fixture.Model->OnCombatHit.Broadcast(Hit(7));
	TestEqual(TEXT("its window shows the hit, and nothing counts it"), Fixture.Domain->GetUnreadCount(AcChatTabs::CombatTabId), 0);
	UAcChatWidget* Combat = Fixture.Domain->FindTabWindow(AcChatTabs::CombatTabId);
	TestTrue(TEXT("the window shows every hit"), Combat != nullptr && Fixture.LogText(*Combat).EndsWith(TEXT("for 7 damage.")));
	return true;
}

// #2621: the tab menu's "Show unread lines" / "Hide unread lines" (#2657's words; on the Chat window and a
// detached one). Combat counts nothing by default; a tab that does not count shows no count and no tell
// mark; turned back on, it counts lines from then on (the ones it missed stay uncounted). The player's
// choice is recorded as the tab's `countUnread` (tooling's never), and a file's choice wins over the default.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatUnreadToggleTest,
	"Mattekar.UI.Chat.UnreadToggle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatUnreadToggleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	const FName CountUnread(TEXT("CountUnread"));
	{
		FChatFixture Fixture;
		Fixture.Open();
		UAcChatDomain& Domain = *Fixture.Domain;
		UAcChatWidget* Chat = Fixture.Chat();
		UAcUiTabStrip* Strip = Chat != nullptr ? Fixture.Strip(*Chat) : nullptr;
		UAcUiContextMenu* TabMenu = Chat != nullptr ? Fixture.Menu(*Chat, TEXT("ChatTabMenu")) : nullptr;
		if (!TestTrue(TEXT("the Chat window, its strip and its menu"), Strip != nullptr && TabMenu != nullptr))
		{
			return false;
		}
		Fixture.Model->OnCombatHit.Broadcast(Hit(5));
		Fixture.Model->OnCombatHit.Broadcast(Hit(6));
		TestEqual(TEXT("Combat counts nothing by default"), Domain.GetUnreadCount(AcChatTabs::CombatTabId), 0);
		TestEqual(TEXT("and its tab shows no count"), Strip->GetTabItemCount(1), -1);

		Chat->OpenTabMenu(AcChatTabs::CombatTabId, FVector2D(200.0, 700.0));
		const FAcUiMenuItem* Entry = FChatFixture::Item(*TabMenu, CountUnread);
		TestTrue(TEXT("Combat's menu offers Show unread lines"), Entry != nullptr && Entry->bEnabled &&
			Entry->Label.ToString() == TEXT("Show unread lines"));
		TestTrue(TEXT("choosing it"), FChatFixture::Choose(*TabMenu, CountUnread));
		TestTrue(TEXT("turns counting on"), AcChatTabs::CountsUnread(*Domain.FindTab(AcChatTabs::CombatTabId)));
		TestEqual(TEXT("the hits it missed stay uncounted"), Domain.GetUnreadCount(AcChatTabs::CombatTabId), 0);
		Fixture.Model->OnCombatHit.Broadcast(Hit(7));
		TestEqual(TEXT("a new hit counts"), Strip->GetTabItemCount(1), 1);

		Domain.SelectTab(AcChatTabs::CombatTabId);
		Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("hail")));
		Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("psst"), true));
		TestTrue(TEXT("Chat counts its lines and marks a tell"), Domain.GetUnreadCount(AcChatTabs::MainTabId) == 2 &&
			Strip->IsTabAlerted(0));
		Chat->OpenTabMenu(AcChatTabs::MainTabId, FVector2D(200.0, 700.0));
		Entry = FChatFixture::Item(*TabMenu, CountUnread);
		TestTrue(TEXT("Chat's menu offers Hide unread lines"), Entry != nullptr &&
			Entry->Label.ToString() == TEXT("Hide unread lines"));
		TestTrue(TEXT("choosing it"), FChatFixture::Choose(*TabMenu, CountUnread));
		TestTrue(TEXT("clears its count and mark at once"), Strip->GetTabItemCount(0) == -1 && !Strip->IsTabAlerted(0) &&
			!Domain.HasTellAlert(AcChatTabs::MainTabId));
		Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("again"), true));
		TestTrue(TEXT("and it counts nothing more"), Domain.GetUnreadCount(AcChatTabs::MainTabId) == 0 &&
			!Strip->IsTabAlerted(0));

		TArray<FAcLayoutChatTab> Recorded;
		TestTrue(TEXT("both choices are recorded"), Fixture.Manager->GetChatTabs(Recorded) && Recorded.Num() == 2 &&
			Recorded[0].CountUnread == TOptional<bool>(false) && Recorded[1].CountUnread == TOptional<bool>(true));

		// A detached window's tab menu has the entry too.
		Domain.SelectTab(AcChatTabs::MainTabId);
		TestTrue(TEXT("Combat pops out"), Domain.DetachTab(AcChatTabs::CombatTabId, nullptr));
		UAcChatWidget* Combat = Domain.FindTabWindow(AcChatTabs::CombatTabId);
		UAcUiContextMenu* CombatMenu = Combat != nullptr ? Fixture.Menu(*Combat, TEXT("ChatTabMenu")) : nullptr;
		if (TestNotNull(TEXT("the Combat window's menu"), CombatMenu))
		{
			Combat->OpenTabMenu(AcChatTabs::CombatTabId, FVector2D(600.0, 300.0));
			const FAcUiMenuItem* DetachedEntry = FChatFixture::Item(*CombatMenu, CountUnread);
			TestTrue(TEXT("reads Hide unread lines there too"), DetachedEntry != nullptr &&
				DetachedEntry->Label.ToString() == TEXT("Hide unread lines"));
			TestTrue(TEXT("and hides them"), FChatFixture::Choose(*CombatMenu, CountUnread) &&
				!AcChatTabs::CountsUnread(*Domain.FindTab(AcChatTabs::CombatTabId)));
		}
		{
			const FAcUiToolingLayoutScope ToolingLayout;
			Domain.SetTabCountsUnread(AcChatTabs::CombatTabId, true);
		}
		Fixture.Manager->GetChatTabs(Recorded);
		TestTrue(TEXT("tooling's toggle records nothing"), Recorded.Num() == 2 &&
			Recorded[1].CountUnread == TOptional<bool>(false));
	}
	{
		// The file's choice wins over the default, either way.
		FChatFixture Fixture;
		Fixture.Open(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat"],"countUnread":false},)")
			TEXT(R"({"id":"Combat","name":"Combat","filters":["combat"],"countUnread":true}]})"));
		Fixture.Model->OnCombatHit.Broadcast(Hit(5));
		TestEqual(TEXT("a saved Combat that counts, counts"), Fixture.Domain->GetUnreadCount(AcChatTabs::CombatTabId), 1);
		Fixture.Domain->SelectTab(AcChatTabs::CombatTabId);
		Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("hail")));
		TestEqual(TEXT("a saved Chat that does not, does not"), Fixture.Domain->GetUnreadCount(AcChatTabs::MainTabId), 0);
	}
	return true;
}

// #7805: the tab menu's "Show timestamps" / "Hide timestamps". Turned on, the tab shows each new line's local
// arrival time before it (the lines it already showed stay unstamped) and another tab shows none; turned off, none.
// The choice is recorded as the tab's `timestamps`, and a tab read on with it stamps its lines.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTimestampToggleTest,
	"Mattekar.UI.Chat.TimestampToggle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTimestampToggleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	const FName Timestamps(TEXT("Timestamps"));
	const auto IsStamped = [](const FString& Text)
	{
		// "h:mm:ss " (retail's form): one or two hour digits.
		int32 Colon = INDEX_NONE;
		return Text.FindChar(TEXT(':'), Colon) && (Colon == 1 || Colon == 2) && Text.Len() > Colon + 6 &&
			Text[Colon + 3] == TEXT(':') && Text[Colon + 6] == TEXT(' ') && FChar::IsDigit(Text[0]);
	};
	const auto ShownLines = [](const UAcChatWidget& Window)
	{
		TArray<FString> Result;
		FString Text;
		FLinearColor Color;
		for (int32 Index = 0; Window.GetShownLine(Index, Text, Color); ++Index)
		{
			Result.Add(Text);
		}
		return Result;
	};
	{
		FChatFixture Fixture;
		Fixture.Open();
		UAcChatDomain& Domain = *Fixture.Domain;
		UAcChatWidget* Chat = Fixture.Chat();
		UAcUiContextMenu* TabMenu = Chat != nullptr ? Fixture.Menu(*Chat, TEXT("ChatTabMenu")) : nullptr;
		if (!TestNotNull(TEXT("the Chat window's tab menu"), TabMenu))
		{
			return false;
		}
		Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("before")));
		Chat->OpenTabMenu(AcChatTabs::MainTabId, FVector2D(200.0, 700.0));
		const FAcUiMenuItem* Entry = FChatFixture::Item(*TabMenu, Timestamps);
		TestTrue(TEXT("the menu offers Show timestamps"), Entry != nullptr && Entry->bEnabled &&
			Entry->Label.ToString() == TEXT("Show timestamps"));
		TestTrue(TEXT("choosing it"), FChatFixture::Choose(*TabMenu, Timestamps));
		Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("after"), true));
		TArray<FString> Lines = ShownLines(*Chat);
		if (TestEqual(TEXT("both lines shown"), Lines.Num(), 2))
		{
			TestTrue(TEXT("the earlier line stays unstamped"), !IsStamped(Lines[0]) && Lines[0].EndsWith(TEXT("before")));
			TestTrue(TEXT("the new line is stamped"), IsStamped(Lines[1]) && Lines[1].EndsWith(TEXT("after")));
		}
		TArray<FAcLayoutChatTab> Recorded;
		TestTrue(TEXT("the choice is recorded on its tab alone"), Fixture.Manager->GetChatTabs(Recorded) &&
			Recorded.Num() == 2 && Recorded[0].bShowTimestamps && !Recorded[1].bShowTimestamps);

		Fixture.Model->OnCombatHit.Broadcast(Hit(5));
		Domain.SelectTab(AcChatTabs::CombatTabId);
		Lines = ShownLines(*Chat);
		TestTrue(TEXT("a tab without the choice shows no stamp"), Lines.Num() == 1 && !IsStamped(Lines[0]));

		Domain.SelectTab(AcChatTabs::MainTabId);
		Chat->OpenTabMenu(AcChatTabs::MainTabId, FVector2D(200.0, 700.0));
		Entry = FChatFixture::Item(*TabMenu, Timestamps);
		TestTrue(TEXT("the menu then offers Hide timestamps"), Entry != nullptr &&
			Entry->Label.ToString() == TEXT("Hide timestamps"));
		TestTrue(TEXT("choosing it"), FChatFixture::Choose(*TabMenu, Timestamps));
		Lines = ShownLines(*Chat);
		TestTrue(TEXT("takes every stamp away"), Lines.Num() == 2 && !IsStamped(Lines[0]) && !IsStamped(Lines[1]));
		Fixture.Manager->GetChatTabs(Recorded);
		TestTrue(TEXT("and is recorded"), Recorded.Num() == 2 && !Recorded[0].bShowTimestamps);
	}
	{
		FChatFixture Fixture;
		Fixture.Open(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat"],"timestamps":true},)")
			TEXT(R"({"id":"Combat","name":"Combat","filters":["combat"]}]})"));
		Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("hail")));
		const TArray<FString> Lines = Fixture.Chat() != nullptr ? ShownLines(*Fixture.Chat()) : TArray<FString>();
		TestTrue(TEXT("a saved tab with timestamps stamps its lines"), Lines.Num() == 1 && IsStamped(Lines[0]));
	}
	{
		// A pushed profile's tab with timestamps on stamps every line it shows, whatever cutoff the same id had.
		FChatFixture Fixture;
		Fixture.Open();
		Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("earlier")));
		Fixture.Domain->SetTabShowsTimestamps(AcChatTabs::MainTabId, true);
		Fixture.Manager->GetLayoutProfiles().SetRoot(Fixture.Root);
		Fixture.Manager->ActivateLayoutProfile(FChatFixture::Scope(), Gid);
		const TArray<FString> Lines = Fixture.Chat() != nullptr ? ShownLines(*Fixture.Chat()) : TArray<FString>();
		TestTrue(TEXT("a profile push stamps the tab's earlier line too"), Lines.Num() == 1 && IsStamped(Lines[0]));
	}
	return true;
}

// #2656: chat.magic is the combat group's, so a tab that shows only magic lines says so while its log is
// empty ("No combat events yet."), never "This tab shows nothing".
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatMagicOnlyEmptyTest,
	"Mattekar.UI.Chat.MagicOnlyEmpty",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatMagicOnlyEmptyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	FChatFixture Fixture;
	Fixture.Open(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Magic","filters":["chat.magic"]}]})"));
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("the Chat window"), Chat))
	{
		return false;
	}
	TestEqual(TEXT("an empty magic-only tab waits for combat events"), Chat->GetShownLogText(),
		FString(TEXT("No combat events yet.")));
	return true;
}

// The player's edits are recorded (the tab list, a tab's detached entry, its removal); tooling's last the
// session only; a removed tab's Chat.<id> leaves the character file; the strip keeps one tab and Chat
// holds 8.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabEditsTest,
	"Mattekar.UI.Chat.TabEdits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabEditsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	FChatFixture Fixture;
	Fixture.Open();
	UAcChatDomain& Domain = *Fixture.Domain;
	FAcLayoutProfileStore& Profiles = Fixture.Manager->GetLayoutProfiles();
	TArray<FAcLayoutChatTab> Recorded;

	{
		const FAcUiToolingLayoutScope ToolingLayout;
		TestFalse(TEXT("tooling adds a tab"), Domain.AddTab().IsEmpty());
		TestEqual(TEXT("for the session"), Domain.GetTabs().Num(), 3);
		TestTrue(TEXT("and removes it again"), Domain.RemoveTab(Domain.GetTabs().Last().Id));
	}
	TestFalse(TEXT("tooling's edits record nothing"), Fixture.Manager->GetChatTabs(Recorded) || Profiles.HasPendingWrite());

	const FString Id = Domain.AddTab();
	const FAcLayoutChatTab* Added = Domain.FindTab(Id);
	TestTrue(TEXT("a new tab is New tab, showing chat, and on view"), Added != nullptr && Added->Name == TEXT("New tab") &&
		Added->Filters == TArray<FString>{TEXT("chat")} && Domain.GetSelectedTabId() == Id);
	TestTrue(TEXT("with a generated id"), Id.StartsWith(TEXT("t")) && AcLayoutProfileFormat::IsValidChatTabId(Id));
	TestTrue(TEXT("the player's add is recorded"), Fixture.Manager->GetChatTabs(Recorded) && Recorded.Num() == 3);
	TestFalse(TEXT("a blank name is refused"), Domain.RenameTab(Id, TEXT("   ")));
	TestFalse(TEXT("so is a 25-character one"), Domain.RenameTab(Id, FString::ChrN(25, TEXT('x'))));
	TestTrue(TEXT("a name is taken, trimmed"), Domain.RenameTab(Id, TEXT(" Trade ")) && Domain.FindTab(Id)->Name == TEXT("Trade"));
	TestTrue(TEXT("unticking System messages on Chat"), Domain.SetTabFilter(AcChatTabs::MainTabId, EAcChatKind::System, false));
	const TArray<FString> NoSystem = AcChatTabs::ToggleKind({AcChatTabs::ChatGroupKey}, EAcChatKind::System, false);
	TestEqual(TEXT("expands its group"), Domain.FindTab(AcChatTabs::MainTabId)->Filters, NoSystem);
	TestTrue(TEXT("moving the new tab left"), Domain.MoveTab(Id, -1) && Domain.GetTabs()[1].Id == Id);
	Fixture.Manager->GetChatTabs(Recorded);
	TestTrue(TEXT("each edit is recorded"), Recorded.Num() == 3 && Recorded[1].Name == TEXT("Trade") &&
		Recorded[0].Filters == NoSystem);

	const FVector2D Drop(500.0, 300.0);
	TestTrue(TEXT("the new tab drags out"), Domain.DetachTab(Id, &Drop));
	TestTrue(TEXT("its entry is detached"), Fixture.Manager->IsPanelDetached(UAcChatDomain::TabPanelId(Id)));
	TestTrue(TEXT("removing it"), Domain.RemoveTab(Id));
	TestNull(TEXT("removes its entry from the character file"), Profiles.Find(UAcChatDomain::TabPanelId(Id)));
	TestNull(TEXT("and closes its window"), Domain.FindTabWindow(Id));
	Fixture.Manager->GetChatTabs(Recorded);
	TestEqual(TEXT("and the list is recorded without it"), Recorded.Num(), 2);

	TestTrue(TEXT("Combat pops out"), Domain.DetachTab(AcChatTabs::CombatTabId, nullptr));
	TestFalse(TEXT("the strip's last tab cannot pop out"), Domain.DetachTab(AcChatTabs::MainTabId, nullptr));
	TestFalse(TEXT("nor be removed"), Domain.RemoveTab(AcChatTabs::MainTabId));
	TestFalse(TEXT("and each says why"), Domain.WhyCannotRemoveTab(AcChatTabs::MainTabId).IsEmpty() ||
		Domain.WhyCannotDetachTab(AcChatTabs::MainTabId).IsEmpty());
	TestTrue(TEXT("a tab's window can go (its tab with it)"), Domain.RemoveTab(AcChatTabs::CombatTabId));
	bool bCombatOnly = Domain.SetTabFilter(AcChatTabs::MainTabId, EAcChatKind::CombatOutgoing, true);
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		if (FCString::Strcmp(AcChatTabs::GroupFor(Kind), AcChatTabs::ChatGroupKey) == 0 &&
			AcChatTabs::Selects(Domain.FindTab(AcChatTabs::MainTabId)->Filters, Kind))
		{
			bCombatOnly &= Domain.SetTabFilter(AcChatTabs::MainTabId, Kind, false);
		}
	}
	TestTrue(TEXT("Chat shows combat only"), bCombatOnly && !AcChatTabs::SelectsAnyChat(Domain.FindTab(AcChatTabs::MainTabId)->Filters));
	TestFalse(TEXT("so no tab takes a tell (the entry is hidden)"), Domain.BeginTellRecipient(TEXT("Ann")));
	Domain.SetTabFilter(AcChatTabs::MainTabId, EAcChatKind::Speech, true);
	TestTrue(TEXT("a tab showing speech takes it"), Domain.BeginTellRecipient(TEXT("Ann")));
	TestNull(TEXT("and Chat.Combat leaves the file"), Profiles.Find(TEXT("Chat.Combat")));
	while (Domain.GetTabs().Num() < AcLayoutProfileFormat::MaxChatTabs)
	{
		if (!TestFalse(TEXT("tabs add up to the cap"), Domain.AddTab().IsEmpty()))
		{
			break;
		}
	}
	TestTrue(TEXT("a ninth is refused, and says why"), Domain.AddTab().IsEmpty() && !Domain.WhyCannotAddTab().IsEmpty());
	return true;
}

// The tab menu lists what can be done to the tab it opened for, and says why an entry is off (never a
// footer): the strip's last tab cannot pop out or be removed, the first cannot move left, a full Chat
// adds no tab. Its Filters... opens the filter menu, whose boxes show and set the tab's kinds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatMenuLimitsTest,
	"Mattekar.UI.Chat.MenuLimits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatMenuLimitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	FChatFixture Fixture;
	Fixture.Open();
	UAcChatWidget* Chat = Fixture.Chat();
	UAcUiContextMenu* TabMenu = Chat != nullptr ? Fixture.Menu(*Chat, TEXT("ChatTabMenu")) : nullptr;
	UAcUiContextMenu* FilterMenu = Chat != nullptr ? Fixture.Menu(*Chat, TEXT("ChatFilterMenu")) : nullptr;
	if (!TestTrue(TEXT("the Chat window and its menus"), TabMenu != nullptr && FilterMenu != nullptr))
	{
		return false;
	}
	Fixture.Domain->DetachTab(AcChatTabs::CombatTabId, nullptr);
	Chat->OpenTabMenu(AcChatTabs::MainTabId, FVector2D(200.0, 700.0));
	TestTrue(TEXT("the tab menu opens"), TabMenu->IsOpen());
	for (const FName Key : {FName(TEXT("PopOut")), FName(TEXT("Remove")), FName(TEXT("MoveLeft")), FName(TEXT("MoveRight"))})
	{
		const FAcUiMenuItem* Entry = FChatFixture::Item(*TabMenu, Key);
		TestTrue(FString::Printf(TEXT("on the strip's last tab %s is off and says why"), *Key.ToString()),
			Entry != nullptr && !Entry->bEnabled && !Entry->DisabledReason.IsEmpty());
	}
	const FAcUiMenuItem* Remove = FChatFixture::Item(*TabMenu, TEXT("Remove"));
	TestTrue(TEXT("Remove tab is destructive"), Remove != nullptr && Remove->Role == EAcUiButtonRole::Destructive);
	TestTrue(TEXT("New tab is on"), FChatFixture::Item(*TabMenu, TEXT("NewTab")) != nullptr &&
		FChatFixture::Item(*TabMenu, TEXT("NewTab"))->bEnabled);

	// The detached Combat window's own menu returns it; it has no New tab, Move or Pop out.
	UAcChatWidget* Combat = Fixture.Domain->FindTabWindow(AcChatTabs::CombatTabId);
	UAcUiContextMenu* CombatMenu = Combat != nullptr ? Fixture.Menu(*Combat, TEXT("ChatTabMenu")) : nullptr;
	if (TestNotNull(TEXT("the Combat window's menu"), CombatMenu))
	{
		Combat->OpenTabMenu(AcChatTabs::CombatTabId, FVector2D(600.0, 300.0));
		TestTrue(TEXT("opening it closes the other"), CombatMenu->IsOpen() && !TabMenu->IsOpen());
		TestTrue(TEXT("it offers Return to Chat, not Pop out or New tab"), FChatFixture::Item(*CombatMenu, TEXT("Return")) != nullptr &&
			FChatFixture::Item(*CombatMenu, TEXT("PopOut")) == nullptr && FChatFixture::Item(*CombatMenu, TEXT("NewTab")) == nullptr);
		TestTrue(TEXT("Return to Chat"), FChatFixture::Choose(*CombatMenu, TEXT("Return")));
		TestFalse(TEXT("returns the tab to the strip"), Fixture.Domain->IsTabDetached(AcChatTabs::CombatTabId));
	}

	// Filters: the boxes show the tab's kinds, and a box sets its kind.
	Fixture.Model->OnSystemMessage.Broadcast(System(TEXT("Available help: @help"), 0x00));
	Fixture.Model->OnSystemMessage.Broadcast(System(TEXT("You cast Heal Self I and restore 24 points of your health."), 7));
	TestTrue(TEXT("Chat shows a system line"), Fixture.LogText(*Chat).Contains(TEXT("Available help")));
	TestFalse(TEXT("but not a magic line (#2656: Combat shows it)"), Fixture.LogText(*Chat).Contains(TEXT("Heal Self")));
	Chat->OpenTabMenu(AcChatTabs::MainTabId, FVector2D(200.0, 700.0));
	TestTrue(TEXT("Filters..."), FChatFixture::Choose(*TabMenu, TEXT("Filters")));
	TestTrue(TEXT("opens the filter menu"), FilterMenu->IsOpen());
	UAcUiCheckBox* SystemBox = Cast<UAcUiCheckBox>(Fixture.Control(*Chat, TEXT("ChatFilterMenu/ChatFilterSystem")));
	UAcUiCheckBox* Magic = Cast<UAcUiCheckBox>(Fixture.Control(*Chat, TEXT("ChatFilterMenu/ChatFilterMagic")));
	UAcUiCheckBox* YourAttacks = Cast<UAcUiCheckBox>(Fixture.Control(*Chat, TEXT("ChatFilterMenu/ChatFilterYourAttacks")));
	if (!TestTrue(TEXT("tooling reaches the boxes by the menu's name"), SystemBox != nullptr && Magic != nullptr &&
		YourAttacks != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("System messages is ticked on Chat"), SystemBox->IsChecked());
	TestFalse(TEXT("Magic is not"), Magic->IsChecked());
	TestFalse(TEXT("nor Your attacks"), YourAttacks->IsChecked());
	SystemBox->SetIsChecked(false);
	SystemBox->OnPayloadCheckChanged().Broadcast(*SystemBox, false, SystemBox->GetPayload());
	TestFalse(TEXT("unticking System messages hides the line"), Fixture.LogText(*Chat).Contains(TEXT("Available help")));
	TestTrue(TEXT("and the menu stays open"), FilterMenu->IsOpen());
	SystemBox->SetIsChecked(true);
	SystemBox->OnPayloadCheckChanged().Broadcast(*SystemBox, true, SystemBox->GetPayload());
	TestTrue(TEXT("ticking it brings the line back (the log kept it)"), Fixture.LogText(*Chat).Contains(TEXT("Available help")));
	TestEqual(TEXT("and Chat shows chat again"), Fixture.Domain->FindTab(AcChatTabs::MainTabId)->Filters,
		TArray<FString>{TEXT("chat")});
	// The player can still have magic in Chat: ticking Magic shows the Heal Self line there too.
	Magic->SetIsChecked(true);
	Magic->OnPayloadCheckChanged().Broadcast(*Magic, true, Magic->GetPayload());
	TestTrue(TEXT("ticking Magic on Chat shows the magic line"), Fixture.LogText(*Chat).Contains(TEXT("Heal Self")));
	TestEqual(TEXT("as the chat.magic key beside chat"), Fixture.Domain->FindTab(AcChatTabs::MainTabId)->Filters,
		(TArray<FString>{TEXT("chat"), TEXT("chat.magic")}));
	Magic->SetIsChecked(false);
	Magic->OnPayloadCheckChanged().Broadcast(*Magic, false, Magic->GetPayload());
	TestEqual(TEXT("unticking it again leaves chat"), Fixture.Domain->FindTab(AcChatTabs::MainTabId)->Filters,
		TArray<FString>{TEXT("chat")});

	// Every kind has one box, and a channel's box hides and shows that channel's lines.
	TSet<int32> BoxKinds;
	int32 Boxes = 0;
	UWidgetTree::ForWidgetAndChildren(FilterMenu->GetContent(), [&BoxKinds, &Boxes](UWidget* Widget)
	{
		if (const UAcUiCheckBox* Box = Cast<UAcUiCheckBox>(Widget))
		{
			BoxKinds.Add(Box->GetPayload().Aux);
			++Boxes;
		}
	});
	TestTrue(TEXT("one box per kind"), Boxes == AcChatTabs::KindCount && BoxKinds.Num() == AcChatTabs::KindCount);
	Fixture.Model->OnSystemMessage.Broadcast(System(TEXT("[General] Ann says, \"wts pyreals\""), 0x1B));
	UAcUiCheckBox* General = Cast<UAcUiCheckBox>(Fixture.Control(*Chat, TEXT("ChatFilterMenu/ChatFilterGeneral")));
	if (TestTrue(TEXT("Chat shows the General line, and General has a box"), General != nullptr &&
		Fixture.LogText(*Chat).Contains(TEXT("wts pyreals"))))
	{
		General->SetIsChecked(false);
		General->OnPayloadCheckChanged().Broadcast(*General, false, General->GetPayload());
		TestFalse(TEXT("unticking General hides it"), Fixture.LogText(*Chat).Contains(TEXT("wts pyreals")));
		TestTrue(TEXT("and only it"), Fixture.LogText(*Chat).Contains(TEXT("Available help")));
		General->SetIsChecked(true);
		General->OnPayloadCheckChanged().Broadcast(*General, true, General->GetPayload());
		TestTrue(TEXT("ticking it shows it again"), Fixture.LogText(*Chat).Contains(TEXT("wts pyreals")));
	}

	while (Fixture.Domain->GetTabs().Num() < AcLayoutProfileFormat::MaxChatTabs)
	{
		Fixture.Domain->AddTab();
	}
	Chat->OpenTabMenu(AcChatTabs::MainTabId, FVector2D(200.0, 700.0));
	const FAcUiMenuItem* NewTab = FChatFixture::Item(*TabMenu, TEXT("NewTab"));
	TestTrue(TEXT("a full Chat's New tab is off and says why"), NewTab != nullptr && !NewTab->bEnabled &&
		!NewTab->DisabledReason.IsEmpty());
	return true;
}

// Rename opens on the tab's name; a blank or over-long name leaves Rename off; Enter commits; Escape keeps
// the name. A new tab's rename opens at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatRenameMenuTest,
	"Mattekar.UI.Chat.RenameMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatRenameMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	FChatFixture Fixture;
	Fixture.Open();
	UAcChatWidget* Chat = Fixture.Chat();
	UAcUiContextMenu* TabMenu = Chat != nullptr ? Fixture.Menu(*Chat, TEXT("ChatTabMenu")) : nullptr;
	UAcUiContextMenu* RenameMenu = Chat != nullptr ? Fixture.Menu(*Chat, TEXT("ChatRenameMenu")) : nullptr;
	if (!TestTrue(TEXT("the Chat window and its menus"), TabMenu != nullptr && RenameMenu != nullptr))
	{
		return false;
	}
	Chat->OpenTabMenu(AcChatTabs::CombatTabId, FVector2D(200.0, 700.0));
	TestTrue(TEXT("Rename..."), FChatFixture::Choose(*TabMenu, TEXT("Rename")));
	UAcUiTextField* Field = Cast<UAcUiTextField>(Fixture.Control(*Chat, TEXT("ChatRenameMenu/ChatRenameField")));
	UAcUiButton* Confirm = Cast<UAcUiButton>(Fixture.Control(*Chat, TEXT("ChatRenameMenu/ChatRenameConfirm")));
	if (!TestTrue(TEXT("opens the rename menu, its field and Rename"), RenameMenu->IsOpen() && Field != nullptr && Confirm != nullptr))
	{
		return false;
	}
	TestEqual(TEXT("on the tab's name"), Field->GetText().ToString(), FString(TEXT("Combat")));
	const auto Type = [Field](const FString& Text)
	{
		Field->SetText(FText::FromString(Text));
		Field->OnTextChanged.Broadcast(Field->GetText());
	};
	Type(TEXT("   "));
	TestFalse(TEXT("a blank name leaves Rename off"), Confirm->GetIsEnabled());
	Type(FString::ChrN(25, TEXT('x')));
	TestFalse(TEXT("so does a 25-character one"), Confirm->GetIsEnabled());
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnEnter);
	TestTrue(TEXT("and Enter keeps the menu open"), RenameMenu->IsOpen() &&
		Fixture.Domain->FindTab(AcChatTabs::CombatTabId)->Name == TEXT("Combat"));
	Type(TEXT("Fights"));
	TestTrue(TEXT("a good name turns Rename on"), Confirm->GetIsEnabled());
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnEnter);
	TestFalse(TEXT("Enter renames and closes"), RenameMenu->IsOpen());
	TestEqual(TEXT("the tab is renamed"), Fixture.Labels(*Chat), TArray<FString>{TEXT("Chat"), TEXT("Fights")});

	Chat->OpenTabMenu(AcChatTabs::CombatTabId, FVector2D(200.0, 700.0));
	FChatFixture::Choose(*TabMenu, TEXT("Rename"));
	Type(TEXT("Nope"));
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnCleared);
	TestFalse(TEXT("Escape closes the rename"), RenameMenu->IsOpen());
	TestEqual(TEXT("and keeps the name"), Fixture.Domain->FindTab(AcChatTabs::CombatTabId)->Name, FString(TEXT("Fights")));

	Chat->OpenTabMenu(AcChatTabs::MainTabId, FVector2D(200.0, 700.0));
	TestTrue(TEXT("New tab"), FChatFixture::Choose(*TabMenu, TEXT("NewTab")));
	TestTrue(TEXT("opens its rename at once, on New tab"), RenameMenu->IsOpen() && Field->GetText().ToString() == TEXT("New tab"));
	return true;
}

// Chat conforms to the kit: its strip, its menus' entries and controls, the entry and a tab window's
// return control, each named and kit-built.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceChatTest,
	"Mattekar.UI.Kit.Conformance.Chat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceChatTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	FChatFixture Fixture;
	Fixture.Open();
	Fixture.Domain->DetachTab(AcChatTabs::CombatTabId, nullptr);
	for (UAcChatWidget* Window : {Fixture.Chat(), Fixture.Domain->FindTabWindow(AcChatTabs::CombatTabId)})
	{
		if (!TestNotNull(TEXT("the window"), Window))
		{
			return false;
		}
		// The rename menu's field is painted once the menu builds it, so it is checked open.
		Window->OpenTabMenu(Window == Fixture.Chat() ? FString(AcChatTabs::MainTabId) : FString(AcChatTabs::CombatTabId),
			FVector2D(200.0, 600.0));
		if (UAcUiContextMenu* TabMenu = Fixture.Menu(*Window, TEXT("ChatTabMenu")))
		{
			FChatFixture::Choose(*TabMenu, TEXT("Rename"));
		}
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s %s: %s"), *Window->GetHudPanelId().ToString(), *Finding.Widget,
				*Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s has no conformance finding"), *Window->GetHudPanelId().ToString()), Findings.Num(), 0);
	}
	return true;
}

// A chat tab's own window (Chat.<tab id>) is registered through the chat-tab row: a read-only HUD element
// of server text in the chat corner that only a player's drag creates, on Chat.Combat's HUD row. Only a
// valid tab id is one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPanelsChatTabIdsTest,
	"Mattekar.UI.Panels.ChatTabIds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPanelsChatTabIdsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcUiPanelDescriptor* Tab = AcUiPanels::FindDescriptor(TEXT("Chat.t1a2b3c4d"));
	if (!TestNotNull(TEXT("a player's tab window resolves"), Tab))
	{
		return false;
	}
	TestTrue(TEXT("as a read-only HUD element of server text in the chat corner, made by a drag"),
		Tab->Tier == EAcUiTier::Hud && Tab->Control == EAcUiPanelControl::ReadOnly && Tab->bServerAuthoredText &&
		Tab->DefaultZone == EAcUiZone::ChatCorner && Tab->bRequiresPlayerDetach);
	TestFalse(TEXT("it is not a listed row"), AcUiPanels::IsListedPanelId(TEXT("Chat.t1a2b3c4d")));
	TestNotNull(TEXT("the prefix matches ignoring case, as panel ids do"), AcUiPanels::FindDescriptor(TEXT("CHAT.t1a2b3c4d")));
	TestTrue(TEXT("Chat.Combat is"), AcUiPanels::IsListedPanelId(TEXT("Chat.Combat")));
	for (const TCHAR* Id : {TEXT("Chat.a.b"), TEXT("Chat.1abc"), TEXT("Chat."), TEXT("Chatt.t1"), TEXT("Radar.t1")})
	{
		TestNull(FString::Printf(TEXT("%s is not a chat tab"), Id), AcUiPanels::FindDescriptor(Id));
	}
	const FAcUiPanelZ TabZ = UAcUiWindowManager::ResolvePanelZ(TEXT("Chat.t1a2b3c4d"), EAcUiPresentSource::FirstParty);
	const FAcUiPanelZ CombatZ = UAcUiWindowManager::ResolvePanelZ(TEXT("Chat.Combat"), EAcUiPresentSource::FirstParty);
	TestTrue(TEXT("on Chat.Combat's HUD row"), TabZ.Normal == CombatZ.Normal && TabZ.LayoutEdit == CombatZ.LayoutEdit);
	TestTrue(TEXT("not the mod band"), TabZ.Normal != UAcUiWindowManager::ResolvePanelZ(TEXT("Mod.Compass"),
		EAcUiPresentSource::FirstParty).Normal);
	return true;
}

#endif
