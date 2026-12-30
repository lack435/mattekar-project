#include "AcChatDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatHistory.h"
#include "AcChatStartKeys.h"
#include "AcChatTestFixture.h"
#include "AcInputActionCatalog.h"
#include "AcNotificationsDomain.h"
#include "Kit/AcUiButton.h"

#include "Components/ScrollBox.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// Chat review 9: the group window's drawn return control and its fade (C9-1), "/" and "@" opening the
// entry (C9-3), and the entry's command history (C9-5).

// A detached window's return control is a drawn glyph, not a letter; it fades unless the pointer is over
// the window, by render opacity alone: it stays visible and clickable, its words unchanged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatReturnControlTest,
	"Mattekar.UI.Chat.ReturnControl",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatReturnControlTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcChatDragTests::FDragFixture;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the return control checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatDomain& Domain = *Fixture.Domain;
	const FString Talk = Domain.AddTab();
	Domain.SelectTab(AcChatTabs::MainTabId);
	const FVector2D Drop(700.0, 300.0);
	Domain.DetachTab(AcChatTabs::CombatTabId, &Drop);
	Domain.MoveTabToWindow(Talk, AcChatTabs::CombatTabId);
	UAcChatWidget* Window = Domain.FindWindow(AcChatTabs::CombatTabId);
	if (!TestNotNull(TEXT("Combat's window"), Window))
	{
		return false;
	}
	Fixture.Settle(Window);
	UAcUiButton* Return = Cast<UAcUiButton>(Window->WidgetTree->FindWidget(TEXT("DetachedCloseButton")));
	if (!TestNotNull(TEXT("its return control"), Return))
	{
		return false;
	}
	TestNotNull(TEXT("draws its glyph"), Window->WidgetTree->FindWidget(TEXT("ChatReturnGlyph")));
	TestTrue(TEXT("with no letter for a label"), Return->GetLabel().IsEmpty());
	TestEqual(TEXT("and says what it does"), Return->GetAccessibleLabel().ToString(),
		FString(TEXT("Return These 2 Tabs to Chat")));
	const UWidget* ChatReturn = Fixture.Chat()->WidgetTree->FindWidget(TEXT("DetachedCloseButton"));
	TestTrue(TEXT("the Chat window shows none"), ChatReturn == nullptr || !ChatReturn->IsVisible());

	FVector2D Origin = FVector2D::ZeroVector;
	FVector2D Size = FVector2D::ZeroVector;
	if (!TestTrue(TEXT("the window has its place"), Window->GetFrameScreenRect(Origin, Size)))
	{
		return false;
	}
	const FVector2D Outside = Origin - FVector2D(40.0, 40.0);
	const FVector2D Inside = Origin + Size * 0.5;
	Window->UpdateReturnFade(Outside, 1.0f);
	TestEqual(TEXT("away from the window it is faded"), Return->GetRenderOpacity(), UAcChatWidget::ReturnFadedOpacity, 0.001f);
	TestTrue(TEXT("and still shown, so it can be clicked"), Return->GetVisibility() == ESlateVisibility::Visible);
	Window->UpdateReturnFade(Inside, UAcChatWidget::ReturnFadeSeconds * 0.5f);
	TestTrue(TEXT("over the window it eases up"), Return->GetRenderOpacity() > UAcChatWidget::ReturnFadedOpacity &&
		Return->GetRenderOpacity() < 1.0f);
	Window->UpdateReturnFade(Inside, UAcChatWidget::ReturnFadeSeconds);
	TestEqual(TEXT("to full within its ease"), Return->GetRenderOpacity(), 1.0f, 0.001f);
	Window->UpdateReturnFade(Outside, UAcChatWidget::ReturnFadeSeconds);
	TestEqual(TEXT("and fades again once the pointer leaves"), Return->GetRenderOpacity(), UAcChatWidget::ReturnFadedOpacity, 0.001f);
	TestEqual(TEXT("its words never change"), Return->GetAccessibleLabel().ToString(), FString(TEXT("Return These 2 Tabs to Chat")));
	return true;
}

