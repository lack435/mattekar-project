#include "AcCharacterCreateStage.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterCreateChoiceButton.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcTooltipWidget.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Components/EditableTextBox.h"
#include "Containers/Ticker.h"
#include "Components/TextBlock.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Components/UniformGridSlot.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/Text/STextBlock.h"
#include "UObject/StrongObjectPtr.h"

// #9476: the creator over its scene. The lists, the segmented gender and Back / Next drive the same draft and pages as
// the steppers and tabs do; the face and the clothing are two panels with their own swatches; the arrows move the
// keyboard where the eye goes.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterCreateStageTest, "Mattekar.UI.PreWorld.CreateOverItsScene",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterCreateStageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the creator's keys and lists are skipped"));
		return true;
	}
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen is created"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	Screen->SetPreWorldDomain(Domain);
	FAcPreWorldScreenTestAccess::SetAppearance(*Screen, MakeAppearance());
	OpenAppearance(Model);
	FWidgetRenderer* Renderer = new FWidgetRenderer(true);
	ON_SCOPE_EXIT { BeginCleanup(Renderer); };
	TStrongObjectPtr<UTextureRenderTarget2D> Target(
		FWidgetRenderer::CreateTargetFor(FVector2D(1920.0, 1080.0), TF_Bilinear, true));
	const auto Settle = [&]
	{
		FAcPreWorldScreenTestAccess::Tick(*Screen);
		Host.Prepass();
		// The arrows go by where things are, which a paint works out.
		if (FApp::CanEverRender())
		{
			FHittestGrid Grid;
			Renderer->DrawWindow(Target.Get(), Grid, Host.Window, 1.0f, FVector2D(1920.0, 1080.0), 0.0f);
			FlushRenderingCommands();
		}
	};
	const auto Focused = [Screen] { return Screen->GetFocusedControlName(); };
	Settle();

	TestTrue(TEXT("the creator's stage is up"), IsShown(*Screen, TEXT("PreWorldCreateStage")));
	TestTrue(TEXT("with no way back from the first step"),
		!IsShown(*Screen, TEXT("CreationBack")) && IsShown(*Screen, TEXT("CreationNext")));

	// A list row and a gender choose in the draft.
	Click(*Screen, TEXT("CreationGenders/Tab1"));
	TestEqual(TEXT("the second gender is in the draft"), Domain->GetPresentedCreation().gender_key, 2u);
	OpenAppearance(Model);
	Click(*Screen, TEXT("CreationHeritageRow1"));
	TestEqual(TEXT("the second heritage is in the draft"), Domain->GetPresentedCreation().heritage_key, 2u);

	// Next walks the steps, and Create takes its place on the last.
	for (int32 Page = 1; Page < 6; ++Page)
	{
		Click(*Screen, TEXT("CreationNext"));
		Settle();
		TestEqual(TEXT("Next is the next step"), Screen->GetCreationPage(), Page);
	}
	TestTrue(TEXT("the last step creates"), IsShown(*Screen, TEXT("PreWorldCreateSubmit")) &&
		IsShown(*Screen, TEXT("CreationSubmit")));
	TestEqual(TEXT("and asks for the name it lacks"), Focused(), FString(TEXT("CreationName")));
	const UTextBlock* Amount = Find<UTextBlock>(*Screen, TEXT("CreationSpendCreditsAmount"));
	TestTrue(TEXT("what is not spent is said"), Amount && IsShown(*Screen, TEXT("CreationSpendCreditsLine")));
	TestEqual(TEXT("with how much it is"), Amount ? Amount->GetText().ToString() : FString(), FString(TEXT("12 skill credits")));
	TestFalse(TEXT("and only that"), IsShown(*Screen, TEXT("CreationSpendPointsLine")));
	if (UWidget* Tab = Find<UWidget>(*Screen, PageButtons[5]))
	{
		Tab->SetKeyboardFocus();
	}
	FAcUiSlateTestHost::PressKey(EKeys::Down, FModifierKeysState());
	TestEqual(TEXT("Down from the steps: what is not spent"), Focused(), FString(TEXT("CreationSpendCredits")));
	Click(*Screen, TEXT("CreationSpendCredits"));
	TestEqual(TEXT("and Spend goes to its step"), Screen->GetCreationPage(), 2);
	Settle();
	Click(*Screen, PageButtons[5]);
	Settle();
	Click(*Screen, TEXT("CreationBack"));
	TestEqual(TEXT("Back is the step before"), Screen->GetCreationPage(), 4);
	if (UEditableTextBox* Name = Find<UEditableTextBox>(*Screen, TEXT("CreationName")))
	{
		// As typing it does.
		Name->SetText(FText::FromString(TEXT("Mira")));
		Name->OnTextChanged.Broadcast(Name->GetText());
	}
	Settle();
	Click(*Screen, TEXT("CreationNext"));
	Settle();
	TestTrue(FString::Printf(TEXT("with a name, the last step starts on what creates (%s)"), *Focused()),
		Focused() == TEXT("CreationSubmit") || Focused() == TEXT("CreationConfirmAttributes"));
	Click(*Screen, TEXT("CreationBack"));
	FAcUiSlateTestHost::PressKey(EKeys::Gamepad_FaceButton_Right, FModifierKeysState());
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("and so is the pad's B"), Screen->GetCreationPage(), 3);

	// Face and clothing: each in its panel, with its own swatches only.
	UAcPreWorldDomain* Fresh = FAcUiModelTestAccess::MakePreWorldDomain();
	Screen->SetPreWorldDomain(Fresh);
	OpenAppearance(*Fresh->GetModel());
	Click(*Screen, PageButtons[3]);
	Settle();
	const FString Clothes = ChildNames(*Screen, TEXT("PreWorldCreateRightClothing"));
	const FString Face = ChildNames(*Screen, TEXT("PreWorldCreationSteps"));
	TestTrue(FString::Printf(TEXT("the shirt is on the right (%s)"), *Clothes), Clothes.Contains(TEXT("CreationShirtStylePadRow")) &&
		Clothes.Contains(TEXT("CreationShirtColorPadRow")) && !Clothes.Contains(TEXT("Hair")) && !Clothes.Contains(TEXT("Eye")));
	TestTrue(FString::Printf(TEXT("the hair on the left (%s)"), *Face), Face.Contains(TEXT("CreationHairColorPadRow")) &&
		!Face.Contains(TEXT("Shirt")));

	// Swatches are the whole of their row, and the keyboard's way too.
	const UAcUiStepper* HairArrows = Find<UAcUiStepper>(*Screen, TEXT("CreationHairColor"));
	TestTrue(TEXT("a colour has its swatches and no arrows"), HairArrows && !HairArrows->IsVisible() &&
		ChildNames(*Screen, TEXT("CreationHairColorRow")).Contains(TEXT("CreationHairColorSwatches")));
	const UAcUiStepper* Eyes = Find<UAcUiStepper>(*Screen, TEXT("CreationEyes"));
	TestTrue(TEXT("a face steps"), Eyes && Eyes->IsVisible());
	const int32 HairColor = Fresh->GetPresentedCreation().hair_color_index;
	const auto LineOf = [Screen](const TCHAR* Swatch)
	{
		const UWidget* Found = Find<UWidget>(*Screen, Swatch);
		const UUniformGridSlot* Place = Found ? Cast<UUniformGridSlot>(Found->Slot) : nullptr;
		return Place ? Place->GetRow() : INDEX_NONE;
	};
	TestTrue(TEXT("thirty skins are too narrow for one line: two of fifteen"), LineOf(TEXT("CreationSkinShadeStop14")) == 0 &&
		LineOf(TEXT("CreationSkinShadeStop15")) == 1 && LineOf(TEXT("CreationSkinShadeStop29")) == 1);
	TestEqual(TEXT("thirteen hair shades stay on one"), LineOf(TEXT("CreationHairShadeStop12")), 0);
	FAcPreWorldCreationChoiceRow Skin;
	Skin.Field = EAcPreWorldCreationField::SkinShade;
	FAcPreWorldCreationChoiceRow Crest;
	Crest.Field = EAcPreWorldCreationField::HairStyle;
	const TArray<FAcPreWorldCreationChoiceRow> Olthoi = FAcPreWorldScreenTestAccess::ShortenCreateRows({Skin, Crest}, 12u);
	TestTrue(TEXT("the Olthoi Soldier has a crest and no skin to choose"), Olthoi.Num() == 1 &&
		Olthoi[0].Field == EAcPreWorldCreationField::HairStyle && Olthoi[0].Label == TEXT("Crest"));
	const TArray<FAcPreWorldCreationChoiceRow> Metal = FAcPreWorldScreenTestAccess::ShortenCreateRows({Skin, Crest}, 6u);
	TestTrue(TEXT("a Gear Knight's say what they color"), Metal.Num() == 2 && Metal[0].Label == TEXT("Gears") &&
		Metal[1].Label == TEXT("Head"));
	TestEqual(TEXT("the other one has both"), FAcPreWorldScreenTestAccess::ShortenCreateRows({Skin, Crest}, 13u).Num(), 2);
	if (UWidget* Chosen = Find<UWidget>(*Screen, *FString::Printf(TEXT("CreationHairColorSwatch%d"), HairColor));
		Chosen && FApp::CanEverRender())
	{
		Chosen->SetKeyboardFocus();
		FAcUiSlateTestHost::PressKey(EKeys::Right, FModifierKeysState());
		TestEqual(TEXT("Right along them chooses the next"), Fresh->GetPresentedCreation().hair_color_index, HairColor + 1);
	}
	if (UWidget* EyeColor = Find<UWidget>(*Screen, TEXT("CreationEyeColorSwatch0")); EyeColor && FApp::CanEverRender())
	{
		EyeColor->SetKeyboardFocus();
		FAcUiSlateTestHost::PressKey(EKeys::Up, FModifierKeysState());
		TestEqual(TEXT("Up from the eyes' colours: their arrows"), Focused(), FString(TEXT("CreationEyes/Decrease")));
		FAcUiSlateTestHost::PressKey(EKeys::Right, FModifierKeysState());
		TestEqual(TEXT("and Right the one across"), Focused(), FString(TEXT("CreationEyes/Increase")));
		FAcUiSlateTestHost::PressKey(EKeys::Left, FModifierKeysState());
		FAcUiSlateTestHost::PressKey(EKeys::Left, FModifierKeysState());
		TestEqual(TEXT("Left ends at the row's first"), Focused(), FString(TEXT("CreationEyes/Decrease")));
	}

	// The keyboard: down from the step line into its choices, down the list, and across to the way on.
	Click(*Screen, PageButtons[0]);
	Settle();
	if (UWidget* Tab = Find<UWidget>(*Screen, PageButtons[0]))
	{
		Tab->SetKeyboardFocus();
	}
	FAcUiSlateTestHost::PressKey(EKeys::Down, FModifierKeysState());
	TestEqual(TEXT("Down from the steps: the choice in force"), Focused(), FString(TEXT("CreationHeritageRow0")));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Nothing is painted here: the moves by place are skipped"));
		return true;
	}
	FAcUiSlateTestHost::PressKey(EKeys::Down, FModifierKeysState());
	TestEqual(TEXT("Down the list"), Focused(), FString(TEXT("CreationHeritageRow1")));
	FAcUiSlateTestHost::PressKey(EKeys::Down, FModifierKeysState());
	TestEqual(TEXT("past its end: the button under it"), Focused(), FString(TEXT("CreationCancel")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterCreateRefusalTest, "Mattekar.UI.PreWorld.CreateRefusalAndTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterCreateRefusalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the creator's keys are skipped"));
		return true;
	}
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen is created"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	Screen->SetPreWorldDomain(Domain);
	FAcPreWorldScreenTestAccess::SetAppearance(*Screen, MakeAppearance());

	// A full account says why it offers no new character.
	PublishRoster(Model);
	const UAcUiButton* Create = Find<UAcUiButton>(*Screen, TEXT("PreWorldCreate"));
	const FString WithRoom = Create ? UAcTooltipWidget::GetText(Create).ToString() : FString();
	const TArray<FAcPreWorldIdentityValue> Roster = Model.GetIdentities();
	FAcUiModelTestAccess::SetPreWorldRoster(Model, AC_PREWORLD_MODE_CHARACTER_LIST,
		static_cast<uint32>(Model.GetSelectedGid()), 1u, Roster);
	TestTrue(TEXT("a full account creates no more"), Create && !Create->GetIsEnabled());
	TestTrue(TEXT("and its tooltip says so"), Create && UAcTooltipWidget::GetText(Create).ToString() != WithRoom &&
		UAcTooltipWidget::GetText(Create).ToString().Contains(TEXT("slots are in use")));

	OpenAppearance(Model);
	Click(*Screen, PageButtons[5]);
	UEditableTextBox* Name = Find<UEditableTextBox>(*Screen, TEXT("CreationName"));
	if (!TestNotNull(TEXT("the name's field"), Name))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	Host.Prepass();
	Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Taken")));
	Click(*Screen, TEXT("CreationSubmit"));
	const FString Refusal = TEXT("The name you have selected is already in use.");
	const auto Refuse = [&] { FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Rejected, Refusal, true); };
	const auto ShowsRefusal = [Screen, &Refusal]
	{
		const UTextBlock* Status = Find<UTextBlock>(*Screen, TEXT("PreWorldCreateStatus"));
		return Status && Status->IsVisible() && Status->GetText().ToString() == Refusal;
	};
	Refuse();
	TestTrue(TEXT("a refused name says so"), ShowsRefusal());
	Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Taken Too")));
	TestFalse(TEXT("until it is changed"), ShowsRefusal());
	Click(*Screen, TEXT("CreationSubmit"));
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Pending, FString());
	Refuse();
	TestTrue(TEXT("and again when refused again"), ShowsRefusal());
	Click(*Screen, PageButtons[1]);
	TestFalse(TEXT("another step does not show it over the character"), ShowsRefusal());
	Click(*Screen, PageButtons[5]);
	TestTrue(TEXT("the summary shows it again"), ShowsRefusal());
	Click(*Screen, PageButtons[1]);
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Pending, FString());
	Refuse();
	TestFalse(TEXT("nor one that arrives on another step"), ShowsRefusal());
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Rejected, Refusal);
	TestTrue(TEXT("but a refused change shows where it was made"), ShowsRefusal());
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Indeterminate, Refusal, true);
	TestTrue(TEXT("and so does a creation the server never answered"), ShowsRefusal());
	Click(*Screen, PageButtons[5]);

	// The keyboard alone: Enter takes a typed name on to the button, and Tab goes round every control.
	Name->SetKeyboardFocus();
	FAcUiSlateTestHost::PressKey(EKeys::Enter, FModifierKeysState());
	const FString Submit = Screen->GetFocusedControlName();
	TestTrue(FString::Printf(TEXT("Enter in the name: the create button (%s)"), *Submit),
		Submit == TEXT("CreationSubmit") || Submit == TEXT("CreationConfirmAttributes"));
	FAcUiSlateTestHost::PressKey(EKeys::Tab, FModifierKeysState());
	TestNotEqual(TEXT("Tab leaves it"), Screen->GetFocusedControlName(), Submit);
	FAcUiSlateTestHost::PressKey(EKeys::Tab, FModifierKeysState(true, false, false, false, false, false, false, false, false));
	TestEqual(TEXT("Shift+Tab comes back"), Screen->GetFocusedControlName(), Submit);
	return true;
}

