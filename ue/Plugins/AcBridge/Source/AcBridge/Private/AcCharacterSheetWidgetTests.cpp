#include "AcCharacterSheet.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterOperationCopy.h"
#include "AcCharacterSheetInternal.h"
#include "AcCharacterSheetTestAccess.h"
#include "AcNotificationsDomain.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcTooltipWidget.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/PanelWidget.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P3-21/P3-22: the character sheet on the kit. Its five tabs over a character, title and
// housing model filled through the test access (as bridge snapshots fill them): the sections
// (UAcUiSection), pooled rows (UAcUiListRow) and states (UAcUiStateBlock) each tab shows, in order;
// the section defaults and their saved state; the skill and title searches; selection across a
// rebuild; the footer's lines and actions per selection; the rows' rich tooltips; the Property
// tab's kit controls and the handlers they run; the abandonment and training questions (kit
// confirmations); the words the window shows; and the window's size, minimum and tab strip. The sheet is presented on a game
// viewport overlay the test owns (FHudLayoutTestViewport) and keeps its preferences in a user-config
// section of the test's own, removed on exit and never flushed to disk.

namespace AcCharacterSheetWidgetTests
{
	using Access = FAcCharacterSheetWidgetTestAccess;

	FString TextsUnder(const UWidget* Widget)
	{
		TArray<FString> Texts;
		TArray<const UWidget*> Pending = { Widget };
		while (Pending.Num() > 0)
		{
			const UWidget* Next = Pending[0];
			Pending.RemoveAt(0);
			if (const UTextBlock* Block = Cast<UTextBlock>(Next))
			{
				Texts.Add(Block->GetText().ToString());
			}
			else if (const UPanelWidget* Panel = Cast<UPanelWidget>(Next))
			{
				for (int32 Index = Panel->GetChildrenCount() - 1; Index >= 0; --Index)
				{
					Pending.Insert(Panel->GetChildAt(Index), 0);
				}
			}
		}
		return FString::Join(Texts, TEXT(" / "));
	}

	/** The function names a dynamic delegate calls, without the objects (their names vary by run). */
	template <typename DelegateType>
	FString Handlers(const DelegateType& Delegate)
	{
		FString Bound = Delegate.template ToString<UObject>();
		Bound.RemoveFromStart(TEXT("["));
		Bound.RemoveFromEnd(TEXT("]"));
		TArray<FString> Entries;
		Bound.ParseIntoArray(Entries, TEXT(", "));
		for (FString& Entry : Entries)
		{
			int32 Dot = INDEX_NONE;
			if (Entry.FindLastChar(TEXT('.'), Dot))
			{
				Entry.RightChopInline(Dot + 1);
			}
		}
		return FString::Join(Entries, TEXT(","));
	}

