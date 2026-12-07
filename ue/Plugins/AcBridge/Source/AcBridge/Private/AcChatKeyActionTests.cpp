#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatTestFixture.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "AcBridgeSubsystem.h"
#include "AcInputActionCatalog.h"
#include "AcRetailKeymap.h"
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
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatKeyCatalogTest,
	"Mattekar.Input.ChatCatalog", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatKeyCatalogTest::RunTest(const FString& Parameters)
{
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	TArray<FName> Actions{TEXT("ui.chat_entry_toggle")};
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

#endif
