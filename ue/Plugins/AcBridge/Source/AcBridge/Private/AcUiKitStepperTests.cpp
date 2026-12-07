#include "Kit/AcUiStepper.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiFocusPolicy.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiTextField.h"

#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcUiSlateTestHost.h"

// ADR 0046 P3 kit: UAcUiStepper. A stepper is built on its own; the typing checks host it in a
// registered virtual window (no OS window) and type through Slate's own routing, as the text field
// tests do.

namespace AcUiKitStepperTests
{
	/** A stepper over Minimum-Maximum that counts ValueName ("hours"). */
	UAcUiStepper* MakeStepper(const TCHAR* Name, int32 Minimum, int32 Maximum, const TCHAR* ValueName)
	{
		UAcUiStepper* Stepper = NewObject<UAcUiStepper>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiStepper::StaticClass(), FName(Name)));
		Stepper->SetRange(Minimum, Maximum);
		Stepper->SetValueName(FText::FromString(ValueName));
		return Stepper;
	}

	/** A choice stepper for ValueName ("heritage"), built for a shell when bShell. */
	UAcUiStepper* MakeChoice(const TCHAR* Name, const TCHAR* ValueName, bool bShell)
	{
		UAcUiStepper* Stepper = NewObject<UAcUiStepper>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiStepper::StaticClass(), FName(Name)));
		Stepper->SetMode(EAcUiStepperMode::Choice);
		Stepper->SetShellFocusable(bShell);
		Stepper->SetValueName(FText::FromString(ValueName));
		return Stepper;
	}
}

// Steps and set values stay in the range; the button that would pass a bound is off at it; a step
// fires OnValueChanged only when the value moved, and SetValue never does. The buttons' clicks step
// it, and each says what it does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitStepperClampTest,
	"Mattekar.UI.Kit.Stepper.ClampAndStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitStepperClampTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiStepper* Stepper = AcUiKitStepperTests::MakeStepper(TEXT("KitTestHours"), 0, 23, TEXT("hours"));
	// Built, so its buttons' clicks come through as a player's do.
	Stepper->TakeWidget();
	ON_SCOPE_EXIT { Stepper->ReleaseSlateResources(true); };
	TArray<int32> Changes;
	Stepper->OnStepperValueChanged().AddLambda([&Changes](UAcUiStepper&, int32 Value) { Changes.Add(Value); });
	UAcUiButton* Decrease = Stepper->GetDecreaseButton();
	UAcUiButton* Increase = Stepper->GetIncreaseButton();
	UAcUiTextField* Field = Stepper->GetField();
	if (!TestTrue(TEXT("the stepper built its field and buttons"), Decrease && Increase && Field))
	{
		return false;
	}

	Stepper->SetValue(30);
	TestEqual(TEXT("a set value above the range is the maximum"), Stepper->GetValue(), 23);
	TestEqual(TEXT("and the field shows it"), Field->GetText().ToString(), FString(TEXT("23")));
	TestTrue(TEXT("at the maximum, Increase is off and Decrease on"), !Increase->GetIsEnabled() && Decrease->GetIsEnabled());
	TestTrue(TEXT("SetValue fires nothing"), Changes.IsEmpty());
	Stepper->Step(1);
	TestTrue(TEXT("a step past the maximum stays there and fires nothing"), Stepper->GetValue() == 23 && Changes.IsEmpty());
	Decrease->OnClicked.Broadcast();
	TestEqual(TEXT("Decrease steps down"), Stepper->GetValue(), 22);
	TestTrue(TEXT("and says so once"), Changes == TArray<int32>({22}));
	TestTrue(TEXT("off the bound both buttons are on"), Increase->GetIsEnabled() && Decrease->GetIsEnabled());
	Increase->OnClicked.Broadcast();
	TestEqual(TEXT("Increase steps up"), Stepper->GetValue(), 23);
	Stepper->SetValue(-5);
	TestEqual(TEXT("a set value below the range is the minimum"), Stepper->GetValue(), 0);
	TestTrue(TEXT("at the minimum Decrease is off"), !Decrease->GetIsEnabled() && Increase->GetIsEnabled());

	Stepper->SetRange(5, 2);
	TestTrue(TEXT("a maximum under the minimum is raised to it, and the value follows"),
		Stepper->GetMinimum() == 5 && Stepper->GetMaximum() == 5 && Stepper->GetValue() == 5);
	Stepper->SetRange(0, 23);

	TestEqual(TEXT("Decrease says what it does"), Decrease->GetAccessibleLabel().ToString(), FString(TEXT("Decrease hours")));
	TestEqual(TEXT("and Increase"), Increase->GetAccessibleLabel().ToString(), FString(TEXT("Increase hours")));
	TArray<FString> Names;
	AcUiKitChrome::ForEachKitControlDeep(*Stepper, [&Names](UWidget& Control) { Names.Add(Control.GetName()); });
	TestTrue(TEXT("its controls are its own: Decrease, Value, Increase"),
		Names == TArray<FString>({TEXT("Decrease"), TEXT("Value"), TEXT("Increase")}));
	TestTrue(TEXT("found by name as tooling finds them"), Stepper->FindKitControl(TEXT("Increase")) == Increase &&
		Stepper->FindKitControl(TEXT("Value")) == Field);
	return true;
}

