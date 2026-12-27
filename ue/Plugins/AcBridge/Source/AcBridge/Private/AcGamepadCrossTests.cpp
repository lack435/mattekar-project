#include "AcGamepadCross.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcGamepad.h"
#include "AcGamepadCrossDomain.h"
#include "AcUiModel.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// #9506: the item shortcuts under a held trigger.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCrossPlacesTest, "Mattekar.Input.Gamepad.CrossPlaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCrossPlacesTest::RunTest(const FString&)
{
	using ESet = EAcGamepadCrossSet;
	TestEqual(TEXT("the left trigger starts the item shortcuts"), FAcGamepadCrosses::ShortcutOf(ESet::Left, 0), 0);
	TestEqual(TEXT("the right trigger goes on with them"), FAcGamepadCrosses::ShortcutOf(ESet::Right, 0), 8);
	TestEqual(TEXT("both reach the last"), FAcGamepadCrosses::ShortcutOf(ESet::Both, 1), 17);
	TestEqual(TEXT("and no further"), FAcGamepadCrosses::ShortcutOf(ESet::Both, 2), int32(INDEX_NONE));
	TestEqual(TEXT("no trigger, no slot"), FAcGamepadCrosses::ShortcutOf(ESet::None, 0), int32(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCrossPressTest, "Mattekar.Input.Gamepad.CrossPresses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCrossPressTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	IConsoleVariable& Switch = *IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Gamepad"));
	const int32 Previous = Switch.GetInt();
	ON_SCOPE_EXIT { Switch.SetWithCurrentPriority(Previous); };
	Switch.SetWithCurrentPriority(1);

	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->ApplyCommittedBindings(Player);
	FAcGamepadCrosses& Crosses = Input->GetGamepadCrosses();
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey LT = EKeys::Gamepad_LeftTrigger;
	const FKey RT = EKeys::Gamepad_RightTrigger;
	const auto Press = [Input](const FKey& Key, bool bRepeat = false, bool bGameHasPad = true)
	{
		return Access::PressForCross(*Input, Key, bRepeat, bGameHasPad);
	};

	TestFalse(TEXT("without a trigger a button is its own"), Press(A));
	TestFalse(TEXT("a trigger itself goes on"), Press(LT));
	TestTrue(TEXT("a button already down keeps what it was doing"), !Press(A, true) && !Crosses.Release(A));
	TestTrue(TEXT("a press under the trigger is the slot's alone"), Press(A));
	TArray<FAcGamepadCrosses::FPress> Presses = Crosses.TakePresses();
	TestTrue(TEXT("one press of the last slot"), Presses.Num() == 1 && Presses[0].Set == EAcGamepadCrossSet::Left &&
		Presses[0].Button == 7);
	TestTrue(TEXT("lit while down"), Crosses.IsDown(7));
	TestTrue(TEXT("its repeats go nowhere"), Press(A, true) && Crosses.TakePresses().IsEmpty());
	TestFalse(TEXT("the trigger let go first"), Crosses.Release(LT));
	TestTrue(TEXT("fires nothing"), Crosses.GetSet() == EAcGamepadCrossSet::None && Crosses.TakePresses().IsEmpty());
	TestTrue(TEXT("the button's repeats and release still go nowhere"), Press(A, true) && Crosses.Release(A));
	TestFalse(TEXT("and its next press is its own again"), Press(A));

	Press(RT);
	TestFalse(TEXT("the shoulders keep targeting"), Press(EKeys::Gamepad_RightShoulder));
	Input->SetCombatMode(EAcInputCombatModes::Magic);
	TestTrue(TEXT("in the magic stance the D-pad is the held trigger's before the spell bar's"),
		Press(EKeys::Gamepad_DPad_Left) && Crosses.TakePresses().Num() == 1);
	Press(LT);
	Press(B);
	Presses = Crosses.TakePresses();
	TestTrue(TEXT("both triggers are a set of their own"), Presses.Num() == 1 &&
		Presses[0].Set == EAcGamepadCrossSet::Both && Presses[0].Button == 6);

	Crosses.Release(B);
	TestFalse(TEXT("where a window has the pad a button is the window's"), Press(B, false, false));
	TestTrue(TEXT("and the sets are closed"), Crosses.GetSet() == EAcGamepadCrossSet::None);
	Press(RT);
	Access::SetInWorld(*Input, false);
	TestTrue(TEXT("out of the world too"), !Press(B) && Crosses.GetSet() == EAcGamepadCrossSet::None);
	Access::SetInWorld(*Input, true);

	TestTrue(TEXT("the triggers' buttons are known for their pictures"), Input->FindGamepadKey(TEXT("gamepad.cross_left")) == LT);
	Player.FindMutable(TEXT("camera.zoom"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key =
		EKeys::Gamepad_RightTriggerAxis;
	Input->ApplyCommittedBindings(Player);
	TestFalse(TEXT("a trigger the player zooms with opens no set"), Input->FindGamepadKey(TEXT("gamepad.cross_right")).IsValid());

	Switch.SetWithCurrentPriority(0);
	Access::FollowGamepadSwitch(*Input);
	TestTrue(TEXT("switched off, nothing is taken"), !Press(LT) && !Press(A) && Crosses.TakePresses().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCrossAskTest, "Mattekar.Input.Gamepad.CrossAsks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCrossAskTest::RunTest(const FString&)
{
	FAcGamepadCrosses Crosses;
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey RT = EKeys::Gamepad_RightTrigger;
	Crosses.Ask();
	TestTrue(TEXT("while it asks a button is taken without a trigger"), Crosses.Press(A, false) && Crosses.Release(A));
	TestTrue(TEXT("and answers nothing"), Crosses.TakePresses().IsEmpty());
	Crosses.Press(RT, false);
	Crosses.HoldTrigger(EAcGamepadCrossTrigger::Right, RT);
	TestTrue(TEXT("a trigger answers nothing by itself"), Crosses.TakePresses().IsEmpty());
	Crosses.Press(B, false);
	TArray<FAcGamepadCrosses::FPress> Presses = Crosses.TakePresses();
	TestTrue(TEXT("under it a button is its slot, B too"), Presses.Num() == 1 && Presses[0].Set == EAcGamepadCrossSet::Right &&
		Presses[0].Button == 6);
	Crosses.Release(RT);
	TestTrue(TEXT("the trigger let go fires nothing"), Crosses.TakePresses().IsEmpty() && Crosses.Release(B));
	Crosses.Press(EKeys::Gamepad_RightShoulder, false);
	Crosses.Press(B, false);
	Presses = Crosses.TakePresses();
	TestTrue(TEXT("a shoulder button answers nothing and B gives up"), Presses.Num() == 1 &&
		Presses[0].Button == FAcGamepadCrosses::Cancel);
	Crosses.Press(RT, false);
	Crosses.HoldTrigger(EAcGamepadCrossTrigger::Right, RT);
	TestFalse(TEXT("not answered yet"), Crosses.IsAnswerOver());
	Crosses.Press(A, false);
	Crosses.SetAnswered();
	TestFalse(TEXT("answered, it goes on while the trigger is held"), Crosses.IsAnswerOver());
	Crosses.Release(RT);
	TestTrue(TEXT("and a press after that is no answer"), Crosses.IsAnswerOver());
	Crosses.StopAsking();
	TestTrue(TEXT("the asking over, what was pressed is gone with it"), !Crosses.IsAsking() &&
		Crosses.GetSet() == EAcGamepadCrossSet::None && Crosses.TakePresses().IsEmpty());
	TestTrue(TEXT("and a button still down goes nowhere"), Crosses.Press(A, true) && Crosses.Release(A));
	TestFalse(TEXT("its next press is its own"), Crosses.Press(A, false));

	const FKey LT = EKeys::Gamepad_LeftTrigger;
	Crosses.Ask();
	Crosses.HoldTrigger(EAcGamepadCrossTrigger::Left, LT);
	Crosses.Press(A, false);
	Presses = Crosses.TakePresses();
	TestTrue(TEXT("the left trigger's slots answer too"), Presses.Num() == 1 &&
		Presses[0].Set == EAcGamepadCrossSet::Left && Presses[0].Button == 7);
	Crosses.StopAsking();

	// Y casts the marked spell in the window under the picture.
	const FKey Y = EKeys::Gamepad_FaceButton_Top;
	Crosses.Ask();
	Crosses.SetAnswered();
	TestTrue(TEXT("a button that ends the answered asking does nothing else"), Crosses.IsAnswerOver() && Crosses.EndAnswerWith(Y) &&
		!Crosses.IsAsking() && Crosses.TakePresses().IsEmpty() && Crosses.Press(Y, true) && Crosses.Release(Y));
	Crosses.Ask();
	Crosses.SetAnswered();
	TestFalse(TEXT("a step goes on in the window"), Crosses.EndAnswerWith(EKeys::Gamepad_DPad_Down) || Crosses.IsAsking());
	for (const FKey& Shoulder : {EKeys::Gamepad_LeftShoulder, EKeys::Gamepad_RightShoulder})
	{
		Crosses.Ask();
		Crosses.SetAnswered();
		TestFalse(TEXT("a shoulder button goes on in the window"), Crosses.EndAnswerWith(Shoulder) || Crosses.IsAsking());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCrossCanAskTest, "Mattekar.Input.Gamepad.CrossAskRequiresFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCrossCanAskTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	IConsoleVariable& Switch = *IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Gamepad"));
	const int32 Previous = Switch.GetInt();
	ON_SCOPE_EXIT { Switch.SetWithCurrentPriority(Previous); };
	Switch.SetWithCurrentPriority(1);

	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->ApplyCommittedBindings(Player);
	Access::DeviceTracker(*Input).NoteKey(EKeys::Gamepad_FaceButton_Bottom);

	const int32 Window = 0;
	Input->GetGamepadCursor().Follow(true, true, {&Window});
	Input->GetGamepadFocus().Follow(Input->GetGamepadCursor(), {&Window}, /*bTopUsesCursor=*/false);
	TestTrue(TEXT("offered while gamepad focus steps through windows"),
		UAcGamepadCrossDomain::CanAskForItemButton(*Input, true));
	Input->GetGamepadFocus().ToggleCursor();
	Input->GetGamepadFocus().Follow(Input->GetGamepadCursor(), {&Window}, /*bTopUsesCursor=*/false);
	TestFalse(TEXT("hidden in free-cursor mode when TickAsk would dismiss it"),
		UAcGamepadCrossDomain::CanAskForItemButton(*Input, true));
	TestFalse(TEXT("hidden when shortcut bar is unavailable"),
		UAcGamepadCrossDomain::CanAskForItemButton(*Input, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadHelpfulSpellTest, "Mattekar.Input.Gamepad.HelpfulSpellReachesPlayers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadHelpfulSpellTest::RunTest(const FString&)
{
	const auto Helps = [](int32 Bitfield, int32 TargetType, bool bKnown = true)
	{
		FAcUiActionBarSpell Spell;
		Spell.bMetadataValid = bKnown;
		Spell.Bitfield = Bitfield;
		Spell.TargetType = TargetType;
		return UAcGamepadCrossDomain::HelpsOthers(Spell);
	};
	TestTrue(TEXT("a heal for another"), Helps(0x4, 0x10));
	TestTrue(TEXT("a blessing of what they wear"), Helps(0x4, 0x6));
	TestFalse(TEXT("one for the caster only"), Helps(0xC, 0x10));
	TestFalse(TEXT("a bolt"), Helps(0x3, 0x10));
	TestFalse(TEXT("one with no target"), Helps(0x4, 0));
	TestFalse(TEXT("one not known yet"), Helps(0x4, 0x10, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCrossTileTest, "Mattekar.UI.Kit.ItemSlot.ShowsAnothersItem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCrossTileTest::RunTest(const FString&)
{
	UAcUiItemSlot* Bar = NewObject<UAcUiItemSlot>(GetTransientPackage());
	UAcUiItemSlot* Shown = NewObject<UAcUiItemSlot>(GetTransientPackage());
	Bar->SetArt(FAcUiItemArt());
	Bar->SetCount(12);
	Bar->SetCooldown(0.5f, 3.0f);
	Bar->SetDimmed(true);
	Bar->SetKeyLabel(INVTEXT("Ctrl+1"));
	Shown->ShowItemOf(*Bar);
	TestTrue(TEXT("the item, its count, cooldown and fade"), !Shown->IsEmpty() && Shown->GetCountText().EqualTo(INVTEXT("12")) &&
		Shown->GetCooldownRatio() == 0.5f && Shown->GetCooldownText().EqualTo(INVTEXT("3")) && Shown->IsDimmed());
	TestTrue(TEXT("not its key"), Shown->GetKeyLabel().IsEmpty());
	Bar->ClearArt();
	Bar->SetDimmed(false);
	Shown->ShowItemOf(*Bar);
	TestTrue(TEXT("an emptied slot shows empty"), Shown->IsEmpty() && Shown->GetCountText().IsEmpty() && !Shown->IsDimmed());
	return true;
}

#endif