	/**
	 * What the content shows, in order. Outline has one token per section ("S:<key>(<count>)+" when
	 * expanded, "-" when collapsed), row ("R<kind>:<id>"), button ("B:<label>") and text field
	 * ("F:<placeholder>"), and "P:" for a prompt that holds the keyboard; Log has every widget with
	 * its texts, tones, state and handlers.
	 */
	void Describe(const UWidget* Widget, int32 Depth, TArray<FString>& Outline, TArray<FString>& Log)
	{
		if (Widget == nullptr)
		{
			return;
		}
		const FString Indent = FString::ChrN(Depth * 2, TEXT(' '));
		const FString Shown = Widget->IsVisible() ? TEXT("") : TEXT(" (hidden)");
		const FString Enabled = Widget->GetIsEnabled() ? TEXT("") : TEXT(" (disabled)");
		if (const UAcUiSection* Section = Cast<UAcUiSection>(Widget))
		{
			Outline.Add(FString::Printf(TEXT("S:%s(%d)%s"), *Section->GetPayload().Key.ToString(), Section->GetCount(),
				Section->IsExpanded() ? TEXT("+") : TEXT("-")));
			Log.Add(Indent + FString::Printf(TEXT("section %s: %s (%d) %s"), *Section->GetPayload().Key.ToString(),
				*Section->GetTitle().ToString(), Section->GetCount(),
				Section->IsExpanded() ? TEXT("expanded") : TEXT("collapsed")));
			// A collapsed section's kept rows are not shown (#2418).
			if (Section->IsExpanded())
			{
				Describe(Section->GetContent(), Depth + 1, Outline, Log);
			}
			return;
		}
		if (const UAcUiListRow* Row = Cast<UAcUiListRow>(Widget))
		{
			if (!Row->IsVisible())
			{
				// A row the search hides stays in its place (#2418): not shown.
				return;
			}
			const FAcUiPayload Payload = Row->GetPayload();
			Outline.Add(FString::Printf(TEXT("R%d:%lld"), Payload.Aux, Payload.Id));
			Log.Add(Indent + FString::Printf(TEXT("%s %s %lld: %s / %s / %s [%d]%s%s"), *Row->GetName(),
				*Payload.Key.ToString(), Payload.Id, *Row->GetCellText(0).ToString(), *Row->GetCellText(1).ToString(),
				*Row->GetCellText(2).ToString(), static_cast<int32>(Row->GetCellTone(2)),
				Row->IsSelected() ? TEXT(" (selected)") : TEXT(""), Row->IsUnavailable() ? TEXT(" (unavailable)") : TEXT("")));
			return;
		}
		if (const UButton* Button = Cast<UButton>(Widget))
		{
			const UAcUiButton* Kit = Cast<UAcUiButton>(Button);
			const FString Label = Kit != nullptr ? Kit->GetLabel().ToString() : TextsUnder(Button);
			Outline.Add(TEXT("B:") + Label);
			Log.Add(Indent + Button->GetName() + TEXT(": ") + Label + Shown + Enabled + TEXT(" -> ") +
				Handlers(Button->OnClicked));
			return;
		}
		if (const UEditableTextBox* Field = Cast<UEditableTextBox>(Widget))
		{
			const UAcUiTextField* KitField = Cast<UAcUiTextField>(Field);
			const FString Hint = KitField != nullptr ? KitField->GetPlaceholder().ToString() : Field->GetHintText().ToString();
			Outline.Add(TEXT("F:") + Hint);
			Log.Add(Indent + Field->GetName() + TEXT(": ") + Hint + TEXT(" = '") +
				Field->GetText().ToString() + TEXT("' -> ") + Handlers(Field->OnTextChanged));
			return;
		}
		if (const UTextBlock* Block = Cast<UTextBlock>(Widget))
		{
			if (Block->GetName().StartsWith(TEXT("CharacterSkillHeading")) && Block->IsVisible())
			{
				// Skills' plain headings (they never collapse).
				Outline.Add(TEXT("H:") + Block->GetText().ToString());
			}
			Log.Add(Indent + TEXT("text: ") + Block->GetText().ToString() + Shown);
			return;
		}
		if (const UProgressBar* Bar = Cast<UProgressBar>(Widget))
		{
			Log.Add(Indent + FString::Printf(TEXT("progress: %.3f"), Bar->GetPercent()));
			return;
		}
		if (const UAcUiStateBlock* State = Cast<UAcUiStateBlock>(Widget))
		{
			Outline.Add(TEXT("X:") + State->GetTitle().ToString() +
				(State->GetActionLabel().IsEmpty() ? FString() : TEXT(" [") + State->GetActionLabel().ToString() + TEXT("]")));
			Log.Add(Indent + TEXT("state: ") + State->GetTitle().ToString() + TEXT(" / ") + State->GetDetail().ToString());
			return;
		}
		if (const UAcUiConfirmation* Prompt = Cast<UAcUiConfirmation>(Widget); Prompt != nullptr && Prompt->IsPending())
		{
			Outline.Add(TEXT("P:") + Prompt->GetQuestion().ToString());
			Log.Add(Indent + Prompt->GetName() + TEXT(" asks: ") + Prompt->GetQuestion().ToString());
			return;
		}
		Log.Add(Indent + Widget->GetClass()->GetName() + Shown + Enabled);
		if (const UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
		{
			for (int32 Index = 0; Index < Panel->GetChildrenCount(); ++Index)
			{
				Describe(Panel->GetChildAt(Index), Depth + 1, Outline, Log);
			}
		}
	}

	/** The content's outline, joined; the full description goes to the test log under Label. */
	FString Outline(FAutomationTestBase& Test, const UAcCharacterSheetWidget& Sheet, const TCHAR* Label)
	{
		TArray<FString> Tokens;
		TArray<FString> Log;
		UVerticalBox* Content = Access::Content(Sheet);
		for (int32 Index = 0; Content != nullptr && Index < Content->GetChildrenCount(); ++Index)
		{
			Describe(Content->GetChildAt(Index), 0, Tokens, Log);
		}
		Test.AddInfo(FString::Printf(TEXT("character sheet %s:\n%s"), Label, *FString::Join(Log, TEXT("\n"))));
		return FString::Join(Tokens, TEXT(" ; "));
	}

	template <typename WidgetType>
	WidgetType* Find(const UAcCharacterSheetWidget& Sheet, const TCHAR* Name)
	{
		return Cast<WidgetType>(Sheet.WidgetTree->FindWidget(FName(Name)));
	}

	/** A control by the name tooling uses (a section's header is CharacterSectionAugmentationsNotAcquired/Header). */
	UAcUiButton* Control(const UAcCharacterSheetWidget& Sheet, const TCHAR* Name)
	{
		return Cast<UAcUiButton>(AcUiKitChrome::Resolve(*Sheet.WidgetTree, Sheet.GetWindowFrame(), Name));
	}

	bool IsShown(const UAcCharacterSheetWidget& Sheet, const TCHAR* Name)
	{
		const UWidget* Widget = Sheet.WidgetTree->FindWidget(FName(Name));
		return Widget != nullptr && Widget->GetVisibility() != ESlateVisibility::Collapsed &&
			Widget->GetVisibility() != ESlateVisibility::Hidden;
	}

	/** Click the frame's tab for Tab (an EAcCharacterSheetTab value), as the player does. */
	void ClickTab(const UAcCharacterSheetWidget& Sheet, int32 Tab)
	{
		if (UAcUiWindowFrame* Frame = Sheet.GetWindowFrame())
		{
			Frame->GetTabStrip()->SelectTab(AcCharacterSheetPrivate::TabStripIndex(static_cast<EAcCharacterSheetTab>(Tab)));
		}
	}

	void Paint(const FHudLayoutTestViewport& Viewport, const FIntPoint& Size = FIntPoint(1920, 1080))
	{
		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, Size);
		}
	}

	/** The text runs the painted sheet shows now (the text check's walk). */
	TArray<FAcUiTextRun> ShownText(const UAcCharacterSheetWidget& Sheet)
	{
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Sheet.GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		return Runs;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetBuildsAllTabsTest,
	"Mattekar.UI.CharacterSheet.BuildsAllTabs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetBuildsAllTabsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetWidgetTests;
	using namespace AcCharacterSheetTestData;

	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcTitleModel* Titles = NewObject<UAcTitleModel>(GetTransientPackage());
	UAcHousingModel* Housing = NewObject<UAcHousingModel>(GetTransientPackage());
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);

	// The frame: its title, five tabs in order (each opening its tab), and its close control. Retail's Character
	// Information page is the Attributes tab's header, so there is no Summary tab.
	UAcUiWindowFrame* Frame = Sheet->GetWindowFrame();
	if (!TestNotNull(TEXT("the sheet adopts its kit window frame"), Frame))
	{
		return false;
	}
	TestEqual(TEXT("the title"), Frame->GetTitle().ToString(), FString(TEXT("Character")));
	TestEqual(TEXT("five tabs"), Frame->GetTabStrip()->GetTabCount(), 5);
	TArray<FString> TabLabels;
	for (const FText& Label : Frame->GetTabStrip()->GetLabels())
	{
		TabLabels.Add(Label.ToString());
	}
	TestEqual(TEXT("the tab labels, in sentence case"), FString::Join(TabLabels, TEXT(",")),
		FString(TEXT("Attributes,Skills,Augmentations,Titles,Property")));
	TestNotNull(TEXT("the close control"), Frame->GetCloseButton());
	TestEqual(TEXT("it opens on Attributes"), static_cast<int32>(Sheet->GetActiveTab()),
		static_cast<int32>(EAcCharacterSheetTab::Attributes));

	// Before a snapshot: the loading state, and the frame's status line says why.
	TestEqual(TEXT("waiting: the status line"), Frame->GetStatus().ToString(), FString(TEXT("Waiting for the game")));
	TestTrue(TEXT("waiting: in the warning tone"), Frame->GetStatusTone() == EAcUiTone::Warning);
	TestEqual(TEXT("waiting: the loading state"), Outline(*this, *Sheet, TEXT("waiting")),
		FString(TEXT("X:Loading your character")));
	TestTrue(TEXT("waiting: a Loading state"), Access::State(*Sheet) != nullptr &&
		Access::State(*Sheet)->GetKind() == EAcUiStateKind::Loading);

	FillCharacter(*Domain->GetModel());
	Access::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	// The header and footer say the level, experience and credits; the status line says nothing more.
	TestTrue(TEXT("the status line is clear"), Frame->GetStatus().IsEmpty() && Frame->GetStatusTooltip().IsEmpty());

	// The header, as retail's: who the character is, the experience and the level, large.
	FAcCharacterSheetIdentity Identity;
	Identity.Name = TEXT("Tolan");
	Identity.Description = FText::FromString(TEXT("Male Sho Adventurer"));
	Identity.PlayerKillerStatus = FText::FromString(TEXT("Non-Player Killer"));
	Access::SetIdentity(*Sheet, Identity);
	TestEqual(TEXT("attributes: the header"), Access::HeaderText(*Sheet),
		FString(TEXT("Tolan | Male Sho Adventurer | Non-Player Killer | Total experience: 600 | XP for next level: 100 | ")
			TEXT("Character level: 10")));
	TestTrue(TEXT("attributes: halfway through level 10"), FMath::IsNearlyEqual(Access::HeaderProgress(*Sheet), 0.5f));
	Access::SetIdentity(*Sheet, FAcCharacterSheetIdentity());
	TestEqual(TEXT("attributes: an unknown identity takes no lines"), Access::HeaderText(*Sheet),
		FString(TEXT("Total experience: 600 | XP for next level: 100 | Character level: 10")));
	{
		// Without the level table (a missing catalogue) it never claims the highest level.
		const TArray<FAcCharacterSkillValue> Kept = Domain->GetModel()->GetSkills();
		FAcUiModelTestAccess::SetCharacter(*Domain->GetModel(), 10, 600, 250, 6, Domain->GetModel()->GetPrimaries(),
			Domain->GetModel()->GetVitals(), Kept, Domain->GetModel()->GetAugmentations(), {});
		TestTrue(TEXT("attributes: no level table, the next level isn't known"),
			Access::HeaderText(*Sheet).Contains(TEXT("XP for next level: Unknown")));
		FillCharacter(*Domain->GetModel());
	}

	// One list in retail's order, the attributes then the vitals: nothing to collapse.
	TestEqual(TEXT("attributes: one list, no sections"), Outline(*this, *Sheet, TEXT("attributes")),
		FString(TEXT("R1:1 ; R1:2 ; R1:3 ; R2:1 ; R2:3 ; R2:5")));
	// A row is retail's icon, name and value; the base and buffs are in its tooltip.
	const UAcUiListRow* Strength = Find<UAcUiListRow>(*Sheet, TEXT("CharacterPrimaryRow1"));
	TestTrue(TEXT("a buffed primary: its name, and its effective value in the positive tone"),
		Strength != nullptr && Strength->GetColumns().Num() == 3 &&
		Strength->GetColumns()[0].Kind == EAcUiCellKind::Icon && Strength->GetCellText(1).ToString() == TEXT("Strength") &&
		Strength->GetCellText(2).ToString() == TEXT("110") && Strength->GetCellTone(2) == EAcUiTone::Positive);
	const UAcUiListRow* Quickness = Find<UAcUiListRow>(*Sheet, TEXT("CharacterPrimaryRow3"));
	TestTrue(TEXT("a debuffed one in the negative tone"), Quickness != nullptr &&
		Quickness->GetCellText(2).ToString() == TEXT("70") && Quickness->GetCellTone(2) == EAcUiTone::Negative);
	const UAcUiListRow* Health = Find<UAcUiListRow>(*Sheet, TEXT("CharacterVitalRow1"));
	TestTrue(TEXT("a vital reads what it has of its maximum"), Health != nullptr &&
		Health->GetCellText(2).ToString() == TEXT("80 / 100"));
	TestTrue(TEXT("the footer shows with nothing selected"), IsShown(*Sheet, TEXT("CharacterSheetFooter")));
	TestEqual(TEXT("and says what to do, with the credits and experience to spend"), Access::StatFooter(*Sheet),
		FString(TEXT("Select an attribute to improve | Skill credits available: 6 | Unassigned experience: 250")));
	TestTrue(TEXT("SelectFirstVisibleRow selects Strength"), Sheet->SelectFirstVisibleRow());
	TestEqual(TEXT("the first row is selected"), Sheet->GetSelectedRowId(), 1);
	TestTrue(TEXT("its row shows the selection"), Strength != nullptr && Strength->IsSelected());
	TestEqual(TEXT("retail's footer: the selection, what raising it costs, and what there is to spend"),
		Access::StatFooter(*Sheet),
		FString(TEXT("Strength: 110 (+10) | Experience to raise: 120 | Unassigned experience: 250")));
	{
		// A vital reads what it has of its maximum, then retail's parts: what vitae takes (5%: 100 to 95), then what
		// enchantments take from there (95 to 94).
		TArray<FAcCharacterStatValue> Vitals = Domain->GetModel()->GetVitals();
		for (FAcCharacterStatValue& Vital : Vitals)
		{
			if (Vital.Id == 1)
			{
				Vital.EffectiveValue = 94;
			}
		}
		FAcUiModelTestAccess::SetCharacter(*Domain->GetModel(), 10, 600, 250, 6, Domain->GetModel()->GetPrimaries(),
			MoveTemp(Vitals), Domain->GetModel()->GetSkills(), Domain->GetModel()->GetAugmentations(),
			Domain->GetModel()->GetLevelThresholds(), FAcCharacterVitae::FromBridge(true, 0.95f, 0, 0));
		Sheet->SelectRow(EAcCharacterSheetRowKind::Vital, 1);
		TestTrue(FString::Printf(TEXT("a vital's heading: current of maximum, vitae, then enchantments (%s)"),
			*Access::StatFooter(*Sheet)), Access::StatFooter(*Sheet).StartsWith(TEXT("Health: 80/94 (-5) (-1) | ")));
		Sheet->SelectRow(EAcCharacterSheetRowKind::Primary, 1);
		TestTrue(TEXT("an attribute takes no vitae, as retail's"),
			Access::StatFooter(*Sheet).StartsWith(TEXT("Strength: 110 (+10) | ")));
		FillCharacter(*Domain->GetModel());
		Sheet->SelectRow(EAcCharacterSheetRowKind::Primary, 1);
	}
	TestTrue(TEXT("with +1"), IsShown(*Sheet, TEXT("CharacterRaise1")));
	TestTrue(TEXT("and +10"), IsShown(*Sheet, TEXT("CharacterRaise10")));
	TestFalse(TEXT("but not Train"), IsShown(*Sheet, TEXT("CharacterTrain")));
	TestFalse(TEXT("nor Set display title"), IsShown(*Sheet, TEXT("CharacterSetTitle")));

	ClickTab(*Sheet, 2);
	TestEqual(TEXT("Skills keeps its own selection (none yet)"), Sheet->GetSelectedRowId(), 0);
	TestTrue(TEXT("the header shows over Skills too, as retail's"), IsShown(*Sheet, TEXT("CharacterSheetHeader")));
	TestEqual(TEXT("the Skills footer says what to do"), Access::StatFooter(*Sheet),
		FString(TEXT("Select a skill to improve | Skill credits available: 6 | Unassigned experience: 250")));
	TestTrue(TEXT("the skills tab shows the search"), Access::Search(*Sheet)->IsVisible());
	TestEqual(TEXT("skills: retail's four headings over one list, nothing collapsed"),
		Outline(*this, *Sheet, TEXT("skills")),
		FString(TEXT("H:Specialized ; R3:6 ; H:Trained ; R3:14 ; R3:16 ; H:Usable untrained ; R3:34 ; R3:38 ; ")
			TEXT("H:Unusable untrained ; R3:1")));
	TestNull(TEXT("skills: no collapsible sections"), Find<UAcUiSection>(*Sheet, TEXT("CharacterSectionSkillsTrained")));
	Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 14);
	TestFalse(TEXT("a trained skill has no Train"), IsShown(*Sheet, TEXT("CharacterTrain")));
	const UAcUiListRow* ArcaneLore = Find<UAcUiListRow>(*Sheet, TEXT("CharacterSkillRow14"));
	TestTrue(TEXT("a skill's row is its icon, name and value (the heading names its class)"), ArcaneLore != nullptr &&
		ArcaneLore->GetColumns().Num() == 3 && ArcaneLore->GetCellText(1).ToString() == TEXT("Arcane Lore") &&
		ArcaneLore->GetCellText(2).ToString() == TEXT("150"));
	Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 34);
	TestEqual(TEXT("an untrained skill's footer: what training costs and the credits to spend"),
		Access::StatFooter(*Sheet),
		FString(TEXT("Alchemy: 40 | Skill credits to train: 4 | Skill credits available: 6")));
	TestTrue(TEXT("an untrained one shows Train"), IsShown(*Sheet, TEXT("CharacterTrain")));
	const UAcUiListRow* Axe = Find<UAcUiListRow>(*Sheet, TEXT("CharacterSkillRow1"));
	TestTrue(TEXT("an unusable untrained skill's row is unavailable"), Axe != nullptr && Axe->IsUnavailable());
	Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 1);
	TestFalse(TEXT("an unusable skill offers no Train"), IsShown(*Sheet, TEXT("CharacterTrain")));
	TestTrue(TEXT("and keeps +1 and +10"), IsShown(*Sheet, TEXT("CharacterSheetFooterRaise")));
	TestNull(TEXT("a retired skill (not in the client's skill table) has no row"),
		Find<UAcUiListRow>(*Sheet, TEXT("CharacterSkillRow2")));
	{
		// Every heading shows, as retail's, even one with no skills under it.
		const TArray<FAcCharacterSkillValue> Kept = Domain->GetModel()->GetSkills();
		TArray<FAcCharacterSkillValue> NoSpecialized = Kept;
		NoSpecialized.RemoveAll([](const FAcCharacterSkillValue& Skill)
		{
			return Skill.AdvancementClass == EAcCharacterAdvancementClass::Specialized;
		});
		FAcUiModelTestAccess::SetCharacter(*Domain->GetModel(), 10, 600, 250, 6, Domain->GetModel()->GetPrimaries(),
			Domain->GetModel()->GetVitals(), MoveTemp(NoSpecialized), Domain->GetModel()->GetAugmentations(),
			Domain->GetModel()->GetLevelThresholds());
		TestTrue(TEXT("skills: an empty heading still shows"),
			Outline(*this, *Sheet, TEXT("skills, none specialized")).StartsWith(TEXT("H:Specialized ; H:Trained ; ")));
		FillCharacter(*Domain->GetModel());
	}
	Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 14);

	ClickTab(*Sheet, 3);
	TestFalse(TEXT("the augmentations tab hides the search"), Access::Search(*Sheet)->IsVisible());
	TestEqual(TEXT("augmentations: acquired by category, then not acquired (collapsed)"),
		Outline(*this, *Sheet, TEXT("augmentations")),
		FString(TEXT("S:Augmentations.Acquired.Attributes(1)+ ; R4:10 ; S:Augmentations.Acquired.Skills(2)+ ; ")
			TEXT("R4:20 ; R4:21 ; S:Augmentations.NotAcquired(2)-")));
	const UAcUiSection* Category = Find<UAcUiSection>(*Sheet, TEXT("CharacterSectionAugmentationsAcquiredSkills"));
	TestTrue(TEXT("a category keeps the catalogue's own name"), Category != nullptr &&
		Category->GetTitle().ToString() == TEXT("Skills"));
	Sheet->ToggleSection(FName(TEXT("Augmentations.NotAcquired")));
	TestEqual(TEXT("augmentations: not acquired expanded"), Outline(*this, *Sheet, TEXT("augmentations, expanded")),
		FString(TEXT("S:Augmentations.Acquired.Attributes(1)+ ; R4:10 ; S:Augmentations.Acquired.Skills(2)+ ; ")
			TEXT("R4:20 ; R4:21 ; S:Augmentations.NotAcquired(2)+ ; R4:31 ; R4:30")));
	Sheet->ToggleSection(FName(TEXT("Augmentations.NotAcquired")));

	const UAcUiListRow* Steel = Find<UAcUiListRow>(*Sheet, TEXT("CharacterAugmentationRow21"));
	TestTrue(TEXT("an augmentation: its category and its rank of the maximum"), Steel != nullptr &&
		Steel->GetCellText(1).ToString() == TEXT("Skills") && Steel->GetCellText(2).ToString() == TEXT("1 of 1"));

	// Titles: loading without a snapshot, then the earned titles.
	ClickTab(*Sheet, 4);
	TestEqual(TEXT("titles: loading"), Outline(*this, *Sheet, TEXT("titles, loading")),
		FString(TEXT("X:Loading your titles")));
	FillTitles(*Titles);
	TestEqual(TEXT("titles: the earned titles"), Outline(*this, *Sheet, TEXT("titles")),
		FString(TEXT("R8:1 ; R8:7 ; R8:12")));
	const UAcUiListRow* Current = Find<UAcUiListRow>(*Sheet, TEXT("CharacterTitleRow12"));
	TestTrue(TEXT("the displayed title reads Current, in the positive tone"), Current != nullptr &&
		Current->GetCellText(2).ToString() == TEXT("Current") && Current->GetCellTone(2) == EAcUiTone::Positive);
	Sheet->SelectRow(EAcCharacterSheetRowKind::Title, 7);
	TestTrue(TEXT("a title selection shows Set as title"), IsShown(*Sheet, TEXT("CharacterSetTitle")));
	const FString TitleTexts = TextsUnder(Access::Content(*Sheet));
	TestTrue(TEXT("titles: the current title, then the earned ones counted"),
		TitleTexts.StartsWith(TEXT("Current title / Master Alchemist / Earned titles (3)")));
	TestFalse(TEXT("and not +1 or +10"), IsShown(*Sheet, TEXT("CharacterSheetFooterActions")));

	// Property: loading, no house, then a house with its kit controls.
	ClickTab(*Sheet, 5);
	TestEqual(TEXT("property: loading"), Outline(*this, *Sheet, TEXT("property, loading")),
		FString(TEXT("X:Loading your property")));
	FAcUiModelTestAccess::SetHousing(*Housing, false, 0, 0u, AC_HOUSING_HOOK_VISIBILITY_UNKNOWN, {}, {});
	TestEqual(TEXT("property: no house"), Outline(*this, *Sheet, TEXT("property, no house")),
		FString(TEXT("X:You don't own a property ; B:Recall to allegiance residence")));
	FillHouse(*Housing);
	const FString HouseControls = TEXT("B:Recall to property ; B:Recall to allegiance residence ; ")
		TEXT("B:Hide empty hooks ; B:Open to public ; B:Revoke allegiance access ; ")
		TEXT("B:Grant allegiance storage ; R0:0 ; R0:1342177283 ; R0:1342177282 ; B:Remove guest ; ")
		TEXT("B:Allow storage ; B:Boot guest ; F:Player name ; B:Add guest ; B:Boot player ; ")
		TEXT("B:Boot everyone ; B:Remove all guests ; B:Revoke all storage");
	TestEqual(TEXT("property: a house"), Outline(*this, *Sheet, TEXT("property, house")),
		HouseControls + TEXT(" ; B:Abandon property..."));
	const struct
	{
		const TCHAR* Name;
		const TCHAR* Handler;
	} PropertyActions[] = {
		{ TEXT("CharacterHouseRecall"), TEXT("HandleHouseRecallClicked") },
		{ TEXT("CharacterMansionRecall"), TEXT("HandleMansionRecallClicked") },
		{ TEXT("CharacterHookVisibility"), TEXT("HandleHookVisibilityClicked") },
		{ TEXT("CharacterOpenHouse"), TEXT("HandleOpenHouseClicked") },
		{ TEXT("CharacterAllegianceGuest"), TEXT("HandleAllegianceGuestClicked") },
		{ TEXT("CharacterAllegianceStorage"), TEXT("HandleAllegianceStorageClicked") },
		{ TEXT("CharacterGuestAdd"), TEXT("HandleGuestAddClicked") },
		{ TEXT("CharacterGuestRemove"), TEXT("HandleGuestRemoveClicked") },
		{ TEXT("CharacterGuestStorage"), TEXT("HandleGuestStorageClicked") },
		{ TEXT("CharacterGuestBoot"), TEXT("HandleGuestBootClicked") },
		{ TEXT("CharacterBootNamed"), TEXT("HandleNamedBootClicked") },
		{ TEXT("CharacterBootAll"), TEXT("HandleBootAllClicked") },
		{ TEXT("CharacterRemoveAllGuests"), TEXT("HandleRemoveAllGuestsClicked") },
		{ TEXT("CharacterRemoveAllStorage"), TEXT("HandleRemoveAllStorageClicked") },
		{ TEXT("CharacterAbandon"), TEXT("HandleAbandonBeginClicked") },
	};
	for (const auto& Action : PropertyActions)
	{
		const UAcUiButton* Button = Find<UAcUiButton>(*Sheet, Action.Name);
		TestTrue(FString::Printf(TEXT("property: %s is a kit button running %s"), Action.Name, Action.Handler),
			Button != nullptr && Button->OnClicked.Contains(Sheet, Action.Handler));
		TestFalse(FString::Printf(TEXT("property: %s is disabled without a bridge"), Action.Name),
			Button != nullptr && Button->GetIsEnabled());
	}
	const UAcUiTextField* GuestName = Find<UAcUiTextField>(*Sheet, TEXT("CharacterGuestName"));
	TestTrue(TEXT("property: the guest's name is a kit field that keeps its draft"), GuestName != nullptr &&
		GuestName->GetRole() == EAcUiTextFieldRole::Entry &&
		GuestName->OnTextChanged.Contains(Sheet, TEXT("HandleHousingGuestNameChanged")));
	const FString PropertyTexts = TextsUnder(Access::Content(*Sheet));
	TestTrue(TEXT("property: the house type, by name"), PropertyTexts.StartsWith(TEXT("Villa / Location / ")));
	TestTrue(TEXT("property: the guests, counted"), PropertyTexts.Contains(TEXT("Guests (2)")));
	const UAcUiListRow* Ander = Find<UAcUiListRow>(*Sheet, TEXT("CharacterGuestRow0"));
	const UAcUiListRow* Bree = Find<UAcUiListRow>(*Sheet, TEXT("CharacterGuestRow1"));
	TestTrue(TEXT("property: each guest a kit row, by name, with their access"), Ander != nullptr && Bree != nullptr &&
		Ander->GetCellText(0).ToString() == TEXT("Ander") && Ander->GetCellText(1).ToString() == TEXT("Guest") &&
		Bree->GetCellText(0).ToString() == TEXT("Bree") &&
		Bree->GetCellText(1).ToString() == TEXT("Guest and storage") && Bree->GetCellTone(1) == EAcUiTone::Positive);
	TestTrue(TEXT("property: a paid requirement"), PropertyTexts.Contains(TEXT("Pyreals / 500 of 500 (paid)")));
	TestTrue(TEXT("property: an unpaid one"), PropertyTexts.Contains(TEXT("Trade Notes / 1 of 2")));
	TestFalse(TEXT("property: no maintenance timestamp (retail derives its dates; the raw field is not one)"),
		PropertyTexts.Contains(TEXT("Maintenance timestamp")));

	// A rebuild keeps the same named controls (they are pooled, not built again).
	const UAcUiButton* Recall = Find<UAcUiButton>(*Sheet, TEXT("CharacterHouseRecall"));
	FAcUiModelTestAccess::SetHousingAccess(*Housing, true, true, false, {});
	TestTrue(TEXT("property: a rebuild keeps its controls"), Recall != nullptr &&
		Find<UAcUiButton>(*Sheet, TEXT("CharacterHouseRecall")) == Recall);
	TestTrue(TEXT("and relabels them"), Find<UAcUiButton>(*Sheet, TEXT("CharacterOpenHouse")) != nullptr &&
		Find<UAcUiButton>(*Sheet, TEXT("CharacterOpenHouse"))->GetLabel().ToString() == TEXT("Close to public"));

	// Abandonment asks first, in place, in a destructive role; Cancel reads Keep; Escape keeps it.
	Find<UAcUiButton>(*Sheet, TEXT("CharacterAbandon"))->OnClicked.Broadcast();
	TestTrue(TEXT("the abandonment prompt is pending"), Access::IsAbandonPending(*Sheet));
	TestTrue(TEXT("property: the question in the Abandon button's place"),
		Outline(*this, *Sheet, TEXT("property, abandon")).EndsWith(TEXT("P:Abandon your property? Everything on its ")
			TEXT("hooks and in its storage stays with it, and you lose access to it.")));
	UAcUiConfirmation* AbandonPrompt = Access::AbandonPrompt(*Sheet);
	TestTrue(TEXT("abandon: Abandon is destructive, Cancel reads Keep"), AbandonPrompt != nullptr &&
		AbandonPrompt->GetConfirmButton()->GetRole() == EAcUiButtonRole::Destructive &&
		AbandonPrompt->GetConfirmButton()->GetLabel().ToString() == TEXT("Abandon") &&
		AbandonPrompt->GetCancelButton()->GetLabel().ToString() == TEXT("Keep"));
	TestTrue(TEXT("abandon: tooling reaches Confirm by name"),
		Control(*Sheet, TEXT("CharacterAbandonPrompt/Confirm")) == AbandonPrompt->GetConfirmButton());
	TestFalse(TEXT("abandon: no search while it asks"), Sheet->HasSearchField());
	// A rebuild while it asks (a guest arrives) keeps the question.
	FAcUiModelTestAccess::SetHousingAccess(*Housing, true, true, false, { Guest(0x50000004, TEXT("Cara"), false) });
	TestTrue(TEXT("abandon: a rebuild keeps the question"), Access::IsAbandonPending(*Sheet) &&
		Access::AbandonPrompt(*Sheet) == AbandonPrompt);
	TestTrue(TEXT("Escape answers it no"), Sheet->DismissForEscape());
	TestFalse(TEXT("which is no longer pending"), Access::IsAbandonPending(*Sheet));
	TestTrue(TEXT("and the sheet stays open"), Sheet->IsCharacterSheetOpen());
	// A question whose prompt leaves the view is answered no: the house goes, or the tab changes.
	Find<UAcUiButton>(*Sheet, TEXT("CharacterAbandon"))->OnClicked.Broadcast();
	FAcUiModelTestAccess::SetHousing(*Housing, false, 0, 0u, AC_HOUSING_HOOK_VISIBILITY_UNKNOWN, {}, {});
	TestFalse(TEXT("abandon: the house going answers it no"), Access::IsAbandonPending(*Sheet));
	FillHouse(*Housing);
	Find<UAcUiButton>(*Sheet, TEXT("CharacterAbandon"))->OnClicked.Broadcast();
	ClickTab(*Sheet, 0);
	TestFalse(TEXT("abandon: a tab change answers it no"), Access::IsAbandonPending(*Sheet));

	TestTrue(TEXT("Escape closes the sheet"), Sheet->DismissForEscape());
	TestFalse(TEXT("which is closed"), Sheet->IsCharacterSheetOpen());
	return true;
}