// "/" and "@" are read from the player's keyboard layout: the key and exactly its modifiers type the
// character (US "@" is Shift+2, German AltGr+Q), so the same key with other modifiers is not it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatStartKeysTest,
	"Mattekar.UI.Chat.StartKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatStartKeysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcChatStartKeys::FScan;
	const auto Modifiers = [](bool bShift, bool bControl, bool bAlt)
	{
		return FModifierKeysState(bShift, false, bControl, false, bAlt, false, false, false, false);
	};
	// VkKeyScanEx results: US '/' = 0x00BF (VK_OEM_2), US '@' = 0x0132 (Shift+2), German '@' = 0x0651
	// (AltGr+Q), German '/' = 0x0137 (Shift+7).
	const FScan UsSlash = AcChatStartKeys::DecodeScan(0x00BF);
	const FScan UsAt = AcChatStartKeys::DecodeScan(0x0132);
	const FScan GermanAt = AcChatStartKeys::DecodeScan(0x0651);
	const FScan GermanSlash = AcChatStartKeys::DecodeScan(0x0137);
	TestTrue(TEXT("US /: the slash key alone"), AcChatStartKeys::Matches(UsSlash, 0xBF, Modifiers(false, false, false)));
	TestFalse(TEXT("Shift+slash is ? there, not /"), AcChatStartKeys::Matches(UsSlash, 0xBF, Modifiers(true, false, false)));
	TestTrue(TEXT("US @: Shift+2"), AcChatStartKeys::Matches(UsAt, '2', Modifiers(true, false, false)));
	TestFalse(TEXT("2 alone is the action bar's"), AcChatStartKeys::Matches(UsAt, '2', Modifiers(false, false, false)));
	TestFalse(TEXT("Ctrl+Shift+2 is not @"), AcChatStartKeys::Matches(UsAt, '2', Modifiers(true, true, false)));
	TestTrue(TEXT("German @: AltGr (Ctrl+Alt) + Q"), AcChatStartKeys::Matches(GermanAt, 'Q', Modifiers(false, true, true)));
	TestFalse(TEXT("Q alone is not"), AcChatStartKeys::Matches(GermanAt, 'Q', Modifiers(false, false, false)));
	TestTrue(TEXT("German /: Shift+7"), AcChatStartKeys::Matches(GermanSlash, '7', Modifiers(true, false, false)));
	TestFalse(TEXT("a character the layout can't type matches nothing"),
		AcChatStartKeys::DecodeScan(-1).IsValid() || AcChatStartKeys::Matches(AcChatStartKeys::DecodeScan(-1), 0, Modifiers(false, false, false)));
	TestFalse(TEXT("nor one needing a shift state beyond Shift, Ctrl and Alt"), AcChatStartKeys::DecodeScan(0x0851).IsValid());
	FModifierKeysState Command(false, false, false, false, false, false, true, false, false);
	TestFalse(TEXT("a command key held is never a start key"), AcChatStartKeys::Matches(UsSlash, 0xBF, Command));

	// #8569: each character is a catalogued action bound to its layout key in every preset and in Original View, so a
	// player sees no change until they edit it; the layout key is that action's alone, and it saves and loads.
	constexpr EAcInputBindingDevice Keyboard = EAcInputBindingDevice::KeyboardMouse;
	constexpr EAcInputBindingSlot Primary = EAcInputBindingSlot::Primary;
	const auto BoundToLayoutKey = [](const FAcInputBindingSet& Bindings, TCHAR Character)
	{
		const FAcInputChord* Chord = Bindings.Find(AcChatStartKeys::ActionOf(Character), EAcInputBindingDevice::KeyboardMouse,
			EAcInputBindingSlot::Primary);
		return Chord && Chord->Key == AcChatStartKeys::LayoutKeyOf(Character) && !Chord->bShift && !Chord->bControl &&
			!Chord->bAlt;
	};
	FAcInputBindingSet Modern;
	Modern.ResetToDefaults();
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	FAcInputBindingSet OriginalView;
	OriginalView.ResetToOriginalView(Modern);
	for (const TCHAR Character : AcChatStartKeys::Characters)
	{
		const FName Action = AcChatStartKeys::ActionOf(Character);
		const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Action);
		TestTrue(*FString::Printf(TEXT("%s is a rebindable Interface action"), *Action.ToString()), Definition &&
			Definition->bRebindable && Definition->Context == EAcInputContext::Ui &&
			Definition->Category == EAcInputCategory::Interface);
		TestTrue(*FString::Printf(TEXT("Modern binds %c to its layout key"), Character), BoundToLayoutKey(Modern, Character));
		TestTrue(*FString::Printf(TEXT("so does Classic (%c)"), Character), BoundToLayoutKey(Classic, Character));
		TestTrue(*FString::Printf(TEXT("and Original View (%c)"), Character), BoundToLayoutKey(OriginalView, Character));
		FAcInputChord Layout;
		Layout.Key = AcChatStartKeys::LayoutKeyOf(Character);
		TestEqual(*FString::Printf(TEXT("its key reads as the character (%c)"), Character), Layout.ToDisplayString(),
			FString(1, &Character));
		FAcInputChord Loaded;
		TestTrue(*FString::Printf(TEXT("the layout key saves and loads (%c)"), Character),
			FAcInputChord::FromConfigString(Layout.ToConfigString(), Loaded) && Loaded.Equals(Layout));
		TestFalse(TEXT("no other action takes a layout key"), AcInputActionCatalog::IsChordAllowed(TEXT("ui.map"), Layout));
		Layout.bShift = true;
		TestFalse(TEXT("nor with a modifier (the layout holds those)"), AcInputActionCatalog::IsChordAllowed(Action, Layout));
	}
	FAcInputChord Swapped;
	Swapped.Key = AcChatStartKeys::LayoutKeyOf(TEXT('@'));
	TestFalse(TEXT("nor the other start action"), AcInputActionCatalog::IsChordAllowed(AcInputActionCatalog::ChatStartSlashAction, Swapped));

	// Unbound by the player, Original View leaves it unbound; rebound, Original View keeps the layout key.
	FAcInputBindingSet Player = Modern;
	FName Conflict;
	EAcInputBindingDevice ConflictDevice = Keyboard;
	EAcInputBindingSlot ConflictSlot = Primary;
	TestTrue(TEXT("/ unbinds"), Player.TryAssign(AcInputActionCatalog::ChatStartSlashAction, Keyboard, Primary, FAcInputChord(),
		Conflict, ConflictDevice, ConflictSlot));
	FAcInputChord F6;
	F6.Key = EKeys::F6;
	TestTrue(TEXT("@ rebinds to F6"), Player.TryAssign(AcInputActionCatalog::ChatStartAtAction, Keyboard, Primary, F6, Conflict,
		ConflictDevice, ConflictSlot));
	FAcInputBindingSet Loaded = Player;
	Loaded.ValidateAndRepair();
	TestFalse(TEXT("a saved unbind survives repair"), Loaded.HasKeyboardBinding(AcInputActionCatalog::ChatStartSlashAction));
	OriginalView.ResetToOriginalView(Player);
	TestFalse(TEXT("Original View keeps / unbound"), OriginalView.HasKeyboardBinding(AcInputActionCatalog::ChatStartSlashAction));
	TestTrue(TEXT("and @ on the layout key"), BoundToLayoutKey(OriginalView, TEXT('@')));
	return true;
}

