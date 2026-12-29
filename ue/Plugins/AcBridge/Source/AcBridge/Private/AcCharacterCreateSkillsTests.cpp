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
#include "Components/ScrollBox.h"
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
	// By way of the professions, which leave the screen again.
	Click(*Screen, PageButtons[1]);
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	Host.Prepass();
	Host.Paint(FVector2D(1920.0, 1080.0));
	Click(*Screen, PageButtons[2]);
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	Host.Prepass();
	Host.Paint(FVector2D(1920.0, 1080.0));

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

	// The arrow keys go through the skills in their order. Bow (1), with no way down
	// and no credits for the way up, is stopped at itself; Left there stays.
	const auto Press = [Screen](const FKey& Key)
	{
		FAcUiSlateTestHost::PressKey(Key, FModifierKeysState());
		return Screen->GetFocusedControlName();
	};
	TestEqual(TEXT("Down: the next skill"), Press(EKeys::Down), FString(TEXT("CreationSkill1")));
	TestEqual(TEXT("Left stays"), Press(EKeys::Left), FString(TEXT("CreationSkill1")));
	TestEqual(TEXT("Down again: a way down is all it has"), Press(EKeys::Down), FString(TEXT("CreationSkill3Lower")));
	TestEqual(TEXT("Up"), Press(EKeys::Up), FString(TEXT("CreationSkill1")));
	TestEqual(TEXT("Up to where it began"), Press(EKeys::Up), FString(TEXT("CreationSkill2Lower")));
	TestEqual(TEXT("Left on a way down stays, whatever lies there"), Press(EKeys::Left), FString(TEXT("CreationSkill2Lower")));
	TestEqual(TEXT("the pad's up and down go the same way"), Press(EKeys::Gamepad_DPad_Down), FString(TEXT("CreationSkill1")));
	TestEqual(TEXT("and back"), Press(EKeys::Gamepad_DPad_Up), FString(TEXT("CreationSkill2Lower")));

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

// #10156: more skills than the list shows. The arrow keys chose by where rows were drawn last, so Left on a way up went to
// one out of sight.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterCreateSkillsScrollTest, "Mattekar.UI.PreWorld.SkillsByArrowKeysOutOfSight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterCreateSkillsScrollTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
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
	const FVector2D Size(1920.0, 1080.0);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), Size);
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	OpenCreation(Model);

	// Forty skills, none trained, each with a way up only.
	constexpr int32 SkillCount = 40;
	FAcPreWorldCreationCatalogState Catalog = Model.GetCreationCatalog();
	FAcPreWorldCreationStateState State = Model.GetCreationState();
	Catalog.Options.RemoveAll([](const FAcPreWorldCreationOptionState& Option)
	{
		return Option.Kind == AC_PREWORLD_CREATION_OPTION_SKILL;
	});
	for (int32 Skill = 0; Skill < SkillCount; ++Skill)
	{
		FAcPreWorldCreationOptionState& Option = Catalog.Options.Add_GetRef(MakeOption(AC_PREWORLD_CREATION_OPTION_SKILL,
			static_cast<uint32>(Skill), 0u, 0u, *FString::Printf(TEXT("Skill %02d"), Skill)));
		Option.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
		Option.Value0 = 2;
		Option.Value1 = 4;
		State.Echo.skill_levels[Skill] = 1u;
	}
	State.Echo.skill_count = SkillCount;
	FAcUiModelTestAccess::SetPreWorldCreation(Model, MoveTemp(Catalog), MoveTemp(State));
	const auto Draw = [Screen, &Host, &Size]()
	{
		FAcPreWorldScreenTestAccess::Tick(*Screen);
		// The list scrolls to it over time.
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			Host.Prepass();
			Host.Paint(Size, 1.0f);
		}
	};
	Click(*Screen, PageButtons[2]);
	Draw();

	TArray<FString> Order;
	for (int32 Group = 0; Group < 5; ++Group)
	{
		TArray<FString> Names;
		ChildNames(*Screen, *FString::Printf(TEXT("CreationSkillGroup%dRows"), Group)).ParseIntoArray(Names, TEXT(","));
		for (const FString& Name : Names)
		{
			Order.Add(Name.LeftChop(3) + TEXT("Raise"));
		}
	}
	UAcUiButton* First = Order.Num() == SkillCount ? Find<UAcUiButton>(*Screen, *Order[0]) : nullptr;
	if (!TestNotNull(TEXT("every skill is in the list"), First))
	{
		return false;
	}
	const UScrollBox* Scroll = nullptr;
	for (const UPanelWidget* Parent = First->GetParent(); Parent && !Scroll; Parent = Parent->GetParent())
	{
		Scroll = Cast<UScrollBox>(Parent);
	}
	if (!TestTrue(TEXT("which does not show them all"), Scroll && Scroll->GetScrollOffsetOfEnd() > 100.0f))
	{
		return false;
	}
	const auto IsInView = [Screen, Scroll](const FString& Name)
	{
		const FSlateRect View = Scroll->GetCachedGeometry().GetLayoutBoundingRect();
		const FSlateRect Row = Find<UAcUiButton>(*Screen, *Name)->GetCachedGeometry().GetLayoutBoundingRect();
		return Row.GetArea() > 0.0f && Row.Top >= View.Top - 0.5f && Row.Bottom <= View.Bottom + 0.5f;
	};
	const auto Press = [Screen, &Draw](const FKey& Key)
	{
		FAcUiSlateTestHost::PressKey(Key, FModifierKeysState());
		Draw();
		return Screen->GetFocusedControlName();
	};
	TestFalse(TEXT("the last one is out of sight"), IsInView(Order.Last()));
	First->SetKeyboardFocus();
	const auto Check = [this, &Press, &IsInView](const TCHAR* Way, const FString& Name, const FString& Focused)
	{
		return TestEqual(FString::Printf(TEXT("%s goes to the next skill"), Way), Focused, Name) &&
			TestTrue(FString::Printf(TEXT("%s shows %s"), Way, *Name), IsInView(Name)) &&
			TestEqual(TEXT("Left stays on it"), Press(EKeys::Left), Name) &&
			TestEqual(TEXT("so does Right"), Press(EKeys::Right), Name);
	};
	for (int32 Index = 1; Index < SkillCount; ++Index)
	{
		if (!Check(TEXT("Down"), Order[Index], Press(EKeys::Down)))
		{
			return false;
		}
	}
	for (int32 Index = SkillCount - 2; Index >= 0; --Index)
	{
		if (!Check(TEXT("Up"), Order[Index], Press(EKeys::Up)))
		{
			return false;
		}
	}
	return true;
}

#endif
