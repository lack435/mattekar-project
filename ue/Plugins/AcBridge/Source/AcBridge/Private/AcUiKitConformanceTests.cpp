#include "AcUiKitConformance.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterSheet.h"
#include "AcCharacterSheetTestAccess.h"
#include "AcJournalDomain.h"
#include "AcJournalModel.h"
#include "AcJournalWidget.h"
#include "AcLinkStatusHoverButton.h"
#include "AcMagicWidget.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcSocialWidget.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiSection.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/MultiLineEditableTextBox.h"
#include "Components/PanelWidget.h"
#include "Components/VerticalBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// ADR 0046 P3 kit conformance: the rules on a tree built for the purpose, and the reports of the
// windows on the kit (Magic, the Journal, Social, the character sheet).

namespace AcUiKitConformanceTests
{
	/** The rules one widget broke, in the order the check reports them. */
	TArray<FName> RulesFor(const TArray<AcUiKitConformance::FFinding>& Findings, const FString& Widget)
	{
		TArray<FName> Rules;
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			if (Finding.Widget == Widget)
			{
				Rules.Add(Finding.Rule);
			}
		}
		return Rules;
	}

	FString Join(const TArray<FName>& Rules)
	{
		FString Joined;
		for (const FName& Rule : Rules)
		{
			Joined += (Joined.IsEmpty() ? TEXT("") : TEXT(", ")) + Rule.ToString();
		}
		return Joined.IsEmpty() ? FString(TEXT("none")) : Joined;
	}
}

