#include "AcLegacyViewDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcHudLayoutTestViewport.h"
#include "AcInputActionCatalog.h"
#include "AcLegacyViewSurface.h"
#include "AcLocalSettingsScope.h"
#include "AcOriginalViewKeymap.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "MattekarPlayerSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"

namespace AcOriginalViewRetailKeysTests
{
	/** Player as it plays in Remastered: with the pad's default buttons on whatever the player left free (#9506). */
	FAcInputBindingSet AsPlayed(FAcInputBindingSet Player)
	{
		Player.ValidateAndRepair();
		AcGamepad::LayDefaultButtons(Player);
		return Player;
	}

	/** The keyboard action Key runs with the specified modifiers; None when none does. */
	FName ActionOn(const FAcInputBindingSet& Bindings, const FKey& Key, bool bAlt = false, bool bControl = false)
	{
		for (const FAcInputBindingEntry& Entry : Bindings.Entries)
		{
			const FAcInputChord& Chord = Entry.Chord;
			if (Entry.Device == EAcInputBindingDevice::KeyboardMouse && Chord.Key == Key && Chord.bAlt == bAlt &&
				!Chord.bShift && Chord.bControl == bControl && !Chord.bCommand)
			{
				return Entry.ActionId;
			}
		}
		return NAME_None;
	}

	/** The account's saved bindings as the store keeps them (empty when this run has no writable scope). */
	TArray<FString> SavedBindings()
	{
		TArray<FString> Lines;
		const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
		const FString& Filename = UMattekarPlayerSettings::GetUserConfigFilename();
		if (GConfig && !Scope.Section.IsEmpty() && !Filename.IsEmpty())
		{
			GConfig->GetSection(*Scope.Section, Lines, Filename);
		}
		return Lines;
	}
}