// The window's size comes from the registry: it opens at 820x640 and resizes by its frame's grip
// down to 540x420. At Text Scale 1 at its default width the five tabs share one line; at the minimum
// at Text Scale 1.5 every tab stays inside the frame, whole and apart (they wrap), and the title bar
// still drags. The sheet no longer sizes itself to the viewport: a viewport smaller than the window
// leaves its size alone (the window manager places it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetTabsFitAtMinimumTest,
	"Mattekar.UI.CharacterSheet.TabsFitAtMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetTabsFitAtMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetWidgetTests;
	using namespace AcCharacterSheetTestData;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("CharacterSheet"));
	if (!TestNotNull(TEXT("the sheet has a registry row"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("its default size is 820x640"), Descriptor->DefaultSize.Equals(FVector2D(820.0, 640.0)));
	TestTrue(TEXT("its minimum is 540x420"), Descriptor->MinSize.Equals(FVector2D(540.0, 420.0)));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted size and tab checks are skipped"));
		return true;
	}
	IConsoleVariable* Unlocked = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
	const int32 PriorUnlocked = Unlocked != nullptr ? Unlocked->GetInt() : 0;
	const EConsoleVariableFlags SetBy = Unlocked != nullptr
		? static_cast<EConsoleVariableFlags>(Unlocked->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorScale);
		if (Unlocked != nullptr)
		{
			Unlocked->Set(PriorUnlocked, SetBy);
		}
	};
	if (Unlocked != nullptr)
	{
		Unlocked->Set(0, SetBy);
	}
	AcUiPresentation::SetTextScaleOverride(1.0f);
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	FillCharacter(*Domain->GetModel());
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	Paint(Viewport);
	TestTrue(FString::Printf(TEXT("it opens at its registry size (%s)"), *Sheet->GetFrameSize().ToString()),
		Sheet->GetFrameSize().Equals(Descriptor->DefaultSize, 0.5));
	TestTrue(TEXT("it is resizable"), Sheet->GetHudPanelDiagnostics().bResizable);
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	TestTrue(TEXT("its frame shows a grip with the HUD locked"), Sheet->FindLayoutResizePoint(Facts, Target));
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));

	// The size the viewport leaves no longer changes it (the removed responsive clamp fought the
	// window manager and the player's own size).
	Paint(Viewport, FIntPoint(900, 500));
	TestTrue(FString::Printf(TEXT("a small viewport leaves its size alone (%s)"), *Sheet->GetFrameSize().ToString()),
		Sheet->GetFrameSize().Equals(Descriptor->DefaultSize, 0.5));

	UAcUiWindowFrame* Frame = Sheet->GetWindowFrame();
	UAcUiTabStrip* Strip = Frame != nullptr ? Frame->GetTabStrip() : nullptr;
	if (!TestNotNull(TEXT("the sheet's frame has its strip"), Strip))
	{
		return false;
	}
	const auto CheckTabs = [this, Frame, Strip, Sheet](const TCHAR* When, bool bOneLineExpected)
	{
		const FGeometry& FrameGeometry = Frame->GetCachedGeometry();
		const float FrameLeft = static_cast<float>(FrameGeometry.GetAbsolutePosition().X);
		const float FrameRight = FrameLeft + static_cast<float>(FrameGeometry.GetAbsoluteSize().X);
		TArray<FSlateRect> Tabs;
		float FirstTop = 0.0f;
		bool bOneLine = true;
		for (int32 Index = 0; Index < Strip->GetTabCount(); ++Index)
		{
			const UAcUiKitButton* Tab = Cast<UAcUiKitButton>(Strip->GetTabButton(Index));
			if (!TestTrue(FString::Printf(TEXT("%s: tab %d is built"), When, Index),
				Tab != nullptr && Tab->GetLabelText() != nullptr))
			{
				continue;
			}
			const FGeometry& Geometry = Tab->GetCachedGeometry();
			const FSlateRect Rect(Geometry.GetAbsolutePosition(), Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize());
			const FString What = FString::Printf(TEXT("%s: '%s'"), When, *Tab->GetLabelText()->GetText().ToString());
			TestTrue(FString::Printf(TEXT("%s is inside the frame (%.1f..%.1f in %.1f..%.1f)"), *What, Rect.Left,
				Rect.Right, FrameLeft, FrameRight), Rect.Left >= FrameLeft - 0.5f && Rect.Right <= FrameRight + 0.5f);
			const float Shown = static_cast<float>(Tab->GetLabelText()->GetCachedGeometry().GetLocalSize().X);
			const float Needed = static_cast<float>(Tab->GetLabelText()->GetDesiredSize().X);
			TestTrue(FString::Printf(TEXT("%s is whole (%.1f of %.1f)"), *What, Shown, Needed), Shown >= Needed - 0.5f);
			for (const FSlateRect& Other : Tabs)
			{
				TestFalse(FString::Printf(TEXT("%s overlaps no other tab"), *What),
					FSlateRect::DoRectanglesIntersect(Rect.InsetBy(FMargin(0.5f)), Other.InsetBy(FMargin(0.5f))));
			}
			if (Index == 0)
			{
				FirstTop = Rect.Top;
			}
			bOneLine = bOneLine && FMath::IsNearlyEqual(Rect.Top, FirstTop, 0.5f);
			Tabs.Add(Rect);
		}
		if (bOneLineExpected)
		{
			TestTrue(FString::Printf(TEXT("%s: the five tabs share one line"), When), bOneLine);
		}
		FVector2D Title;
		TestTrue(FString::Printf(TEXT("%s: the title bar still drags"), When),
			Frame->FindTitleDragPoint(Title) && Sheet->IsLayoutDragHandleHit(Title));
	};
	Paint(Viewport);
	CheckTabs(TEXT("820 wide, Text Scale 1.0"), true);

	USizeBox* SizeBox = Access::Frame(*Sheet);
	SizeBox->SetWidthOverride(static_cast<float>(Descriptor->MinSize.X));
	SizeBox->SetHeightOverride(static_cast<float>(Descriptor->MinSize.Y));
	AcUiPresentation::SetTextScaleOverride(1.5f);
	Paint(Viewport);
	CheckTabs(TEXT("540 wide, Text Scale 1.5"), false);

	// At the minimum at Text Scale 1.5, every tab populated: no text is cut off, and only a runtime
	// name (a row's first column) may end in its ellipsis; a detail or value never does.
	UAcTitleModel* Titles = NewObject<UAcTitleModel>(GetTransientPackage());
	UAcHousingModel* Housing = NewObject<UAcHousingModel>(GetTransientPackage());
	Access::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	FillTitles(*Titles);
	FillHouse(*Housing);
	for (int32 Tab = static_cast<int32>(EAcCharacterSheetTab::Attributes); Tab <= static_cast<int32>(EAcCharacterSheetTab::Property); ++Tab)
	{
		ClickTab(*Sheet, Tab);
		if (Tab == static_cast<int32>(EAcCharacterSheetTab::Skills))
		{
			Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 34);
		}
		Paint(Viewport);
		TSet<FString> Names;
		for (int32 Index = 0; Index < Sheet->GetVisibleRowCount(); ++Index)
		{
			if (const UAcUiListRow* Row = Access::ShownRow(*Sheet, Index))
			{
				// The name is the first text column, after an attribute or skill row's icon.
				const TArray<FAcUiListColumn>& Columns = Row->GetColumns();
				Names.Add(Row->GetCellText(Columns.Num() > 0 && Columns[0].Kind == EAcUiCellKind::Icon ? 1 : 0).ToString());
			}
		}
		int32 Runs = 0;
		for (const FAcUiTextRun& Run : ShownText(*Sheet))
		{
			++Runs;
			TestEqual(FString::Printf(TEXT("Text Scale 1.5, tab %d: '%s' is not cut off"), Tab, *Run.Text),
				Run.OverflowPx, 0);
			if (Run.bElided)
			{
				TestTrue(FString::Printf(TEXT("Text Scale 1.5, tab %d: only a name ends in an ellipsis ('%s')"), Tab,
					*Run.Text), Names.Contains(Run.Text));
			}
		}
		TestTrue(FString::Printf(TEXT("tab %d: the check read the sheet's text (%d runs)"), Tab, Runs), Runs > 5);
	}
	return true;
}