// A bare engine-control subclass left on the engine style is flagged default_style (a subclass
// escapes the engine_class rule, not this one); a kit button is not. Each other rule catches its
// own case.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceDefaultStyleTest,
	"Mattekar.UI.Kit.Conformance.FlagsDefaultStyledSubclass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceDefaultStyleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiKitConformanceTests::RulesFor;
	const auto Expect = [this](const TCHAR* What, const TArray<FName>& Actual, const TArray<FName>& Expected)
	{
		TestTrue(FString::Printf(TEXT("%s (reported: %s)"), What, *AcUiKitConformanceTests::Join(Actual)),
			Actual == Expected);
	};
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UVerticalBox* Root = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestRoot"));
	Tree->RootWidget = Root;
	// An engine-control subclass (the System Menu's latency hover area, which is no control), left
	// unstyled here: one named, one under a generated name.
	UAcLinkStatusHoverButton* Subclass = Tree->ConstructWidget<UAcLinkStatusHoverButton>(
		UAcLinkStatusHoverButton::StaticClass(),
		TEXT("TestBareSubclass"));
	UAcUiButton* Kit = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TestKitButton"));
	Kit->SetLabel(FText::FromString(TEXT("Next")));
	UAcUiButton* Icon = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TestIconButton"));
	Icon->SetRole(EAcUiButtonRole::Icon);
	UButton* Engine = Tree->ConstructWidget<UButton>(UButton::StaticClass());
	UEditableTextBox* Field = Tree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass(), TEXT("TestField"));
	UAcLinkStatusHoverButton* Unnamed =
		Tree->ConstructWidget<UAcLinkStatusHoverButton>(UAcLinkStatusHoverButton::StaticClass());
	UMultiLineEditableTextBox* EngineArea = Tree->ConstructWidget<UMultiLineEditableTextBox>(
		UMultiLineEditableTextBox::StaticClass(), TEXT("TestEngineArea"));
	UAcUiTextArea* KitArea = Tree->ConstructWidget<UAcUiTextArea>(UAcUiTextArea::StaticClass(), TEXT("TestKitArea"));
	UAcUiStepper* Stepper = Tree->ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(), TEXT("TestStepper"));
	UAcUiSection* Section = Tree->ConstructWidget<UAcUiSection>(UAcUiSection::StaticClass(), TEXT("TestSection"));
	Section->SetTitle(FText::FromString(TEXT("Trained")));
	// Built, as in a window: the area paints itself from the theme, and the stepper and the section
	// make their own controls, on first build.
	KitArea->TakeWidget();
	Stepper->TakeWidget();
	Section->TakeWidget();
	ON_SCOPE_EXIT
	{
		KitArea->ReleaseSlateResources(true);
		Stepper->ReleaseSlateResources(true);
		Section->ReleaseSlateResources(true);
	};
	for (UWidget* Widget : {static_cast<UWidget*>(Subclass), static_cast<UWidget*>(Kit), static_cast<UWidget*>(Icon),
		static_cast<UWidget*>(Engine), static_cast<UWidget*>(Field), static_cast<UWidget*>(Unnamed),
		static_cast<UWidget*>(EngineArea), static_cast<UWidget*>(KitArea), static_cast<UWidget*>(Stepper),
		static_cast<UWidget*>(Section)})
	{
		Root->AddChildToVerticalBox(Widget);
	}
	TArray<AcUiKitConformance::FFinding> Findings;
	AcUiKitConformance::CheckTree(*Tree, Findings);
	for (const AcUiKitConformance::FFinding& Finding : Findings)
	{
		AddInfo(FString::Printf(TEXT("%s: %s"), *Finding.Widget, *Finding.Rule.ToString()));
	}
	const FName DefaultStyle(TEXT("default_style"));
	const FName EngineClass(TEXT("engine_class"));
	const FName AutoName(TEXT("auto_name"));
	Expect(TEXT("a bare subclass on the engine style is flagged default_style, and only that"),
		RulesFor(Findings, Subclass->GetName()), TArray<FName>({DefaultStyle}));
	TestTrue(TEXT("a kit button is not flagged"), RulesFor(Findings, Kit->GetName()).IsEmpty());
	Expect(TEXT("an Icon button with no accessible label is"), RulesFor(Findings, Icon->GetName()),
		TArray<FName>({FName(TEXT("icon_without_accessible_text"))}));
	Icon->SetAccessibleLabel(FText::FromString(TEXT("Close test window")));
	TArray<AcUiKitConformance::FFinding> Labelled;
	AcUiKitConformance::CheckTree(*Tree, Labelled);
	TestTrue(TEXT("until it has one"), RulesFor(Labelled, Icon->GetName()).IsEmpty());
	Expect(TEXT("an engine button under a generated name breaks three rules"), RulesFor(Findings, Engine->GetName()),
		TArray<FName>({EngineClass, AutoName, DefaultStyle}));
	Expect(TEXT("an engine text box keeps the engine class and style"), RulesFor(Findings, Field->GetName()),
		TArray<FName>({EngineClass, DefaultStyle}));
	Expect(TEXT("a subclass under a generated name"), RulesFor(Findings, Unnamed->GetName()),
		TArray<FName>({AutoName, DefaultStyle}));
	Expect(TEXT("an engine multi-line box keeps the engine class and style"),
		RulesFor(Findings, EngineArea->GetName()), TArray<FName>({EngineClass, DefaultStyle}));
	TestTrue(TEXT("a kit text area is not flagged"), RulesFor(Findings, KitArea->GetName()).IsEmpty());
	for (const TCHAR* Control : {TEXT("TestStepper"), TEXT("TestStepper/Decrease"), TEXT("TestStepper/Value"),
		TEXT("TestStepper/Increase")})
	{
		TestTrue(FString::Printf(TEXT("a kit stepper's %s is not flagged"), Control), RulesFor(Findings, Control).IsEmpty());
	}
	for (const TCHAR* Control : {TEXT("TestSection"), TEXT("TestSection/Header")})
	{
		TestTrue(FString::Printf(TEXT("a kit section's %s is not flagged"), Control), RulesFor(Findings, Control).IsEmpty());
	}
	TestTrue(TEXT("a layout widget is never flagged"), RulesFor(Findings, Root->GetName()).IsEmpty());
	return true;
}

