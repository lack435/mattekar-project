#include "AcGamepadCross.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcGamepad.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// #9506: the shortcuts and spells under a held trigger.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCrossPlacesTest, "Mattekar.Input.Gamepad.CrossPlaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCrossPlacesTest::RunTest(const FString&)
{
	using ESet = EAcGamepadCrossSet;
	const auto Check = [this](const TCHAR* What, ESet Set, int32 Slot, bool bMagic, bool bSpell, int32 Index)
	{
		const FAcGamepadCrossPlace Place = FAcGamepadCrosses::PlaceOf(Set, Slot, bMagic);
		TestTrue(What, Place.bSpell == bSpell && Place.Index == Index);
	};
	Check(TEXT("the left trigger starts the item shortcuts"), ESet::Left, 0, false, false, 0);
	Check(TEXT("in the magic stance too"), ESet::Left, 7, true, false, 7);
	Check(TEXT("the right trigger goes on with them"), ESet::Right, 0, false, false, 8);
	Check(TEXT("both reach the last"), ESet::Both, 1, false, false, 17);
	Check(TEXT("and no further"), ESet::Both, 2, false, false, INDEX_NONE);
	Check(TEXT("in the magic stance the right trigger has the tab's first spells"), ESet::Right, 0, true, true, 0);
	Check(TEXT("and both its next"), ESet::Both, 7, true, true, 15);
	TestEqual(TEXT("no trigger, no slot"), FAcGamepadCrosses::PlaceOf(ESet::None, 0, true).Index, int32(INDEX_NONE));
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
	TestFalse(TEXT("the shoulders keep targeting beside item shortcuts"), Press(EKeys::Gamepad_RightShoulder));
	Crosses.SetMagicStance(true);
	TestTrue(TEXT("and step the tab beside spells"), Press(EKeys::Gamepad_RightShoulder));
	Press(LT);
	Press(B);
	Presses = Crosses.TakePresses();
	TestTrue(TEXT("both triggers are a set of their own"), Presses.Num() == 2 &&
		Presses[0].Button == FAcGamepadCrosses::NextTab && Presses[1].Set == EAcGamepadCrossSet::Both && Presses[1].Button == 6);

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
	TestTrue(TEXT("a shoulder button steps the tab and B gives up"), Presses.Num() == 2 &&
		Presses[0].Button == FAcGamepadCrosses::NextTab && Presses[1].Button == FAcGamepadCrosses::Cancel);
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

	// Y casts the marked spell in the window under the picture.
	const FKey Y = EKeys::Gamepad_FaceButton_Top;
	Crosses.Ask();
	Crosses.SetAnswered();
	TestTrue(TEXT("a button that ends the answered asking does nothing else"), Crosses.IsAnswerOver() && Crosses.EndAnswerWith(Y) &&
		!Crosses.IsAsking() && Crosses.TakePresses().IsEmpty() && Crosses.Press(Y, true) && Crosses.Release(Y));
	Crosses.Ask();
	Crosses.SetAnswered();
	TestFalse(TEXT("a step goes on in the window"), Crosses.EndAnswerWith(EKeys::Gamepad_DPad_Down) || Crosses.IsAsking());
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