// A section collapsed and expanded again by its header lays its rows out on the next frame, without
// another section changing (P3-22 review: the rows stayed unpainted until a different header was
// clicked).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetSectionReexpandLaysOutTest,
	"Mattekar.UI.CharacterSheet.SectionReexpandLaysOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetSectionReexpandLaysOutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetWidgetTests;
	using namespace AcCharacterSheetTestData;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the layout check is skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	// A long acquired category taller than the window, as a high-level character's is, and one in another.
	TArray<FAcCharacterAugmentationValue> Augmentations;
	for (int32 Index = 0; Index < 30; ++Index)
	{
		Augmentations.Add(Augmentation(100 + Index, *FString::Printf(TEXT("Augmentation %02d"), Index), TEXT("Skills"), 1,
			1, true));
	}
	Augmentations.Add(Augmentation(10, TEXT("Innate Renewal"), TEXT("Attributes"), 2, 5, true));
	FAcUiModelTestAccess::SetCharacter(*Domain->GetModel(), 10, 600, 250, 6, {}, {}, {}, MoveTemp(Augmentations), {});
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	ClickTab(*Sheet, 3);
	Paint(Viewport);
	// The painted height of a section (its header and, expanded, its rows).
	const auto SectionHeight = [Sheet](const TCHAR* Name)
	{
		const UAcUiSection* Section = Find<UAcUiSection>(*Sheet, Name);
		return Section != nullptr ? static_cast<float>(Section->GetCachedGeometry().GetLocalSize().Y) : -1.0f;
	};
	const TCHAR* const Name = TEXT("CharacterSectionAugmentationsAcquiredSkills");
	UAcUiButton* Header = Control(*Sheet, TEXT("CharacterSectionAugmentationsAcquiredSkills/Header"));
	if (!TestNotNull(TEXT("the long category's header is reached by name"), Header))
	{
		return false;
	}
	// A real click runs inside the header's own pointer event, whose widget path keeps the section's
	// Slate widget alive while the sheet rebuilds its content: hold it, as that path does.
	const UAcUiSection* Section = Find<UAcUiSection>(*Sheet, Name);
	const auto Click = [Header, Section]()
	{
		const TSharedPtr<SWidget> EventPath = Section != nullptr ? Section->GetCachedWidget() : nullptr;
		Header->OnClicked.Broadcast();
	};
	const float Expanded = SectionHeight(Name);
	Click();
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	const float Collapsed = SectionHeight(Name);
	TestTrue(FString::Printf(TEXT("collapsing shrinks it (%.1f -> %.1f)"), Expanded, Collapsed),
		Collapsed > 0.0f && Collapsed < Expanded);
	Click();
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	TestTrue(FString::Printf(TEXT("expanded again, its rows are laid out on the next frame (%.1f, was %.1f)"),
		SectionHeight(Name), Expanded), FMath::IsNearlyEqual(SectionHeight(Name), Expanded, 0.5f));
	return true;
}