// The factory map keeps the retail bindings. Entering Original View installs the local Original View profile.
// Remastered edits wait for the return to Remastered. Exercise the transitions through the native UI preview.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailKeysTest,
	"Mattekar.UI.OriginalView.RetailKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailKeysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcOriginalViewRetailKeysTests;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
	UAcLegacyViewDomain* Legacy = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.OriginalView.Emulation"));
	IConsoleVariable* Enable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LegacyView.Enable"));
	if (!TestNotNull(TEXT("a game world has the bridge's input"), Input) ||
		!TestNotNull(TEXT("and Original View"), Legacy) || !TestNotNull(TEXT("the source cvar"), Source) ||
		!TestNotNull(TEXT("the enable cvar"), Enable))
	{
		return false;
	}
	const int32 PriorSource = Source->GetInt();
	const int32 PriorEnable = Enable->GetInt();
	ON_SCOPE_EXIT
	{
		Source->Set(PriorSource, ECVF_SetByConsole);
		Enable->Set(PriorEnable, ECVF_SetByConsole);
	};
	Source->Set(2, ECVF_SetByConsole); // the native UI preview
	Enable->Set(1, ECVF_SetByConsole);
	const auto Live = [Input]() -> const FAcInputBindingSet& { return Input->GetCommittedBindingsForDiagnostics(); };
	const TArray<FString> SavedBefore = SavedBindings();

	// F7 switches views in either preset.
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	Input->ApplyCommittedBindings(Classic);
	TestEqual(TEXT("Classic Remastered keeps G for Sit"), ActionOn(Live(), EKeys::G), FName(TEXT("combat.sit")));
	TestEqual(TEXT("Classic Remastered keeps V for shoulder"), ActionOn(Live(), EKeys::V), FName(TEXT("camera.shoulder")));
	TestEqual(TEXT("a Classic player's F7 toggles the view"), ActionOn(Live(), EKeys::F7), FName(TEXT("original_view.toggle")));

	// A Modern player with one key of their own.
	FAcInputBindingSet Own;
	Own.ResetToDefaults();
	*Own.FindMutable(TEXT("ui.journal"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
		FAcInputChord();
	*Own.FindMutable(TEXT("move.jump"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary) =
		FAcInputChord();
	Input->ApplyCommittedBindings(Own);
	TestTrue(TEXT("the player's set is live"), Live().Equals(AsPlayed(Own)));
	TestEqual(TEXT("a Modern player's G toggles the view"), ActionOn(Live(), EKeys::G), FName(TEXT("original_view.toggle")));
	TestEqual(TEXT("a Modern player's F7 toggles the view"), ActionOn(Live(), EKeys::F7), FName(TEXT("original_view.toggle")));
	TestEqual(TEXT("and / is not a key of theirs"), ActionOn(Live(), EKeys::Slash), FName());
	TestEqual(TEXT("a Modern player's T examines"), ActionOn(Live(), EKeys::T), FName(TEXT("selected.examine")));
	TestEqual(TEXT("the Modern 0 chord is free"), ActionOn(Live(), EKeys::Zero), NAME_None);
	TestEqual(TEXT("the Modern Ctrl+0 chord is free"), ActionOn(Live(), EKeys::Zero, false, true), NAME_None);

	FAcInputBindingSet Factory;
	Factory.ResetToOriginalView(Own);
	Factory.ValidateAndRepair();
	FAcOriginalViewKeymap Profile;
	Profile.Load();
	FAcInputBindingSet ExpectedOriginalView;
	ExpectedOriginalView.ResetToOriginalView(Own, &Profile);
	ExpectedOriginalView.ValidateAndRepair();

	Legacy->bLatestInWorld = true;
	if (!TestTrue(TEXT("Original View is entered"), Legacy->RequestEnter()))
	{
		return false;
	}
	TestTrue(TEXT("its keys are live"), Input->AreOriginalViewBindingsActive());
	TestTrue(TEXT("Original View installs the profile's bindings"), Live().Equals(ExpectedOriginalView));
	TestEqual(TEXT("factory 0 creates a shortcut"), ActionOn(Factory, EKeys::Zero), FName(TEXT("item_shortcut.create")));
	// #8410: the player presets walk on either Shift; retail's factory map only on LeftShift.
	TestEqual(TEXT("factory LeftShift walks"), ActionOn(Factory, EKeys::LeftShift), FName(TEXT("move.run")));
	TestEqual(TEXT("factory RightShift does not"), ActionOn(Factory, EKeys::RightShift), FName());
	TestEqual(TEXT("factory Ctrl+0 creates a shortcut"), ActionOn(Factory, EKeys::Zero, false, true),
		FName(TEXT("item_shortcut.create")));
	const auto ExpectFactory = [this, &Factory]()
	{
		const struct
		{
			FKey Key;
			bool bAlt;
			const TCHAR* Action;
		} Keys[] = {
			{EKeys::Slash, false, TEXT("select.closest_player")},
			{EKeys::M, false, TEXT("select.next_fellow")},
			{EKeys::E, false, TEXT("selected.examine")},
			{EKeys::F, false, TEXT("selected.pick_up")},
			{EKeys::T, false, TEXT("selected.split_stack")},
			{EKeys::S, false, TEXT("move.stop")},
			{EKeys::X, false, TEXT("move.backward")},
			{EKeys::Z, false, TEXT("move.strafe_left")},
			{EKeys::A, true, TEXT("move.strafe_left")},
			{EKeys::G, false, TEXT("original_view.toggle")},
			{EKeys::V, false, TEXT("combat.sit")},
			{EKeys::F7, false, TEXT("original_view.toggle")},
			{EKeys::Tab, false, TEXT("ui.chat_entry_toggle")},
			{EKeys::One, true, TEXT("ui.floating_chat.1")},
			{EKeys::Two, true, TEXT("ui.floating_chat.2")},
			{EKeys::Three, true, TEXT("ui.floating_chat.3")},
			{EKeys::Four, true, TEXT("ui.floating_chat.4")},
			{EKeys::F6, false, TEXT("ui.spell_components")},
			{EKeys::F2, false, TEXT("camera.alternate_mode")},
			{EKeys::Divide, false, TEXT("camera.alternate_mode")},
		};
		for (const auto& Expected : Keys)
		{
			TestEqual(FString::Printf(TEXT("factory: %s%s"), Expected.bAlt ? TEXT("Alt+") : TEXT(""),
				*Expected.Key.ToString()), ActionOn(Factory, Expected.Key, Expected.bAlt), FName(Expected.Action));
		}
	};
	ExpectFactory();
	const FAcInputChord* SecondaryToggle = Live().Find(TEXT("original_view.toggle"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary);
	TestTrue(TEXT("Original View keeps F7 as the secondary toggle"), SecondaryToggle && SecondaryToggle->Key == EKeys::F7);
	const FAcInputChord* PadJump = Live().Find(TEXT("move.jump"), EAcInputBindingDevice::Gamepad,
		EAcInputBindingSlot::Primary);
	TestTrue(TEXT("the gamepad keeps the player's bindings"), PadJump && !PadJump->IsValid());

	// A Settings apply in Original View is the player's: it waits for the way back.
	FAcInputBindingSet Edited = Own;
	FAcInputChord Journal;
	Journal.Key = EKeys::ScrollLock;
	*Edited.FindMutable(TEXT("ui.journal"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) = Journal;
	Input->ApplyCommittedBindings(Edited);
	TestTrue(TEXT("an apply in Original View leaves its keys live"), Live().Equals(ExpectedOriginalView));

	Legacy->RequestExit(TEXT("toggle"));
	TestFalse(TEXT("the toggle ends Original View's keys"), Input->AreOriginalViewBindingsActive());
	TestTrue(TEXT("the player's set, with the edit, is live exactly"), Live().Equals(AsPlayed(Edited)));

	// Again, then the world goes away under it.
	TestTrue(TEXT("Original View is entered again"), Legacy->RequestEnter());
	TestTrue(TEXT("re-entering restores the Original View profile"), Live().Equals(ExpectedOriginalView));
	Legacy->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("leaving the world leaves Original View"), Legacy->GetMode() == EAcLegacyViewMode::Remastered);
	TestFalse(TEXT("and its keys"), Input->AreOriginalViewBindingsActive());
	TestTrue(TEXT("the player's set is live again"), Live().Equals(AsPlayed(Edited)));

	TestTrue(TEXT("the saved bindings are untouched"), SavedBindings() == SavedBefore);
	return true;
}

// #6113: Original View's keys are kept across view switches, and follow the player's set and the keymap when either
// changes between them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailKeysReuseTest,
	"Mattekar.UI.OriginalView.RetailKeysReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailKeysReuseTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
	UAcLegacyViewDomain* Legacy = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.OriginalView.Emulation"));
	IConsoleVariable* Enable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LegacyView.Enable"));
	if (!TestNotNull(TEXT("a game world has the bridge's input"), Input) ||
		!TestNotNull(TEXT("and Original View"), Legacy) || !TestNotNull(TEXT("the source cvar"), Source) ||
		!TestNotNull(TEXT("the enable cvar"), Enable))
	{
		return false;
	}
	const int32 PriorSource = Source->GetInt();
	const int32 PriorEnable = Enable->GetInt();
	ON_SCOPE_EXIT
	{
		Source->Set(PriorSource, ECVF_SetByConsole);
		Enable->Set(PriorEnable, ECVF_SetByConsole);
	};
	Source->Set(2, ECVF_SetByConsole); // the native UI preview
	Enable->Set(1, ECVF_SetByConsole);
	Legacy->bLatestInWorld = true;
	const auto Live = [Input]() -> const FAcInputBindingSet& { return Input->GetCommittedBindingsForDiagnostics(); };
	constexpr EAcInputBindingDevice Gamepad = EAcInputBindingDevice::Gamepad;
	constexpr EAcInputBindingDevice Keyboard = EAcInputBindingDevice::KeyboardMouse;
	constexpr EAcInputBindingSlot Primary = EAcInputBindingSlot::Primary;
	const FName Jump(TEXT("move.jump"));
	const FName Forward(TEXT("move.forward"));

	FAcInputBindingSet Own;
	Own.ResetToDefaults();
	Input->ApplyCommittedBindings(Own);
	if (!TestTrue(TEXT("Original View is entered"), Legacy->RequestEnter()))
	{
		return false;
	}
	FAcOriginalViewKeymap Saved;
	Saved.Load();
	const auto Expected = [&Saved](const FAcInputBindingSet& Player)
	{
		FAcInputBindingSet Projection;
		Projection.ResetToOriginalView(Player, &Saved);
		Projection.ValidateAndRepair();
		return Projection;
	};
	const FAcInputBindingSet First = Live();
	TestTrue(TEXT("the first entry installs the profile's keys"), First.Equals(Expected(Own)));
	Legacy->RequestExit(TEXT("toggle"));
	TestTrue(TEXT("Original View is entered again"), Legacy->RequestEnter());
	TestTrue(TEXT("the second entry installs the same keys"), Live().Equals(First));
	Legacy->RequestExit(TEXT("toggle"));

	// The player rebinds between visits: the gamepad, which Original View takes from them, follows.
	FAcInputBindingSet Rebound = Own;
	FAcInputChord* ReboundJump = Rebound.FindMutable(Jump, Gamepad, Primary);
	FAcInputChord ReboundChord;
	ReboundChord.Key = EKeys::Gamepad_RightThumbstick;
	*ReboundJump = ReboundJump->IsValid() ? FAcInputChord() : ReboundChord;
	Input->ApplyCommittedBindings(Rebound);
	Rebound.ValidateAndRepair();
	TestFalse(TEXT("the rebind changes Original View's keys"), Expected(Rebound).Equals(First));
	TestTrue(TEXT("Original View is entered after the rebind"), Legacy->RequestEnter());
	TestTrue(TEXT("its keys follow the rebind"), Live().Equals(Expected(Rebound)));

	// The Original View keymap is saved in Options: the next visit uses it.
	FAcOriginalViewKeymap Edited = Saved;
	FAcInputChord V;
	V.Key = EKeys::V;
	FName Conflict;
	TestTrue(TEXT("the fixture moves V to forward"),
		Edited.TryAssign(Forward, 0, V, true, Conflict) == FAcOriginalViewKeymap::EAssignment::Applied);
	FString Error;
	if (Input->ApplyOriginalViewKeymap(Edited, Error))
	{
		Legacy->RequestExit(TEXT("toggle"));
		TestTrue(TEXT("Original View is entered after the save"), Legacy->RequestEnter());
		const FAcInputChord* EditedForward = Live().Find(Forward, Keyboard, Primary);
		TestTrue(TEXT("forward is on V"), EditedForward && EditedForward->Key == EKeys::V);
		TestTrue(TEXT("the saved keymap is restored"), Input->ApplyOriginalViewKeymap(Saved, Error));
	}
	else
	{
		AddWarning(FString::Printf(TEXT("The keymap cannot be saved in this run (%s): a saved keymap is not checked"),
			*Error));
	}
	Legacy->RequestExit(TEXT("toggle"));
	TestTrue(TEXT("the player's set is live again"), Live().Equals(AcOriginalViewRetailKeysTests::AsPlayed(Rebound)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewCustomToggleTest,
	"Mattekar.UI.OriginalView.CustomToggleRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewCustomToggleTest::RunTest(const FString&)
{
	const FHudLayoutTestViewport Fixture(UGameViewportClient::StaticClass(), EWorldType::Game);
	TGuardValue<TObjectPtr<UGameViewportClient>> ViewportGuard(GEngine->GameViewport, Fixture.World->GetGameViewport());
	UAcBridgeSubsystem* Bridge = Fixture.World->GetSubsystem<UAcBridgeSubsystem>();
	UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
	UAcLegacyViewDomain* View = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.OriginalView.Emulation"));
	IConsoleVariable* Enable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LegacyView.Enable"));
	if (!TestNotNull(TEXT("the bridge has input"), Input) || !TestNotNull(TEXT("the view domain exists"), View) ||
		!TestNotNull(TEXT("the source cvar exists"), Source) || !TestNotNull(TEXT("the enable cvar exists"), Enable))
	{
		return false;
	}
	const int32 PriorSource = Source->GetInt();
	const int32 PriorEnable = Enable->GetInt();
	ON_SCOPE_EXIT
	{
		Source->Set(PriorSource, ECVF_SetByConsole);
		Enable->Set(PriorEnable, ECVF_SetByConsole);
	};
	Source->Set(2, ECVF_SetByConsole); // Native UI preview, with the same committed view bindings.
	Enable->Set(1, ECVF_SetByConsole);
	FAcBridgeInputTestAccess::SetSavedOriginalViewKeymap(*Input, MakeShared<FAcOriginalViewKeymap>());
	View->bLatestInWorld = true;
	FAcFrameContextV2 InWorld{};
	InWorld.bInWorld = true;
	const FName Toggle(TEXT("original_view.toggle"));
	const auto PressToggle = [&](const FKey& Key)
	{
		const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
		FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
		const bool bMatches = Input->MatchesCommittedAction(Toggle, Event);
		FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, false);
		if (bMatches)
		{
			const int32 Binding = FAcBridgeInputTestAccess::AddBinding(*Input, Toggle, Key);
			FAcBridgeInputTestAccess::Press(*Input, Binding);
			FAcBridgeInputTestAccess::Release(*Input, Binding);
			View->TickDomain(InWorld, 0.0f);
		}
		return bMatches;
	};
	const auto CheckHint = [&](const FString& Expected)
	{
		View->Surface->ArmEmulationHint(100.0);
		TestEqual(TEXT("the entry hint names the active return key"), View->Surface->GetEmulationHintText(), Expected);
		View->Surface->RemoveEmulationHint();
	};
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	Input->ApplyCommittedBindings(Classic);
	TestFalse(TEXT("Classic G is not the toggle"), PressToggle(EKeys::G));
	TestTrue(TEXT("Classic F7 enters Original View"), PressToggle(EKeys::F7));
	TestTrue(TEXT("Original View's input is active"), Input->AreOriginalViewBindingsActive());
	CheckHint(TEXT("Original View - press F7 to return"));
	TestTrue(TEXT("Classic F7 leaves Original View"), PressToggle(EKeys::F7));
	TestFalse(TEXT("Classic bindings are restored"), Input->AreOriginalViewBindingsActive());

	constexpr EAcInputBindingDevice Keyboard = EAcInputBindingDevice::KeyboardMouse;
	FAcInputChord Custom;
	Custom.Key = EKeys::ScrollLock;
	FAcInputChord Alternate;
	Alternate.Key = EKeys::Pause;
	TestTrue(TEXT("the primary key is reassigned"),
		Classic.ReplaceConflictAndAssign(Toggle, Keyboard, EAcInputBindingSlot::Primary, Custom));
	TestTrue(TEXT("the secondary key is reassigned"),
		Classic.ReplaceConflictAndAssign(Toggle, Keyboard, EAcInputBindingSlot::Secondary, Alternate));
	Input->ApplyCommittedBindings(Classic);
	TestTrue(TEXT("the custom key enters Original View"), PressToggle(Custom.Key));
	TestTrue(TEXT("Original View's input is active after the custom press"), Input->AreOriginalViewBindingsActive());
	CheckHint(TEXT("Original View - press ") + Custom.ToDisplayString() + TEXT(" to return"));
	TestEqual(TEXT("the second custom key also carries over"),
		AcOriginalViewRetailKeysTests::ActionOn(Input->GetCommittedBindingsForDiagnostics(), Alternate.Key), Toggle);
	TestTrue(TEXT("the same custom key leaves Original View"), PressToggle(Custom.Key));
	TestFalse(TEXT("Original View's input is inactive"), Input->AreOriginalViewBindingsActive());
	TestTrue(TEXT("the player's custom keys are restored"),
		Input->GetCommittedBindingsForDiagnostics().Equals(AcOriginalViewRetailKeysTests::AsPlayed(Classic)));
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
