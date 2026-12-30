#include "AcGamepadSpellWalk.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "AcGamepadTestSwitch.h"
#include "AcGamepadSpellPlacer.h"
#include "AcGamepadWheel.h"
#include "AcHudLayoutTestViewport.h"
#include "AcInputActionCatalog.h"
#include "AcLobbyDomain.h"
#include "AcNativePlayerState.h"
#include "AcNativeSessionTypes.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #9506: the gamepad's spell bar buttons in the magic stance.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadTabWheelTest, "Mattekar.Input.Gamepad.TabWheelLeavesTheLeftStick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadTabWheelTest::RunTest(const FString&)
{
	const FKey Up = EKeys::Gamepad_DPad_Up;
	FAcGamepadWheel Wheel(/*bInRightStickOnly=*/true);
	const auto Tick = [&Wheel](float Seconds) { Wheel.Tick(8, 0.24f, Seconds); };
	Wheel.NoteStick(EKeys::Gamepad_LeftY, 1.0f);
	Wheel.Hold(FKeyEvent(Up, FModifierKeysState(), 0, false, 0, 0), false);
	Tick(0.2f);
	TestFalse(TEXT("walking does not open it sooner"), Wheel.IsOpen());
	Tick(0.1f);
	Tick(0.02f);
	TestTrue(TEXT("held, it opens, and walking marks nothing"), Wheel.IsOpen() && Wheel.GetMarked() == INDEX_NONE);
	TestTrue(TEXT("nor does the rest of the D-pad, which it takes"), Wheel.Press(EKeys::Gamepad_DPad_Right, false));
	Tick(0.02f);
	TestEqual(TEXT("so a thumb that slips chooses nothing"), Wheel.GetMarked(), int32(INDEX_NONE));
	TestTrue(TEXT("Y opens no chat"), Wheel.Press(EKeys::Gamepad_FaceButton_Top, false) && !Wheel.TakeChat() && Wheel.IsOpen());
	Wheel.NoteStick(EKeys::Gamepad_RightX, 1.0f);
	Tick(0.02f);
	TestEqual(TEXT("the right stick marks"), Wheel.GetMarked(), 2);
	Wheel.Release(Up);
	TestEqual(TEXT("and letting go chooses"), Wheel.TakeChosen(), 2);
	Tick(0.02f);
	TestTrue(TEXT("the camera waits for the stick"), Wheel.HoldsSticks());
	Wheel.NoteStick(EKeys::Gamepad_RightX, 0.0f);
	Tick(0.02f);
	TestFalse(TEXT("but not for the character to stop"), Wheel.HoldsSticks());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadSpellButtonsTest, "Mattekar.Input.Gamepad.SpellBarButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadSpellButtonsTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->ApplyCommittedBindings(Player);
	const FKey Left = EKeys::Gamepad_DPad_Left;
	const FKey Right = EKeys::Gamepad_DPad_Right;
	const FKey Up = EKeys::Gamepad_DPad_Up;
	const auto Press = [Input](const FKey& Key, bool bRepeat = false) { return Access::PressForSpells(*Input, Key, bRepeat); };
	FAcGamepadSpellWalk& Walk = Input->GetGamepadSpellWalk();
	FAcGamepadWheel& Wheel = Input->GetGamepadTabWheel();

	Input->SetCombatMode(EAcInputCombatModes::Melee);
	TestFalse(TEXT("in another stance the D-pad is what it was"), Press(Left) || Press(Right) || Press(Up));
	TestTrue(TEXT("with the cursor and the Inventory on it"), Input->FindGamepadKeyNow(TEXT("gamepad.cursor")) == Left &&
		Input->FindGamepadKeyNow(TEXT("ui.inventory")) == Right);

	Input->SetCombatMode(EAcInputCombatModes::Magic);
	TestTrue(TEXT("in the magic stance they have no button"), !Input->FindGamepadKeyNow(TEXT("gamepad.cursor")).IsValid() &&
		!Input->FindGamepadKeyNow(TEXT("ui.inventory")).IsValid());
	TestFalse(TEXT("and down still leaves it"), Press(EKeys::Gamepad_DPad_Down));
	TestTrue(TEXT("right is the spell bar's"), Press(Right) && Press(Right, true));
	TOptional<FAcGamepadSpellWalk::FStep> Step = Walk.TakeStep(0.016f);
	TestTrue(TEXT("one step, the button's own"), Step && Step->bNext && Step->bPressed && !Walk.TakeStep(0.016f));
	int32 Held = 0;
	bool bAllHeld = true;
	for (int32 Frame = 0; Frame < 60; ++Frame)
	{
		if (Step = Walk.TakeStep(1.0f / 60.0f); Step)
		{
			++Held;
			bAllHeld &= Step->bNext && !Step->bPressed;
		}
	}
	TestTrue(FString::Printf(TEXT("held for a second it goes on by itself (%d)"), Held), Held >= 4 && bAllHeld);
	TestTrue(TEXT("left takes over from it"), Press(Left));
	Step = Walk.TakeStep(0.016f);
	TestTrue(TEXT("the other way"), Step && !Step->bNext && Step->bPressed);
	TestTrue(TEXT("both releases are the bar's"), Walk.Release(Left) && Walk.Release(Right));
	TestTrue(TEXT("and end it"), !Walk.TakeStep(5.0f));

	TestTrue(TEXT("up is the tabs'"), Press(Up));
	Wheel.Tick(8, 0.24f, 0.1f);
	TestTrue(TEXT("a tap"), Wheel.Release(Up) && !Wheel.IsOpen());
	// #10356: which is the nearest target, as in the other stances.
	TArray<FName> Actions;
	Access::SetGamepadAction(*Input, [&Actions](FName ActionId) { Actions.Add(ActionId); return true; });
	Input->TakeGamepadTabTap();
	TestEqual(TEXT("the nearest target"), Actions, TArray<FName>({TEXT("gamepad.target_nearest")}));
	Input->TakeGamepadTabTap();
	TestEqual(TEXT("once"), Actions.Num(), 1);
	const auto Tap = [&Wheel](const FKey& Key)
	{
		Wheel.Hold(FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0), false);
		Wheel.Release(Key);
	};
	Tap(EKeys::Gamepad_RightThumbstick);
	Input->TakeGamepadTabTap();
	TestEqual(TEXT("a button of the player's own for the tabs has only the wheel"), Actions.Num(), 1);
	Tap(Up);
	Input->SetCombatMode(EAcInputCombatModes::Melee);
	Input->TakeGamepadTabTap();
	Input->SetCombatMode(EAcInputCombatModes::Magic);
	Input->TakeGamepadTabTap();
	TestEqual(TEXT("the stance left before it counts: nothing, then or later"), Actions.Num(), 1);
	FAcGamepadSpellPlacer& Placer = Input->GetGamepadSpellPlacer();
	Placer.Start(27, TEXT("Flame Bolt I"));
	TestTrue(TEXT("while a spell is put on the bar up is the placer's"), Access::PressForPlacing(*Input, Up) && Wheel.Release(Up));
	Input->TakeGamepadTabTap();
	Placer.Stop();
	Input->TakeGamepadTabTap();
	TestEqual(TEXT("whose tap is no target's once it has stopped"), Actions.Num(), 1);
	Placer.Start(27, TEXT("Flame Bolt I"));
	Access::PressForPlacing(*Input, Up);
	Wheel.Release(Up);
	Placer.Stop();
	TestTrue(TEXT("up in the stance, with that tap not taken yet"), Press(Up));
	Input->TakeGamepadTabTap();
	TestEqual(TEXT("is no target's before it is let go"), Actions.Num(), 1);
	Wheel.Release(Up);
	Input->TakeGamepadTabTap();
	TestEqual(TEXT("is a target again"), Actions.Num(), 2);

	Input->SetCharacterHeadingDeg(0.0f);
	Input->SetCameraYawDeg(0.0f);
	const int32 Look = Access::AddStickBinding(*Input, TEXT("gamepad.look"), EKeys::Gamepad_Right2D);
	const int32 Move = Access::AddStickBinding(*Input, TEXT("gamepad.move"), EKeys::Gamepad_Left2D);
	const float Pitch = Input->GetCameraPitchDeg();
	Press(Up);
	Wheel.Tick(8, 0.24f, 0.3f);
	Access::PushStick(*Input, Look, FVector2D(0.0, 1.0));
	Access::TickLookStick(*Input, 0.1f);
	TestTrue(TEXT("held, the wheel opens and the camera rests"), Wheel.IsOpen() && Input->GetCameraPitchDeg() == Pitch);
	Access::PushStick(*Input, Move, FVector2D(0.0, 1.0));
	uint32 Buttons = 0;
	TestTrue(TEXT("while the character runs on"), Access::TickMoveStick(*Input, Buttons, 0.1f).IsSet());
	TestTrue(TEXT("B closes the wheel and nothing else"), Access::PressForWheel(*Input, EKeys::Gamepad_FaceButton_Right));
	Wheel.Release(Up);
	TestTrue(TEXT("with nothing chosen"), !Wheel.IsOpen() && Wheel.TakeChosen() == INDEX_NONE && !Wheel.TakeTap());

	Switch.Set(false);
	TestFalse(TEXT("off, none of it is there"), Press(Left) || Press(Right) || Press(Up));
	return true;
}

