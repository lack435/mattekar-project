#include "AcInputActionCatalog.h"
#include "AcInputBindingStore.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "GenericPlatform/GenericApplication.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace AcInputCombatModesTests
{
	FAcInputChord KeyChord(const FKey& Key, bool bControl = false)
	{
		FAcInputChord Chord;
		Chord.Key = Key;
		Chord.bControl = bControl;
		return Chord;
	}

	FModifierKeysState Modifiers(bool bControl)
	{
		return FModifierKeysState(false, false, bControl, false, false, false, false, false, false);
	}

	bool Assign(FAcInputBindingSet& Bindings, const TCHAR* ActionId, const FAcInputChord& Chord, FName& OutConflict)
	{
		EAcInputBindingDevice Device = EAcInputBindingDevice::KeyboardMouse;
		EAcInputBindingSlot Slot = EAcInputBindingSlot::Primary;
		return Bindings.TryAssign(ActionId, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, Chord,
			OutConflict, Device, Slot);
	}
}

// #3698: a mode-specific binding layers over a mode-independent one on the same chord instead of conflicting with
// it; two mode-independent bindings, or two whose modes overlap, still conflict.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputCombatModeConflictTest,
	"Mattekar.Input.CombatModes.Conflicts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputCombatModeConflictTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputCombatModesTests;
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	FAcInputBindingSet Repaired = Bindings;
	TestFalse(TEXT("the default layout needs no repair"), Repaired.ValidateAndRepair());
	const FAcInputChord* PlainOne = Bindings.Find(TEXT("item_shortcut.1"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Secondary);
	const FAcInputChord* SpellOne = Bindings.Find(TEXT("action_bar.1"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	TestTrue(TEXT("1 is both item shortcut 1 and the spell bar's slot 1"), PlainOne && SpellOne &&
		PlainOne->Equals(KeyChord(EKeys::One)) && SpellOne->Equals(KeyChord(EKeys::One)));
	const FAcInputChord* AttackLow = Bindings.Find(TEXT("combat.attack_low"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	TestTrue(TEXT("Delete is Attack Low beside Previous Spell"), AttackLow && AttackLow->Equals(KeyChord(EKeys::Delete)));

	FName Conflict;
	TestTrue(TEXT("a mode-independent action takes a magic-only key"),
		Assign(Bindings, TEXT("ui.inventory"), KeyChord(EKeys::Delete), Conflict));
	TestFalse(TEXT("two mode-independent actions conflict"),
		Assign(Bindings, TEXT("ui.map"), KeyChord(EKeys::W), Conflict));
	TestEqual(TEXT("with the one holding it"), Conflict, FName(TEXT("move.forward")));
	TestFalse(TEXT("two magic actions conflict"),
		Assign(Bindings, TEXT("spell.cast_selected"), KeyChord(EKeys::PageDown), Conflict));
	TestEqual(TEXT("with the magic one"), Conflict, FName(TEXT("spell.select_next")));
	TestFalse(TEXT("melee-and-missile actions conflict with each other"),
		Assign(Bindings, TEXT("combat.power_increase"), KeyChord(EKeys::End), Conflict));
	TestEqual(TEXT("not with the magic action on End"), Conflict, FName(TEXT("combat.attack_medium")));
	TestTrue(TEXT("but not with a magic one"),
		Assign(Bindings, TEXT("combat.power_increase"), KeyChord(EKeys::Insert, true), Conflict));

	TestTrue(TEXT("Any conflicts only with Any"),
		AcInputActionCatalog::CombatModesConflict(EAcInputCombatModes::Any, EAcInputCombatModes::Any) &&
		!AcInputActionCatalog::CombatModesConflict(EAcInputCombatModes::Any, EAcInputCombatModes::Magic));
	TestTrue(TEXT("specific modes conflict when they overlap"),
		AcInputActionCatalog::CombatModesConflict(EAcInputCombatModes::MeleeOrMissile, EAcInputCombatModes::Missile) &&
		!AcInputActionCatalog::CombatModesConflict(EAcInputCombatModes::MeleeOrMissile, EAcInputCombatModes::Magic));
	return true;
}

// #3698: which binding a press fires, by combat mode: the spell bar's 1 in magic mode, item shortcut 1 elsewhere,
// and the more specific Ctrl+1 over both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputCombatModeDispatchTest,
	"Mattekar.Input.CombatModes.Dispatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputCombatModeDispatchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputCombatModesTests;
	using AcInputActionCatalog::FAcInputKeyCandidate;
	using AcInputActionCatalog::WinsKeyPress;
	const FAcInputKeyCandidate Shortcut{KeyChord(EKeys::One), EAcInputCombatModes::Any};
	const FAcInputKeyCandidate ShortcutControl{KeyChord(EKeys::One, true), EAcInputCombatModes::Any};
	const FAcInputKeyCandidate Spell{KeyChord(EKeys::One), EAcInputCombatModes::Magic};
	const FAcInputKeyCandidate SameKey[] = {Shortcut, ShortcutControl, Spell};
	for (const EAcInputCombatModes Mode :
		{EAcInputCombatModes::Peace, EAcInputCombatModes::Melee, EAcInputCombatModes::Missile})
	{
		TestTrue(TEXT("outside magic, 1 uses the shortcut"), WinsKeyPress(Shortcut, SameKey, Modifiers(false), Mode));
		TestFalse(TEXT("and not the spell bar"), WinsKeyPress(Spell, SameKey, Modifiers(false), Mode));
	}
	TestTrue(TEXT("in magic, 1 casts from the spell bar"),
		WinsKeyPress(Spell, SameKey, Modifiers(false), EAcInputCombatModes::Magic));
	TestFalse(TEXT("and the shortcut gives way"),
		WinsKeyPress(Shortcut, SameKey, Modifiers(false), EAcInputCombatModes::Magic));
	TestTrue(TEXT("Ctrl+1 is the shortcut in magic too"),
		WinsKeyPress(ShortcutControl, SameKey, Modifiers(true), EAcInputCombatModes::Magic));
	TestFalse(TEXT("over the spell bar's plain 1"),
		WinsKeyPress(Spell, SameKey, Modifiers(true), EAcInputCombatModes::Magic));

	TestTrue(TEXT("retail melee"), AcInputActionCatalog::CombatModeFromRetail(2u) == EAcInputCombatModes::Melee);
	TestTrue(TEXT("retail magic"), AcInputActionCatalog::CombatModeFromRetail(8u) == EAcInputCombatModes::Magic);
	TestTrue(TEXT("nothing read is peace"), AcInputActionCatalog::CombatModeFromRetail(0u) == EAcInputCombatModes::Peace);

	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	const TArray<AcInputActionCatalog::FAcInputLayeredBinding> Layered =
		AcInputActionCatalog::FindLayeredBindings(Bindings, TEXT("item_shortcut.1"));
	TestTrue(TEXT("item shortcut 1's plain 1 is the spell bar's in magic mode"), Layered.Num() == 1 &&
		Layered[0].OverridingAction == TEXT("action_bar.1") && Layered[0].Modes == EAcInputCombatModes::Magic);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputOptionsModifiersTest,
	"Mattekar.Input.OptionsModifiers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputOptionsModifiersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputCombatModesTests;
	using AcInputActionCatalog::FAcInputKeyCandidate;
	using AcInputActionCatalog::WinsKeyPress;
	constexpr EAcInputCombatModes Peace = EAcInputCombatModes::Peace;
	const FAcInputKeyCandidate Options{KeyChord(EKeys::F11), EAcInputCombatModes::Any, TEXT("ui.options")};
	const FAcInputKeyCandidate Rebound{KeyChord(EKeys::F11, true), EAcInputCombatModes::Any, TEXT("ui.options")};
	const FAcInputKeyCandidate Gameplay{KeyChord(EKeys::F11), EAcInputCombatModes::Any, TEXT("item_shortcut.1")};
	const FAcInputKeyCandidate SameKey[] = {Options, Rebound, Gameplay};
	const FModifierKeysState ControlShift(true, false, true, false, false, false, false, false, false);
	TestTrue(TEXT("plain F11 opens Options"), WinsKeyPress(Options, SameKey, Modifiers(false), Peace));
	TestFalse(TEXT("DHS chord does not open Options"), WinsKeyPress(Options, SameKey, ControlShift, Peace));
	TestTrue(TEXT("a rebound Options chord works"), WinsKeyPress(Rebound, SameKey, Modifiers(true), Peace));
	TestFalse(TEXT("the rebound Options chord rejects an extra modifier"),
		WinsKeyPress(Rebound, SameKey, ControlShift, Peace));
	TestTrue(TEXT("an unmatched Options chord does not shadow a gameplay binding"),
		WinsKeyPress(Gameplay, SameKey, ControlShift, Peace));

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
	const int32 Binding = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("ui.options"), EKeys::F11);
	Input->NotifyModifierKeysChanged(ControlShift);
	Input->NotifyPhysicalKeyPressed(EKeys::F11);
	Input->NotifyPhysicalKeyReleased(EKeys::F11);
	Input->NotifyModifierKeysChanged(Modifiers(false));
	FAcBridgeInputTestAccess::Press(*Input, Binding);
	TestFalse(TEXT("a quick DHS chord still uses the modifiers at its key-down"),
		Input->ConsumeActionPressed(TEXT("ui.options")));

	Input->NotifyPhysicalKeyPressed(EKeys::F11);
	Input->NotifyModifierKeysChanged(ControlShift);
	FAcBridgeInputTestAccess::Press(*Input, Binding);
	TestTrue(TEXT("plain F11 still opens Options if modifiers are pressed after its key-down"),
		Input->ConsumeActionPressed(TEXT("ui.options")));
	return true;
}

// #3698: an attack key holds the attack in melee and missile mode beside the combat bar's own hold; the attack
// goes only when both have let go, and leaving melee and missile lets go of both. In magic mode the same key is the
// spell key, and its release lets go of nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputCombatModeAttackHoldTest,
	"Mattekar.Input.CombatModes.AttackHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputCombatModeAttackHoldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	const int32 AttackLow = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("combat.attack_low"), EKeys::Delete);
	const int32 PreviousSpell = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("spell.select_previous"), EKeys::Delete);
	const auto Attacking = [Input]()
	{
		return (Input->GetHeldButtonMaskForDiagnostics() & AC_IN_ATTACK) != 0u;
	};
	Input->SetCombatMode(EAcInputCombatModes::Melee);
	FAcBridgeInputTestAccess::Press(*Input, AttackLow);
	TestTrue(TEXT("Delete holds the attack in melee"), Attacking());
	Input->SetCombatAttackHeld(AC_ATK_HEIGHT_HIGH, true);
	FAcBridgeInputTestAccess::Release(*Input, AttackLow);
	TestTrue(TEXT("letting go of the key keeps the bar's hold"), Attacking());
	Input->SetCombatAttackHeld(AC_ATK_HEIGHT_HIGH, false);
	TestFalse(TEXT("the attack goes when both have let go"), Attacking());

	FAcBridgeInputTestAccess::Press(*Input, AttackLow);
	Input->SetCombatMode(EAcInputCombatModes::Peace);
	TestFalse(TEXT("leaving melee lets go of a held key's attack"), Attacking());
	FAcBridgeInputTestAccess::Release(*Input, AttackLow);

	Input->SetCombatMode(EAcInputCombatModes::Magic);
	Input->SetCombatAttackHeld(AC_ATK_HEIGHT_MEDIUM, true);
	FAcBridgeInputTestAccess::Press(*Input, AttackLow);
	FAcBridgeInputTestAccess::Press(*Input, PreviousSpell);
	TestTrue(TEXT("in magic Delete is the spell key"), Input->ConsumeActionPressed(TEXT("spell.select_previous")));
	FAcBridgeInputTestAccess::Release(*Input, AttackLow);
	TestTrue(TEXT("and its release lets go of no attack"), Attacking());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputLayeredStanceAttackTest,
	"Mattekar.Input.CombatModes.LayeredStanceAttack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputLayeredStanceAttackTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	for (const bool bAttackFirst : {false, true})
	{
		for (const EAcInputCombatModes Mode : {EAcInputCombatModes::Peace, EAcInputCombatModes::Melee})
		{
			UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
			Access::SetNativeLobby(*Input, *Lobby);
			const int32 Inventory = Access::AddBinding(*Input, TEXT("ui.inventory"), EKeys::End);
			const int32 Attack = Access::AddBinding(*Input, TEXT("combat.attack_medium"), EKeys::End);
			Access::Press(*Input, bAttackFirst ? Attack : Inventory);
			Access::Press(*Input, bAttackFirst ? Inventory : Attack);
			TestEqual(TEXT("neither action runs during callback collection"),
				Input->GetActionActivationSerialForDiagnostics(), uint64{0});

			// Supply the mode visible to dispatch once this input tick's stance has been resolved.
			Input->SetCombatMode(Mode);
			Access::Release(*Input, Inventory);
			Access::Release(*Input, Attack);
			Access::DispatchStanceBindings(*Input);

			const bool bPeace = Mode == EAcInputCombatModes::Peace;
			TestEqual(TEXT("exactly one binding fires in either callback order"),
				Input->GetActionActivationSerialForDiagnostics(), uint64{1});
			TestEqual(TEXT("the resolved mode selects the binding"), Input->GetLastActivatedActionForDiagnostics(),
				FName(bPeace ? TEXT("ui.inventory") : TEXT("combat.attack_medium")));
			TestEqual(TEXT("only the peace action enters the one-frame buffer"),
				Input->ConsumeActionPressed(TEXT("ui.inventory")), bPeace);
			TestFalse(TEXT("an early release still ends the attack hold"), Access::IsBindingActive(*Input, Attack));
		}
	}
	return true;
}