// ADR 0018 section 8 on the kit: Train asks in place of the footer (CharacterTrainPrompt), with the
// skill, what it becomes, its cost and what is left, and holds the keyboard while it asks. Confirm
// reaches the domain (which checks the proposal again before it spends anything); the player's no
// (Cancel, Escape, a tab change, the sheet closing) ends the proposal silently; the game ending it
// (expired, the character changed) puts the footer back and says why, once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetTrainConfirmationTest,
	"Mattekar.UI.CharacterSheet.TrainConfirmation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetTrainConfirmationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetWidgetTests;
	using namespace AcCharacterSheetTestData;
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	FillCharacter(*Domain->GetModel());
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	ClickTab(*Sheet, 2);
	const UAcCharacterModel* Model = Domain->GetModel();

	// Nothing selected (ac_character train opens the sheet as it is): the footer shows the question.
	TestEqual(TEXT("the footer says what to do with nothing selected"), Access::StatFooter(*Sheet),
		FString(TEXT("Select a skill to improve | Skill credits available: 6 | Unassigned experience: 250")));
	Access::PlantTrainProposal(*Domain, *Sheet, 34);
	UAcUiConfirmation* Prompt = Access::TrainPrompt(*Sheet);
	if (!TestTrue(TEXT("the training question is pending"), Prompt != nullptr && Prompt->IsPending()))
	{
		return false;
	}
	TestTrue(TEXT("the footer shows it with nothing selected"), Access::IsFooterShown(*Sheet));
	TestEqual(TEXT("the question: the skill, what it becomes, the cost and what is left"),
		Prompt->GetQuestion().ToString(),
		FString(TEXT("Train Alchemy? It becomes trained for 4 skill credits; you'll have 2 left.")));
	TestEqual(TEXT("Confirm reads Train"), Prompt->GetConfirmButton()->GetLabel().ToString(), FString(TEXT("Train")));
	TestTrue(TEXT("tooling reaches Confirm by name"),
		Control(*Sheet, TEXT("CharacterTrainPrompt/Confirm")) == Prompt->GetConfirmButton());
	TestTrue(TEXT("it asks with a Confirmation claim (the kit claims the keyboard for it)"),
		Prompt->GetClaim() == EAcUiClaim::Confirmation);
	TestFalse(TEXT("no search while it asks"), Sheet->HasSearchField());
	TestTrue(TEXT("the footer adds nothing while it asks"), Model->GetOperationMessage().IsEmpty());

	// The first Escape answers no and the sheet stays open; the second closes it.
	TestTrue(TEXT("the first Escape is consumed"), Sheet->DismissForEscape());
	TestFalse(TEXT("by the question"), Prompt->IsPending());
	TestFalse(TEXT("the proposal ends"), Domain->IsTrainConfirmationPending());
	TestTrue(TEXT("silently"), Model->GetOperationMessage().IsEmpty());
	TestTrue(TEXT("and the sheet stays open"), Sheet->IsCharacterSheetOpen());
	TestTrue(TEXT("the claim is released"), WindowManager->GetKeyboardClaimOwner() != Sheet &&
		WindowManager->GetKeyboardClaimRequestScope(Sheet) == nullptr);
	TestTrue(TEXT("the second Escape closes the sheet"), Sheet->DismissForEscape());
	TestFalse(TEXT("which is closed"), Sheet->IsCharacterSheetOpen());
	Sheet->SetCharacterSheetOpen(true);

	// Confirm reaches the domain, which checks the proposal before spending (here it refuses: the
	// planted proposal matches no snapshot) and says why centre-screen; the footer goes (#2533).
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
	FAcUiModelTestAccess::SetCharacterNotifications(*Domain, Notifications);
	Access::PlantTrainProposal(*Domain, *Sheet, 34);
	TestTrue(TEXT("the diagnostic seam answers the question as its Train button does"),
		Domain->ActivateTrainConfirmationForDiagnostic(true));
	TestFalse(TEXT("confirmed: the question is answered"), Prompt->IsPending());
	TestFalse(TEXT("the domain ended the proposal"), Domain->IsTrainConfirmationPending());
	TestEqual(TEXT("and said why nothing was trained"), Model->GetOperationMessage(),
		FString(TEXT("Your character changed, so nothing was trained. Try again.")));
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
	const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
	TestTrue(TEXT("centre-screen"), Lines.Num() == 1 &&
		Lines[0].Text.ToString() == Model->GetOperationMessage() && Lines[0].Severity == EAcNotificationSeverity::Warning);
	TestEqual(TEXT("not in the footer, which says what to do again"), Access::StatFooter(*Sheet),
		FString(TEXT("Select a skill to improve | Skill credits available: 6 | Unassigned experience: 250")));

	// The game ending the question: the footer comes back with its reason, said once.
	Access::PlantTrainProposal(*Domain, *Sheet, 38);
	FAcUiModelTestAccess::CancelTrainProposal(*Domain, TEXT("The question timed out, so nothing was trained."));
	TestFalse(TEXT("an expired proposal puts the footer back"), Prompt->IsPending());
	TestEqual(TEXT("with its reason (the prompt's own no adds nothing)"), Model->GetOperationMessage(),
		FString(TEXT("The question timed out, so nothing was trained.")));
	TestEqual(TEXT("with Cancelled as its state"), static_cast<int32>(Model->GetOperationStatus()),
		static_cast<int32>(EAcCharacterOperationStatus::Cancelled));

	// Cancel, a tab change and closing the sheet each answer no.
	Access::PlantTrainProposal(*Domain, *Sheet, 34);
	Prompt->GetCancelButton()->OnClicked.Broadcast();
	TestFalse(TEXT("Cancel answers no"), Prompt->IsPending() || Domain->IsTrainConfirmationPending());
	Access::PlantTrainProposal(*Domain, *Sheet, 34);
	ClickTab(*Sheet, 3);
	TestFalse(TEXT("a tab change answers no"), Prompt->IsPending() || Domain->IsTrainConfirmationPending());
	Access::PlantTrainProposal(*Domain, *Sheet, 34);
	Sheet->SetCharacterSheetOpen(false);
	TestFalse(TEXT("closing the sheet answers no"), Prompt->IsPending() || Domain->IsTrainConfirmationPending());
	TestTrue(TEXT("and releases the claim"), WindowManager->GetKeyboardClaimOwner() != Sheet &&
		WindowManager->GetKeyboardClaimRequestScope(Sheet) == nullptr);
	return true;
}