// A shell-focusable control (it takes the keyboard) is flagged inside a window, whose keyboard stays
// with the game; the same controls on a plain tree (the pre-world shell's own check) are not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceShellFocusableTest,
	"Mattekar.UI.Kit.Conformance.FlagsShellFocusableInWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceShellFocusableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiKitConformanceTests::RulesFor;
	FHudLayoutTestViewport Viewport;
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic) || !TestNotNull(TEXT("with a tree"), Magic->WidgetTree.Get()))
	{
		return false;
	}
	UPanelWidget* Column = nullptr;
	Magic->WidgetTree->ForEachWidget([&Column](UWidget* Widget)
	{
		UPanelWidget* Panel = Cast<UPanelWidget>(Widget);
		if (Column == nullptr && Panel != nullptr && Panel->CanHaveMultipleChildren())
		{
			Column = Panel;
		}
	});
	if (Column == nullptr && Magic->WidgetTree->RootWidget == nullptr)
	{
		// Not built yet: the controls go in a column of their own at the window's root.
		Column = Magic->WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestColumn"));
		Magic->WidgetTree->RootWidget = Column;
	}
	if (!TestNotNull(TEXT("the window has a panel to add to"), Column))
	{
		return false;
	}
	UAcUiButton* Button = Magic->WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TestShellButton"));
	Button->SetLabel(FText::FromString(TEXT("Enter")));
	Button->SetShellFocusable(true);
	UAcUiStepper* Stepper = Magic->WidgetTree->ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(),
		TEXT("TestShellStepper"));
	Stepper->SetMode(EAcUiStepperMode::Choice);
	Stepper->SetShellFocusable(true);
	Stepper->SetValueName(FText::FromString(TEXT("heritage")));
	Stepper->TakeWidget();
	ON_SCOPE_EXIT { Stepper->ReleaseSlateResources(true); };
	UAcUiTabStrip* Strip = Magic->WidgetTree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(),
		TEXT("TestShellStrip"));
	Strip->SetShellFocusable(true);
	Strip->SetLabels({FText::FromString(TEXT("Heritage")), FText::FromString(TEXT("Profession"))});
	Strip->TakeWidget();
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	Column->AddChild(Button);
	Column->AddChild(Stepper);
	Column->AddChild(Strip);
	const FName Rule(TEXT("shell_focusable_in_window"));

	TArray<AcUiKitConformance::FFinding> InWindow;
	AcUiKitConformance::Check(*Magic, InWindow);
	TestTrue(TEXT("a shell button in a window is flagged"), RulesFor(InWindow, TEXT("TestShellButton")).Contains(Rule));
	TestTrue(TEXT("so is a shell stepper"), RulesFor(InWindow, TEXT("TestShellStepper")).Contains(Rule));
	TestTrue(TEXT("and each of its arrows"), RulesFor(InWindow, TEXT("TestShellStepper/Decrease")).Contains(Rule) &&
		RulesFor(InWindow, TEXT("TestShellStepper/Increase")).Contains(Rule));
	TestTrue(TEXT("so is a shell tab strip, and each of its tabs"), RulesFor(InWindow, TEXT("TestShellStrip")).Contains(Rule) &&
		RulesFor(InWindow, TEXT("TestShellStrip/Tab0")).Contains(Rule) &&
		RulesFor(InWindow, TEXT("TestShellStrip/Tab1")).Contains(Rule));

	TArray<AcUiKitConformance::FFinding> OnTree;
	AcUiKitConformance::CheckTree(*Magic->WidgetTree, OnTree);
	TestFalse(TEXT("the same controls off a window are not"), OnTree.ContainsByPredicate(
		[&Rule](const AcUiKitConformance::FFinding& Finding) { return Finding.Rule == Rule; }));
	return true;
}