// Up and Down walk the lines sent (newest first), Down past the newest brings back the draft; the newest
// 50 are kept per account in chat-history.json next to the layout profile, never under tooling.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatHistoryTest,
	"Mattekar.UI.Chat.History",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatHistoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcChatHistory History;
	FString Text;
	TestFalse(TEXT("nothing to recall at first"), History.RecallOlder(TEXT("draft"), Text));
	TestTrue(TEXT("a sent line is kept"), History.Record(TEXT("/tell Ann, hi")));
	TestTrue(TEXT("another"), History.Record(TEXT("hello")));
	TestFalse(TEXT("the same as the newest is not kept twice"), History.Record(TEXT("hello")));
	TestFalse(TEXT("an empty line never"), History.Record(TEXT("")));
	TestFalse(TEXT("nor a blank one"), History.Record(TEXT("   ")));
	TestTrue(TEXT("Up: the newest"), History.RecallOlder(TEXT("half typed"), Text) && Text == TEXT("hello"));
	TestTrue(TEXT("Up: the one before"), History.RecallOlder(TEXT("hello"), Text) && Text == TEXT("/tell Ann, hi"));
	Text.Reset();
	TestTrue(TEXT("Up at the oldest stays"), !History.RecallOlder(TEXT("/tell Ann, hi"), Text) && Text.IsEmpty());
	TestTrue(TEXT("Down: the next"), History.RecallNewer(Text) && Text == TEXT("hello"));
	TestTrue(TEXT("Down past the newest: the draft"), History.RecallNewer(Text) && Text == TEXT("half typed") &&
		!History.IsRecalling());
	TestFalse(TEXT("Down with nothing recalled does nothing"), History.RecallNewer(Text));
	History.RecallOlder(TEXT(""), Text);
	History.Record(TEXT("third"));
	TestTrue(TEXT("sending ends the recall: Up starts at the newest"), History.RecallOlder(TEXT(""), Text) && Text == TEXT("third"));
	FAcChatHistory Capped;
	for (int32 Index = 0; Index < FAcChatHistory::MaxLines + 1; ++Index)
	{
		Capped.Record(FString::Printf(TEXT("line %d"), Index));
	}
	TestTrue(TEXT("the 51st drops the oldest"), Capped.GetLines().Num() == FAcChatHistory::MaxLines &&
		Capped.GetLines()[0] == TEXT("line 1") && Capped.GetLines().Last() == TEXT("line 50"));
	TArray<FString> Parsed;
	FString Error;
	TestTrue(TEXT("its file reads back"), FAcChatHistory::Parse(FAcChatHistory::Serialize(Capped.GetLines()), Parsed, Error) &&
		Parsed == Capped.GetLines());
	TestFalse(TEXT("another schema is refused"), FAcChatHistory::Parse(TEXT("{\"schema\":2,\"lines\":[]}"), Parsed, Error));
	TestFalse(TEXT("a line that is not a string is refused"),
		FAcChatHistory::Parse(TEXT("{\"schema\":1,\"lines\":[\"a\",3]}"), Parsed, Error) || !Parsed.IsEmpty());

	// Through the domain: saved next to the layout profile (a scratch root here), read back at the next login.
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the domain round trip is skipped"));
		return true;
	}
	FString Path;
	FString LayoutBefore;
	{
		AcChatDragTests::FDragFixture Fixture;
		UAcChatDomain& Domain = *Fixture.Domain;
		Path = Domain.GetChatHistoryPath();
		TestTrue(TEXT("the account's file is next to its layout profiles"),
			Path == FPaths::Combine(Fixture.Root, TEXT("Accounts"), TEXT("v1-00000000000000c8"), TEXT("chat-history.json")));
		TestTrue(TEXT("and there is none yet"), !FPaths::FileExists(Path) && Domain.GetChatHistory().GetLines().IsEmpty());
		Domain.RecordSentChat(TEXT("hello"));
		Domain.RecordSentChat(TEXT("/e waves"));
		Domain.FinishChatHistorySave(/*bWait=*/true);
		FString Saved;
		TestTrue(TEXT("each sent line is saved"), FFileHelper::LoadFileToString(Saved, *Path) &&
			FAcChatHistory::Parse(Saved, Parsed, Error) && Parsed == TArray<FString>({TEXT("hello"), TEXT("/e waves")}));
		{
			const FAcUiToolingLayoutScope Tooling;
			Domain.RecordSentChat(TEXT("tooling"));
		}
		TestEqual(TEXT("a line sent while tooling acts is recalled"), Domain.GetChatHistory().GetLines().Last(), FString(TEXT("tooling")));
		TestTrue(TEXT("but never saved"), FFileHelper::LoadFileToString(Saved, *Path) &&
			FAcChatHistory::Parse(Saved, Parsed, Error) && Parsed.Num() == 2);
		Fixture.Manager->SetLayoutSessionReadOnly(true);
		Domain.RecordSentChat(TEXT("read-only"));
		TestTrue(TEXT("nor while the layout session is read-only"), FFileHelper::LoadFileToString(Saved, *Path) &&
			FAcChatHistory::Parse(Saved, Parsed, Error) && Parsed.Num() == 2);
		Fixture.Manager->SetLayoutSessionReadOnly(false);
		Domain.RecordSentChat(TEXT("after"));
		Domain.FinishChatHistorySave(/*bWait=*/true);
		TestTrue(TEXT("the next saved line leaves the unsaved ones out of the file"), FFileHelper::LoadFileToString(Saved, *Path) &&
			FAcChatHistory::Parse(Saved, Parsed, Error) && Parsed == TArray<FString>({TEXT("hello"), TEXT("/e waves"), TEXT("after")}));
		TestEqual(TEXT("and out of the recall"), Domain.GetChatHistory().GetLines(), Parsed);
		TArray<FString> LayoutFiles;
		IFileManager::Get().FindFiles(LayoutFiles, *FPaths::Combine(Fixture.Root, TEXT("Accounts"), TEXT("v1-00000000000000c8"),
			TEXT("Layout"), TEXT("*.json")), true, false);
		for (const FString& File : LayoutFiles)
		{
			FString Layout;
			FFileHelper::LoadFileToString(Layout, *FPaths::Combine(Fixture.Root, TEXT("Accounts"), TEXT("v1-00000000000000c8"),
				TEXT("Layout"), File));
			TestFalse(FString::Printf(TEXT("the layout profile %s holds no history"), *File), Layout.Contains(TEXT("/e waves")));
		}

		// The next login reads it back: a fresh domain on the same account.
		UAcChatDomain* Next = NewObject<UAcChatDomain>();
		Next->BindForTesting(Fixture.Viewport.World, Fixture.Manager);
		TestEqual(TEXT("a new session recalls the saved lines"), Next->GetChatHistory().GetLines(),
			TArray<FString>({TEXT("hello"), TEXT("/e waves"), TEXT("after")}));
		FString Recalled;
		TestTrue(TEXT("Up recalls the newest saved line"), Next->RecallChatHistory(true, FString(), Recalled) &&
			Recalled == TEXT("after"));
		Next->OnBridgeLost();
	}
	return true;
}