/** Eight tabs in the magic stance; Spells by tab, the wand's own spell with bEndowment. */
static FAcUiActionBarState MakeSpellBar(const TArray<TArray<int64>>& Spells, int32 OpenTab, bool bEndowment)
{
	FAcUiActionBarState State;
	State.bValid = true;
	State.bSpellsValid = true;
	State.bCombatValid = true;
	State.Presentation = EAcUiActionBarPresentation::Spell;
	State.ActiveTab = OpenTab;
	State.Tabs.SetNum(8);
	for (int32 Tab = 0; Tab < Spells.Num(); ++Tab)
	{
		for (const int64 Id : Spells[Tab])
		{
			State.Tabs[Tab].Spells.AddDefaulted_GetRef().SpellId = Id;
		}
		State.Tabs[Tab].SourceCount = Spells[Tab].Num();
	}
	State.Endowment.bPresent = bEndowment;
	State.Endowment.ItemIid = bEndowment ? 0x80002F75 : 0;
	State.Endowment.Spell.SpellId = bEndowment ? 0x51 : 0;
	return State;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadSpellWalkTest, "Mattekar.Input.Gamepad.WalksTheSpellBar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadSpellWalkTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the walk along the spell bar is skipped"));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	FAcUiActionBarState Bar;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* SpellBar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), SpellBar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		SpellBar->RemoveFromParent();
		Domain->BindForTesting(nullptr, nullptr);
	};
	Manager->Present(SpellBar);
	SpellBar->SetActionBarDomain(Domain);
	Domain->BindForTesting(SpellBar, &Bar);

	// The session's answers, in the snapshot at once: a selection is the open tab's, as retail's is.
	uint32 NextSeq = 2u;
	Domain->TestSpellTabSender = [&Bar, &NextSeq](uint32 Tab)
	{
		Bar.ActiveTab = static_cast<int32>(Tab);
		return NextSeq += 2u;
	};
	Domain->TestSpellSelectionSender = [&Bar](int64 SpellId)
	{
		Bar.Tabs[Bar.ActiveTab].SelectedSpellId = SpellId;
		Bar.Endowment.SelectedTabs &= ~(1 << Bar.ActiveTab);
		return true;
	};
	Domain->TestEndowmentSender = [&Bar](uint32, int32 Tab, int64)
	{
		Bar.Endowment.SelectedTabs |= 1 << Tab;
		return true;
	};
	const auto Settle = [Domain]()
	{
		Domain->FavoriteEdit = FAcSpellFavoriteEditTracker();
		Domain->SettleSpellForGamepad();
	};
	const auto Where = [&Bar, &Settle]()
	{
		Settle();
		return FString::Printf(TEXT("%d:%s"), Bar.ActiveTab + 1, Bar.Endowment.IsSelectedOn(Bar.ActiveTab) ? TEXT("wand")
			: *LexToString(Bar.Tabs[Bar.ActiveTab].SelectedSpellId));
	};
	const auto Step = [Domain, &Where](bool bNext, bool bPressed = true)
	{
		const bool bStepped = Domain->StepSpellForGamepad(bNext, bPressed);
		const FString Now = Where();
		return bStepped ? Now : TEXT("stays ") + Now;
	};

	Bar = MakeSpellBar({{10, 11, 12}, {}, {30, 31}, {}, {}, {}, {}, {80, 81}}, 0, false);
	TestEqual(TEXT("with none selected, the first"), Step(true), TEXT("1:10"));
	TestEqual(TEXT("the next"), Step(true), TEXT("1:11"));
	TestEqual(TEXT("a held button too"), Step(true, false), TEXT("1:12"));
	const UAcActionBarDomain::FSpellInUse Now = Domain->FindSpellInUse();
	TestTrue(TEXT("read as the third of three on the first tab"), Now.Tab == 0 && Now.Place == 2 && Now.Spells.Num() == 3 &&
		Now.Spell && Now.Spell->SpellId == 12);
	TestEqual(TEXT("held it stops at the tab's end"), Step(true, false), TEXT("stays 1:12"));
	TestEqual(TEXT("a press goes on past the empty tab"), Step(true), TEXT("3:30"));
	TestEqual(TEXT("held back it stops there too"), Step(false, false), TEXT("stays 3:30"));
	TestEqual(TEXT("back to the last of the tab before"), Step(false), TEXT("1:12"));
	Step(false);
	TestEqual(TEXT("and along it"), Step(false), TEXT("1:10"));
	TestEqual(TEXT("before the very first comes the very last"), Step(false), TEXT("8:81"));
	TestEqual(TEXT("and the other way round"), Step(true), TEXT("1:10"));

	Step(true);
	TestTrue(TEXT("a tab from the wheel"), Domain->ChooseTabForGamepad(2));
	TestEqual(TEXT("has the spell it had"), Where(), TEXT("3:30"));
	Step(true);
	Domain->ChooseTabForGamepad(0);
	TestEqual(TEXT("as the one left has"), Where(), TEXT("1:11"));
	Domain->ChooseTabForGamepad(2);
	TestEqual(TEXT("each its own"), Where(), TEXT("3:31"));
	Bar.Tabs[7].SelectedSpellId = 0;
	Domain->ChooseTabForGamepad(7);
	TestEqual(TEXT("one never used opens on its first"), Where(), TEXT("8:80"));
	TestTrue(TEXT("an empty one opens"), Domain->ChooseTabForGamepad(3));
	TestEqual(TEXT("with nothing to cast"), Where(), TEXT("4:0"));
	TestTrue(TEXT("and says so"), Domain->FindSpellInUse().Tab == 3 && !Domain->FindSpellInUse().Spell);
	TestEqual(TEXT("from there the next that has any"), Step(true), TEXT("8:80"));

	Bar = MakeSpellBar({{10, 11}, {}, {30}}, 0, true);
	TestEqual(TEXT("with a caster that has a spell the first is still a favorite"), Step(true), TEXT("1:10"));
	TestEqual(TEXT("before it is the caster's own"), Step(false), TEXT("1:wand"));
	TestTrue(TEXT("which is what the cast button casts"), Domain->FindSpellInUse().bEndowment);
	TestEqual(TEXT("after that the first again"), Step(true), TEXT("1:10"));
	Step(false);
	TestEqual(TEXT("and before it the last tab's last"), Step(false), TEXT("3:30"));

	// Retail's client answers a tab switch some frames later, and until then nothing can be selected on that tab.
	Bar = MakeSpellBar({{10}, {20, 21, 22}}, 0, false);
	Bar.Tabs[0].SelectedSpellId = 10;
	Domain->TestSpellTabSender = [&NextSeq](uint32) { return NextSeq += 2u; };
	TestTrue(TEXT("back past the first asks for the tab"), Domain->StepSpellForGamepad(false, true));
	TestTrue(TEXT("and waits for it"), !Domain->SettleSpellForGamepad() && Bar.Tabs[0].SelectedSpellId == 10);
	Bar.ActiveTab = 1;
	Domain->FavoriteEdit = FAcSpellFavoriteEditTracker();
	TestTrue(TEXT("then selects the last spell there"), Domain->SettleSpellForGamepad() && Bar.Tabs[1].SelectedSpellId == 22 &&
		Bar.Tabs[0].SelectedSpellId == 10);
	Domain->FavoriteEdit.Begin(NextSeq += 2u, FPlatformTime::Seconds());
	TestFalse(TEXT("an edit of the bar on its way holds the next step too"), Domain->SettleSpellForGamepad());
	Domain->FavoriteEdit = FAcSpellFavoriteEditTracker();
	TestTrue(TEXT("until it is answered"), Domain->SettleSpellForGamepad());

	Bar = MakeSpellBar({{10}, {}}, 0, false);
	Bar = MakeSpellBar({}, 0, false);
	TestEqual(TEXT("a bar with no spell at all has nowhere to go"), Step(true), TEXT("stays 1:0"));
	Bar.Presentation = EAcUiActionBarPresentation::Melee;
	TestTrue(TEXT("nor has any other stance"), !Domain->StepSpellForGamepad(true, true) && !Domain->ChooseTabForGamepad(2) &&
		Domain->FindSpellInUse().Tab == INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadSpellPlacerTest, "Mattekar.Input.Gamepad.SpellPlacer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadSpellPlacerTest::RunTest(const FString&)
{
	using FPlacer = FAcGamepadSpellPlacer;
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey Y = EKeys::Gamepad_FaceButton_Top;
	const FKey Left = EKeys::Gamepad_DPad_Left;
	const FKey Right = EKeys::Gamepad_DPad_Right;
	const FKey Down = EKeys::Gamepad_DPad_Down;
	FPlacer Placer;
	TArray<TArray<int64>> Tabs = {{10, 11, 12}, {}, {30, 31}};
	int32 Open = 0;
	/** One frame; a tab opens at once, as the native bar's does, and what is put or taken off is said and left to the test. */
	const auto Tick = [&]()
	{
		FPlacer::FBar Bar;
		Bar.Tab = Open;
		Bar.TabCount = Tabs.Num();
		Bar.Spells = Tabs[Open];
		for (int32 Each = 0; Each <= Bar.Spells.Num(); ++Each)
		{
			Bar.Order.Add(Each);
		}
		const TOptional<FPlacer::FOrder> Order = Placer.Tick(Bar, 0.016f);
		if (!Order)
		{
			return FString();
		}
		if (Order->Kind == FPlacer::EOrder::OpenTab)
		{
			Open = Order->Tab;
			return FString::Printf(TEXT("tab %d"), Open);
		}
		return FString::Printf(TEXT("%s %lld at %d:%d"), Order->Kind == FPlacer::EOrder::Put ? TEXT("put") : TEXT("off"),
			Order->Spell.SpellId, Order->Tab, Order->Place);
	};
	const auto Press = [&](const FKey& Key)
	{
		Placer.Press(Key, false);
		Placer.Release(Key);
		return Tick();
	};

	TestFalse(TEXT("off, no button is its"), Placer.Press(A, false));
	Placer.Start(50, TEXT("Heal"));
	Tick();
	TestEqual(TEXT("a spell of the book starts after the last"), Placer.GetPlace(), 3);
	TestEqual(TEXT("A puts it there"), Press(A), FString(TEXT("put 50 at 0:3")));
	TestFalse(TEXT("and the pad is the book's again"), Placer.IsOn() || Placer.Press(A, false));
	Tabs[0].Add(50);
	Placer.Start(51, TEXT("Harm"));
	Tick();
	Press(Left);
	Press(Left);
	TestEqual(TEXT("moved along, it goes before what is there"), Press(A), FString(TEXT("put 51 at 0:2")));

	Placer.Start(52, TEXT("Bolt"));
	Tick();
	TestEqual(TEXT("down is the next tab, an empty one too"), Press(Down), FString(TEXT("tab 1")));
	Tick();
	TestEqual(TEXT("at its first free place"), Placer.GetPlace(), 0);
	TestEqual(TEXT("where A puts it"), Press(A), FString(TEXT("put 52 at 1:0")));
	Placer.Start(52, TEXT("Bolt"));
	Tick();
	Placer.StepTabBack();
	TestEqual(TEXT("up is the one before"), Tick(), FString(TEXT("tab 0")));
	Placer.StepTabBack();
	Tick();
	TestEqual(TEXT("round to the last"), Open, 2);
	// Both buttons before the bar has moved on.
	Placer.Press(Down, false);
	Placer.Release(Down);
	Placer.Press(A, false);
	TestEqual(TEXT("a quick press waits for the tab"), Tick(), FString(TEXT("tab 0")));
	TestEqual(TEXT("and goes on that one"), Tick(), FString(TEXT("put 52 at 0:4")));
	Placer.Release(A);
	// A tab that never comes, asked for by a step or on the wheel: what was pressed for it is not done on the one shown.
	for (const bool bWheel : {false, true})
	{
		Placer.Start(53, TEXT("Arc"));
		Tick();
		if (bWheel)
		{
			Placer.AwaitTab(1);
		}
		else
		{
			TestEqual(TEXT("a step asks for a tab"), Press(Down), FString(TEXT("tab 1")));
			Open = 0;
		}
		TestTrue(TEXT("A waits for it"), Press(A).IsEmpty());
		FString Done;
		for (int32 Frame = 0; Frame < 80; ++Frame)
		{
			Done += Tick();
		}
		TestTrue(TEXT("and is dropped with it"), Done.IsEmpty() && Placer.IsOn() && Placer.GetHeld());
		TestEqual(TEXT("the next A counts again"), Press(A), FString(TEXT("put 53 at 0:4")));
	}
	Placer.Start(53, TEXT("Arc"));
	Tick();
	TestTrue(TEXT("B puts nothing"), Press(B).IsEmpty() && !Placer.IsOn());

	Tabs = {{10, 11, 12}, {20}};
	Open = 0;
	Placer.Browse(1);
	Tick();
	TestTrue(TEXT("on the bar it starts where it was told, with nothing in hand"), Placer.GetPlace() == 1 && !Placer.GetHeld());
	TestTrue(TEXT("A picks up"), Press(A).IsEmpty() && Placer.GetHeld() && Placer.GetHeld()->SpellId == 11);
	Press(Left);
	TestTrue(TEXT("B lets it be"), Press(B).IsEmpty() && Placer.IsOn() && !Placer.GetHeld() && Placer.GetPlace() == 1);
	Press(A);
	Press(Right);
	TestEqual(TEXT("one step right is past the next spell, not the place it has"), Placer.GetPlace(), 3);
	TestEqual(TEXT("A puts it down after the last"), Press(A), FString(TEXT("put 11 at 0:3")));
	TestTrue(TEXT("and stays on the bar"), Placer.IsOn() && !Placer.GetHeld());
	TestTrue(TEXT("the next waits until the bar shows it"), Press(Y).IsEmpty());
	Tabs[0] = {10, 12, 11};
	TestEqual(TEXT("then Y takes off the one that was moved"), Tick(), FString(TEXT("off 11 at 0:2")));
	Tabs[0] = {10, 12};
	Tick();
	TestEqual(TEXT("the mark is on the one left at the end"), Placer.GetPlace(), 1);
	Press(A);
	Press(Down);
	TestEqual(TEXT("one can be carried to another tab"), Press(A), FString(TEXT("put 12 at 1:1")));
	Placer.NoteRefused();
	Press(Left);
	Press(A);
	Press(Down);
	Tick();
	TestEqual(TEXT("B goes back to the tab it is from"), Press(B), FString(TEXT("tab 1")));
	Tick();
	TestTrue(TEXT("and to its place"), Placer.IsOn() && !Placer.GetHeld() && Placer.GetPlace() == 0);
	TestTrue(TEXT("LT goes back to the book"), Press(EKeys::Gamepad_LeftTrigger).IsEmpty() && !Placer.IsOn());

	Placer.NoteStick(EKeys::Gamepad_LeftX, 1.0f);
	Open = 0;
	Placer.Browse(0);
	Tick();
	TestEqual(TEXT("a stick already pushed moves nothing"), Placer.GetPlace(), 0);
	Placer.NoteStick(EKeys::Gamepad_LeftX, 0.0f);
	Tick();
	Placer.NoteStick(EKeys::Gamepad_LeftX, 1.0f);
	Tick();
	TestEqual(TEXT("pushed anew it does"), Placer.GetPlace(), 1);
	Press(B);
	TestTrue(TEXT("and is nothing else's until it rests"), !Placer.IsOn() && Placer.HoldsSticks());
	Placer.NoteStick(EKeys::Gamepad_LeftX, 0.0f);
	TestFalse(TEXT("which it then does"), Placer.HoldsSticks());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadPlaceButtonsTest, "Mattekar.Input.Gamepad.PlaceButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadPlaceButtonsTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcGamepadSpellPlacer& Placer = Input->GetGamepadSpellPlacer();
	TestFalse(TEXT("off, every button is the window's"), Access::PressForPlacing(*Input, EKeys::Gamepad_DPad_Up));
	Placer.Browse(0);
	TestTrue(TEXT("up is the wheel of tabs, in any stance"), Access::PressForPlacing(*Input, EKeys::Gamepad_DPad_Up) &&
		Input->GetGamepadTabWheel().IsHeld());
	Input->GetGamepadTabWheel().Close();
	TestTrue(TEXT("the triggers do nothing else"), Access::PressForPlacing(*Input, EKeys::Gamepad_RightTrigger));
	TestFalse(TEXT("the keyboard is not its"), Access::PressForPlacing(*Input, EKeys::A));
	TestTrue(TEXT("View goes back to the game"), !Access::PressForPlacing(*Input, EKeys::Gamepad_Special_Left) && !Placer.IsOn());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadPlacesSpellsTest, "Mattekar.Input.Gamepad.PlacesSpellsInPeace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadPlacesSpellsTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: putting spells on the bar is skipped"));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	TArray<int64> Long;
	for (int64 Id = 10; Id < 30; ++Id)
	{
		Long.Add(Id);
	}
	FAcUiActionBarState Bar = MakeSpellBar({Long, {40, 12}, {}}, 0, false);
	Bar.Presentation = EAcUiActionBarPresentation::None;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* SpellBar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), SpellBar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		SpellBar->RemoveFromParent();
		Domain->BindForTesting(nullptr, nullptr);
	};
	SpellBar->SetActionBarDomain(Domain);
	Manager->Present(SpellBar);
	Domain->BindForTesting(SpellBar, &Bar);
	TArray<FString> Sent;
	Domain->TestNativeFavoriteSender = [&Sent](const FAcNativeFavoriteEdit& Edit)
	{
		Sent.Add(FString::Printf(TEXT("%u on %d at %d from %d"), Edit.SpellId, Edit.Bar, Edit.Position, Edit.SourceBar));
		return true;
	};
	const auto Paint = [&Viewport, SpellBar]()
	{
		SpellBar->RefreshSplitView();
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	};
	Paint();
	TestFalse(TEXT("in peace there is no spell bar"), SpellBar->FindPlaceRect(0).IsSet());
	Domain->SetShownForPlacing(true);
	Paint();
	TestEqual(TEXT("shown to put spells on, it has a place after the last"), SpellBar->ReadPlaces().Last(), Long.Num());
	TestTrue(TEXT("its first in view"), SpellBar->FindPlaceRect(0).IsSet());

	UAcSpellDragOperation* Drag = NewObject<UAcSpellDragOperation>();
	Drag->SpellId = 50;
	SpellBar->ShowPlace(Drag, Long.Num());
	Paint();
	TestTrue(TEXT("the last one after a long tab is scrolled to"), SpellBar->FindPlaceRect(Long.Num()).IsSet() &&
		!SpellBar->FindPlaceRect(0).IsSet());
	TestEqual(TEXT("and marked"), SpellBar->GetShownInsertIndex(), Long.Num());
	TestTrue(TEXT("a new spell"), Domain->PutSpellForGamepad(*Drag, 3) == EAcUiItemSlotDrop::Accept);
	Drag->Source = EAcSpellDragSource::ActionBar;
	Drag->SourceTab = 1;
	Drag->SpellId = 40;
	TestTrue(TEXT("one of another tab"), Domain->PutSpellForGamepad(*Drag, 0) == EAcUiItemSlotDrop::Accept);
	Drag->SpellId = 12;
	TestTrue(TEXT("but not one this tab has too"), Domain->PutSpellForGamepad(*Drag, 0) == EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("went out as a mouse's drops do"), FString::Join(Sent, TEXT("; ")),
		FString(TEXT("50 on 0 at 3 from -1; 40 on 0 at 0 from 1")));
	Domain->SetShownForPlacing(false);
	Paint();
	TestTrue(TEXT("done, it is gone, and the bar's own state was never touched"), !SpellBar->FindPlaceRect(0).IsSet() &&
		Bar.Presentation == EAcUiActionBarPresentation::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCastButtonTest, "Mattekar.Input.Gamepad.CastOnYourself",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCastButtonTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->ApplyCommittedBindings(Player);
	Input->SetCombatMode(EAcInputCombatModes::Magic);
	const FKey X = EKeys::Gamepad_FaceButton_Left;
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	Access::DeviceTracker(*Input).NoteKey(X);
	TArray<FString> Sent;
	Access::SetSpellCast(*Input, [&Sent](int64 SpellId, uint32 TargetId)
	{
		Sent.Add(FString::Printf(TEXT("%lld on %u"), SpellId, TargetId));
		return true;
	});
	const auto TakeSent = [&Sent]()
	{
		const FString All = FString::Join(Sent, TEXT("; "));
		Sent.Reset();
		return All;
	};
	const auto Press = [Input](const FKey& Key)
	{
		// As the preprocessor asks: a second press on the button that just chose is taken before.
		return Access::PressForAim(*Input, Key) || Access::PressForCast(*Input, Key);
	};
	const FAcGamepadSpellAim& Aim = Input->GetGamepadSpellAim();
	constexpr uint32 Me = 1;
	constexpr uint32 Helm = 2;
	constexpr uint32 Shield = 3;

	Access::SetCast(*Input, {});
	TestFalse(TEXT("any other spell is the binding's, at once"), Press(X) || Aim.IsHeld());
	Access::SetCast(*Input, {51, Me, {Me}});
	TestTrue(TEXT("with nothing else to choose it is cast as X goes down"), Press(X));
	TestEqual(TEXT("on the player or the friend"), TakeSent(), FString(TEXT("51 on 1")));
	Access::ReleaseForCast(*Input, X);
	TestTrue(TEXT("once"), Sent.IsEmpty());

	Access::SetCast(*Input, {51, Me, {Me, Helm, Shield}});
	TestTrue(TEXT("a tap"), Press(X) && Sent.IsEmpty());
	Input->TickGamepadCast(0.1f);
	Access::ReleaseForCast(*Input, X);
	TestEqual(TEXT("goes on the player or the friend too"), TakeSent(), FString(TEXT("51 on 1")));

	Press(X);
	Access::SetCast(*Input, {52, Me, {Me, Helm}});
	Access::ReleaseForCast(*Input, X);
	TestTrue(TEXT("a tap whose spell changed meanwhile casts nothing"), Sent.IsEmpty());
	Access::SetCast(*Input, {51, Me, {Me, Helm, Shield}});

	const auto Hold = [&]()
	{
		Press(X);
		Input->TickGamepadCast(0.3f);
		Access::ReleaseForCast(*Input, X);
	};
	Hold();
	TestTrue(TEXT("held, it asks for the piece, from the player on"), Aim.IsChoosing() && Aim.GetTarget() == Me && Sent.IsEmpty());
	TestTrue(TEXT("RB steps to the next"), Press(EKeys::Gamepad_RightShoulder) && Aim.GetTarget() == Helm);
	TestTrue(TEXT("LB back, and round the end"), Press(EKeys::Gamepad_LeftShoulder) && Press(EKeys::Gamepad_LeftShoulder) &&
		Aim.GetTarget() == Shield);
	TestFalse(TEXT("jump is still jump"), Press(EKeys::Gamepad_FaceButton_Top));
	TestTrue(TEXT("A casts"), Press(A) && !Aim.IsChoosing());
	TestEqual(TEXT("on that piece alone"), TakeSent(), FString(TEXT("51 on 3")));
	TestTrue(TEXT("a second A does nothing more"), Press(A) && Sent.IsEmpty());
	Access::EndSecondPress(*Input);

	Hold();
	Press(EKeys::Gamepad_RightShoulder);
	Access::SetCast(*Input, {51, Me, {Me, Shield}});
	Input->TickGamepadCast(0.02f);
	TestEqual(TEXT("a piece taken off gives way to the player"), Aim.GetTarget(), Me);
	TestTrue(TEXT("B leaves"), Press(B) && !Aim.IsChoosing() && Sent.IsEmpty());
	Hold();
	Press(EKeys::Gamepad_RightShoulder);
	TestTrue(TEXT("X again is the player"), Press(X) && !Aim.IsChoosing());
	TestEqual(TEXT("whoever is selected"), TakeSent(), FString(TEXT("51 on 1")));
	Access::EndSecondPress(*Input);
	Hold();
	Access::SetCast(*Input, {52, Me, {Me, Helm}});
	Input->TickGamepadCast(0.02f);
	TestFalse(TEXT("another spell ends it"), Aim.IsChoosing());
	Access::SetCast(*Input, {51, Me, {Me, Helm}});
	Hold();
	Access::SetCast(*Input, {});
	TestTrue(TEXT("and before the next frame too"), !Press(A) && !Aim.IsChoosing() && Sent.IsEmpty());

	// At peace: a tap on an enemy starts the fight, a hold shows its details.
	TArray<FAcNativeCombatInput> Fights;
	Access::SetCombat(*Input, [&Fights](const FAcNativeCombatInput& Fight) { Fights.Add(Fight); return true; });
	Input->SetCombatMode(EAcInputCombatModes::Peace);
	Access::SetOpening(*Input, {});
	TestFalse(TEXT("with anything else targeted X is the details', at once"), Press(X));
	FAcNativeCombatInput Opening{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_MEDIUM};
	Opening.bDrawsWeapon = true;
	Opening.TargetId = 9u;
	Opening.OpeningSpellId = 27u;
	Access::SetOpening(*Input, Opening);
	Press(X);
	Input->TickGamepadCast(0.1f);
	Access::ReleaseForCast(*Input, X);
	TestTrue(TEXT("a tap draws and attacks, or casts the spell"), Fights.Num() == 1 && Fights[0].bDrawsWeapon &&
		Fights[0].TargetId == 9u && Fights[0].OpeningSpellId == 27u);
	TestFalse(TEXT("and shows no details"), Input->ConsumeGamepadInspect());
	Hold();
	TestTrue(TEXT("a hold shows them, and starts nothing"), Input->ConsumeGamepadInspect() && Fights.Num() == 1);

	Switch.Set(false);
	TestFalse(TEXT("off, none of it is there"), Press(X));
	return true;
}