// Magic is on the kit (ADR 0046 P3-05): its conformance is asserted, with no finding at all, on
// both tabs of a populated book and on its unavailable state. The walk reaches every composite's
// own controls (a missed composite would conform vacuously).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceMagicTest,
	"Mattekar.UI.Kit.Conformance.Magic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceMagicTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicSpellValue> Spells;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcMagicSpellValue& Spell = Spells.AddDefaulted_GetRef();
		Spell.SpellId = 100 + Index;
		Spell.School = 1 + Index;
		Spell.Level = 1 + Index;
		Spell.bLearned = true;
		Spell.Name = FString::Printf(TEXT("Test spell %d"), Index);
	}
	TArray<FAcMagicEffectValue> Effects;
	FAcMagicEffectValue& Effect = Effects.AddDefaulted_GetRef();
	Effect.RawEnchantmentId = 700;
	Effect.Name = TEXT("Test effect");
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells), MoveTemp(Effects));
	Magic->SetMagicDomain(Domain);
	Magic->SetMagicOpen(true);
	// Both tabs have built their rows and state blocks; each state block offers its action once.
	Magic->SetActiveTabForVerification(1);
	Magic->SetActiveTabForVerification(0);
	const auto Report = [this, Magic](const TCHAR* When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Magic, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Magic %s: %s"), When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: Magic has no conformance finding"), When), Findings.Num(), 0);
	};
	Report(TEXT("populated"));

	// The walk reached the controls of every kind the window holds.
	TArray<FString> Walked;
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Magic->WidgetTree,
		[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	for (const TCHAR* Expected : {TEXT("MagicSearch"), TEXT("MagicSchool1"), TEXT("MagicLevel8"),
		TEXT("MagicSpellHeader"), TEXT("MagicSpellRow0"), TEXT("MagicSpellRow2"), TEXT("MagicEffectRow0"),
		TEXT("MagicEffectFilter/Tab2"), TEXT("MagicPrevious"), TEXT("WindowClose"), TEXT("Tab1")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	TestTrue(TEXT("the retired Magic subclasses are gone"), !Walked.ContainsByPredicate([](const FString& Name)
	{
		return Name.StartsWith(TEXT("AcMagicRowButton")) || Name.StartsWith(TEXT("AcMagicFilterCheck"));
	}));

	// A search that matches nothing offers the state block's action, which conforms too.
	Magic->SetFilter(true, 1, false);
	Magic->SetFilter(true, 2, false);
	Magic->SetFilter(true, 3, false);
	Walked.Reset();
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Magic->WidgetTree,
		[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	TestTrue(TEXT("the walk reaches the state block's action"), Walked.Contains(TEXT("MagicSpellState/Action")));
	Report(TEXT("no match"));

	FAcUiModelTestAccess::SetMagicUnavailable(*Domain->GetModel(), TEXT("Your spellbook has not arrived yet."));
	Report(TEXT("unavailable"));
	return true;
}

// The Journal is on the kit (ADR 0046 P3-07): its conformance is asserted, with no finding at all,
// on each tab of a populated journal, with a question pending, with the page search matching
// nothing, and with the contracts unavailable. The walk reaches every composite's own controls.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceJournalTest,
	"Mattekar.UI.Kit.Conformance.Journal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceJournalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	if (!TestNotNull(TEXT("the journal window is created"), Journal))
	{
		return false;
	}
	ON_SCOPE_EXIT { Journal->RemoveFromParent(); };
	WindowManager->Present(Journal);
	UAcJournalDomain* Domain = FAcUiModelTestAccess::MakeJournalDomain();
	TArray<FAcContractValue> Contracts;
	FAcContractValue& Contract = Contracts.AddDefaulted_GetRef();
	Contract.ContractId = 101;
	Contract.Name = TEXT("Test contract");
	Contract.Status = TEXT("In progress");
	Contract.Stage = EAcContractStage::InProgress;
	FAcUiModelTestAccess::SetJournalContracts(*Domain->GetModel(), MoveTemp(Contracts));
	FAcJournalPageValue Page;
	Page.PageNumber = 1;
	Page.Title = TEXT("Drudge hideout");
	FAcUiModelTestAccess::SetJournalPages(*Domain->GetModel(), {Page}, 1, true);
	Journal->SetJournalDomain(Domain);
	Journal->SetJournalOpen(true);
	const auto Report = [this, Journal](const TCHAR* When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Journal, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Journal %s: %s"), When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: Journal has no conformance finding"), When), Findings.Num(), 0);
	};
	// Every tab has built its rows; the Contracts tab asks its question.
	Journal->SetActiveTabForVerification(2);
	Journal->SetActiveTabForVerification(1);
	Journal->SetActiveTabForVerification(0);
	Journal->ActivateContract(101);
	if (UAcUiButton* Abandon = Cast<UAcUiButton>(Journal->WidgetTree->FindWidget(TEXT("JournalAbandon"))))
	{
		Abandon->OnClicked.Broadcast();
	}
	Report(TEXT("populated, asking"));

	TArray<FString> Walked;
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Journal->WidgetTree,
		[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	for (const TCHAR* Expected : {TEXT("JournalContractRow0"), TEXT("JournalAbandonPrompt/Confirm"),
		TEXT("JournalLabel"), TEXT("JournalTitle"), TEXT("JournalNotes"), TEXT("JournalTimerDays/Decrease"),
		TEXT("JournalTimerDays/Value"), TEXT("JournalTimerMinutes/Increase"), TEXT("JournalSearch"),
		TEXT("JournalPageRow0"), TEXT("JournalDeletePage"), TEXT("WindowClose"), TEXT("Tab2")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}

	// A page search that matches nothing offers the state block's action, which conforms too.
	Journal->SetActiveTabForVerification(2);
	if (UAcUiTextField* Search = Cast<UAcUiTextField>(Journal->WidgetTree->FindWidget(TEXT("JournalSearch"))))
	{
		Search->SetText(FText::FromString(TEXT("olthoi")));
		Search->OnTextChanged.Broadcast(Search->GetText());
	}
	Walked.Reset();
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Journal->WidgetTree,
		[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	TestTrue(TEXT("the walk reaches the state block's action"), Walked.Contains(TEXT("JournalPageState/Action")));
	Report(TEXT("no match"));

	FAcUiModelTestAccess::SetJournalUnavailable(*Domain->GetModel(), TEXT("Journal is disconnected."));
	Journal->SetActiveTabForVerification(0);
	Report(TEXT("unavailable"));
	return true;
}

// Social (ADR 0046 P3-10) conforms before any snapshot and with every list filled (a fellow's row
// over its meters, the vassals under their header, friends, squelches), on each of its tabs. The walk
// reaches the frame's tabs and the pooled rows by slot.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceSocialTest,
	"Mattekar.UI.Kit.Conformance.Social",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceSocialTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestNotNull(TEXT("the social window is created"), Social))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	WindowManager->Present(Social);
	Social->SetSocialOpen(true);
	const auto Report = [this, Social](const TCHAR* When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Social, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Social %s: %s"), When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: Social has no conformance finding"), When), Findings.Num(), 0);
	};
	Report(TEXT("before any snapshot"));

	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	UAcSocialModel& Model = *Domain->GetModel();
	constexpr uint32 Player = 0x50000001u;
	FAcFellowshipMemberValue Fellow;
	Fellow.ObjectId = Player;
	Fellow.Name = TEXT("Test Player");
	Fellow.MaxHealth = Fellow.CurrentHealth = 100;
	FAcUiModelTestAccess::SetSocialFellowship(Model, Player, Player, TEXT("Test Company"), {Fellow});
	FAcAllegianceMemberValue Patron;
	Patron.ObjectId = 0x50000402;
	Patron.Name = TEXT("Test Patron");
	FAcAllegianceMemberValue Vassal;
	Vassal.ObjectId = 0x50000410;
	Vassal.Name = TEXT("Test Vassal");
	FAcUiModelTestAccess::SetSocialAllegiance(Model, Player, TEXT("Test Order"), Patron, Patron, {Vassal});
	FAcFriendValue Friend;
	Friend.ObjectId = 0x50000501;
	Friend.Name = TEXT("Test Friend");
	FAcUiModelTestAccess::SetSocialFriends(Model, Player, {Friend});
	FAcSquelchValue Squelched;
	Squelched.Name = TEXT("Test Spammer");
	FAcUiModelTestAccess::SetSocialSquelches(Model, Player, {Squelched});
	Social->SetSocialDomain(Domain);
	for (int32 Tab = 3; Tab >= 0; --Tab)
	{
		Social->SetActiveTabForVerification(Tab);
		Report(*FString::Printf(TEXT("populated, tab %d"), Tab));
	}

	TArray<FString> Walked;
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Social->WidgetTree,
		[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	for (const TCHAR* Expected : {TEXT("SocialFellowRow0"), TEXT("SocialVassalRow0"), TEXT("SocialFriendRow0"),
		TEXT("SocialSquelchRow0"), TEXT("SocialDisband"), TEXT("SocialShareXp"), TEXT("SocialFriendName"),
		TEXT("WindowClose"), TEXT("Tab3")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// The character sheet (ADR 0046 P3-21, P3-22) conforms before any snapshot, on each tab populated,
// on the Property tab with a house and its abandonment question pending, and with the training
// question pending, with nothing allowed. The walk reaches the frame's controls, the kit search, a
// pooled row and a section's header, the footer's actions, the Property controls and both prompts'
// buttons (a missed composite or pool would conform vacuously).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceCharacterSheetTest,
	"Mattekar.UI.Kit.Conformance.CharacterSheet",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceCharacterSheetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcTitleModel* Titles = NewObject<UAcTitleModel>(GetTransientPackage());
	UAcHousingModel* Housing = NewObject<UAcHousingModel>(GetTransientPackage());
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	TSet<FString> Walked;
	const auto Report = [this, Sheet, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Sheet, Findings);
		int32 Reported = 0;
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: CharacterSheet %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
			++Reported;
		}
		TestEqual(FString::Printf(TEXT("%s: the character sheet has no conformance finding"), *When), Reported, 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Sheet->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Report(TEXT("before any snapshot"));

	FillCharacter(*Domain->GetModel());
	FAcCharacterSheetWidgetTestAccess::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	FillTitles(*Titles);
	FillHouse(*Housing);
	for (int32 Tab = static_cast<int32>(EAcCharacterSheetTab::Property); Tab >= 0; --Tab)
	{
		Sheet->SelectTab(static_cast<EAcCharacterSheetTab>(Tab));
		Report(FString::Printf(TEXT("populated, tab %d"), Tab));
	}
	Sheet->SelectTab(EAcCharacterSheetTab::Property);
	// A guest row selected (review 12, H4): the selection plate, and the actions on that guest.
	if (UAcUiListRow* GuestRow = Cast<UAcUiListRow>(Sheet->WidgetTree->FindWidget(TEXT("CharacterGuestRow1"))))
	{
		GuestRow->OnPayloadClicked().Broadcast(*GuestRow, GuestRow->GetPayload());
		TestTrue(TEXT("the guest row is selected"), GuestRow->IsSelected());
	}
	Report(TEXT("a guest selected"));
	if (UButton* Abandon = Cast<UButton>(Sheet->WidgetTree->FindWidget(TEXT("CharacterAbandon"))))
	{
		Abandon->OnClicked.Broadcast();
	}
	TestTrue(TEXT("the abandonment prompt is pending"), FAcCharacterSheetWidgetTestAccess::IsAbandonPending(*Sheet));
	Report(TEXT("abandonment pending"));

	Sheet->SelectTab(EAcCharacterSheetTab::Skills);
	FAcCharacterSheetWidgetTestAccess::PlantTrainProposal(*Domain, *Sheet, 34);
	TestTrue(TEXT("the training prompt is pending"), FAcCharacterSheetWidgetTestAccess::IsTrainPromptShown(*Sheet));
	Report(TEXT("training pending"));

	for (const TCHAR* Expected : {TEXT("WindowClose"), TEXT("Tab4"), TEXT("CharacterSearch"), TEXT("CharacterSkillRow14"),
		TEXT("CharacterSectionAugmentationsNotAcquired/Header"), TEXT("CharacterRaise1"), TEXT("CharacterSetTitle"),
		TEXT("CharacterHouseRecall"), TEXT("CharacterGuestName"), TEXT("CharacterGuestRow1"),
		TEXT("CharacterGuestStorage"), TEXT("CharacterAbandonPrompt/Confirm"),
		TEXT("CharacterTrainPrompt/Confirm")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
