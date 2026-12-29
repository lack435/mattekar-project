#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatTestFixture.h"
#include "AcChatStartKeys.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "AcBridgeSubsystem.h"
#include "AcInputActionCatalog.h"
#include "AcRetailKeymap.h"
#include "AcEditHudDomain.h"
#include "AcUiSlateTestHost.h"
#include "Components/EditableTextBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"
#include "Widgets/Input/SEditableTextBox.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatEntryToggleTest,
	"Mattekar.UI.Chat.EntryToggle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatEntryToggleTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: chat entry focus checks skipped"));
		return true;
	}
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget& Chat = *Fixture.Chat();
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<SViewport> PreviousViewport = Slate.GetGameViewport();
	const TSharedRef<SViewport> Viewport = SNew(SViewport)[Fixture.Viewport.Layer];
	const TSharedRef<FSceneViewport> ViewportInterface = MakeShared<FSceneViewport>(Fixture.Viewport.World->GetGameViewport(), Viewport);
	Viewport->SetViewportInterface(ViewportInterface);
	FAcUiSlateTestHost KeyboardHost(Viewport, FVector2D(1920.0, 1080.0));
	Slate.RegisterGameViewport(Viewport);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterGameViewport();
		if (PreviousViewport.IsValid())
		{
			Slate.RegisterGameViewport(PreviousViewport.ToSharedRef());
		}
	};
	Chat.ChatEntry->SetText(FText::GetEmpty());
	TestFalse(TEXT("Idle chat does not report focus"), Fixture.Domain->IsChatEntryFocused());
	TestTrue(TEXT("First action focuses the chat entry"), Chat.ToggleEntryForKey());
	TestTrue(TEXT("Entry owns the keyboard"), Chat.ChatEntry->HasKeyboardFocus());
	TestTrue(TEXT("The empty chat entry reports focus"), Fixture.Domain->IsChatEntryFocused());
	Chat.ChatEntry->SetText(FText::FromString(TEXT("unsent draft")));
	TestTrue(TEXT("An unsent draft retains focus"), Fixture.Domain->IsChatEntryFocused());
	TestTrue(TEXT("Second action returns the keyboard"), Chat.ToggleEntryForKey());
	TestFalse(TEXT("Entry released the keyboard"), Chat.ChatEntry->HasKeyboardFocus());
	TestFalse(TEXT("A retained draft does not report focus after release"), Fixture.Domain->IsChatEntryFocused());
	TestEqual(TEXT("Toggle keeps the unsent draft"), Chat.ChatEntry->GetText().ToString(), FString(TEXT("unsent draft")));
	Chat.ChatEntry->SetVisibility(ESlateVisibility::Collapsed);
	TestFalse(TEXT("A hidden entry cannot take focus"), Chat.ToggleEntryForKey());
	Chat.ChatEntry->SetVisibility(ESlateVisibility::Visible);
	UWorld* InputWorld = UWorld::CreateWorld(EWorldType::Game, false);
	FWorldContext& InputContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	InputContext.SetCurrentWorld(InputWorld);
	InputContext.GameViewport = Fixture.Viewport.World->GetGameViewport();
	Fixture.Domain->Subsystem = InputWorld->GetSubsystem<UAcBridgeSubsystem>();
	UAcBridgeInput* Input = Fixture.Domain->Subsystem->GetInputSource();
	ON_SCOPE_EXIT
	{
		FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, false);
		Fixture.Domain->Subsystem = nullptr;
		GEngine->GetWorldContextFromWorldChecked(InputWorld).GameViewport = nullptr;
		GEngine->DestroyWorldContext(InputWorld);
		InputWorld->DestroyWorld(false);
	};
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	Input->ApplyCommittedBindings(Classic);
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
	const FKeyEvent Press(EKeys::Tab, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0);
	const FKeyEvent Repeat(EKeys::Tab, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), true, 0, 0);
	TestTrue(TEXT("The bound input resolves Tab to chat toggle"), Input->MatchesCommittedAction(TEXT("ui.chat_entry_toggle"), Press));
	TestNotNull(TEXT("The input world has the test viewport"), InputWorld->GetGameViewport());
	TestTrue(TEXT("The toggle key down is claimed"), Fixture.Domain->HandleChatActionKeyDown(Press));
	TestTrue(TEXT("A claimed press consumes its repeat"), Fixture.Domain->HandleChatActionKeyDown(Repeat));
	TestTrue(TEXT("A repeat keeps entry focus"), Chat.ChatEntry->HasKeyboardFocus());
	Fixture.Domain->HandleChatActionKeyUp(Press);
	TestFalse(TEXT("Key up ends repeat ownership"), Fixture.Domain->HandleChatActionKeyDown(Repeat));
	const TSharedRef<SEditableTextBox> OtherEntry = SNew(SEditableTextBox);
	FAcUiSlateTestHost OtherHost(OtherEntry);
	Slate.SetKeyboardFocus(OtherEntry);
	TestFalse(TEXT("Another entry keeps the first Tab"), Fixture.Domain->HandleChatActionKeyDown(Press));
	TestFalse(TEXT("Another entry also keeps held Tab repeats"), Fixture.Domain->HandleChatActionKeyDown(Repeat));
	TestTrue(TEXT("The other entry retains focus"), OtherEntry->HasKeyboardFocus());
	TestFalse(TEXT("Focus on another text field does not count as chat"), Fixture.Domain->IsChatEntryFocused());

	// #10035: a chat window's key, bound to one that types.
	FAcInputBindingSet Numbered = Classic;
	FAcInputChord Chord;
	Chord.Key = EKeys::J;
	TestTrue(TEXT("Window 2 takes a key"), Numbered.ReplaceConflictAndAssign(TEXT("ui.floating_chat.2"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, Chord) && Input->ApplyCommittedBindings(Numbered));
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
	const FKeyEvent WindowKey(EKeys::J, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0);
	const auto HasWindow = [&Fixture]() { return Fixture.Domain->FindNumberedTab(2) != nullptr; };
	TestTrue(TEXT("Typed in another field, it stays that field's"),
		!Fixture.Domain->HandleChatActionKeyDown(WindowKey) && !HasWindow());
	Slate.SetKeyboardFocus(Viewport);
	TestTrue(TEXT("The chat entry takes the keyboard"), Chat.ToggleEntryForKey() && Chat.ChatEntry->HasKeyboardFocus());
	TestTrue(TEXT("Typed in chat, it stays chat's"), !Fixture.Domain->HandleChatActionKeyDown(WindowKey) && !HasWindow());
	Slate.SetKeyboardFocus(Viewport);
	TestTrue(TEXT("In the game it makes its window"), Fixture.Domain->HandleChatActionKeyDown(WindowKey) && HasWindow());

	// #10083: Toggle Chat Window and Toggle Chat Entry, bound to letters.
	UAcUiWindowManager* InputManager = Fixture.Domain->GetWindowManager();
	if (!TestNotNull(TEXT("The input world has a window manager"), InputManager))
	{
		return false;
	}
	// Hiding Chat is saved in the layout profile, so it takes an open one.
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000c9");
	Scope.bWritable = true;
	InputManager->GetLayoutProfiles().SetRoot(Fixture.Root);
	InputManager->ActivateLayoutProfile(Scope, AcChatDragTests::Gid);
	ON_SCOPE_EXIT { InputManager->GetLayoutProfiles().Deactivate(); };
	FAcInputBindingSet Lettered = Classic;
	Chord.Key = EKeys::K;
	FAcInputChord EntryChord;
	EntryChord.Key = EKeys::L;
	TestTrue(TEXT("The two toggles take letters"), Lettered.ReplaceConflictAndAssign(TEXT("ui.chat_window_toggle"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, Chord) &&
		Lettered.ReplaceConflictAndAssign(TEXT("ui.chat_entry_toggle"),
			EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, EntryChord) &&
		Input->ApplyCommittedBindings(Lettered));
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
	const FKeyEvent ShownKey(EKeys::K, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 'K', 'K');
	const FKeyEvent EntryKey(EKeys::L, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 'L', 'L');
	Slate.SetKeyboardFocus(OtherEntry);
	TestTrue(TEXT("Typed in another field, both stay that field's"), !Fixture.Domain->HandleChatActionKeyDown(ShownKey) &&
		!Fixture.Domain->HandleChatActionKeyDown(EntryKey) && !Chat.IsElementHidden() && OtherEntry->HasKeyboardFocus());
	Slate.SetKeyboardFocus(Viewport);
	TestTrue(TEXT("In the game the entry's key opens it"),
		Fixture.Domain->HandleChatActionKeyDown(EntryKey) && Chat.ChatEntry->HasKeyboardFocus());
	TestTrue(TEXT("Typed in chat, both stay chat's"), !Fixture.Domain->HandleChatActionKeyDown(ShownKey) &&
		!Fixture.Domain->HandleChatActionKeyDown(EntryKey) && !Chat.IsElementHidden() && Chat.ChatEntry->HasKeyboardFocus());
	TestTrue(TEXT("The classic keys return"), Input->ApplyCommittedBindings(Classic));
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
	const FKeyEvent TabKey(EKeys::Tab, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, '\t', 9);
	TestTrue(TEXT("Tab, which types nothing, still leaves the entry"),
		Fixture.Domain->HandleChatActionKeyDown(TabKey) && !Chat.ChatEntry->HasKeyboardFocus());
	TestTrue(TEXT("The letters again"), Input->ApplyCommittedBindings(Lettered));
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
	TestTrue(TEXT("In the game the window's key hides Chat"),
		Fixture.Domain->HandleChatActionKeyDown(ShownKey) && Chat.IsElementHidden());
	return true;
}

// #8569: "/" and "@" are the chat start actions. Bound to their layout key (the default), the key that types the
// character on the player's layout (US Shift+2, German AltGr+Q for "@") opens the entry for the character it types;
// unbound, it reaches the game; bound to another key, that key's release opens the entry with the character added.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatStartKeyActionsTest,
	"Mattekar.UI.Chat.StartKeyActions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatStartKeyActionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: chat start key focus checks skipped"));
		return true;
	}
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget& Chat = *Fixture.Chat();
	FSlateApplication& Slate = FSlateApplication::Get();
	const int32 UserIndex = Slate.GetUserIndexForKeyboard();
	const TSharedPtr<SViewport> PreviousViewport = Slate.GetGameViewport();
	const TSharedRef<SViewport> Viewport = SNew(SViewport)[Fixture.Viewport.Layer];
	UGameViewportClient* Client = Fixture.Viewport.World->GetGameViewport();
	const TSharedRef<FSceneViewport> ViewportInterface = MakeShared<FSceneViewport>(Client, Viewport);
	Viewport->SetViewportInterface(ViewportInterface);
	// The domain hands a start key on only while this viewport, the game's, has the keyboard.
	Client->Viewport = &ViewportInterface.Get();
	FAcUiSlateTestHost KeyboardHost(Viewport, FVector2D(1920.0, 1080.0));
	Slate.RegisterGameViewport(Viewport);
	UWorld* InputWorld = UWorld::CreateWorld(EWorldType::Game, false);
	FWorldContext& InputContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	InputContext.SetCurrentWorld(InputWorld);
	InputContext.GameViewport = Client;
	Fixture.Domain->Subsystem = InputWorld->GetSubsystem<UAcBridgeSubsystem>();
	UAcBridgeInput* Input = Fixture.Domain->Subsystem->GetInputSource();
	ON_SCOPE_EXIT
	{
		AcChatStartKeys::SetLayoutForTesting({});
		FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, false);
		Fixture.Domain->Subsystem = nullptr;
		GEngine->GetWorldContextFromWorldChecked(InputWorld).GameViewport = nullptr;
		GEngine->DestroyWorldContext(InputWorld);
		InputWorld->DestroyWorld(false);
		Client->Viewport = nullptr;
		Slate.UnregisterGameViewport();
		if (PreviousViewport.IsValid())
		{
			Slate.RegisterGameViewport(PreviousViewport.ToSharedRef());
		}
	};
	FAcBridgeInputTestAccess::SetApplicationActive(*Input, true);
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
	const auto Modifiers = [](bool bShift, bool bControl, bool bAlt)
	{
		return FModifierKeysState(bShift, false, bControl, false, bAlt, false, false, false, false);
	};
	const auto KeyEvent = [UserIndex](const FKey& Key, const FModifierKeysState& Held, uint32 KeyCode, bool bRepeat = false)
	{
		return FKeyEvent(Key, Held, UserIndex, bRepeat, 0, KeyCode);
	};
	constexpr uint32 F6Code = 0x75;
	const FString Game(TEXT("<the game's>"));
	// Over the world, an empty entry: one press, and what the entry then holds (the character the key types is not
	// sent here: Slate's character event follows a claimed down into the focused entry).
	const auto Press = [&](const FKeyEvent& Down) -> FString
	{
		Chat.ChatEntry->SetText(FText::GetEmpty());
		Slate.SetUserFocusToGameViewport(UserIndex);
		if (!Fixture.Domain->HandleStartKeyDown(Down))
		{
			return Game;
		}
		Fixture.Domain->HandleStartKeyUp(Down);
		return Chat.ChatEntry->HasKeyboardFocus() ? Chat.ChatEntry->GetText().ToString() : FString(TEXT("<no focus>"));
	};
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	FAcBridgeInputTestAccess::SetCommittedBindings(*Input, Bindings);

	// VkKeyScanEx results: US '/' VK_OEM_2, '@' Shift+2; German '/' Shift+7, '@' AltGr+Q.
	AcChatStartKeys::SetLayoutForTesting([](TCHAR Character) -> int16
	{
		return Character == TEXT('/') ? 0x00BF : Character == TEXT('@') ? 0x0132 : -1;
	});
	const FKeyEvent UsSlash = KeyEvent(EKeys::Slash, Modifiers(false, false, false), 0xBF);
	const FKeyEvent UsAt = KeyEvent(EKeys::Two, Modifiers(true, false, false), '2');
	TestEqual(TEXT("US /: the default opens the entry for the key's own character"), Press(UsSlash), FString());
	TestEqual(TEXT("US @ (Shift+2) too"), Press(UsAt), FString());
	TestEqual(TEXT("2 alone stays the game's"), Press(KeyEvent(EKeys::Two, Modifiers(false, false, false), '2')), Game);
	AcChatStartKeys::SetLayoutForTesting([](TCHAR Character) -> int16
	{
		return Character == TEXT('/') ? 0x0137 : Character == TEXT('@') ? 0x0651 : -1;
	});
	TestEqual(TEXT("German @ (AltGr+Q) opens the entry"), Press(KeyEvent(EKeys::Q, Modifiers(false, true, true), 'Q')),
		FString());
	TestEqual(TEXT("German / (Shift+7) too"), Press(KeyEvent(EKeys::Seven, Modifiers(true, false, false), '7')),
		FString());
	TestEqual(TEXT("the US slash key is no start key there"), Press(UsSlash), Game);

	// Unbound: the key passes through untouched.
	AcChatStartKeys::SetLayoutForTesting([](TCHAR Character) -> int16
	{
		return Character == TEXT('/') ? 0x00BF : Character == TEXT('@') ? 0x0132 : -1;
	});
	FName Conflict;
	EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
	for (const FName Action : {AcInputActionCatalog::ChatStartSlashAction, AcInputActionCatalog::ChatStartAtAction})
	{
		TestTrue(*FString::Printf(TEXT("%s unbinds"), *Action.ToString()), Bindings.TryAssign(Action,
			EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, FAcInputChord(), Conflict, ConflictDevice,
			ConflictSlot));
	}
	FAcBridgeInputTestAccess::SetCommittedBindings(*Input, Bindings);
	TestEqual(TEXT("unbound /: the key reaches the game"), Press(UsSlash), Game);
	TestEqual(TEXT("unbound @: so does Shift+2"), Press(UsAt), Game);
	TestFalse(TEXT("the entry stays closed"), Chat.ChatEntry->HasKeyboardFocus());

	// Rebound: F6 starts a command, Shift+Slash (which types "?") a tell; each opens at its release with its prefix.
	FAcInputChord F6;
	F6.Key = EKeys::F6;
	FAcInputChord ShiftSlash;
	ShiftSlash.Key = EKeys::Slash;
	ShiftSlash.bShift = true;
	TestTrue(TEXT("/ rebinds to F6"), Bindings.TryAssign(AcInputActionCatalog::ChatStartSlashAction,
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, F6, Conflict, ConflictDevice, ConflictSlot));
	TestTrue(TEXT("@ rebinds to Shift+Slash"), Bindings.TryAssign(AcInputActionCatalog::ChatStartAtAction,
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, ShiftSlash, Conflict, ConflictDevice,
		ConflictSlot));
	FAcBridgeInputTestAccess::SetCommittedBindings(*Input, Bindings);
	TestEqual(TEXT("F6 opens the entry with /"), Press(KeyEvent(EKeys::F6, Modifiers(false, false, false), F6Code)),
		FString(TEXT("/")));
	TestEqual(TEXT("Shift+Slash opens it with @"), Press(KeyEvent(EKeys::Slash, Modifiers(true, false, false), 0xBF)),
		FString(TEXT("@")));
	TestEqual(TEXT("the old / key is the game's now"), Press(UsSlash), Game);

	// A rebound key held: its repeats stay claimed, the entry opens only at its release, and a draft is kept.
	Chat.ChatEntry->SetText(FText::FromString(TEXT("hi ")));
	Slate.SetUserFocusToGameViewport(UserIndex);
	const FKeyEvent F6Down = KeyEvent(EKeys::F6, Modifiers(false, false, false), F6Code);
	TestTrue(TEXT("the down is claimed"), Fixture.Domain->HandleStartKeyDown(F6Down));
	TestTrue(TEXT("and its repeat"), Fixture.Domain->HandleStartKeyDown(KeyEvent(EKeys::F6, Modifiers(false, false, false),
		F6Code, true)));
	TestFalse(TEXT("the entry waits for the release"), Chat.ChatEntry->HasKeyboardFocus());
	Fixture.Domain->HandleStartKeyUp(F6Down);
	TestEqual(TEXT("the release adds / after the draft"), Chat.ChatEntry->GetText().ToString(), FString(TEXT("hi /")));
	TestTrue(TEXT("with the keyboard"), Chat.ChatEntry->HasKeyboardFocus());

	// Another key pressed while F6 is held (W to walk) is the game's, and F6's release still opens the entry.
	Chat.ChatEntry->SetText(FText::GetEmpty());
	Slate.SetUserFocusToGameViewport(UserIndex);
	TestTrue(TEXT("F6 down again is claimed"), Fixture.Domain->HandleStartKeyDown(F6Down));
	TestFalse(TEXT("W meanwhile is the game's"), Fixture.Domain->HandleStartKeyDown(
		KeyEvent(EKeys::W, Modifiers(false, false, false), 'W')));
	TestTrue(TEXT("F6's repeat is still claimed"), Fixture.Domain->HandleStartKeyDown(
		KeyEvent(EKeys::F6, Modifiers(false, false, false), F6Code, true)));
	Fixture.Domain->HandleStartKeyUp(F6Down);
	TestEqual(TEXT("its release opens the entry with /"), Chat.ChatEntry->GetText().ToString(), FString(TEXT("/")));
	TestTrue(TEXT("with the keyboard, after another key"), Chat.ChatEntry->HasKeyboardFocus());

	// The keyboard moved elsewhere while the key was held: its release leaves it there.
	Chat.ChatEntry->SetText(FText::GetEmpty());
	Slate.SetUserFocusToGameViewport(UserIndex);
	TestTrue(TEXT("a second down is claimed"), Fixture.Domain->HandleStartKeyDown(F6Down));
	const TSharedRef<SEditableTextBox> OtherEntry = SNew(SEditableTextBox);
	FAcUiSlateTestHost OtherHost(OtherEntry);
	Slate.SetKeyboardFocus(OtherEntry);
	Fixture.Domain->HandleStartKeyUp(F6Down);
	TestTrue(TEXT("the release leaves the other widget the keyboard"), OtherEntry->HasKeyboardFocus());
	TestTrue(TEXT("and the entry empty"), Chat.ChatEntry->GetText().IsEmpty());

	// / rebound to the US @ key (Shift+2) while @ keeps its layout key: the binding wins.
	FAcInputChord ShiftTwo;
	ShiftTwo.Key = EKeys::Two;
	ShiftTwo.bShift = true;
	Bindings.ResetToDefaults();
	TestTrue(TEXT("/ rebinds to Shift+2"), Bindings.TryAssign(AcInputActionCatalog::ChatStartSlashAction,
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, ShiftTwo, Conflict, ConflictDevice, ConflictSlot));
	FAcBridgeInputTestAccess::SetCommittedBindings(*Input, Bindings);
	TestEqual(TEXT("Shift+2 opens the entry with /, not as the layout @"), Press(UsAt), FString(TEXT("/")));
	Chat.ChatEntry->SetText(FText::GetEmpty());
	Slate.SetUserFocusToGameViewport(UserIndex);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatKeyCatalogTest,
	"Mattekar.Input.ChatCatalog", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatKeyCatalogTest::RunTest(const FString& Parameters)
{
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	TArray<FName> Actions{TEXT("ui.chat_entry_toggle"), TEXT("ui.chat_window_toggle")};
	for (int32 Index = 1; Index <= 4; ++Index)
	{
		Actions.Add(FName(*FString::Printf(TEXT("ui.floating_chat.%d"), Index)));
	}
	for (const FName Action : Actions)
	{
		const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Action);
		TestTrue(*FString::Printf(TEXT("%s is a rebindable UI action"), *Action.ToString()),
			Definition && Definition->bRebindable && Definition->Context == EAcInputContext::Ui);
		TestFalse(*FString::Printf(TEXT("%s has no Modern chord"), *Action.ToString()),
			Bindings.Entries.ContainsByPredicate([Action](const FAcInputBindingEntry& Entry)
			{
				return Entry.ActionId == Action && Entry.Chord.IsValid();
			}));
	}
	AcRetailKeymap::FKeymap Keymap;
	FString Error;
	TestTrue(TEXT("Authored custom chat keymap parses"), AcRetailKeymap::Parse(
		TEXT("\"Chat keys\" [ 1 ] Devices [ Keyboard [ GUID_SysKeyboard ] ] ")
		TEXT("MetaKeys [ 3 [ 0 DIK_LMENU ] ] Bindings [ ")
		TEXT("ToggleChatEntry [ ToggleChatEntry [ \"\" [ 0 DIK_F8 ] ] ] ")
		TEXT("UICommands [ ToggleFloatingChatWindow4 [ \"\" [ 0 DIK_F9 ] 0x00000004 ] ] ]"),
		Keymap, Error));
	AcRetailKeymap::FImportResult Imported;
	AcRetailKeymap::Import(Keymap, Bindings, Imported);
	const FAcInputChord* Toggle = Bindings.Find(TEXT("ui.chat_entry_toggle"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
	const FAcInputChord* Floating = Bindings.Find(TEXT("ui.floating_chat.4"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
	TestTrue(TEXT("Custom entry toggle imports"), Toggle && Toggle->Key == EKeys::F8);
	TestTrue(TEXT("Custom floating chat imports with Alt"), Floating && Floating->Key == EKeys::F9 && Floating->bAlt);
	return true;
}

// #8565: Chat hidden (the toggle key here, as Edit HUD's Show on the HUD) still takes a line: the entry taking the keyboard
// shows the window for now, its saved entry staying hidden, and once the entry lets the keyboard go it hides again.
// The key shows it again; Edit HUD refuses the key while it holds Chat's look.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatHiddenComposeTest,
	"Mattekar.UI.Chat.HiddenWindowStillComposes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatHiddenComposeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: chat entry focus checks skipped"));
		return true;
	}
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget& Chat = *Fixture.Chat();
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<SViewport> PreviousViewport = Slate.GetGameViewport();
	const TSharedRef<SViewport> Viewport = SNew(SViewport)[Fixture.Viewport.Layer];
	const TSharedRef<FSceneViewport> ViewportInterface = MakeShared<FSceneViewport>(Fixture.Viewport.World->GetGameViewport(), Viewport);
	Viewport->SetViewportInterface(ViewportInterface);
	FAcUiSlateTestHost KeyboardHost(Viewport, FVector2D(1920.0, 1080.0));
	Slate.RegisterGameViewport(Viewport);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterGameViewport();
		if (PreviousViewport.IsValid())
		{
			Slate.RegisterGameViewport(PreviousViewport.ToSharedRef());
		}
	};
	FAcLayoutProfileStore& Profiles = Fixture.Manager->GetLayoutProfiles();
	const auto SavedHidden = [&Profiles]()
	{
		const FAcLayoutEntry* Entry = Profiles.Find(TEXT("Chat"));
		return Entry && Entry->bHasVisible && !Entry->bVisible;
	};
	if (!TestTrue(TEXT("the toggle key hides Chat"), Fixture.Domain->ToggleChatWindowShown()))
	{
		return false;
	}
	Fixture.Settle(&Chat);
	TestTrue(TEXT("saved hidden"), SavedHidden());
	TestTrue(TEXT("its frame collapsed"), Chat.IsElementHidden() && Chat.IsElementCollapsed());

	TestTrue(TEXT("the chat key still opens the entry"), Chat.ToggleEntryForKey());
	TestTrue(TEXT("which has the keyboard"), Chat.ChatEntry->HasKeyboardFocus());
	TestTrue(TEXT("the window shows while the player types"), Chat.IsElementRevealed() && !Chat.IsElementCollapsed());
	Fixture.Settle(&Chat);
	TestTrue(TEXT("and stays shown through the next frames"), !Chat.IsElementCollapsed() && Chat.ChatEntry->HasKeyboardFocus());
	TestTrue(TEXT("its saved entry still hidden"), SavedHidden() && Chat.IsElementHidden());
	TestTrue(TEXT("the key again gives the keyboard back"), Chat.ToggleEntryForKey());
	Fixture.Settle(&Chat);
	TestTrue(TEXT("and the window hides again"), !Chat.IsElementRevealed() && Chat.IsElementCollapsed());

	// Enter's path (FocusEntryUnchecked) and a start key's reveal it the same way.
	TestTrue(TEXT("a start key opens it too"), Chat.OpenEntryForStartKey());
	TestTrue(TEXT("shown while typing"), !Chat.IsElementCollapsed() && Chat.ChatEntry->HasKeyboardFocus());
	Slate.SetUserFocusToGameViewport(Slate.GetUserIndexForKeyboard());
	Fixture.Settle(&Chat);
	TestTrue(TEXT("the keyboard gone back to the world hides it"), Chat.IsElementCollapsed());

	// The gamepad's wheel opens it from any tab: one showing no chat gives way to one that does.
	Fixture.Domain->SelectTab(AcChatTabs::CombatTabId);
	Fixture.Settle(&Chat);
	TestTrue(TEXT("Combat has no entry"), !Chat.CanOpenEntryForStartKey());
	TestTrue(TEXT("the gamepad's chat opens one"), Fixture.Domain->OpenEntryForGamepad());
	TestTrue(TEXT("on the Chat tab"), Chat.GetShownTabId() == AcChatTabs::MainTabId && Chat.ChatEntry->HasKeyboardFocus());
	TestTrue(TEXT("whose window is found by its keyboard"), Fixture.Domain->FindFocusedEntryWindow() == &Chat);
	Fixture.Domain->RecordSentChat(TEXT("hello"));
	TestTrue(TEXT("an earlier line comes back"), Chat.RecallLine(true) && Chat.ChatEntry->GetText().ToString() == TEXT("hello"));
	TestTrue(TEXT("and goes again"), Chat.RecallLine(false) && Chat.ChatEntry->GetText().IsEmpty());
	Slate.SetUserFocusToGameViewport(Slate.GetUserIndexForKeyboard());
	Fixture.Settle(&Chat);
	TestTrue(TEXT("the keyboard gone, no window has it"), !Fixture.Domain->FindFocusedEntryWindow());

	// A tell started from the retail log's name takes the same reveal.
	TestTrue(TEXT("a retail log tell opens the entry"), Chat.BeginTellRecipient(TEXT("Ann"), true));
	TestTrue(TEXT("shown for the tell"), !Chat.IsElementCollapsed() && Chat.ChatEntry->HasKeyboardFocus());
	Slate.SetUserFocusToGameViewport(Slate.GetUserIndexForKeyboard());
	Fixture.Settle(&Chat);
	TestTrue(TEXT("and hidden once the keyboard goes"), Chat.IsElementCollapsed());
	// Called off with a gamepad.
	Chat.ChatEntry->SetText(FText::FromString(Chat.ChatEntry->GetText().ToString() + TEXT("hi")));
	const FString Typed = Chat.ChatEntry->GetText().ToString();
	Chat.DropUntouchedTell();
	TestEqual(TEXT("what the player typed stays"), Chat.ChatEntry->GetText().ToString(), Typed);
	TestTrue(TEXT("another tell"), Chat.BeginTellRecipient(TEXT("Ann"), true) && !Chat.ChatEntry->GetText().IsEmpty());
	Chat.DropUntouchedTell();
	TestTrue(TEXT("one with nothing typed goes"), Chat.ChatEntry->GetText().IsEmpty());
	TestTrue(TEXT("a tell before a sent line"), Chat.BeginTellRecipient(TEXT("Ann"), true));
	const FText Prefill = Chat.ChatEntry->GetText();
	Chat.ChatEntry->OnTextCommitted.Broadcast(FText::FromString(TEXT("/bug")), ETextCommit::OnEnter);
	TestTrue(TEXT("the line went"), Chat.ChatEntry->GetText().IsEmpty());
	Chat.ChatEntry->SetText(Prefill);
	Chat.DropUntouchedTell();
	TestEqual(TEXT("the same text typed after it stays"), Chat.ChatEntry->GetText().ToString(), Prefill.ToString());
	Chat.ChatEntry->SetText(FText::GetEmpty());
	Slate.SetUserFocusToGameViewport(Slate.GetUserIndexForKeyboard());
	Fixture.Settle(&Chat);

	{
		UAcEditHudDomain* EditHud = NewObject<UAcEditHudDomain>();
		EditHud->ConnectForTesting(*Fixture.Manager, Fixture.Viewport.World, nullptr, AcChatDragTests::Gid, []() { return false; });
		ON_SCOPE_EXIT { EditHud->Deinitialize(); };
		TestTrue(TEXT("Edit HUD opens"), EditHud->Begin());
		TestFalse(TEXT("the key is refused while Edit HUD holds Chat's look"), Fixture.Domain->ToggleChatWindowShown());
		TestTrue(TEXT("Cancel"), EditHud->Cancel());
	}
	TestTrue(TEXT("the key shows Chat again"), Fixture.Domain->ToggleChatWindowShown());
	Fixture.Settle(&Chat);
	TestFalse(TEXT("its saved entry no longer hides it"), SavedHidden());
	TestTrue(TEXT("and it is shown"), !Chat.IsElementHidden() && !Chat.IsElementCollapsed());
	return true;
}

#endif