// #10118: Attributes and Skills share one column, which changes sides. Moved under a key press that holds it, its numbers
// stayed what they were.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterCreateStepKeyTest, "Mattekar.UI.PreWorld.CreateStepByKeyKeepsNumbers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterCreateStepKeyTest::RunTest(const FString&)
{
	using namespace AcPreWorldScreenTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the creator's keys are skipped"));
		return true;
	}
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	Screen->SetPreWorldDomain(Domain);
	OpenCreation(*Domain->GetModel());
	// The stage comes up before it follows the draft.
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	Click(*Screen, PageButtons[1]);
	Host.Prepass();
	UWidget* const Arrow = Find<UWidget>(*Screen, TEXT("CreationAttribute1/Decrease"));
	const UTextBlock* const Points = Find<UTextBlock>(*Screen, TEXT("PreWorldCreationPointsValue"));
	if (!TestNotNull(TEXT("an attribute's arrow"), Arrow) || !TestNotNull(TEXT("the points"), Points))
	{
		return false;
	}
	const auto Painted = [Points]()
	{
		const TSharedPtr<SWidget> Text = Points->GetCachedWidget();
		return Text ? StaticCastSharedPtr<STextBlock>(Text)->GetText().ToString() : FString();
	};
	Arrow->SetKeyboardFocus();
	TestTrue(TEXT("holds the keyboard"), Arrow->HasKeyboardFocus());
	FAcUiSlateTestHost::PressKey(EKeys::PageDown);
	TestEqual(TEXT("under the press the step stays"), Screen->GetCreationPage(), 1);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	Host.Prepass();
	TestEqual(TEXT("Page Down: the skills"), Screen->GetCreationPage(), 2);
	TestEqual(TEXT("with their credits"), Painted(), FString(TEXT("12")));
	TestTrue(TEXT("a skill is trained"), Domain->StepCreation(EAcPreWorldCreationField::Skill, 0, 1));
	TestEqual(TEXT("which its credits show"), Points->GetText().ToString(), FString(TEXT("6")));
	TestEqual(TEXT("and the credits on the screen follow"), Painted(), FString(TEXT("6")));
	return true;
}

#endif