// #2204: the gallery asks the real training question without an input writer. The exception is
// presentation-only: the skill still needs to be trainable, and Confirm never submits under Harness.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetHarnessTrainConfirmationTest,
	"Mattekar.UI.CharacterSheet.HarnessTrainConfirmation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetHarnessTrainConfirmationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	const TCHAR* const OverrideVariable = TEXT("AC_BRIDGE_TEST_SECTION");
	const FString PriorOverride = FPlatformMisc::GetEnvironmentVariable(OverrideVariable);
	ON_SCOPE_EXIT { FPlatformMisc::SetEnvironmentVar(OverrideVariable, *PriorOverride); };
	FPlatformMisc::SetEnvironmentVar(OverrideVariable, TEXT(""));
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	FillCharacter(*Domain->GetModel());
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (!Sheet)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	FAcUiModelTestAccess::BindCharacterSheet(*Domain, *Sheet);
	UAcCharacterModel& Model = *Domain->GetModel();
	TestFalse(TEXT("ordinary disconnected training stays refused"), Domain->RequestTrain(34));
	TestEqual(TEXT("with the disconnected reason"), Model.GetOperationMessage(), FString(TEXT("The game isn't connected.")));
	TestFalse(TEXT("without a question"), Domain->IsTrainConfirmationPending());

	FPlatformMisc::SetEnvironmentVar(OverrideVariable, TEXT("Local\\AC1Bridge.Harness.TrainConfirmationTest"));
	TestFalse(TEXT("Harness still refuses an already-trained skill"), Domain->RequestTrain(14));
	TestFalse(TEXT("and an untrained skill without TRAINABLE"), Domain->RequestTrain(38));
	if (!TestTrue(TEXT("Harness asks the normal question for a trainable skill"), Domain->RequestTrain(34)))
	{
		return false;
	}
	UAcUiConfirmation* Prompt = FAcCharacterSheetWidgetTestAccess::TrainPrompt(*Sheet);
	if (!TestTrue(TEXT("the sheet presents the pending question"), Prompt && Prompt->IsPending() &&
		Domain->IsTrainConfirmationPending()))
	{
		return false;
	}
	TestEqual(TEXT("the question comes from the synthetic snapshot"), Prompt->GetQuestion().ToString(),
		FString(TEXT("Train Alchemy? It becomes trained for 4 skill credits; you'll have 2 left.")));
	TestTrue(TEXT("Confirm reaches the controller"), Domain->ActivateTrainConfirmationForDiagnostic(true));
	TestFalse(TEXT("Confirm ends the question and proposal"), Prompt->IsPending() || Domain->IsTrainConfirmationPending());
	TestEqual(TEXT("Harness refuses Confirm before any submission"), Model.GetOperationMessage(),
		FString(TEXT("The game isn't connected.")));
	TestEqual(TEXT("no operation is pending"), Model.GetOperationStatus(), EAcCharacterOperationStatus::Cancelled);
	TestEqual(TEXT("credits stay unchanged"), Model.GetAvailableSkillCredits(), 6);
	FAcCharacterSkillValue Skill;
	TestTrue(TEXT("the skill remains untrained"), Model.FindSkill(34, Skill) &&
		Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained);
	return true;
}

