#include "AcCharacterCreateSkills.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldCreationSkills.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldScreen.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiButton.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// #9476: the creator's skills over its scene. The fixture's four skills (OpenCreation) are none of the game's, so they
// share one group: Arcane Lore trained by the heritage, Bow trained, Axe and Life Magic not, with 12 credits left.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterCreateSkillsTest, "Mattekar.UI.PreWorld.SkillsKeepTheirPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterCreateSkillsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	using AcPreWorldCreationSkills::EGroup;
	using AcPreWorldCreationSkills::SkillGroup;
	TestTrue(TEXT("a skill's group is what it is for"), SkillGroup(47u) == EGroup::Weapons &&
		SkillGroup(11u) == EGroup::Weapons && SkillGroup(6u) == EGroup::Defense &&
		SkillGroup(34u) == EGroup::Magic && SkillGroup(39u) == EGroup::Crafts && SkillGroup(24u) == EGroup::Everyday);
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the page is skipped"));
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
	PublishRoster(*Domain->GetModel());
	Screen->SetPreWorldDomain(Domain);
	PublishSkillDefinitions(*Domain);
	OpenCreation(*Domain->GetModel());
	Click(*Screen, PageButtons[2]);
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	Host.Prepass();

	// The fixture's skills are numbered 0 to 3, whatever they are called: 1 to 3 are weapon skills by number.
	const TCHAR* const Rows = TEXT("CreationSkillGroup0Rows");
	const FString Opened(TEXT("CreationSkill2Row,CreationSkill1Row,CreationSkill3Row"));
	TestEqual(TEXT("a skill of another group stands in its own"), ChildNames(*Screen, TEXT("CreationSkillGroup4Rows")),
		FString(TEXT("CreationSkill0Row")));
	TestEqual(TEXT("what the draft has stands first"), ChildNames(*Screen, Rows), Opened);
	TestEqual(TEXT("one was chosen: the heritage gives the other"), TextOf(*Screen, TEXT("CreationSkillGroup0HeadingNote")),
		FString(TEXT("1 chosen")));
	TestEqual(TEXT("the first one chosen is the one read about"), TextOf(*Screen, TEXT("PreWorldCreateRightHeadingTitle")),
		FString(TEXT("Bow")));
	Click(*Screen, TEXT("CreationSkill2"));
	TestEqual(TEXT("with its level and score"), TextOf(*Screen, TEXT("CreationSkillWordsState")), FString(TEXT("Trained, 35")));
	TestEqual(TEXT("and why it stays"), TextOf(*Screen, TEXT("CreationSkillWordsReason")),
		FString(TEXT("Your heritage trains this skill.")));
	TestFalse(TEXT("so it has no way down"), IsShown(*Screen, TEXT("CreationSkill2Lower")));

	// Training moves nothing, nor does taking it back.
	Click(*Screen, TEXT("CreationSkill1Lower"));
	Click(*Screen, TEXT("CreationSkill3Raise"));
	TestEqual(TEXT("a trained skill keeps its place"), ChildNames(*Screen, Rows), Opened);
	TestEqual(TEXT("and says so"), TextOf(*Screen, TEXT("CreationSkill3State")), FString(TEXT("Trained")));
	TestEqual(TEXT("the page is about it"), TextOf(*Screen, TEXT("PreWorldCreateRightHeadingTitle")),
		FString(TEXT("Life Magic")));
	Click(*Screen, TEXT("CreationSkill3Lower"));
	Click(*Screen, TEXT("CreationSkill0Raise"));
	TestEqual(TEXT("each group counts its own"), TextOf(*Screen, TEXT("CreationSkillGroup4HeadingNote")),
		FString(TEXT("1 chosen")));
	Click(*Screen, TEXT("CreationSkill0Lower"));
	Click(*Screen, TEXT("CreationSkill3Raise"));

	// At the top the way up is gone, and the keyboard is on the way back.
	if (UAcUiButton* Raise = Find<UAcUiButton>(*Screen, TEXT("CreationSkill2Raise")))
	{
		Raise->SetKeyboardFocus();
		Click(*Screen, TEXT("CreationSkill2Raise"));
		TestEqual(TEXT("specialized"), TextOf(*Screen, TEXT("CreationSkill2State")), FString(TEXT("Specialized")));
		TestFalse(TEXT("there is no way up from there"), IsShown(*Screen, TEXT("CreationSkill2Raise")));
		TestEqual(TEXT("the keyboard is on the way back"), Screen->GetFocusedControlName(), FString(TEXT("CreationSkill2Lower")));
	}

	// The list opens anew with what the draft has by then in front.
	Click(*Screen, PageButtons[1]);
	Click(*Screen, PageButtons[2]);
	TestEqual(TEXT("another visit sorts it again"), ChildNames(*Screen, Rows),
		FString(TEXT("CreationSkill2Row,CreationSkill3Row,CreationSkill1Row")));

	// With little room the word goes under the name.
	UAcCharacterCreateSkills* Page = NewObject<UAcCharacterCreateSkills>();
	Page->Build(*Screen->WidgetTree);
	FAcCharacterCreateSkill Skill;
	Skill.SkillId = 900;
	Page->Layout({Skill});
	const FAcCharacterCreateSkillRow* Row = Page->FindRow(Skill.SkillId);
	const auto IsUp = [](const UWidget& Widget) { return Widget.GetVisibility() != ESlateVisibility::Collapsed; };
	Page->Fit(500.0f);
	TestTrue(TEXT("beside the marks"), IsUp(*Row->StateBox) && !IsUp(*Row->StateUnder));
	Page->Fit(330.0f);
	TestTrue(TEXT("under the name"), !IsUp(*Row->StateBox) && IsUp(*Row->StateUnder));
	return true;
}

#endif