// #10029: when a spell, a kit or a weapon turns the pad back to the last friend or enemy.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadSidesTest, "Mattekar.Input.Gamepad.Spells.FriendAndEnemy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadSidesTest::RunTest(const FString&)
{
	using ESide = FAcGamepadSides::ESide;
	FAcGamepadSides Sides;
	const auto Spell = [&Sides](ESide Side, float Seconds)
	{
		TOptional<ESide> Turned;
		constexpr float Frame = 0.05f;
		for (float Time = 0.0f; Time < Seconds; Time += Frame)
		{
			if (const TOptional<ESide> Turn = Sides.Follow(Side, Frame, /*bAtOnce=*/false, /*bStarts=*/false))
			{
				Turned = Turn;
			}
		}
		return Turned;
	};
	const auto AtOnce = [&Sides](ESide Side, bool bStarts) { return Sides.Follow(Side, 0.0f, /*bAtOnce=*/true, bStarts); };
	TestFalse(TEXT("the stance is taken with whoever is selected"), Spell(ESide::Fight, 1.0f).IsSet());
	TestTrue(TEXT("a helpful spell turns to the friend"), Spell(ESide::Help, 1.0f) == ESide::Help);
	TestFalse(TEXT("once"), Spell(ESide::Help, 1.0f).IsSet());
	TestFalse(TEXT("one for the player alone turns to nobody"), Spell(ESide::Either, 1.0f).IsSet());
	TestTrue(TEXT("an attack spell after it to the enemy"), Spell(ESide::Fight, 1.0f) == ESide::Fight);
	TestFalse(TEXT("passed on the way along the bar"), Spell(ESide::Help, 0.1f).IsSet() || Spell(ESide::Fight, 0.1f).IsSet() ||
		Spell(ESide::Help, 0.1f).IsSet() || Spell(ESide::Fight, 1.0f).IsSet());
	TestFalse(TEXT("selected"), Spell(ESide::Help, 0.05f).IsSet());
	TestTrue(TEXT("and cast at once"), AtOnce(ESide::Help, false) == ESide::Help);
	TestFalse(TEXT("peace ends it"), Spell(ESide::None, 0.05f).IsSet() || Spell(ESide::Fight, 1.0f).IsSet());
	TestTrue(TEXT("a kit used in a fight"), AtOnce(ESide::Help, true) == ESide::Help);
	TestTrue(TEXT("and done with"), AtOnce(ESide::Fight, false) == ESide::Fight);
	Spell(ESide::None, 0.05f);
	TestTrue(TEXT("a kit turns to the friend in peace too"), AtOnce(ESide::Help, true) == ESide::Help);
	TestFalse(TEXT("with no way back"), Spell(ESide::None, 1.0f).IsSet());
	return true;
}

#endif