// The rows' rich tooltips: a vital with its current value and raise costs; a buffed trained skill with
// its buff in tone and its formula; an untrained skill's training cost; an augmentation's category and
// rank. No development note or raw id reaches a line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetRowTooltipsTest,
	"Mattekar.UI.CharacterSheet.RowTooltips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetRowTooltipsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetWidgetTests;
	using namespace AcCharacterSheetTestData;
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	FillCharacter(*Domain->GetModel());
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	const auto Words = [&Sheet](EAcCharacterSheetRowKind Kind, int32 Id)
	{
		return Access::RowTooltip(*Sheet, Kind, Id).ToText().ToString();
	};
	TestEqual(TEXT("a vital"), Words(EAcCharacterSheetRowKind::Vital, 3),
		FString(TEXT("Stamina\nVital\nBase: 150\nBuffs: +10\nEffective: 160\nCurrent: 160\nXP spent: 5,000 XP\n")
			TEXT("Raise by 1: 120 XP\nRaise by 10: 1,450 XP")));
	TestEqual(TEXT("a buffed specialized skill"), Words(EAcCharacterSheetRowKind::Skill, 6),
		FString(TEXT("Melee Defense\nSpecialized skill\nBase: 300\nBuffs: +10\nEffective: 310\n")
			TEXT("Formula: (Coordination + Focus) / 3\nXP spent: 0 XP\nRaise by 1: 90 XP\nRaise by 10: 980 XP")));
	const FAcUiRichTooltipContent Buffed = Access::RowTooltip(*Sheet, EAcCharacterSheetRowKind::Skill, 6);
	TestTrue(TEXT("its buff in the positive tone"), Buffed.Lines.ContainsByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Buffs") && Line.Tone == EAcUiTone::Positive;
	}));
	TestEqual(TEXT("an untrained skill: its description and what training costs"),
		Words(EAcCharacterSheetRowKind::Skill, 34),
		FString(TEXT("Alchemy\nUsable untrained skill\nCombines reagents into potions.\nBase: 40\nEffective: 40\n")
			TEXT("Formula: (Coordination + Focus) / 3\nCost to train: 4 skill credits")));
	TestEqual(TEXT("an augmentation"), Words(EAcCharacterSheetRowKind::Augmentation, 10),
		FString(TEXT("Innate Renewal\nAugmentation, acquired\nCategory: Attributes\nRank: 2 of 5")));

	// v107 (#1926): with the bridge's split, Effective reads "(-harmful) (+helpful) total", a zero side
	// left out, in one tone; a split for another snapshot is not used.
	UAcCharacterModel& Model = *Domain->GetModel();
	auto Record = [](uint32 Id, int32 Neutral, int32 Helpful, int32 Harmful)
	{
		FAcCharacterBuffSplitRecordState Out;
		Out.Id = Id;
		Out.bValid = true;
		Out.NeutralValue = Neutral;
		Out.HelpfulDelta = Helpful;
		Out.HarmfulDelta = Harmful;
		return Out;
	};
	FAcCharacterBuffSplitState Split;
	Split.bValid = true;
	Split.PlayerIid = 0x50000001u;
	Split.Generation = static_cast<uint64>(Model.GetGeneration());
	Split.Primaries = {Record(1, 100, 20, -10), Record(2, 90, 0, 0)};
	Split.Vitals = {Record(3, 170, 0, -10)};
	Split.Skills = {Record(6, 300, 10, 0)};
	FAcUiModelTestAccess::ApplyBuffSplit(Model, Split);
	const auto EffectiveRow = [&Sheet](EAcCharacterSheetRowKind Kind, int32 Id)
	{
		const FAcUiRichTooltipContent Content = Access::RowTooltip(*Sheet, Kind, Id);
		const FAcUiRichTooltipLine* Line = Content.Lines.FindByPredicate([](const FAcUiRichTooltipLine& Candidate)
		{
			return Candidate.Text.ToString() == TEXT("Effective");
		});
		return Line != nullptr ? TPair<FString, EAcUiTone>(Line->Value.ToString(), Line->Tone)
			: TPair<FString, EAcUiTone>(TEXT("<missing>"), EAcUiTone::Muted);
	};
	TestEqual(TEXT("both sides, harmful first"), EffectiveRow(EAcCharacterSheetRowKind::Primary, 1).Key,
		FString(TEXT("(-10) (+20) 110")));
	TestEqual(TEXT("both sides read plain"), EffectiveRow(EAcCharacterSheetRowKind::Primary, 1).Value, EAcUiTone::Normal);
	TestEqual(TEXT("helpful only"), EffectiveRow(EAcCharacterSheetRowKind::Skill, 6).Key, FString(TEXT("(+10) 310")));
	TestEqual(TEXT("in the positive tone"), EffectiveRow(EAcCharacterSheetRowKind::Skill, 6).Value, EAcUiTone::Positive);
	TestEqual(TEXT("harmful only"), EffectiveRow(EAcCharacterSheetRowKind::Vital, 3).Key, FString(TEXT("(-10) 160")));
	TestEqual(TEXT("in the negative tone"), EffectiveRow(EAcCharacterSheetRowKind::Vital, 3).Value, EAcUiTone::Negative);
	TestEqual(TEXT("neither: the total alone"), EffectiveRow(EAcCharacterSheetRowKind::Primary, 2).Key, FString(TEXT("90")));
	TestEqual(TEXT("a split replaces the Buffs row"), Words(EAcCharacterSheetRowKind::Vital, 3),
		FString(TEXT("Stamina\nVital\nBase: 150\nEffective: (-10) 160\nCurrent: 160\nXP spent: 5,000 XP\n")
			TEXT("Raise by 1: 120 XP\nRaise by 10: 1,450 XP")));
	TestEqual(TEXT("a stat the split lacks falls back"), Words(EAcCharacterSheetRowKind::Skill, 34).Contains(TEXT("Effective: 40")),
		true);
	Split.Generation += 1;
	FAcUiModelTestAccess::ApplyBuffSplit(Model, Split);
	TestTrue(TEXT("another generation's split: today's Buffs row"),
		Words(EAcCharacterSheetRowKind::Vital, 3).Contains(TEXT("Buffs: +10\nEffective: 160")));
	Split.Generation -= 1;
	Split.bValid = false;
	FAcUiModelTestAccess::ApplyBuffSplit(Model, Split);
	TestTrue(TEXT("an unknown split: the same"), Words(EAcCharacterSheetRowKind::Primary, 1).Contains(TEXT("Buffs: +10")));
	TestEqual(TEXT("grouped numbers"), AcCharacterSheetPrivate::SplitEffectiveText(724, 5, -4281).ToString(),
		FString(TEXT("(-4,281) (+5) 724")));
	TestTrue(TEXT("a row that went has no tooltip"),
		Access::RowTooltip(*Sheet, EAcCharacterSheetRowKind::Skill, 999).IsEmpty());
	return true;
}

// Retail's house location: the outdoor cell under the house's landblock-relative position, as map
// coordinates (Holtburg's landblock); none for an apartment or a position off the landblock.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetPropertyLocationTest,
	"Mattekar.UI.CharacterSheet.PropertyLocation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetPropertyLocationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector Origin(84.2, 131.5, 60.0);
	TestEqual(TEXT("a villa in Holtburg's landblock"),
		AcCharacterSheetPrivate::PropertyLocation(2, 0xA9B40105u, Origin), FString(TEXT("42.6N, 33.6E")));
	TestEqual(TEXT("the landblock's first outdoor cell"),
		AcCharacterSheetPrivate::PropertyLocation(1, 0xA9B40105u, FVector(1.0, 1.0, 0.0)), FString(TEXT("42.1N, 33.3E")));
	TestTrue(TEXT("an apartment has none"), AcCharacterSheetPrivate::PropertyLocation(4, 0xA9B40105u, Origin).IsEmpty());
	TestTrue(TEXT("a position off the landblock has none"),
		AcCharacterSheetPrivate::PropertyLocation(2, 0xA9B40105u, FVector(200.0, 10.0, 0.0)).IsEmpty());
	return true;
}

// The sheet's rendered text is player text: no developer leak, jargon or all-caps word on any tab in
// the loading, populated, empty, no-match and no-house states, with each question pending, and in
// the footer with every message the game's answers can put there; nor in any row's rich tooltip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetTextCheckCleanTest,
	"Mattekar.UI.CharacterSheet.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetWidgetTests;
	using namespace AcCharacterSheetTestData;
	const auto ReportText = [this](const FString& When, const FString& Text)
	{
		TArray<FAcUiTextFinding> Findings;
		AcUiTextCheck::FindLeaks(Text, Findings);
		for (const FAcUiTextFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), *When, *Text, *Finding.Rule.ToString(),
				*Finding.Match));
		}
	};
	// The footer's answers from the game, for a raise and a training, and the paused form.
	for (uint32 Code = 0; Code <= 18; ++Code)
	{
		for (const uint32 Operation : {static_cast<uint32>(AC_CHARACTER_OPERATION_RAISE_SKILL_1),
			static_cast<uint32>(AC_CHARACTER_OPERATION_TRAIN_SKILL)})
		{
			ReportText(FString::Printf(TEXT("error %u"), Code), AcCharacterOperationErrorText(Code, Operation));
		}
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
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
	Access::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	const auto Check = [this, Sheet, &Viewport, &ReportText](const FString& When)
	{
		Paint(Viewport);
		int32 Runs = 0;
		for (const FAcUiTextRun& Run : ShownText(*Sheet))
		{
			++Runs;
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), *When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the sheet's text (%d runs)"), *When, Runs), Runs > 3);
		ReportText(When + TEXT(", status tooltip"), Sheet->GetWindowFrame()->GetStatusTooltip().ToString());
	};
	const auto CheckTabs = [Sheet, &Check](const FString& When)
	{
		for (int32 Tab = 0; Tab <= static_cast<int32>(EAcCharacterSheetTab::Property); ++Tab)
		{
			ClickTab(*Sheet, Tab);
			Check(FString::Printf(TEXT("%s, tab %d"), *When, Tab));
		}
	};
	CheckTabs(TEXT("loading"));
	FillCharacter(*Domain->GetModel());
	FAcUiModelTestAccess::SetTitles(*Titles, 0, {});
	FAcUiModelTestAccess::SetHousing(*Housing, false, 0, 0u, AC_HOUSING_HOOK_VISIBILITY_UNKNOWN, {}, {});
	CheckTabs(TEXT("no titles, no house"));
	FillTitles(*Titles);
	FillHouse(*Housing);
	CheckTabs(TEXT("populated"));

	ClickTab(*Sheet, 2);
	Sheet->SetSkillSearchText(TEXT("zzz"));
	Check(TEXT("no skill matches"));
	Sheet->SetSkillSearchText(FString());
	ClickTab(*Sheet, 4);
	Sheet->SetSkillSearchText(TEXT("zzz"));
	Check(TEXT("no title matches"));
	Sheet->SetSkillSearchText(FString());

	ClickTab(*Sheet, 5);
	if (UAcUiButton* Abandon = Cast<UAcUiButton>(Sheet->WidgetTree->FindWidget(TEXT("CharacterAbandon"))))
	{
		Abandon->OnClicked.Broadcast();
	}
	Check(TEXT("abandon pending"));
	ClickTab(*Sheet, 2);
	Access::PlantTrainProposal(*Domain, *Sheet, 34);
	Check(TEXT("train pending"));
	Sheet->DismissForEscape();

	// Each message the game's answers can say (centre-screen since #2533, not in the footer).
	Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 14);
	for (uint32 Code = 1; Code <= 17; Code += 4)
	{
		ReportText(FString::Printf(TEXT("an answer, error %u"), Code),
			AcCharacterOperationErrorText(Code, AC_CHARACTER_OPERATION_RAISE_SKILL_1));
	}
	FString Reason;
	Domain->GetModel()->CanRequestRaise1(EAcCharacterAdvancementTarget::Skill, 14, Reason);
	ReportText(TEXT("a raise refused without the game"), Reason);
	Domain->GetModel()->CanRequestTrain(34, Reason);
	ReportText(TEXT("a training refused without the game"), Reason);

	// Every row's rich tooltip, on every tab that has rows.
	for (const EAcCharacterSheetRowKind Kind : {EAcCharacterSheetRowKind::Primary, EAcCharacterSheetRowKind::Vital,
		EAcCharacterSheetRowKind::Skill, EAcCharacterSheetRowKind::Augmentation, EAcCharacterSheetRowKind::Title})
	{
		for (int32 Id = 0; Id <= 40; ++Id)
		{
			for (const FAcUiRichTooltipLine& Line : Access::RowTooltip(*Sheet, Kind, Id).Lines)
			{
				ReportText(FString::Printf(TEXT("tooltip %d:%d"), static_cast<int32>(Kind), Id),
					Line.Text.ToString() + TEXT(" ") + Line.Value.ToString());
			}
		}
	}
	return true;
}