// #3698: an account saved before schema 4 gets item shortcuts' plain 1-9 where that slot is empty and the key is
// free; a key the player gave another action stays theirs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputItemShortcutNumberKeysMigrationTest,
	"Mattekar.Input.Bindings.ItemShortcutNumberKeysMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputItemShortcutNumberKeysMigrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputCombatModesTests;
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	for (int32 Number = 1; Number <= 9; ++Number)
	{
		*Bindings.FindMutable(FName(*FString::Printf(TEXT("item_shortcut.%d"), Number)),
			EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary) = FAcInputChord();
	}
	*Bindings.FindMutable(TEXT("ui.journal"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
		KeyChord(EKeys::Three);
	FAcInputBindingSet Current = Bindings;
	TestFalse(TEXT("schema 4 is left as saved"), FAcInputBindingStore::MigrateItemShortcutNumberKeys(4, Current));
	TestTrue(TEXT("schema 3 migrates"), FAcInputBindingStore::MigrateItemShortcutNumberKeys(3, Bindings));
	const auto Secondary = [&Bindings](int32 Number)
	{
		return *Bindings.Find(FName(*FString::Printf(TEXT("item_shortcut.%d"), Number)),
			EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary);
	};
	TestTrue(TEXT("item shortcut 1 gets 1"), Secondary(1).Equals(KeyChord(EKeys::One)));
	TestFalse(TEXT("item shortcut 3 does not take the player's 3"), Secondary(3).IsValid());
	TestTrue(TEXT("which stays the journal's"), Bindings.Find(TEXT("ui.journal"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary)->Equals(KeyChord(EKeys::Three)));
	TestFalse(TEXT("and the result needs no repair"), Bindings.ValidateAndRepair());
	return true;
}

// #3698: Settings lists the rows by category, every action once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputPresentationOrderTest,
	"Mattekar.Input.CombatModes.PresentationOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputPresentationOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TArray<FAcInputActionDefinition>& Definitions = AcInputActionCatalog::Definitions();
	const TArray<int32>& Order = AcInputActionCatalog::PresentationOrder();
	TestEqual(TEXT("every action once"), TSet<int32>(Order).Num(), Definitions.Num());
	bool bGrouped = true;
	for (int32 Index = 1; Index < Order.Num(); ++Index)
	{
		bGrouped = bGrouped && Definitions[Order[Index - 1]].Category <= Definitions[Order[Index]].Category;
	}
	TestTrue(TEXT("grouped by category"), bGrouped);
	return true;
}

#endif