// A typed value reads back clamped before it is committed (a window saving on its own schedule
// saves what the player sees), and Enter commits it: the field shows the clamped value and
// OnValueChanged fires. An emptied field is the minimum; a run of digits too long for a number is
// the maximum, but leading zeroes count for nothing; the buttons' bounds and a step follow what is
// typed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitStepperTypedTest,
	"Mattekar.UI.Kit.Stepper.TypedValueClamped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitStepperTypedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the typing checks are skipped"));
		return true;
	}
	UAcUiStepper* Stepper = AcUiKitStepperTests::MakeStepper(TEXT("KitTestTypedHours"), 0, 23, TEXT("hours"));
	FAcUiSlateTestHost Host(Stepper->TakeWidget());
	ON_SCOPE_EXIT { Stepper->ReleaseSlateResources(true); };
	TArray<int32> Changes;
	Stepper->OnStepperValueChanged().AddLambda([&Changes](UAcUiStepper&, int32 Value) { Changes.Add(Value); });
	UAcUiTextField* Field = Stepper->GetField();
	if (!TestNotNull(TEXT("the stepper has its field"), Field))
	{
		return false;
	}
	Stepper->SetValue(4);
	Field->SetKeyboardFocus();
	TestTrue(TEXT("the field takes the keyboard"), Field->HasKeyboardFocus());
	Field->SetText(FText::GetEmpty());
	TestEqual(TEXT("an emptied field reads as the minimum"), Stepper->GetValue(), 0);
	FAcUiSlateTestHost::Type(TEXT("99"));
	TestEqual(TEXT("the field holds what was typed"), Field->GetText().ToString(), FString(TEXT("99")));
	TestEqual(TEXT("which reads back clamped before it is committed"), Stepper->GetValue(), 23);
	TestTrue(TEXT("nothing is committed yet"), Changes.IsEmpty());
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("Enter commits it: the field shows the clamped value"), Field->GetText().ToString(), FString(TEXT("23")));
	TestTrue(TEXT("and the stepper says it changed"), Changes == TArray<int32>({23}));

	Field->SetText(FText::FromString(TEXT("123456789012345678901234")));
	TestEqual(TEXT("a run of digits too long for a number is the maximum"), Stepper->GetValue(), 23);
	Field->SetText(FText::FromString(TEXT("0000000000000000000000001")));
	TestEqual(TEXT("leading zeroes say nothing, however many"), Stepper->GetValue(), 1);
	Field->SetText(FText::FromString(TEXT("000")));
	TestEqual(TEXT("and all zeroes are zero"), Stepper->GetValue(), 0);
	// The buttons follow what the player types, before anything is committed.
	Field->SetKeyboardFocus();
	Field->SetText(FText::GetEmpty());
	FAcUiSlateTestHost::Type(TEXT("0"));
	TestTrue(TEXT("typing the minimum turns Decrease off"),
		!Stepper->GetDecreaseButton()->GetIsEnabled() && Stepper->GetIncreaseButton()->GetIsEnabled());
	FAcUiSlateTestHost::Type(TEXT("5"));
	TestTrue(TEXT("typing on past it turns Decrease on"), Stepper->GetDecreaseButton()->GetIsEnabled());
	FAcUiSlateTestHost::Type(TEXT("0"));
	TestTrue(TEXT("and typing past the maximum turns Increase off"), !Stepper->GetIncreaseButton()->GetIsEnabled());
	TestTrue(TEXT("none of it is committed"), Changes == TArray<int32>({23}));
	Field->SetText(FText::FromString(TEXT("7")));
	Stepper->Step(1);
	TestEqual(TEXT("a step starts from the typed value"), Stepper->GetValue(), 8);
	TestEqual(TEXT("and shows where it ended"), Field->GetText().ToString(), FString(TEXT("8")));
	return true;
}