// A section's state is the player's and is kept: a header click expands or collapses it, saves it
// under Section.<key> (Augmentations' sections; Skills' headings never collapse), and a sheet opened later shows it so, on the tab the player left. Collapsing
// the section that holds the selection clears the selection. A click made by tooling (ac_ui, under
// FAcUiToolingLayoutScope) changes what the window shows for this session and writes nothing, now
// or later.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetSectionStatePersistsTest,
	"Mattekar.UI.CharacterSheet.SectionStatePersists",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetSectionStatePersistsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetWidgetTests;
	using namespace AcCharacterSheetTestData;
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	if (!TestNotNull(TEXT("the player's user config is loaded"), FScopedTestPreferences::File()))
	{
		return false;
	}
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	FillCharacter(*Domain->GetModel());
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	ClickTab(*Sheet, 3);
	TestEqual(TEXT("the tab is kept"), Preferences.Read(TEXT("LastTab")), FString(TEXT("3")));

	UAcUiButton* NotAcquired = Control(*Sheet, TEXT("CharacterSectionAugmentationsNotAcquired/Header"));
	if (!TestNotNull(TEXT("the Not acquired section's header is reached by name"), NotAcquired))
	{
		return false;
	}
	NotAcquired->OnClicked.Broadcast();
	TestTrue(TEXT("a header click expands the section and its rows appear"),
		Outline(*this, *Sheet, TEXT("not acquired expanded")).Contains(TEXT("S:Augmentations.NotAcquired(2)+ ; R4:31 ; R4:30")));
	TestEqual(TEXT("and saves it expanded"), Preferences.Read(TEXT("Section.Augmentations.NotAcquired")),
		FString(TEXT("False")));

	Sheet->SelectRow(EAcCharacterSheetRowKind::Augmentation, 20);
	Control(*Sheet, TEXT("CharacterSectionAugmentationsAcquiredSkills/Header"))->OnClicked.Broadcast();
	TestEqual(TEXT("collapsing a category saves it collapsed"), Preferences.Read(TEXT("Section.Augmentations.Acquired.Skills")),
		FString(TEXT("True")));
	TestEqual(TEXT("and clears the selection inside it"), Sheet->GetSelectedRowId(), 0);

	// A sheet opened later reads what the player left.
	UAcCharacterSheetWidget* Second =
		MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (Second == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Second->RemoveFromParent(); };
	Second->SetCharacterSheetOpen(true);
	TestEqual(TEXT("a second sheet opens on Augmentations"), static_cast<int32>(Second->GetActiveTab()), 3);
	TestEqual(TEXT("with the same sections"), Outline(*this, *Second, TEXT("second sheet")),
		FString(TEXT("S:Augmentations.Acquired.Attributes(1)+ ; R4:10 ; S:Augmentations.Acquired.Skills(2)- ; ")
			TEXT("S:Augmentations.NotAcquired(2)+ ; R4:31 ; R4:30")));
	Second->SetCharacterSheetOpen(false);

	// The player types a search: it is kept on close, not on every keystroke.
	Sheet->SetSkillSearchText(TEXT("alch"));
	TestTrue(TEXT("a search is not saved as it is typed"), Preferences.Read(TEXT("SkillSearch")).IsEmpty());

	// Tooling changes what the window shows, for this session only.
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		Control(*Sheet, TEXT("CharacterSectionAugmentationsAcquiredAttributes/Header"))->OnClicked.Broadcast();
		ClickTab(*Sheet, 4);
	}
	TestTrue(TEXT("a tooling click collapses the section on screen"), Access::IsSectionCollapsed(*Sheet,
		FName(TEXT("Augmentations.Acquired.Attributes"))));
	TestEqual(TEXT("but saves nothing"), Preferences.Read(TEXT("Section.Augmentations.Acquired.Attributes")),
		FString(TEXT("False")));
	TestEqual(TEXT("nor the tab it opened"), Preferences.Read(TEXT("LastTab")), FString(TEXT("3")));

	// Closing saves what the player left: their search, and none of what tooling did.
	Sheet->SetCharacterSheetOpen(false);
	TestEqual(TEXT("closing saves the player's search"), Preferences.Read(TEXT("SkillSearch")), FString(TEXT("alch")));
	TestEqual(TEXT("and not the tab tooling opened"), Preferences.Read(TEXT("LastTab")), FString(TEXT("3")));
	TestEqual(TEXT("nor the section tooling collapsed"), Preferences.Read(TEXT("Section.Augmentations.Acquired.Attributes")),
		FString(TEXT("False")));
	TestFalse(TEXT("and leaves nothing to save later"), Access::HasUnsavedPreferences(*Sheet));
	Sheet->SetCharacterSheetOpen(true);

	// So does a session whose layout profile is read-only (the UI gallery's).
	if (WindowManager->SetLayoutSessionReadOnly(true))
	{
		ON_SCOPE_EXIT { WindowManager->SetLayoutSessionReadOnly(false); };
		ClickTab(*Sheet, 5);
		TestEqual(TEXT("a read-only session saves no tab"), Preferences.Read(TEXT("LastTab")), FString(TEXT("3")));
	}
	else
	{
		AddInfo(TEXT("the window manager has no profile to make read-only here; the tooling scope covers the rule"));
	}
	return true;
}

// The search is a Search-role kit field. It matches names and descriptions without changing the
// order, and hides a heading with none of its skills left. A search change clears the selection. The titles keep their own search and placeholder, and the window's search key from
// Attributes opens Skills.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetSearchFiltersTest,
	"Mattekar.UI.CharacterSheet.SearchFilters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetSearchFiltersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetWidgetTests;
	using namespace AcCharacterSheetTestData;
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	FillCharacter(*Domain->GetModel());
	UAcTitleModel* Titles = NewObject<UAcTitleModel>(GetTransientPackage());
	UAcHousingModel* Housing = NewObject<UAcHousingModel>(GetTransientPackage());
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	Access::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	FillTitles(*Titles);

	UAcUiTextField* Search = Find<UAcUiTextField>(*Sheet, TEXT("CharacterSearch"));
	if (!TestTrue(TEXT("the search is a Search-role kit field"), Search != nullptr &&
		Search->GetRole() == EAcUiTextFieldRole::Search && Search == Access::Search(*Sheet)))
	{
		return false;
	}
	TestFalse(TEXT("hidden on Attributes"), Search->IsVisible());
	TestTrue(TEXT("the window has a search field"), Sheet->HasSearchField());
	const bool bFocused = Sheet->FocusSearchField();
	TestEqual(TEXT("the search key from Attributes opens Skills"), static_cast<int32>(Sheet->GetActiveTab()),
		static_cast<int32>(EAcCharacterSheetTab::Skills));
	AddInfo(FString::Printf(TEXT("the field took keyboard focus: %d (a test viewport has no Slate window)"),
		bFocused ? 1 : 0));
	TestTrue(TEXT("where the field shows"), Search->IsVisible());
	TestEqual(TEXT("with the skills placeholder"), Search->GetPlaceholder().ToString(), FString(TEXT("Search skills")));

	Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 6);
	Search->OnTextChanged.Broadcast(FText::FromString(TEXT("alch")));
	TestEqual(TEXT("the field's text is the search"), Sheet->GetSkillSearchText(), FString(TEXT("alch")));
	TestEqual(TEXT("a search change clears the selection"), Sheet->GetSelectedRowId(), 0);
	TestEqual(TEXT("'alch' matches Arcane Lore by its description and Alchemy by name, in order, under their headings"),
		Outline(*this, *Sheet, TEXT("search alch")), FString(TEXT("H:Trained ; R3:14 ; H:Usable untrained ; R3:34")));
	Search->OnTextChanged.Broadcast(FText::FromString(TEXT("arc")));
	TestEqual(TEXT("a heading with none of its skills left hides"), Outline(*this, *Sheet, TEXT("search arc")),
		FString(TEXT("H:Trained ; R3:14")));

	Search->OnTextChanged.Broadcast(FText::FromString(TEXT("zzz")));
	TestEqual(TEXT("'zzz' matches nothing, and the state offers to clear the search"),
		Outline(*this, *Sheet, TEXT("search zzz")), FString(TEXT("X:No skills match [Clear search]")));

	// The titles keep their own search.
	ClickTab(*Sheet, 4);
	TestEqual(TEXT("the titles' search starts empty"), Search->GetText().ToString(), FString());
	TestEqual(TEXT("with its own placeholder"), Search->GetPlaceholder().ToString(), FString(TEXT("Search titles")));
	Search->OnTextChanged.Broadcast(FText::FromString(TEXT("steel")));
	TestEqual(TEXT("'steel' finds the knight's title"), Outline(*this, *Sheet, TEXT("titles, search steel")),
		FString(TEXT("R8:7")));
	Search->OnTextChanged.Broadcast(FText::FromString(TEXT("zzz")));
	TestEqual(TEXT("'zzz' finds no title"), Outline(*this, *Sheet, TEXT("titles, search zzz")),
		FString(TEXT("X:No titles match [Clear search]")));
	UAcUiButton* ClearSearch = Control(*Sheet, TEXT("CharacterState/Action"));
	if (TestNotNull(TEXT("the state's Clear search is reached by name"), ClearSearch))
	{
		ClearSearch->OnClicked.Broadcast();
		TestEqual(TEXT("Clear search clears the titles' search"), Search->GetText().ToString(), FString());
		TestEqual(TEXT("and shows every title again"), Outline(*this, *Sheet, TEXT("titles, cleared")),
			FString(TEXT("R8:1 ; R8:7 ; R8:12")));
	}
	Search->OnTextChanged.Broadcast(FText::FromString(TEXT("steel")));
	ClickTab(*Sheet, 2);
	TestEqual(TEXT("back on Skills the skills' search is kept"), Search->GetText().ToString(), FString(TEXT("zzz")));
	ClickTab(*Sheet, 4);
	TestEqual(TEXT("and the titles' too"), Search->GetText().ToString(), FString(TEXT("steel")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