// #10364: a refusal of the player's own action shows centre-screen while no chat window shows it, and a log scrolled
// up says how many lines came below.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatHiddenRefusalTest,
	"Mattekar.UI.Chat.HiddenRefusal", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatHiddenRefusalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted chat is skipped"));
		return true;
	}
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget& Chat = *Fixture.Chat();
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
	Fixture.Domain->BindNotifications(Notifications);
	ON_SCOPE_EXIT { Fixture.Domain->BindNotifications(nullptr); };
	const auto Say = [&Fixture](const TCHAR* Text, bool bRefusal)
	{
		FAcUiSystemMessage Message;
		Message.Text = Text;
		Message.bRefusal = bRefusal;
		Fixture.Model->OnSystemMessage.Broadcast(Message);
	};
	const auto CountShown = [Notifications]()
	{
		const int32 Count = Notifications->GetStack().GetLines().Num();
		Notifications->AdvanceForTesting(60.0f);
		return Count;
	};
	Say(TEXT("The key doesn't fit this lock.\n"), true);
	TestEqual(TEXT("Chat shows the refusal, so nothing comes centre-screen"), CountShown(), 0);

	Fixture.Domain->SelectTab(TEXT("Combat"));
	Say(TEXT("Welcome to Dereth!"), false);
	TestEqual(TEXT("with another tab open, an ordinary line stays in Chat"), CountShown(), 0);
	Say(TEXT("The key doesn't fit this lock.\n"), true);
	Say(TEXT("The key doesn't fit this lock.\n"), true);
	TestTrue(TEXT("a refusal shows centre-screen, once, as Chat words it"), Notifications->GetStack().GetLines().Num() == 1 &&
		Notifications->GetStack().GetLines()[0].Text.ToString() == TEXT("The key doesn't fit this lock."));
	TestEqual(TEXT("and Chat has each once"), Fixture.Domain->GetChatLog().GetLines().Num(), 4);
	CountShown();

	Fixture.Domain->SelectTab(TEXT("Main"));
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Say(*FString::Printf(TEXT("Line %d"), Index), false);
	}
	Fixture.Settle(&Chat);
	UScrollBox* Scroll = Chat.WidgetTree->FindWidget<UScrollBox>(TEXT("ChatScroll"));
	UAcUiButton* Sign = Chat.WidgetTree->FindWidget<UAcUiButton>(TEXT("ChatNewLines"));
	if (!TestTrue(TEXT("the log and its sign"), Scroll && Sign))
	{
		return false;
	}
	TestFalse(TEXT("no sign at the end of the log"), Sign->IsVisible());
	Scroll->SetScrollOffset(0.0f);
	Scroll->OnUserScrolled.Broadcast(0.0f);
	TestFalse(TEXT("nor while nothing new has come"), Sign->IsVisible());
	Say(TEXT("The key doesn't fit this lock.\n"), true);
	TestEqual(TEXT("scrolled up, a refusal shows centre-screen"), CountShown(), 1);
	TestTrue(TEXT("and the sign counts it"), Sign->IsVisible() && Sign->GetLabel().ToString() == TEXT("1 New Line"));
	Say(TEXT("Another"), false);
	TestEqual(TEXT("and the next"), Sign->GetLabel().ToString(), FString(TEXT("2 New Lines")));
	Fixture.Domain->SetTabFilter(TEXT("Main"), EAcChatKind::System, false);
	TestFalse(TEXT("lines the tab no longer shows are not counted"), Sign->IsVisible());
	Fixture.Domain->SetTabFilter(TEXT("Main"), EAcChatKind::System, true);
	TestTrue(TEXT("shown again, they are"), Sign->IsVisible() && Sign->GetLabel().ToString() == TEXT("2 New Lines"));
	Fixture.Settle(&Chat);
	Sign->OnClicked.Broadcast();
	Fixture.Settle(&Chat);
	TestTrue(TEXT("a click goes to the newest line"), Scroll->GetScrollOffset() >= Scroll->GetScrollOffsetOfEnd() - 2.0f);
	TestFalse(TEXT("where the sign goes away"), Sign->IsVisible());
	Say(TEXT("The key doesn't fit this lock.\n"), true);
	TestEqual(TEXT("and Chat shows a refusal by itself again"), CountShown(), 0);

	TestTrue(TEXT("Chat hides"), Fixture.Domain->ToggleChatWindowShown());
	Fixture.Settle(&Chat);
	Say(TEXT("The key doesn't fit this lock.\n"), true);
	TestEqual(TEXT("hidden, a refusal shows centre-screen"), CountShown(), 1);
	return true;
}

#endif