// #2320: the field shows the value grouped, as an item slot's count is (FText::AsNumber: "12,345" here),
// and reads it back with or without the separators, typed or set; typing a separator is not refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitStepperGroupedTest,
	"Mattekar.UI.Kit.Stepper.GroupedNumbers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitStepperGroupedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiStepper* Stepper = AcUiKitStepperTests::MakeStepper(TEXT("KitTestGroupedArrows"), 1, 99999, TEXT("quantity"));
	FAcUiSlateTestHost Host(Stepper->TakeWidget());
	ON_SCOPE_EXIT { Stepper->ReleaseSlateResources(true); };
	UAcUiTextField* Field = Stepper->GetField();
	if (!TestNotNull(TEXT("the stepper has its field"), Field))
	{
		return false;
	}
	const FString Grouped = FText::AsNumber(12345).ToString();
	TestNotEqual(TEXT("the culture groups 12345"), Grouped, FString(TEXT("12345")));
	if (Grouped.Contains(TEXT(",")))
	{
		TestEqual(TEXT("as 12,345"), Grouped, FString(TEXT("12,345")));
	}
	Stepper->SetValue(12345);
	TestEqual(TEXT("a set 12345 shows grouped"), Field->GetText().ToString(), Grouped);
	TestEqual(TEXT("and reads back 12345"), Stepper->GetValue(), 12345);
	Field->SetText(FText::FromString(TEXT("12,345")));
	TestEqual(TEXT("12,345 reads 12345"), Stepper->GetValue(), 12345);
	Field->SetText(FText::FromString(TEXT("12345")));
	TestEqual(TEXT("so does 12345"), Stepper->GetValue(), 12345);
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnEnter);
	TestEqual(TEXT("committed, it shows grouped"), Field->GetText().ToString(), Grouped);
	Stepper->Step(1);
	TestEqual(TEXT("a step from a grouped value"), Stepper->GetValue(), 12346);
	Stepper->SetValue(999);
	TestEqual(TEXT("under a thousand there is no separator"), Field->GetText().ToString(), FString(TEXT("999")));
	Stepper->SetRange(-1500, 99999);
	Stepper->SetValue(-1234);
	TestEqual(TEXT("a value below zero keeps its sign"), Stepper->GetValue(), -1234);
	Stepper->Step(1);
	TestEqual(TEXT("and steps from there"), Stepper->GetValue(), -1233);
	Stepper->SetRange(1, 99999);
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the typing check is skipped"));
		return true;
	}
	Field->SetKeyboardFocus();
	Field->SetText(FText::GetEmpty());
	FAcUiSlateTestHost::Type(TEXT("1,234"));
	TestEqual(TEXT("a typed separator is kept"), Field->GetText().ToString(), FString(TEXT("1,234")));
	FAcUiSlateTestHost::Type(TEXT("x"));
	TestEqual(TEXT("a letter still is not"), Field->GetText().ToString(), FString(TEXT("1,234")));
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("typed 1,234 commits 1234"), Stepper->GetValue(), 1234);
	return true;
}

// The field takes the keyboard (typing into it is text entry); the buttons never do, so a step
// leaves the keyboard where it was and Space can never press one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitStepperFocusTest,
	"Mattekar.UI.Kit.Stepper.ArrowsNotFocusable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitStepperFocusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiStepper* Stepper = AcUiKitStepperTests::MakeStepper(TEXT("KitTestFocusDays"), 0, 3650, TEXT("days"));
	const TSharedRef<SWidget> Built = Stepper->TakeWidget();
	ON_SCOPE_EXIT { Stepper->ReleaseSlateResources(true); };
	UAcUiButton* Decrease = Stepper->GetDecreaseButton();
	UAcUiButton* Increase = Stepper->GetIncreaseButton();
	UAcUiTextField* Field = Stepper->GetField();
	if (!TestTrue(TEXT("the stepper built its field and buttons"), Decrease && Increase && Field))
	{
		return false;
	}
	for (UAcUiButton* Button : {Decrease, Increase})
	{
		const TSharedPtr<SWidget> Slate = Button->GetCachedWidget();
		TestTrue(FString::Printf(TEXT("%s never takes the keyboard"), *Button->GetName()),
			!Button->GetIsFocusable() && Slate.IsValid() && !Slate->SupportsKeyboardFocus());
		TestTrue(FString::Printf(TEXT("%s is a plated glyph button (Compact), with an accessible label"), *Button->GetName()),
			Button->GetRole() == EAcUiButtonRole::Compact && !Button->GetAccessibleLabel().IsEmpty());
	}
	const TSharedPtr<SWidget> FieldSlate = Field->GetCachedWidget();
	TestTrue(TEXT("the field does take it"), FieldSlate.IsValid() && FieldSlate->SupportsKeyboardFocus());
	TestTrue(TEXT("as a Numeric field"), Field->GetRole() == EAcUiTextFieldRole::Numeric);
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	FAcUiSlateTestHost Host(Built);
	Field->SetKeyboardFocus();
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	TestTrue(TEXT("focus in the field is text entry"), Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused));
	Increase->OnClicked.Broadcast();
	TestTrue(TEXT("a step leaves the keyboard in the field"), Field->HasKeyboardFocus() && Stepper->GetValue() == 1);
	return true;
}

