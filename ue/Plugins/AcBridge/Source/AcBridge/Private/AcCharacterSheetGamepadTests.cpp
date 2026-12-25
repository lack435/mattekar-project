#include "AcCharacterSheet.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterSheetInternal.h"
#include "AcCharacterSheetTestAccess.h"
#include "AcGamepadCursor.h"
#include "AcGamepadFocus.h"
#include "AcGamepadStops.h"
#include "AcGamepadTestPointer.h"
#include "AcShellGamepad.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #9506: the character sheet stepped through by a gamepad, painted in a test viewport. Without a bridge nothing can be
// raised, so its buttons are off, which the mark stops on all the same to say why.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetGamepadTest, "Mattekar.UI.CharacterSheet.GamepadSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetGamepadTest::RunTest(const FString&)
{
	using namespace AcCharacterSheetTestData;
	using Access = FAcCharacterSheetWidgetTestAccess;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted sheet is not stepped through"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (!Sheet)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	FillCharacter(*Domain->GetModel());
	Sheet->SetCharacterSheetOpen(true);

	const FIntPoint Size(1920, 1080);
	FAcGamepadCursor Cursor;
	Cursor.SetInterfaceForTest(FBox2D(FVector2D::ZeroVector, FVector2D(Size)));
	const TSharedRef<FAcTestPointerRecorder> Sent = MakeShared<FAcTestPointerRecorder>(Cursor);
	FSlateApplication::Get().RegisterInputPreProcessor(Sent, 0);
	ON_SCOPE_EXIT
	{
		Cursor.Dismiss();
		FSlateApplication::Get().UnregisterInputPreProcessor(Sent);
	};
	FAcGamepadFocus Focus;
	UAcUiTabStrip* const Tabs = Sheet->GetWindowFrame()->GetTabStrip();
	const auto FindScene = [Sheet, Tabs]()
	{
		FAcGamepadFocus::FScene Scene;
		FAcGamepadFocus::FWindow& Window = Scene.Windows.AddDefaulted_GetRef();
		Window.Id = Sheet;
		Window.Name = Sheet->GetHudPanelId();
		Window.Root = Sheet->GetCachedWidget();
		Window.Skipped = {Sheet->GetWindowFrame()->GetCloseButton()->GetCachedWidget(), Tabs->GetCachedWidget()};
		Window.Tab = Tabs->GetSelectedIndex();
		Window.StepTab = [Tabs](int32 Way) { Tabs->SelectTab(Tabs->GetSelectedIndex() + Way); };
		Sheet->DescribeForGamepad(Window.Offer);
		UAcUiConfirmation* Prompt = Access::TrainPrompt(*Sheet);
		Scene.Prompt = Prompt->IsPending() ? Prompt : nullptr;
		Scene.bPromptOnCancel = Window.Offer.bAsksOnCancel;
		return Scene;
	};
	const auto Frame = [&]()
	{
		PaintHudLayoutTestViewport(Viewport, Size);
		Focus.Tick(FindScene, Cursor, 0.2f, 0.016f);
	};
	const auto Press = [&](const FKey& Key)
	{
		Focus.Press(Key, false);
		Frame();
		Focus.Release(Key);
		Frame();
		Frame();
	};
	const auto IsOn = [Sheet, &Focus](const TCHAR* Name)
	{
		const UWidget* Widget = Sheet->WidgetTree->FindWidget(FName(Name));
		const TSharedPtr<SWidget> Slate = Widget ? Widget->GetCachedWidget() : nullptr;
		const TOptional<FBox2D> Mark = Focus.GetMark();
		return Slate && Mark && AcGamepadStops::FindRect(Slate->GetTickSpaceGeometry()).IsInside(Mark->GetCenter());
	};
	const auto Says = [&](const FKey& Key, const TCHAR* Words)
	{
		TArray<FAcGamepadHint> Hints;
		Focus.DescribeButtons(FindScene(), Hints);
		return Hints.ContainsByPredicate([&Key, Words](const FAcGamepadHint& Hint) { return Hint.Key == Key && Hint.Label.ToString() == Words; });
	};
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey Down = EKeys::Gamepad_DPad_Down;

	Cursor.Follow(true, true, {Sheet});
	Focus.Follow(Cursor, {Sheet}, false);
	for (int32 Each = 0; Each < 4; ++Each)
	{
		Frame();
	}
	TestTrue(TEXT("it opens on the first attribute"), IsOn(TEXT("CharacterPrimaryRow1")));
	TestTrue(TEXT("whose cost shows with no press"), Access::StatFooter(*Sheet).StartsWith(TEXT("Strength: 110")));
	for (int32 Each = 0; Each < 3; ++Each)
	{
		Press(Down);
	}
	TestTrue(FString::Printf(TEXT("a vital is not the attribute of its number (%s)"), *Access::StatFooter(*Sheet)),
		IsOn(TEXT("CharacterVitalRow1")) && Access::StatFooter(*Sheet).StartsWith(TEXT("Health: ")));

	TestTrue(TEXT("A is for raising it"), Says(A, TEXT("Raise...")));
	TestFalse(TEXT("the triggers have nowhere to go"), Says(EKeys::Gamepad_LeftTrigger, TEXT("Next Area")));
	Sent->Take();
	Press(A);
	TestTrue(TEXT("and goes to +1, pressing nothing"), IsOn(TEXT("CharacterRaise1")) && Sent->Take().IsEmpty());
	TestFalse(TEXT("which is off here"), Says(A, TEXT("Raise")));
	Press(A);
	TestTrue(TEXT("so A does nothing"), Sent->Take().IsEmpty());
	Press(Down);
	TestTrue(TEXT("+10 is under it"), IsOn(TEXT("CharacterRaise10")));
	Press(Down);
	Press(EKeys::Gamepad_DPad_Left);
	Press(EKeys::Gamepad_RightTrigger);
	TestTrue(TEXT("and nothing else is in reach"), IsOn(TEXT("CharacterRaise10")));
	TestTrue(TEXT("B goes back"), Focus.LeaveActions());
	Frame();
	TestTrue(TEXT("to the row"), IsOn(TEXT("CharacterVitalRow1")) && !Focus.LeaveActions());

	Press(A);
	Press(EKeys::Gamepad_RightShoulder);
	TestTrue(TEXT("the next tab from there opens on its first row, not its search field"),
		Sheet->GetActiveTab() == EAcCharacterSheetTab::Skills && IsOn(TEXT("CharacterSkillRow6")) && !Focus.LeaveActions());
	Press(EKeys::Gamepad_RightTrigger);
	TestTrue(TEXT("a trigger goes to the search field"), IsOn(TEXT("CharacterSearch")));
	Press(EKeys::Gamepad_LeftTrigger);
	TestTrue(TEXT("and back"), IsOn(TEXT("CharacterSkillRow6")));
	for (int32 Each = 0; Each < 3; ++Each)
	{
		Press(Down);
	}
	TestTrue(TEXT("an untrained skill's A is for training it"), IsOn(TEXT("CharacterSkillRow34")) && Says(A, TEXT("Train...")));
	FillCharacter(*Domain->GetModel(), 150, EAcCharacterAdvancementClass::Trained);
	for (int32 Each = 0; Each < 15; ++Each)
	{
		Frame();
	}
	TestTrue(FString::Printf(TEXT("trained, it goes to another section and the mark with it (%s)"), *Access::StatFooter(*Sheet)),
		IsOn(TEXT("CharacterSkillRow34")) && Access::StatFooter(*Sheet).StartsWith(TEXT("Alchemy: ")) && Says(A, TEXT("Raise...")));
	FillCharacter(*Domain->GetModel());
	for (int32 Each = 0; Each < 15; ++Each)
	{
		Frame();
	}
	Access::PlantTrainProposal(*Domain, *Sheet, 34);
	Frame();
	Frame();
	const TSharedPtr<SWidget> Cancel = Access::TrainPrompt(*Sheet)->GetCancelButton()->GetCachedWidget();
	const TOptional<FBox2D> Asked = Focus.GetMark();
	TestTrue(TEXT("which asks, starting on Cancel"), Cancel && Asked &&
		AcGamepadStops::FindRect(Cancel->GetTickSpaceGeometry()).IsInside(Asked->GetCenter()));

	Sheet->SelectTab(EAcCharacterSheetTab::Attributes);
	Frame();
	Frame();
	TestTrue(TEXT("a tab come back to is where it was left"), IsOn(TEXT("CharacterVitalRow1")) &&
		Access::StatFooter(*Sheet).StartsWith(TEXT("Health: ")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