// Choice mode: the arrows only ask to move (-1, +1) and never change the name shown; the window
// sets it. An arrow with nowhere to go is off and asks nothing; the arrows say "Previous" and "Next"
// with the value's name, the stepper has no field, and its controls are Decrease, Value, Increase.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitStepperChoiceTest,
	"Mattekar.UI.Kit.Stepper.ChoiceMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitStepperChoiceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiStepper* Stepper = AcUiKitStepperTests::MakeChoice(TEXT("KitTestHeritage"), TEXT("heritage"), false);
	FAcUiPayload Payload;
	Payload.Key = TEXT("Creation");
	Payload.Id = 1;
	Stepper->SetPayload(Payload);
	Stepper->SetChoiceText(FText::FromString(TEXT("Aluvian")));
	Stepper->TakeWidget();
	ON_SCOPE_EXIT { Stepper->ReleaseSlateResources(true); };
	TArray<int32> Requests;
	Stepper->OnStepperStepRequested().AddLambda([&Requests](UAcUiStepper& Source, int32 Direction)
	{
		Requests.Add(Direction * 10 + static_cast<int32>(Source.GetPayload().Id));
	});
	UAcUiButton* Decrease = Stepper->GetDecreaseButton();
	UAcUiButton* Increase = Stepper->GetIncreaseButton();
	if (!TestTrue(TEXT("the stepper has its arrows and its name"), Decrease != nullptr && Increase != nullptr &&
		Stepper->GetChoiceBlock() != nullptr))
	{
		return false;
	}
	TestNull(TEXT("and no field"), Stepper->GetField());
	TestEqual(TEXT("the arrows are < and >"), Decrease->GetLabel().ToString() + Increase->GetLabel().ToString(),
		FString(TEXT("<>")));
	TestEqual(TEXT("the previous arrow says what it does"), Decrease->GetAccessibleLabel().ToString(),
		FString(TEXT("Previous heritage")));
	TestEqual(TEXT("and the next one"), Increase->GetAccessibleLabel().ToString(), FString(TEXT("Next heritage")));
	TArray<FString> Controls;
	Stepper->ForEachKitControl([&Controls](UWidget& Control) { Controls.Add(Control.GetName()); });
	TestEqual(TEXT("its controls"), FString::Join(Controls, TEXT(",")), FString(TEXT("Decrease,Value,Increase")));

	Decrease->OnClicked.Broadcast();
	Increase->OnClicked.Broadcast();
	TestEqual(TEXT("each arrow asks once, with the payload"), Requests, TArray<int32>({-9, 11}));
	TestEqual(TEXT("and the name shown does not change"), Stepper->GetChoiceText().ToString(), FString(TEXT("Aluvian")));
	TestEqual(TEXT("in its text block too"), Stepper->GetChoiceBlock()->GetText().ToString(), FString(TEXT("Aluvian")));

	Stepper->SetStepsAvailable(false, true);
	TestTrue(TEXT("an arrow with nowhere to go is off"), !Decrease->GetIsEnabled() && Increase->GetIsEnabled());
	Stepper->Step(-1);
	TestEqual(TEXT("and asks nothing"), Requests.Num(), 2);
	Stepper->Step(5);
	TestEqual(TEXT("a step asks by its sign"), Requests.Last(), 11);
	Stepper->SetChoiceText(FText::FromString(TEXT("Gharu'ndim")));
	TestEqual(TEXT("the window sets the name"), Stepper->GetChoiceBlock()->GetText().ToString(),
		FString(TEXT("Gharu'ndim")));

	AddExpectedMessage(TEXT("SetMode is build time only"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	Stepper->SetMode(EAcUiStepperMode::Numeric);
	TestEqual(TEXT("once built, the mode is kept"), Stepper->GetMode(), EAcUiStepperMode::Choice);
	return true;
}

// A shell stepper's arrows take the keyboard and press on Enter; a window's never do.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitStepperShellArrowsTest,
	"Mattekar.UI.Kit.Stepper.ShellFocusableArrows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitStepperShellArrowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiStepper* Stepper = AcUiKitStepperTests::MakeChoice(TEXT("KitTestShellChoice"), TEXT("gender"), true);
	const TSharedRef<SWidget> Slate = Stepper->TakeWidget();
	ON_SCOPE_EXIT { Stepper->ReleaseSlateResources(true); };
	UAcUiButton* Increase = Stepper->GetIncreaseButton();
	if (!TestNotNull(TEXT("the stepper has its arrows"), Increase))
	{
		return false;
	}
	TestTrue(TEXT("both arrows are shell-focusable"), Stepper->IsShellFocusable() &&
		Stepper->GetDecreaseButton()->IsShellFocusable() && Increase->IsShellFocusable());
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	int32 Next = 0;
	Stepper->OnStepperStepRequested().AddLambda([&Next](UAcUiStepper&, int32 Direction) { Next += Direction; });
	FAcUiSlateTestHost Host(Slate);
	const TSharedPtr<SWidget> Arrow = Increase->GetCachedWidget();
	FSlateApplication::Get().SetKeyboardFocus(Arrow, EFocusCause::Navigation);
	TestTrue(TEXT("the next arrow takes the keyboard"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Arrow &&
		Increase->IsShowingShellFocus());
	FAcUiSlateTestHost::PressKey(EKeys::Enter);
	TestEqual(TEXT("and Enter asks for the next choice"), Next, 1);
	return true;
}

// D7 (#1922): a window that rebuilds its rows inside an arrow's click takes the stepper out of its panel
// and adds it back while the click still runs; the stepper keeps its Slate controls, so the name still
// shows and the arrows still work.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitStepperReaddedInClickTest,
	"Mattekar.UI.Kit.Stepper.ReaddedInClickKeepsChoice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitStepperReaddedInClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVerticalBox* Box = NewObject<UVerticalBox>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UVerticalBox::StaticClass(), FName(TEXT("KitTestRows"))));
	UAcUiStepper* Stepper = AcUiKitStepperTests::MakeChoice(TEXT("KitTestReadded"), TEXT("heritage"), true);
	Stepper->SetChoiceText(FText::FromString(TEXT("Aluvian")));
	Box->AddChildToVerticalBox(Stepper);
	const TSharedRef<SWidget> Slate = Box->TakeWidget();
	ON_SCOPE_EXIT { static_cast<UWidget*>(Box)->ReleaseSlateResources(true); };
	int32 Requests = 0;
	Stepper->OnStepperStepRequested().AddLambda([&Requests, Box](UAcUiStepper& Source, int32)
	{
		++Requests;
		// As the pre-world does: the rows are cleared and re-added, then the echo rebinds the name.
		Box->ClearChildren();
		Box->AddChildToVerticalBox(&Source);
		Source.SetChoiceText(FText::FromString(TEXT("Sho")));
	});
	{
		// The click's widget path holds the stepper's Slate while the handler runs.
		const TSharedPtr<SWidget> ClickPath = Stepper->GetCachedWidget();
		Stepper->GetDecreaseButton()->OnClicked.Broadcast();
	}
	Box->TakeWidget();
	TestEqual(TEXT("the click asked once"), Requests, 1);
	UTextBlock* Name = Stepper->GetChoiceBlock();
	TestTrue(TEXT("the re-added stepper still has its name's Slate"), Name != nullptr && Name->GetCachedWidget().IsValid());
	TestEqual(TEXT("showing the rebound choice"), Name != nullptr ? Name->GetText().ToString() : FString(),
		FString(TEXT("Sho")));
	TestTrue(TEXT("and its arrows' Slate"), Stepper->GetDecreaseButton()->GetCachedWidget().IsValid() &&
		Stepper->GetIncreaseButton()->GetCachedWidget().IsValid());
	Stepper->GetIncreaseButton()->OnClicked.Broadcast();
	TestEqual(TEXT("which still ask"), Requests, 2);

	// Outside its own click a removal tears the stepper's Slate down as usual.
	Box->RemoveChild(Stepper);
	TestFalse(TEXT("an ordinary removal releases the arrows' Slate"),
		Stepper->GetDecreaseButton()->GetCachedWidget().IsValid() ||
		Stepper->GetIncreaseButton()->GetCachedWidget().IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
