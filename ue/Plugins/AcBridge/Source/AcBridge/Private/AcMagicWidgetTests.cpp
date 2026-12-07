#include "AcMagicWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidgetParts.h"
#include "AcSpellDragOperation.h"
#include "Slate/UMGDragDropOp.h"
#include "AcTooltipWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiSettleTestHelpers.h"
#include "AcUiModelTestAccess.h"
#include "ac_bridge_protocol.h"

// ADR 0046 P3 Magic: the window on the kit (P3-03, P3-04, P3-05). Magic is presented on a game
// viewport overlay the test owns (FHudLayoutTestViewport) and shows a model populated through the
// test access, as a bridge snapshot would; the clicks broadcast the controls' own OnClicked (a
// check box's OnCheckStateChanged), as the frame tests do.

namespace AcMagicWidgetTests
{
	/** Count learned spells, spread over every school and level so no filter hides one. */
	TArray<FAcMagicSpellValue> LearnedSpells(int32 Count)
	{
		TArray<FAcMagicSpellValue> Spells;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FAcMagicSpellValue& Spell = Spells.AddDefaulted_GetRef();
			Spell.SpellId = 1000 + Index;
			Spell.School = 1 + Index % 5;
			Spell.Level = 1 + Index % 8;
			Spell.bLearned = true;
			Spell.Name = FString::Printf(TEXT("Test spell %d"), Index);
			Spell.Description = FString::Printf(TEXT("What test spell %d does."), Index);
		}
		return Spells;
	}

	/** Magic, presented and open, showing the domain's model. */
	UAcMagicWidget* OpenMagic(FAutomationTestBase& Test, FHudLayoutTestViewport& Viewport, UAcMagicDomain& Domain)
	{
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
		if (!Test.TestNotNull(TEXT("the magic window is created"), Magic))
		{
			return nullptr;
		}
		WindowManager->Present(Magic);
		Magic->SetMagicDomain(&Domain);
		Magic->SetMagicOpen(true);
		return Magic;
	}

	/** The rows a list shows now (its pooled rows past what it shows are collapsed). */
	int32 ShownRows(const UScrollBox& Rows)
	{
		int32 Shown = 0;
		for (int32 Index = 0; Index < Rows.GetChildrenCount(); ++Index)
		{
			const UWidget* Row = Rows.GetChildAt(Index);
			Shown += Row != nullptr && Row->IsVisible() ? 1 : 0;
		}
		return Shown;
	}

	UAcUiListRow* FindRow(const UAcMagicWidget& Magic, const TCHAR* Name)
	{
		return Cast<UAcUiListRow>(Magic.WidgetTree->FindWidget(FName(Name)));
	}

	/** The row a list shows for a data id (its payload), or null. */
	UAcUiListRow* FindShownRow(const UScrollBox& Rows, int64 Id)
	{
		for (int32 Index = 0; Index < Rows.GetChildrenCount(); ++Index)
		{
			UAcUiListRow* Row = Cast<UAcUiListRow>(Rows.GetChildAt(Index));
			if (Row != nullptr && Row->IsVisible() && Row->GetPayload().Id == Id)
			{
				return Row;
			}
		}
		return nullptr;
	}

	/** What the player types into the field (its own OnTextChanged, as the clicks broadcast OnClicked). */
	void Type(UAcUiTextField& Search, const TCHAR* Text)
	{
		Search.SetText(FText::FromString(Text));
		Search.OnTextChanged.Broadcast(Search.GetText());
	}

	/** A click on a check box: its state flips and it reports the change. */
	void Toggle(UAcUiCheckBox& Check)
	{
		Check.SetIsChecked(!Check.IsChecked());
		Check.OnCheckStateChanged.Broadcast(Check.IsChecked());
	}

	/** Paint the owned overlay a few times, so text that wraps learns its box and settles. */
	void Paint(const FHudLayoutTestViewport& Viewport)
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	}

	/** The text runs Magic shows now, as the text check and layout_check read them. */
	TArray<FAcUiTextRun> ShownText(const UAcMagicWidget& Magic)
	{
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Magic.GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		return Runs;
	}

	FPointerEvent LeftButton(const FVector2D& Position, bool bDown, bool bMove = false)
	{
		TSet<FKey> Pressed;
		if (bDown)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, 0, Position, Position, Pressed, bMove ? EKeys::Invalid : EKeys::LeftMouseButton,
			0.0f, FModifierKeysState());
	}
}

// With more learned spells than a page holds, MagicNext pages forward and stops on the last page,
// MagicPrevious is disabled on the first, and a click past either end stays put.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicPagingClampsTest,
	"Mattekar.UI.Magic.PagingClamps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicPagingClampsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcMagicWidgetTests::ShownRows;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	// 450 spells at 200 a page: pages of 200, 200 and 50.
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(450));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	UAcUiButton* Previous = Cast<UAcUiButton>(Magic->WidgetTree->FindWidget(TEXT("MagicPrevious")));
	UAcUiButton* Next = Cast<UAcUiButton>(Magic->WidgetTree->FindWidget(TEXT("MagicNext")));
	const UScrollBox* Rows = Cast<UScrollBox>(Magic->WidgetTree->FindWidget(TEXT("SpellRows")));
	const UTextBlock* PageText = Cast<UTextBlock>(Magic->WidgetTree->FindWidget(TEXT("MagicPageText")));
	if (!TestTrue(TEXT("Magic pages with kit buttons under their tooling names"), Previous && Next && Rows && PageText))
	{
		return false;
	}
	TestTrue(TEXT("the paging buttons are Secondary"), Previous->GetRole() == EAcUiButtonRole::Secondary &&
		Next->GetRole() == EAcUiButtonRole::Secondary);
	TestEqual(TEXT("labelled Previous"), Previous->GetLabel().ToString(), FString(TEXT("Previous")));
	TestEqual(TEXT("and Next"), Next->GetLabel().ToString(), FString(TEXT("Next")));
	const auto ExpectPage = [this, Previous, Next, Rows](const TCHAR* When, int32 RowCount, bool bPrevious, bool bNext)
	{
		TestEqual(FString::Printf(TEXT("%s: the page shows its rows"), When), ShownRows(*Rows), RowCount);
		TestEqual(FString::Printf(TEXT("%s: Previous is enabled"), When), Previous->GetIsEnabled(), bPrevious);
		TestEqual(FString::Printf(TEXT("%s: Next is enabled"), When), Next->GetIsEnabled(), bNext);
	};
	ExpectPage(TEXT("page one"), 200, false, true);
	TestEqual(TEXT("the page says which rows it holds"), PageText->GetText().ToString(), FString(TEXT("1-200 of 450")));
	Next->OnClicked.Broadcast();
	ExpectPage(TEXT("after Next"), 200, true, true);
	Next->OnClicked.Broadcast();
	ExpectPage(TEXT("on the last page"), 50, true, false);
	TestEqual(TEXT("the last page's rows"), PageText->GetText().ToString(), FString(TEXT("401-450 of 450")));
	TestEqual(TEXT("its rows are the first 50 slots"), Rows->GetChildrenCount(), 200);
	// Delivered anyway (a button a player cannot press still has an OnClicked), it clamps.
	Next->OnClicked.Broadcast();
	ExpectPage(TEXT("Next past the last page"), 50, true, false);
	Previous->OnClicked.Broadcast();
	ExpectPage(TEXT("after Previous"), 200, true, true);
	Previous->OnClicked.Broadcast();
	Previous->OnClicked.Broadcast();
	ExpectPage(TEXT("Previous past the first page"), 200, false, true);
	TestTrue(TEXT("the paging row shows while there is more than one page"),
		Magic->WidgetTree->FindWidget(TEXT("SpellPaging"))->IsVisible());
	AcMagicWidgetTests::Type(*Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch"))), TEXT("spell 44"));
	TestFalse(TEXT("and hides when one page holds every match"),
		Magic->WidgetTree->FindWidget(TEXT("SpellPaging"))->IsVisible());
	return true;
}

// The learned and active counts are the frame's status line, muted and grouped by plural; without
// magic data the line has nothing to count, and the lists' state blocks say why instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicFooterStatusTest,
	"Mattekar.UI.Magic.FooterStatus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicFooterStatusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcMagicSpellValue Unlearned;
	Unlearned.SpellId = 9;
	Unlearned.School = 1;
	Unlearned.Level = 1;
	TArray<FAcMagicSpellValue> Spells = AcMagicWidgetTests::LearnedSpells(12);
	Spells.Add(Unlearned);
	TArray<FAcMagicEffectValue> Effects;
	Effects.AddDefaulted(3);
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells), MoveTemp(Effects));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	const UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	if (!TestNotNull(TEXT("Magic is framed"), Frame))
	{
		return false;
	}
	TestEqual(TEXT("the status line counts the learned spells and active effects"), Frame->GetStatus().ToString(),
		FString(TEXT("12 learned spells, 3 active effects")));
	TestTrue(TEXT("muted"), Frame->GetStatusTone() == EAcUiTone::Muted);
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(1),
		TArray<FAcMagicEffectValue>({FAcMagicEffectValue()}));
	TestEqual(TEXT("one of each reads in the singular"), Frame->GetStatus().ToString(),
		FString(TEXT("1 learned spell, 1 active effect")));

	FAcUiModelTestAccess::SetMagicUnavailable(*Domain->GetModel(), TEXT("Your spellbook has not arrived yet."));
	TestTrue(TEXT("without magic data the status line is empty"), Frame->GetStatus().IsEmpty());
	const UAcUiStateBlock* State = Cast<UAcUiStateBlock>(Magic->WidgetTree->FindWidget(TEXT("MagicSpellState")));
	TestTrue(TEXT("and the spellbook's state block says why"), State != nullptr && State->IsVisible() &&
		State->GetKind() == EAcUiStateKind::Unavailable &&
		State->GetDetail().ToString() == TEXT("Your spellbook has not arrived yet."));
	return true;
}

// The Effects tab's filter is a segmented strip (MagicEffectFilter: All, Beneficial, Harmful): a
// click on a segment shows only those effects, the selected segment says which (no "Showing" line),
// and tooling reaches a segment by its qualified name. A filter that hides every effect offers to
// show them all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicEffectFilterTest,
	"Mattekar.UI.Magic.EffectFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicEffectFilterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcMagicWidgetTests::ShownRows;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicEffectValue> Effects;
	const EAcMagicEffectClassification Kinds[] = {EAcMagicEffectClassification::Beneficial,
		EAcMagicEffectClassification::Harmful, EAcMagicEffectClassification::Beneficial,
		EAcMagicEffectClassification::Unclassified, EAcMagicEffectClassification::Beneficial};
	for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(Kinds)); ++Index)
	{
		FAcMagicEffectValue& Effect = Effects.AddDefaulted_GetRef();
		Effect.RawEnchantmentId = 700 + Index;
		Effect.Classification = Kinds[Index];
		Effect.Name = FString::Printf(TEXT("Test effect %d"), Index);
	}
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(3), MoveTemp(Effects));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	Magic->SetActiveTabForVerification(1);
	UAcUiTabStrip* Filter = Cast<UAcUiTabStrip>(Magic->WidgetTree->FindWidget(TEXT("MagicEffectFilter")));
	const UScrollBox* Rows = Cast<UScrollBox>(Magic->WidgetTree->FindWidget(TEXT("EffectRows")));
	if (!TestTrue(TEXT("the Effects tab filters with a kit strip under its tooling name"), Filter && Rows))
	{
		return false;
	}
	TestTrue(TEXT("a segmented strip"), Filter->GetStyle() == EAcUiTabStripStyle::Segmented);
	const TArray<FText> Labels = Filter->GetLabels();
	TestTrue(TEXT("with All, Beneficial and Harmful"), Labels.Num() == 3 && Labels[0].ToString() == TEXT("All") &&
		Labels[1].ToString() == TEXT("Beneficial") && Labels[2].ToString() == TEXT("Harmful"));
	TestEqual(TEXT("All is selected at first"), Filter->GetSelectedIndex(), 0);
	TestEqual(TEXT("and every effect shows"), ShownRows(*Rows), 5);

	UWidget* Harmful = AcUiKitChrome::Resolve(*Magic->WidgetTree, Magic->GetWindowFrame(), TEXT("MagicEffectFilter/Tab2"));
	TestTrue(TEXT("MagicEffectFilter/Tab2 is the Harmful segment"), Harmful != nullptr && Harmful == Filter->GetTabButton(2));
	Filter->GetTabButton(2)->OnClicked.Broadcast();
	TestEqual(TEXT("a click on Harmful selects it"), Filter->GetSelectedIndex(), 2);
	TestEqual(TEXT("and shows only the harmful effect"), ShownRows(*Rows), 1);
	const UAcUiListRow* HarmfulRow = AcMagicWidgetTests::FindRow(*Magic, TEXT("MagicEffectRow0"));
	TestTrue(TEXT("whose name reads in the negative tone"), HarmfulRow != nullptr &&
		HarmfulRow->GetCellTone(1) == EAcUiTone::Negative);
	Filter->GetTabButton(1)->OnClicked.Broadcast();
	TestEqual(TEXT("Beneficial shows the three beneficial effects"), ShownRows(*Rows), 3);
	Filter->GetTabButton(0)->OnClicked.Broadcast();
	TestEqual(TEXT("All shows them all again"), ShownRows(*Rows), 5);

	// The selected segment says what shows; the old "Showing: ..." line is gone.
	bool bShowingLine = false;
	Magic->WidgetTree->ForEachWidget([&bShowingLine](UWidget* Widget)
	{
		const UTextBlock* Text = Cast<UTextBlock>(Widget);
		bShowingLine = bShowingLine || (Text != nullptr && Text->GetText().ToString().StartsWith(TEXT("Showing")));
	});
	TestFalse(TEXT("no Showing line"), bShowingLine);
	for (const TCHAR* Retired : {TEXT("MagicEffectAll"), TEXT("MagicEffectBeneficial"), TEXT("MagicEffectHarmful")})
	{
		TestNull(FString::Printf(TEXT("%s is retired"), Retired), Magic->WidgetTree->FindWidget(FName(Retired)));
	}

	// Only beneficial effects: Harmful shows none, and its state block offers every effect back.
	TArray<FAcMagicEffectValue> Kind;
	FAcMagicEffectValue& Helpful = Kind.AddDefaulted_GetRef();
	Helpful.RawEnchantmentId = 800;
	Helpful.Classification = EAcMagicEffectClassification::Beneficial;
	Helpful.Name = TEXT("Test boon");
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(3), MoveTemp(Kind));
	Filter->GetTabButton(2)->OnClicked.Broadcast();
	UAcUiStateBlock* State = Cast<UAcUiStateBlock>(Magic->WidgetTree->FindWidget(TEXT("MagicEffectState")));
	if (!TestTrue(TEXT("a filter that hides every effect shows the state block"), State != nullptr &&
		State->IsVisible() && ShownRows(*Rows) == 0))
	{
		return false;
	}
	TestEqual(TEXT("saying so"), State->GetTitle().ToString(), FString(TEXT("No harmful effects")));
	UAcUiButton* ShowAll = Cast<UAcUiButton>(AcUiKitChrome::Resolve(*Magic->WidgetTree, Magic->GetWindowFrame(),
		TEXT("MagicEffectState/Action")));
	if (!TestTrue(TEXT("with its action, reached as MagicEffectState/Action"), ShowAll != nullptr && ShowAll->IsVisible()))
	{
		return false;
	}
	ShowAll->OnClicked.Broadcast();
	TestEqual(TEXT("which selects All"), Filter->GetSelectedIndex(), 0);
	TestEqual(TEXT("and shows the effect"), ShownRows(*Rows), 1);
	TestFalse(TEXT("and the state block goes"), State->IsVisible());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicEffectDurationOptionTest,
	"Mattekar.UI.Magic.EffectDurationOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicEffectDurationOptionTest::RunTest(const FString& Parameters)
{
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	UAcMagicModel& Model = *Domain->GetModel();
	FAcMagicEffectValue Effect;
	Effect.RawEnchantmentId = 700;
	Effect.SpellId = 700;
	Effect.Name = TEXT("Strength Self I");
	Effect.Description = TEXT("Increases Strength.");
	Effect.Classification = EAcMagicEffectClassification::Beneficial;
	Effect.Lifetime = EAcMagicEffectLifetime::Timed;
	Effect.RemainingSeconds = 120.0f;
	FAcUiModelTestAccess::SetMagic(Model, {}, {Effect});
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (!Magic)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	Magic->SetActiveTabForVerification(1);
	UAcUiListRow* Row = AcMagicWidgetTests::FindRow(*Magic, TEXT("MagicEffectRow0"));
	if (!TestNotNull(TEXT("the active effect has a row"), Row))
	{
		return false;
	}
	TestFalse(TEXT("the default displays its countdown"), Row->GetCellText(2).IsEmpty());
	FAcUiModelTestAccess::SetMagicDurationDisplay(Model, false);
	TestTrue(TEXT("turning durations off clears the existing countdown"), Row->GetCellText(2).IsEmpty());
	TestEqual(TEXT("the effect name remains"), Row->GetCellText(1).ToString(), Effect.Name);
	TestEqual(TEXT("the effect remains timed in the authoritative model"), Model.GetEffectValues()[0].RemainingSeconds, 120.0f);
	FAcUiModelTestAccess::SetMagicDurationDisplay(Model, true);
	TestFalse(TEXT("resetting the option restores the countdown without a new effect snapshot"), Row->GetCellText(2).IsEmpty());
	return true;
}

// The spellbook's search is a Search-role kit field (MagicSearch) with its placeholder; what is
// typed filters the learned spells by name, case aside, and clearing it shows them all again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSearchFiltersRowsTest,
	"Mattekar.UI.Magic.SearchFiltersRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSearchFiltersRowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcMagicWidgetTests::ShownRows;
	using AcMagicWidgetTests::Type;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicSpellValue> Spells = AcMagicWidgetTests::LearnedSpells(4);
	const TCHAR* Names[] = {TEXT("Flame Bolt I"), TEXT("Frost Bolt II"), TEXT("Heal Self I"), TEXT("Ring of Flame III")};
	for (int32 Index = 0; Index < Spells.Num(); ++Index)
	{
		Spells[Index].Name = Names[Index];
	}
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	UAcUiTextField* Search = Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch")));
	const UScrollBox* Rows = Cast<UScrollBox>(Magic->WidgetTree->FindWidget(TEXT("SpellRows")));
	if (!TestTrue(TEXT("the spellbook searches with a kit text field under its tooling name"), Search && Rows))
	{
		return false;
	}
	TestTrue(TEXT("a Search-role field"), Search->GetRole() == EAcUiTextFieldRole::Search);
	TestEqual(TEXT("its placeholder"), Search->GetPlaceholder().ToString(), FString(TEXT("Search learned spells")));
	TestTrue(TEXT("and no engine hint text"), Search->GetHintText().IsEmpty());
	TestTrue(TEXT("shown while empty"), Search->IsPlaceholderShown());
	TestNull(TEXT("the old SpellSearch box is retired"), Magic->WidgetTree->FindWidget(TEXT("SpellSearch")));
	TestEqual(TEXT("with no search every learned spell shows"), ShownRows(*Rows), 4);
	Type(*Search, TEXT("flame"));
	TestEqual(TEXT("flame matches two spells, case aside"), ShownRows(*Rows), 2);
	TestFalse(TEXT("and the placeholder goes"), Search->IsPlaceholderShown());
	Type(*Search, TEXT("Bolt II"));
	TestEqual(TEXT("Bolt II matches one"), ShownRows(*Rows), 1);
	Type(*Search, TEXT("zzz"));
	TestEqual(TEXT("nothing matches zzz"), ShownRows(*Rows), 0);
	Type(*Search, TEXT(""));
	TestEqual(TEXT("cleared, every learned spell shows again"), ShownRows(*Rows), 4);
	TestTrue(TEXT("and the placeholder is back"), Search->IsPlaceholderShown());
	return true;
}

// A selected spell stays selected across every rebuild while it is in the book: a new snapshot
// that moves it to another slot, a search that hides it and one that shows it again. Its detail
// stays with it. When it leaves the book the selection and its detail clear.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSelectionSurvivesRebuildTest,
	"Mattekar.UI.Magic.SelectionSurvivesRebuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSelectionSurvivesRebuildTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcMagicWidgetTests::FindShownRow;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicSpellValue> Spells = AcMagicWidgetTests::LearnedSpells(5);
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), TArray<FAcMagicSpellValue>(Spells));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	const UScrollBox* Rows = Cast<UScrollBox>(Magic->WidgetTree->FindWidget(TEXT("SpellRows")));
	UAcUiListRow* Third = AcMagicWidgetTests::FindRow(*Magic, TEXT("MagicSpellRow2"));
	const UTextBlock* DetailName = Cast<UTextBlock>(Magic->WidgetTree->FindWidget(TEXT("MagicSpellDetailName")));
	const UTextBlock* DetailMeta = Cast<UTextBlock>(Magic->WidgetTree->FindWidget(TEXT("MagicSpellDetailMeta")));
	const UTextBlock* DetailBody = Cast<UTextBlock>(Magic->WidgetTree->FindWidget(TEXT("MagicSpellDetailBody")));
	if (!TestTrue(TEXT("Magic has its rows and detail"), Rows && Third && DetailName && DetailMeta && DetailBody))
	{
		return false;
	}
	TestFalse(TEXT("nothing is selected at first"), Third->IsSelected());
	TestEqual(TEXT("and the detail asks for a choice"), DetailMeta->GetText().ToString(),
		FString(TEXT("Select a spell to see what it does.")));
	const int64 Chosen = Third->GetPayload().Id;
	TestEqual(TEXT("the third row carries its spell's id"), Chosen, Spells[2].SpellId);
	Third->OnClicked.Broadcast();
	TestTrue(TEXT("a click selects the row"), Third->IsSelected());
	TestEqual(TEXT("and shows its spell's name"), DetailName->GetText().ToString(), Spells[2].Name);
	TestEqual(TEXT("its school and level"), DetailMeta->GetText().ToString(), FString(TEXT("Item, level III")));
	TestEqual(TEXT("and what it does"), DetailBody->GetText().ToString(), Spells[2].Description);
	int32 SelectedCount = 0;
	for (int32 Index = 0; Index < Rows->GetChildrenCount(); ++Index)
	{
		const UAcUiListRow* Row = Cast<UAcUiListRow>(Rows->GetChildAt(Index));
		SelectedCount += Row != nullptr && Row->IsSelected() ? 1 : 0;
	}
	TestEqual(TEXT("one row is selected"), SelectedCount, 1);

	// A snapshot that puts the spell first (renamed into a line the book lists first): its new slot is the selected one.
	TArray<FAcMagicSpellValue> Reordered = Spells;
	const FString Renamed(TEXT("Arc Bolt I"));
	Reordered[2].Name = Renamed;
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Reordered));
	const UAcUiListRow* Moved = FindShownRow(*Rows, Chosen);
	TestTrue(TEXT("after a new snapshot the spell's new row is selected"), Moved != nullptr && Moved->IsSelected() &&
		Moved == AcMagicWidgetTests::FindRow(*Magic, TEXT("MagicSpellRow0")));
	TestFalse(TEXT("and its old slot is not"), Third->IsSelected());
	TestEqual(TEXT("the detail stays with it"), DetailName->GetText().ToString(), Renamed);

	// A search that hides it keeps the selection, and one that shows it again marks its row.
	UAcUiTextField* Search = Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch")));
	AcMagicWidgetTests::Type(*Search, TEXT("spell 4"));
	TestNull(TEXT("a search can hide the selected spell"), FindShownRow(*Rows, Chosen));
	TestEqual(TEXT("its detail stays"), DetailName->GetText().ToString(), Renamed);
	AcMagicWidgetTests::Type(*Search, TEXT(""));
	const UAcUiListRow* Back = FindShownRow(*Rows, Chosen);
	TestTrue(TEXT("cleared, its row is selected again"), Back != nullptr && Back->IsSelected());

	// It leaves the book: the selection clears.
	TArray<FAcMagicSpellValue> Without = Spells;
	Without.RemoveAt(2);
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Without));
	bool bAnySelected = false;
	for (int32 Index = 0; Index < Rows->GetChildrenCount(); ++Index)
	{
		const UAcUiListRow* Row = Cast<UAcUiListRow>(Rows->GetChildAt(Index));
		bAnySelected = bAnySelected || (Row != nullptr && Row->IsSelected());
	}
	TestFalse(TEXT("when the spell leaves the book no row is selected"), bAnySelected);
	TestEqual(TEXT("and the detail asks for a choice again"), DetailMeta->GetText().ToString(),
		FString(TEXT("Select a spell to see what it does.")));
	AcMagicWidgetTests::Type(*Search, TEXT(""));
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), TArray<FAcMagicSpellValue>(Spells));
	const UAcUiListRow* Returned = FindShownRow(*Rows, Chosen);
	TestTrue(TEXT("nor does it come back selected with the spell"), Returned != nullptr && !Returned->IsSelected());
	return true;
}

// Rows are pooled by slot: a new search, a filter and a new snapshot rebind the same row objects
// (MagicSpellRow<n>) to their new spells rather than constructing rows, and a slot a shorter list
// does not use is collapsed, not removed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicRowsReusedAcrossSearchTest,
	"Mattekar.UI.Magic.RowsReusedAcrossSearch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicRowsReusedAcrossSearchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcMagicWidgetTests::ShownRows;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(12));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	const UScrollBox* Rows = Cast<UScrollBox>(Magic->WidgetTree->FindWidget(TEXT("SpellRows")));
	UAcUiTextField* Search = Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch")));
	if (!TestTrue(TEXT("Magic has its rows and search"), Rows && Search))
	{
		return false;
	}
	TArray<UWidget*> Before;
	for (int32 Index = 0; Index < Rows->GetChildrenCount(); ++Index)
	{
		Before.Add(Rows->GetChildAt(Index));
	}
	TestEqual(TEXT("twelve rows"), Before.Num(), 12);
	UAcUiListRow* First = AcMagicWidgetTests::FindRow(*Magic, TEXT("MagicSpellRow0"));
	TestTrue(TEXT("named by slot"), First != nullptr && First == Before[0]);
	TestEqual(TEXT("showing the first spell"), First->GetCellText(1).ToString(), FString(TEXT("Test spell 0")));

	AcMagicWidgetTests::Type(*Search, TEXT("spell 1"));
	// "Test spell 1", "10" and "11".
	TestEqual(TEXT("the search shows its three matches"), ShownRows(*Rows), 3);
	TestEqual(TEXT("in the same slots"), First->GetCellText(1).ToString(), FString(TEXT("Test spell 1")));
	TestEqual(TEXT("carrying the new spell's id"), First->GetPayload().Id, static_cast<int64>(1001));
	TestEqual(TEXT("its tooltip too"), UAcTooltipWidget::GetText(First).ToString(),
		FString(TEXT("Test spell 1\nWhat test spell 1 does.")));
	AcMagicWidgetTests::Type(*Search, TEXT("spell 1"));
	AcMagicWidgetTests::Type(*Search, TEXT(""));
	Magic->SetFilter(true, 2, false);
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(12));
	TArray<UWidget*> After;
	for (int32 Index = 0; Index < Rows->GetChildrenCount(); ++Index)
	{
		After.Add(Rows->GetChildAt(Index));
	}
	TestTrue(TEXT("after searches, a filter and a snapshot the list holds the same row objects"), Before == After);
	// School 2 is every fifth spell from the second: 1, 6 and 11.
	TestEqual(TEXT("and shows the rows the filter leaves"), ShownRows(*Rows), 9);
	TestTrue(TEXT("the row names are still their slots"), Before[11]->GetFName() == FName(TEXT("MagicSpellRow11")));
	return true;
}

// The school and level check boxes (MagicSchool<n>, MagicLevel<n>) are kit check boxes: a school
// and a level off hide their spells together (a spell shows when its school and its level are
// both on), with the search on top; each box carries its school or level in its payload.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicFiltersCombineTest,
	"Mattekar.UI.Magic.FiltersCombine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicFiltersCombineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcMagicWidgetTests::ShownRows;
	using AcMagicWidgetTests::Toggle;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	// 40 spells: each school 8 times, each level 5 times.
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(40));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	const UScrollBox* Rows = Cast<UScrollBox>(Magic->WidgetTree->FindWidget(TEXT("SpellRows")));
	UAcUiCheckBox* War = Cast<UAcUiCheckBox>(Magic->WidgetTree->FindWidget(TEXT("MagicSchool1")));
	UAcUiCheckBox* Life = Cast<UAcUiCheckBox>(Magic->WidgetTree->FindWidget(TEXT("MagicSchool2")));
	UAcUiCheckBox* LevelOne = Cast<UAcUiCheckBox>(Magic->WidgetTree->FindWidget(TEXT("MagicLevel1")));
	if (!TestTrue(TEXT("the filters are kit check boxes under their tooling names"), Rows && War && Life && LevelOne))
	{
		return false;
	}
	for (int32 School = 1; School <= 5; ++School)
	{
		TestNotNull(FString::Printf(TEXT("MagicSchool%d"), School), Cast<UAcUiCheckBox>(
			Magic->WidgetTree->FindWidget(FName(*FString::Printf(TEXT("MagicSchool%d"), School)))));
	}
	for (int32 Level = 1; Level <= 8; ++Level)
	{
		TestNotNull(FString::Printf(TEXT("MagicLevel%d"), Level), Cast<UAcUiCheckBox>(
			Magic->WidgetTree->FindWidget(FName(*FString::Printf(TEXT("MagicLevel%d"), Level)))));
	}
	TestEqual(TEXT("War is labelled"), War->GetLabel().ToString(), FString(TEXT("War")));
	TestEqual(TEXT("level one in its numeral"), LevelOne->GetLabel().ToString(), FString(TEXT("I")));
	TestTrue(TEXT("its payload names the school"), War->GetPayload().Key == TEXT("School") && War->GetPayload().Id == 1);
	TestTrue(TEXT("every box starts checked"), War->IsChecked() && Life->IsChecked() && LevelOne->IsChecked());
	TestEqual(TEXT("every spell shows"), ShownRows(*Rows), 40);

	// How many of the 40 spells a combination of filters and a search leaves.
	const auto Leaves = [](TFunctionRef<bool(const FAcMagicSpellValue&)> Shows)
	{
		int32 Count = 0;
		for (const FAcMagicSpellValue& Spell : AcMagicWidgetTests::LearnedSpells(40))
		{
			Count += Shows(Spell) ? 1 : 0;
		}
		return Count;
	};
	Toggle(*War);
	TestEqual(TEXT("War off hides its 8 spells"), ShownRows(*Rows), 32);
	Toggle(*LevelOne);
	TestEqual(TEXT("level I off as well hides the level I spells War left"), ShownRows(*Rows),
		Leaves([](const FAcMagicSpellValue& Spell) { return Spell.School != 1 && Spell.Level != 1; }));
	Toggle(*Life);
	TestEqual(TEXT("each filter hides its spells whatever the others hide"), ShownRows(*Rows),
		Leaves([](const FAcMagicSpellValue& Spell) { return Spell.School != 1 && Spell.School != 2 && Spell.Level != 1; }));
	AcMagicWidgetTests::Type(*Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch"))), TEXT("spell 3"));
	TestEqual(TEXT("and the search narrows what the filters leave"), ShownRows(*Rows),
		Leaves([](const FAcMagicSpellValue& Spell)
		{
			return Spell.School != 1 && Spell.School != 2 && Spell.Level != 1 && Spell.Name.Contains(TEXT("spell 3"));
		}));
	Toggle(*War);
	Toggle(*Life);
	Toggle(*LevelOne);
	AcMagicWidgetTests::Type(*Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch"))), TEXT(""));
	TestEqual(TEXT("every filter back on shows every spell"), ShownRows(*Rows), 40);
	return true;
}

// A state block stands in for a list with nothing to show: no learned spells, nothing matching
// the search and filters (with an action that clears them), no active effects, and magic
// unavailable, each with its kind and words; the header and paging go with the rows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicEmptyStatesTest,
	"Mattekar.UI.Magic.EmptyStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicEmptyStatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcMagicWidgetTests::ShownRows;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), TArray<FAcMagicSpellValue>());
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	UAcUiStateBlock* SpellState = Cast<UAcUiStateBlock>(Magic->WidgetTree->FindWidget(TEXT("MagicSpellState")));
	UAcUiStateBlock* EffectState = Cast<UAcUiStateBlock>(Magic->WidgetTree->FindWidget(TEXT("MagicEffectState")));
	const UScrollBox* Rows = Cast<UScrollBox>(Magic->WidgetTree->FindWidget(TEXT("SpellRows")));
	const UWidget* Header = Magic->WidgetTree->FindWidget(TEXT("MagicSpellHeader"));
	const UWidget* Controls = Magic->WidgetTree->FindWidget(TEXT("SpellControls"));
	if (!TestTrue(TEXT("Magic has its state blocks, rows and header"), SpellState && EffectState && Rows && Header &&
		Controls))
	{
		return false;
	}
	const auto Expect = [this](const UAcUiStateBlock* State, const TCHAR* When, EAcUiStateKind Kind, const TCHAR* Title)
	{
		TestTrue(FString::Printf(TEXT("%s: the state block shows"), When), State->IsVisible());
		TestTrue(FString::Printf(TEXT("%s: of its kind"), When), State->GetKind() == Kind);
		TestEqual(FString::Printf(TEXT("%s: saying so"), When), State->GetTitle().ToString(), FString(Title));
		TestFalse(FString::Printf(TEXT("%s: with a line of detail"), When), State->GetDetail().IsEmpty());
	};
	Expect(SpellState, TEXT("no learned spells"), EAcUiStateKind::Empty, TEXT("No learned spells"));
	TestFalse(TEXT("no learned spells: no action"), SpellState->GetActionButton() != nullptr &&
		SpellState->GetActionButton()->IsVisible());
	TestFalse(TEXT("no learned spells: no header"), Header->IsVisible());
	TestFalse(TEXT("no learned spells: nothing to search or filter"), Controls->IsVisible());
	TestFalse(TEXT("nor any count line of its own (no \"0 spells\")"),
		Magic->WidgetTree->FindWidget(TEXT("SpellPaging"))->IsVisible());
	Magic->SetActiveTabForVerification(1);
	Expect(EffectState, TEXT("no active effects"), EAcUiStateKind::Empty, TEXT("No active effects"));
	TestFalse(TEXT("no active effects: no filter to pick"), Magic->WidgetTree->FindWidget(TEXT("MagicEffectFilter"))->IsVisible());
	FAcMagicSnapshotState SpellbookOnly;
	SpellbookOnly.bValid = true;
	SpellbookOnly.bSpellbookOnly = true;
	SpellbookOnly.PlayerIid = static_cast<uint32>(Domain->GetModel()->GetPlayerObjectId());
	SpellbookOnly.Generation = static_cast<uint64>(Domain->GetModel()->GetGeneration() + 1);
	FAcMagicSpellState& NativeSpell = SpellbookOnly.Spells.AddDefaulted_GetRef();
	NativeSpell.SpellId = 1000;
	NativeSpell.School = 1;
	NativeSpell.IconPowerLevel = 1;
	NativeSpell.bLearned = true;
	NativeSpell.Name = TEXT("Native test spell");
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, SpellbookOnly);
	Expect(EffectState, TEXT("spellbook-only effects"), EAcUiStateKind::Unavailable, TEXT("Active effects are unavailable"));
	Magic->SetActiveTabForVerification(0);
	TestEqual(TEXT("spellbook-only update still shows the learned spell"), ShownRows(*Rows), 1);

	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(3));
	TestFalse(TEXT("with spells the state block goes"), SpellState->IsVisible());
	TestTrue(TEXT("and the header comes"), Header->IsVisible());
	AcMagicWidgetTests::Type(*Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch"))), TEXT("zzz"));
	Expect(SpellState, TEXT("no match"), EAcUiStateKind::Empty, TEXT("No matching spells"));
	TestEqual(TEXT("no match: no rows"), ShownRows(*Rows), 0);
	TestTrue(TEXT("no match: the search and filters stay to change"), Controls->IsVisible());
	UAcUiButton* Clear = Cast<UAcUiButton>(AcUiKitChrome::Resolve(*Magic->WidgetTree, Magic->GetWindowFrame(),
		TEXT("MagicSpellState/Action")));
	if (!TestTrue(TEXT("no match: an action clears them"), Clear != nullptr && Clear->IsVisible() &&
		Clear->GetLabel().ToString() == TEXT("Clear search and filters")))
	{
		return false;
	}
	Magic->SetFilter(false, 2, false);
	Clear->OnClicked.Broadcast();
	TestEqual(TEXT("the action shows every spell again"), ShownRows(*Rows), 3);
	TestTrue(TEXT("with the search emptied"), Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch")))
		->GetText().IsEmpty());
	TestTrue(TEXT("and every filter checked"), Cast<UAcUiCheckBox>(Magic->WidgetTree->FindWidget(TEXT("MagicLevel2")))
		->IsChecked());
	TestFalse(TEXT("and the state block gone"), SpellState->IsVisible());

	FAcUiModelTestAccess::SetMagicUnavailable(*Domain->GetModel(), TEXT("The game is not connected."));
	Expect(SpellState, TEXT("unavailable"), EAcUiStateKind::Unavailable, TEXT("Magic is unavailable"));
	TestEqual(TEXT("unavailable: the detail is the reason"), SpellState->GetDetail().ToString(),
		FString(TEXT("The game is not connected.")));
	TestFalse(TEXT("unavailable: nothing to search"), Controls->IsVisible());
	Magic->SetActiveTabForVerification(1);
	Expect(EffectState, TEXT("unavailable effects"), EAcUiStateKind::Unavailable, TEXT("Magic is unavailable"));
	return true;
}

// Magic's size comes from the panel registry (540x650), and it resizes by its frame's grip, even
// with the HUD locked: it grows, and a drag past the minimum holds it at the registry's minimum
// (today's size). There its text fits, at Text Scale 1.0 and 1.5: nothing is cut off (a name too
// long for its column ends in its ellipsis, which is not overflow).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicResizableAtRegistryMinimumTest,
	"Mattekar.UI.Magic.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Magic"));
	if (!TestNotNull(TEXT("Magic has a registry row"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("its default size is 540x650"), Descriptor->DefaultSize.Equals(FVector2D(540.0, 650.0)));
	TestTrue(TEXT("and so is its minimum"), Descriptor->MinSize.Equals(FVector2D(540.0, 650.0)));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize and overflow checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicSpellValue> Spells = AcMagicWidgetTests::LearnedSpells(30);
	Spells[0].Name = TEXT("Aura of Blood Drinker Self VIII of the Very Long Spell Name");
	TArray<FAcMagicEffectValue> Effects;
	FAcMagicEffectValue& Effect = Effects.AddDefaulted_GetRef();
	Effect.RawEnchantmentId = 700;
	Effect.Name = TEXT("Test effect");
	Effect.Lifetime = EAcMagicEffectLifetime::Timed;
	Effect.RemainingSeconds = 3599999.0f;
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells), MoveTemp(Effects));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	UAcHudPanel* Panel = Magic;
	AcMagicWidgetTests::Paint(Viewport);
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(TEXT("Magic is resizable"), Magic->GetHudPanelDiagnostics().bResizable);
	TestTrue(FString::Printf(TEXT("at its registry size (%s)"), *Size.ToString()),
		Magic->GetResizableSize(Size) && Size.Equals(Descriptor->DefaultSize, 0.5));
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Magic->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));

	// Drag the grip with the HUD locked (a framed window's grip is always live).
	const auto DragGrip = [this, Magic, Panel](const FVector2D& Delta)
	{
		FAcHudPanelResizeFacts Grip;
		TSharedPtr<SWidget> Unused;
		if (!Magic->FindLayoutResizePoint(Grip, Unused))
		{
			AddError(TEXT("no grip to drag"));
			return;
		}
		const FGeometry& Geometry = Magic->GetCachedGeometry();
		const FVector2D Release = Grip.PressScreen + Delta * Grip.LayoutScale;
		Panel->NativeOnPreviewMouseButtonDown(Geometry, AcMagicWidgetTests::LeftButton(Grip.PressScreen, true));
		Panel->NativeOnMouseMove(Geometry, AcMagicWidgetTests::LeftButton(Release, true, true));
		Panel->NativeOnMouseButtonUp(Geometry, AcMagicWidgetTests::LeftButton(Release, false));
	};
	DragGrip(FVector2D(80.0, 60.0));
	Magic->GetResizableSize(Size);
	TestTrue(FString::Printf(TEXT("the grip grows the window (%s)"), *Size.ToString()),
		Size.Equals(Descriptor->DefaultSize + FVector2D(80.0, 60.0), 0.5));
	AcMagicWidgetTests::Paint(Viewport);
	DragGrip(FVector2D(-200.0, -200.0));
	Magic->GetResizableSize(Size);
	TestTrue(FString::Printf(TEXT("and a drag past the minimum holds it there (%s)"), *Size.ToString()),
		Size.Equals(Descriptor->MinSize, 0.5));

	// At the minimum, both tabs at both Text Scales: no text is cut off.
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		for (const int32 Tab : {0, 1})
		{
			Magic->SetActiveTabForVerification(Tab);
			AcMagicWidgetTests::Paint(Viewport);
			bool bElided = false;
			for (const FAcUiTextRun& Run : AcMagicWidgetTests::ShownText(*Magic))
			{
				bElided = bElided || Run.bElided;
				TestEqual(FString::Printf(TEXT("Text Scale %.1f, tab %d: '%s' is not cut off"), Scale, Tab, *Run.Text),
					Run.OverflowPx, 0);
			}
			if (Tab == 0)
			{
				TestTrue(FString::Printf(TEXT("Text Scale %.1f: the long spell name ends in its ellipsis"), Scale), bElided);
			}
		}
	}
	return true;
}

// Magic's rendered text is player text: no developer leak, jargon or all-caps word on either tab,
// in the empty, populated, no-match and unavailable states (the text check's advisory rules are
// asserted for Magic, ADR 0046 P3-05).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicTextCheckCleanTest,
	"Mattekar.UI.Magic.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicEffectValue> Effects;
	for (const EAcMagicEffectClassification Kind : {EAcMagicEffectClassification::Beneficial,
		EAcMagicEffectClassification::Harmful, EAcMagicEffectClassification::Unclassified})
	{
		FAcMagicEffectValue& Effect = Effects.AddDefaulted_GetRef();
		Effect.RawEnchantmentId = 700 + Effects.Num();
		Effect.Classification = Kind;
		Effect.Lifetime = EAcMagicEffectLifetime::Timed;
		Effect.RemainingSeconds = 1234.0f;
		Effect.Name = TEXT("Test effect");
		Effect.Description = TEXT("What the effect does.");
	}
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), TArray<FAcMagicSpellValue>());
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	const auto Check = [this, Magic, &Viewport](const TCHAR* When)
	{
		for (const int32 Tab : {0, 1})
		{
			Magic->SetActiveTabForVerification(Tab);
			AcMagicWidgetTests::Paint(Viewport);
			int32 Runs = 0;
			for (const FAcUiTextRun& Run : AcMagicWidgetTests::ShownText(*Magic))
			{
				++Runs;
				for (const FAcUiTextFinding& Finding : Run.Findings)
				{
					AddError(FString::Printf(TEXT("%s, tab %d: '%s' is flagged %s ('%s')"), When, Tab, *Run.Text,
						*Finding.Rule.ToString(), *Finding.Match));
				}
			}
			TestTrue(FString::Printf(TEXT("%s, tab %d: the check read Magic's text (%d runs)"), When, Tab, Runs), Runs > 3);
		}
	};
	Check(TEXT("empty"));
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(8), TArray<FAcMagicEffectValue>(Effects));
	Magic->ActivateRow(1002, false);
	Magic->ActivateRow(702, true);
	Check(TEXT("populated"));
	AcMagicWidgetTests::Type(*Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch"))), TEXT("zzz"));
	Check(TEXT("no match"));
	for (const TCHAR* Reason : {TEXT("The game is not connected."), TEXT("Your spellbook has not arrived yet."),
		TEXT("Your spellbook could not be read. It will show again with the next update.")})
	{
		FAcUiModelTestAccess::SetMagicUnavailable(*Domain->GetModel(), Reason);
		Check(Reason);
	}
	return true;
}

// ADR 0046 P3-14c: the model finds a spell's catalog definition and its effects by id, and says how one of
// an item's spells stands: an item's own spell is active while the item sustains its effect on the player
// (never "inactive" otherwise); an enchantment on the item (listed with the active flag) is active, timed
// by the longest matching timed effect when the item is wielded.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicModelFindSpellTest,
	"Mattekar.UI.Magic.Model.FindSpell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicModelFindSpellTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr int64 Ring = 0x80001111;
	constexpr int64 Sword = 0x80002222;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	UAcMagicModel& Model = *Domain->GetModel();
	TestEqual(TEXT("the model is version 2"), Model.GetMagicModelVersion(), 2);
	TArray<FAcMagicSpellValue> Spells = AcMagicWidgetTests::LearnedSpells(2);
	FAcMagicSpellValue& Cantrip = Spells.AddDefaulted_GetRef();
	Cantrip.SpellId = 0x841;
	Cantrip.Name = TEXT("Major Flame Ward");
	FAcMagicSpellValue& Aura = Spells.AddDefaulted_GetRef();
	Aura.SpellId = 0x5CE;
	Aura.Name = TEXT("Impenetrability VI");
	TArray<FAcMagicEffectValue> Effects;
	FAcMagicEffectValue& Worn = Effects.AddDefaulted_GetRef();
	Worn.SpellId = 0x841;
	Worn.SourceObjectId = Ring;
	Worn.Lifetime = EAcMagicEffectLifetime::SourceSustained;
	for (const float Remaining : {120.0f, 900.0f})
	{
		FAcMagicEffectValue& Timed = Effects.AddDefaulted_GetRef();
		Timed.SpellId = 0x5CE;
		Timed.SourceObjectId = 0x50000001;
		Timed.Lifetime = EAcMagicEffectLifetime::Timed;
		Timed.DurationSeconds = 1800.0f;
		Timed.RemainingSeconds = Remaining;
	}
	FAcUiModelTestAccess::SetMagic(Model, MoveTemp(Spells), MoveTemp(Effects));

	const FAcMagicSpellValue* Found = Model.FindSpell(0x841);
	TestTrue(TEXT("a definition the spellbook does not list is found by id"),
		Found != nullptr && Found->Name == TEXT("Major Flame Ward"));
	TestNull(TEXT("an id the channel has no name for is not"), Model.FindSpell(0x999));
	TestEqual(TEXT("layered effects are all found"), Model.FindEffects(0x5CE).Num(), 2);
	TestEqual(TEXT("an id with no effect has none"), Model.FindEffects(1000).Num(), 0);

	const FAcItemSpellStatus Own = Model.DescribeItemSpell(Ring, 0x841, true);
	TestTrue(TEXT("a worn item's cantrip is active by the effect it sustains"),
		!Own.bEnchantment && Own.Spell == Found && Own.Activity == EAcItemSpellActivity::Active && !Own.bTimed);
	TestTrue(TEXT("another item with the same spell is not known to be working"),
		Model.DescribeItemSpell(Sword, 0x841, true).Activity == EAcItemSpellActivity::Unknown);

	const FAcItemSpellStatus Wielded = Model.DescribeItemSpell(Sword, 0x800005CE, true);
	TestTrue(TEXT("an enchantment on a wielded item is active with the longest timer"),
		Wielded.bEnchantment && Wielded.SpellId == 0x5CE && Wielded.Activity == EAcItemSpellActivity::Active &&
		Wielded.bTimed && Wielded.RemainingSeconds == 900.0f);
	const FAcItemSpellStatus Packed = Model.DescribeItemSpell(Sword, 0x800005CE, false);
	TestTrue(TEXT("on an item in the pack it is active without a timer"),
		Packed.Activity == EAcItemSpellActivity::Active && !Packed.bTimed);
	const FAcItemSpellStatus Unnamed = Model.DescribeItemSpell(Sword, 0x80000999, false);
	TestTrue(TEXT("an enchantment the channel has no name for is still active, unnamed"),
		Unnamed.Spell == nullptr && Unnamed.SpellId == 0x999 && Unnamed.Activity == EAcItemSpellActivity::Active);
	return true;
}

// #2190 S1: a bridge snapshot's effect carries its spell category and power level into the model (an effect
// pin keys on the category), and a change of either alone is an effect change, not a catalog-only one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSnapshotCategoryTest,
	"Mattekar.UI.Magic.Model.SnapshotCarriesCategoryAndPowerLevel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSnapshotCategoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	UAcMagicModel& Model = *Domain->GetModel();
	FAcMagicSnapshotState Snapshot;
	Snapshot.bValid = true;
	Snapshot.bComplete = true;
	Snapshot.PlayerIid = 0x50000001u;
	Snapshot.Generation = 1;
	FAcMagicSpellState& Spell = Snapshot.Spells.AddDefaulted_GetRef();
	Spell.SpellId = 0x532;
	Spell.IconId = 0x06001234;
	Spell.IconPowerLevel = 4;
	Spell.Category = 1;
	Spell.Power = 150;
	Spell.ScarabLevel = 4;
	Spell.bLearned = true;
	Spell.Name = TEXT("Strength Self IV");
	FAcMagicEffectState& Effect = Snapshot.Effects.AddDefaulted_GetRef();
	Effect.RawEnchantmentId = 0x10532;
	Effect.SpellId = 0x532;
	Effect.SourceIid = 0x50000001u;
	Effect.Category = 1;
	Effect.PowerLevel = 150;
	Effect.bHelpful = true;
	Effect.bTimed = true;
	Effect.DurationSeconds = 1800.0f;
	Effect.RemainingSeconds = 1700.0f;
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot);
	const TArray<FAcMagicEffectValue>& Effects = Model.GetEffectValues();
	if (!TestEqual(TEXT("the effect is in the model"), Effects.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("its category is carried"), Effects[0].Category, int64{1});
	TestEqual(TEXT("its power level is carried"), Effects[0].PowerLevel, 150);
	TestEqual(TEXT("and is not the scarab level"), Effects[0].ScarabLevel, 4);

	// A recast at another power in the same category changes only the power level: an effect change.
	Snapshot.Generation = 2;
	Snapshot.Effects[0].PowerLevel = 200;
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot);
	TestEqual(TEXT("the new power level is carried"), Model.GetEffectValues()[0].PowerLevel, 200);
	TestFalse(TEXT("a power level change is not catalog-only"), Model.WasLastChangeCatalogOnly());
	Snapshot.Generation = 3;
	Snapshot.Effects[0].Category = 2;
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot);
	TestEqual(TEXT("the new category is carried"), Model.GetEffectValues()[0].Category, int64{2});
	TestFalse(TEXT("a category change is not catalog-only"), Model.WasLastChangeCatalogOnly());
	return true;
}

// #2370: the bridge republishes the Magic snapshot only on a change, stamped with the client clock its
// countdowns were taken at. A reader that starts later (a PIE restart) ages them by the frame's clock: a
// timed effect observed 60 s before the read shows its time left less 60 s, not the full time again; a
// source-sustained one has no countdown either way. With no stamp, or no clock, they count from the read;
// a stamped read with no clock is aged once by the first frame that brings one (#2387).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicLateReaderAgesCountdownsTest,
	"Mattekar.UI.Magic.Model.LateReaderAgesCountdowns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicLateReaderAgesCountdownsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMagicWidgetParts;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	constexpr double CastClock = 305000000.0;
	constexpr float Remaining = 1799.5f;
	FAcMagicSnapshotState Snapshot;
	Snapshot.bValid = true;
	Snapshot.bComplete = true;
	Snapshot.PlayerIid = 0x50000001u;
	Snapshot.Generation = 1;
	Snapshot.bObservedTimeValid = true;
	Snapshot.ObservedClientMs = AcBridge_ClientClockMs(CastClock);
	for (const uint32 SpellId : {0x532u, 0x533u})
	{
		FAcMagicSpellState& Spell = Snapshot.Spells.AddDefaulted_GetRef();
		Spell.SpellId = SpellId;
		Spell.bLearned = true;
		Spell.Name = SpellId == 0x532u ? TEXT("Strength Self IV") : TEXT("Item cantrip");
	}
	FAcMagicEffectState& Timed = Snapshot.Effects.AddDefaulted_GetRef();
	Timed.RawEnchantmentId = 0x10532;
	Timed.SpellId = 0x532;
	Timed.bHelpful = true;
	Timed.bTimed = true;
	Timed.DurationSeconds = 1800.0f;
	Timed.RemainingSeconds = Remaining;
	FAcMagicEffectState& Sustained = Snapshot.Effects.AddDefaulted_GetRef();
	Sustained.RawEnchantmentId = 0x10533;
	Sustained.SpellId = 0x533;
	Sustained.SourceIid = 0x80000001u;
	Sustained.bHelpful = true;
	Sustained.bSourceSustained = true;

	// The reader starts 60 s after the client took the countdowns.
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot, TOptional<double>(CastClock + 60.0));
	const float Elapsed = Domain->GetEffectElapsedSeconds();
	TestTrue(TEXT("the countdowns are 60 s old, not new"), Elapsed >= 59.99f && Elapsed < 62.0f);
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	Magic->SetActiveTabForVerification(1);
	const UAcUiListRow* TimedRow = nullptr;
	const UAcUiListRow* SustainedRow = nullptr;
	for (const TCHAR* Name : {TEXT("MagicEffectRow0"), TEXT("MagicEffectRow1")})
	{
		const UAcUiListRow* Row = AcMagicWidgetTests::FindRow(*Magic, Name);
		if (Row != nullptr && Row->GetCellText(EffectName).ToString() == TEXT("Strength Self IV"))
		{
			TimedRow = Row;
		}
		else if (Row != nullptr)
		{
			SustainedRow = Row;
		}
	}
	if (!TestTrue(TEXT("Effects lists both"), TimedRow && SustainedRow))
	{
		return false;
	}
	const FString TimeLeft = TimedRow->GetCellText(EffectRemaining).ToString();
	TestEqual(TEXT("the timed row shows its time left less the 60 s"), TimeLeft,
		DurationText(Remaining - Domain->GetEffectElapsedSeconds()).ToString());
	TestNotEqual(TEXT("not the full time left"), TimeLeft, DurationText(Remaining).ToString());
	TestTrue(TEXT("the sustained row has no countdown"), SustainedRow->GetCellText(EffectRemaining).IsEmpty());
	TestTrue(TEXT("and stays source-sustained"),
		Domain->GetModel()->GetEffectValues().ContainsByPredicate([](const FAcMagicEffectValue& Effect)
		{
			return Effect.Lifetime == EAcMagicEffectLifetime::SourceSustained && Effect.RemainingSeconds == 0.0f;
		}));

	// A stamp newer than the frame's clock (the frame lags the publish) is age 0, never ~49 days.
	Snapshot.Generation = 2;
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot, TOptional<double>(CastClock - 0.5));
	TestTrue(TEXT("a lagging frame ages nothing"), Domain->GetEffectElapsedSeconds() < 2.0f);
	// No clock, or no stamp: count from the read, as before.
	Snapshot.Generation = 3;
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot);
	TestTrue(TEXT("without the frame's clock the countdowns count from the read"), Domain->GetEffectElapsedSeconds() < 2.0f);
	Snapshot.Generation = 4;
	Snapshot.bObservedTimeValid = false;
	Snapshot.ObservedClientMs = 0u;
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot, TOptional<double>(CastClock + 60.0));
	TestTrue(TEXT("without the stamp too"), Domain->GetEffectElapsedSeconds() < 2.0f);
	FAcUiModelTestAccess::AgeMagicEffects(*Domain, CastClock + 60.0);
	TestTrue(TEXT("an unstamped read is never aged by a later clock"), Domain->GetEffectElapsedSeconds() < 2.0f);

	// #2387: read with no clock, then a later frame brings one (the snapshot unchanged): aged once, by that frame.
	Snapshot.Generation = 5;
	Snapshot.bObservedTimeValid = true;
	Snapshot.ObservedClientMs = AcBridge_ClientClockMs(CastClock);
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot);
	TestTrue(TEXT("a clockless read counts from the read"), Domain->GetEffectElapsedSeconds() < 2.0f);
	FAcUiModelTestAccess::AgeMagicEffects(*Domain, CastClock + 60.0);
	const float AgedOnce = Domain->GetEffectElapsedSeconds();
	TestTrue(TEXT("the first frame with a clock ages it 60 s"), AgedOnce >= 59.99f && AgedOnce < 62.0f);
	TestEqual(TEXT("aging keeps the generation"), Domain->GetModel()->GetGeneration(), int64{5});
	TestTrue(TEXT("a sustained effect stays sustained, with no countdown"),
		Domain->GetModel()->GetEffectValues().ContainsByPredicate([](const FAcMagicEffectValue& Effect)
		{
			return Effect.Lifetime == EAcMagicEffectLifetime::SourceSustained && Effect.RemainingSeconds == 0.0f;
		}));
	FAcUiModelTestAccess::AgeMagicEffects(*Domain, CastClock + 600.0);
	TestTrue(TEXT("only once: later frames leave it to count down"), Domain->GetEffectElapsedSeconds() < 62.0f);

	// A clock behind the stamp (the frame lags the publish) never moves the basis later than the read.
	Snapshot.Generation = 6;
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot);
	const double ReadBasis = Domain->GetModel()->GetObservedSeconds();
	FAcUiModelTestAccess::AgeMagicEffects(*Domain, CastClock - 0.5);
	TestTrue(TEXT("a lagging clock keeps the read's basis"),
		FMath::Abs(Domain->GetModel()->GetObservedSeconds() - ReadBasis) < 0.001);

	// Effects gone unavailable before a clock came: nothing to age.
	Snapshot.Generation = 7;
	FAcUiModelTestAccess::ApplyMagicSnapshot(*Domain, Snapshot);
	FAcUiModelTestAccess::SetMagicUnavailable(*Domain->GetModel(), TEXT("Your spellbook has not arrived yet."));
	const double UnavailableBasis = Domain->GetModel()->GetObservedSeconds();
	FAcUiModelTestAccess::AgeMagicEffects(*Domain, CastClock + 60.0);
	TestEqual(TEXT("an unavailable model is not aged"), Domain->GetModel()->GetObservedSeconds(), UnavailableBasis);
	return true;
}

// ADR 0046 P3-14c: an appraised item's spell names ride the Magic channel. A snapshot that changes only
// those (the learned spells and the effects as before, countdowns aside) does not re-list the open window;
// one that changes a learned spell or an effect does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicCatalogOnlyChangeTest,
	"Mattekar.UI.Magic.CatalogOnlyChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicCatalogOnlyChangeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	UAcMagicModel& Model = *Domain->GetModel();
	const TArray<FAcMagicSpellValue> Learned = AcMagicWidgetTests::LearnedSpells(4);
	FAcMagicEffectValue Effect;
	Effect.RawEnchantmentId = 0x10000 | 1000;
	Effect.SpellId = 1000;
	Effect.Lifetime = EAcMagicEffectLifetime::Timed;
	Effect.DurationSeconds = 600.0f;
	Effect.RemainingSeconds = 500.0f;
	FAcUiModelTestAccess::SetMagic(Model, TArray<FAcMagicSpellValue>(Learned), TArray<FAcMagicEffectValue>({Effect}));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	const int32 Before = Magic->GetModelApplyCountForVerification();

	// An item's spell name arrives (sorted in among the learned ones) and the effect counts down.
	TArray<FAcMagicSpellValue> WithItemSpell = Learned;
	FAcMagicSpellValue ItemSpell;
	ItemSpell.SpellId = 0x841;
	ItemSpell.Name = TEXT("Major Flame Ward");
	WithItemSpell.Insert(ItemSpell, 1);
	FAcMagicEffectValue Later = Effect;
	Later.RemainingSeconds = 490.0f;
	FAcUiModelTestAccess::SetMagic(Model, TArray<FAcMagicSpellValue>(WithItemSpell),
		TArray<FAcMagicEffectValue>({Later}));
	TestTrue(TEXT("the model reports a catalog-only change"), Model.WasLastChangeCatalogOnly());
	TestEqual(TEXT("and the window does not re-list"), Magic->GetModelApplyCountForVerification(), Before);
	TestNotNull(TEXT("the item's spell is named"), Model.FindSpell(0x841));

	// A learned spell changes: that re-lists.
	TArray<FAcMagicSpellValue> Renamed = WithItemSpell;
	Renamed[0].Name = TEXT("Renamed spell");
	FAcUiModelTestAccess::SetMagic(Model, MoveTemp(Renamed), TArray<FAcMagicEffectValue>({Later}));
	TestFalse(TEXT("a learned change is not catalog-only"), Model.WasLastChangeCatalogOnly());
	TestEqual(TEXT("and re-lists"), Magic->GetModelApplyCountForVerification(), Before + 1);

	// An effect ends: that re-lists too.
	FAcUiModelTestAccess::SetMagic(Model, TArray<FAcMagicSpellValue>(WithItemSpell));
	TestFalse(TEXT("an effect change is not catalog-only"), Model.WasLastChangeCatalogOnly());
	TestEqual(TEXT("and re-lists"), Magic->GetModelApplyCountForVerification(), Before + 2);
	return true;
}

// ADR 0035 P1 (#2191): a learned spell's row drags its spell onto the action bar -- the drag carries the
// spell, its name and that it came from the spellbook -- and an effect's row has no drag at all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSpellRowsDragTest,
	"Mattekar.UI.Magic.SpellRowsDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSpellRowsDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicEffectValue> Effects;
	FAcMagicEffectValue& Effect = Effects.AddDefaulted_GetRef();
	Effect.SpellId = 1001;
	Effect.Name = TEXT("Test spell 1");
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(3), MoveTemp(Effects));
	UAcMagicWidget* Magic = AcMagicWidgetTests::OpenMagic(*this, Viewport, *Domain);
	if (Magic == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	UAcUiListRow* Row = AcMagicWidgetTests::FindRow(*Magic, TEXT("MagicSpellRow1"));
	if (!TestNotNull(TEXT("the spellbook lists its rows"), Row))
	{
		return false;
	}
	TestTrue(TEXT("a learned spell's row can be dragged"), Row->HasDragProvider());
	const UAcSpellDragOperation* Drag = Magic->MakeSpellDrag(*Row);
	if (!TestNotNull(TEXT("and its drag is a spell drag"), Drag))
	{
		return false;
	}
	TestEqual(TEXT("carrying the row's spell"), Drag->SpellId, Row->GetPayload().Id);
	TestEqual(TEXT("and its name"), Drag->Name, FString(TEXT("Test spell 1")));
	TestTrue(TEXT("from the spellbook"), Drag->Source == EAcSpellDragSource::Spellbook &&
		Drag->SourceIndex == INDEX_NONE);
	TestFalse(TEXT("nothing has taken it yet"), Drag->bDropHandled);
	// Slate's drag detection on the row's own button starts a UMG drag of that operation, owned by
	// the Magic window (whose cancellation sees a release nothing took).
	AcMagicWidgetTests::Paint(Viewport);
	const TSharedPtr<SWidget> RowButton = Row->GetCachedWidget();
	if (TestTrue(TEXT("the row is built"), RowButton.IsValid()))
	{
		const FGeometry& RowGeometry = Row->GetCachedGeometry();
		const FVector2D Press = RowGeometry.LocalToAbsolute(RowGeometry.GetLocalSize() * 0.5f);
		const FReply Reply = RowButton->OnDragDetected(RowGeometry, AcMagicWidgetTests::LeftButton(Press, true));
		const TSharedPtr<FUMGDragDropOp> DragDrop = StaticCastSharedPtr<FUMGDragDropOp>(Reply.GetDragDropContent());
		TestTrue(TEXT("a drag past Slate's distance begins a drag and drop"), Reply.IsEventHandled() && DragDrop.IsValid());
		const UAcSpellDragOperation* Started = DragDrop.IsValid()
			? Cast<UAcSpellDragOperation>(DragDrop->GetOperation()) : nullptr;
		TestTrue(TEXT("of the row's spell"), Started != nullptr && Started->SpellId == Row->GetPayload().Id);
	}

	Magic->SetActiveTabForVerification(1);
	const UAcUiListRow* EffectRow = AcMagicWidgetTests::FindRow(*Magic, TEXT("MagicEffectRow0"));
	TestTrue(TEXT("an effect's row has no drag"), EffectRow != nullptr && !EffectRow->HasDragProvider());
	if (EffectRow != nullptr)
	{
		TestNull(TEXT("and asked anyway, makes none"), Magic->MakeSpellDrag(*EffectRow));
	}

	// A spell that leaves the book takes its drag with it (a pooled row past what is shown makes none).
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), AcMagicWidgetTests::LearnedSpells(1));
	TestNull(TEXT("a pooled row no longer shown drags nothing"), Magic->MakeSpellDrag(*Row));
	return true;
}

namespace AcMagicWidgetTests
{
	/**
	 * #2475: Magic opened and stepped through each tab, selection and filter, one paint per step. With bFastPath the
	 * paints are a persistent window that is its own invalidation root (Slate's global invalidation path: a widget
	 * that only ticks is not repainted), else a fresh offscreen window each paint, as the other settle tests.
	 */
	bool RunMagicSettleSteps(FAutomationTestBase& Test, bool bFastPath)
	{
		FHudLayoutTestViewport Viewport;
		UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
		TArray<FAcMagicSpellValue> Spells = LearnedSpells(40);
		for (FAcMagicSpellValue& Spell : Spells)
		{
			Spell.Description = TEXT("Raises the target's resistance to slashing damage for a long while, so that a ")
				TEXT("description runs over several lines in the detail pane and has to wrap on its first paint.");
		}
		TArray<FAcMagicEffectValue> Effects;
		for (int32 Index = 0; Index < 30; ++Index)
		{
			FAcMagicEffectValue& Effect = Effects.AddDefaulted_GetRef();
			Effect.RawEnchantmentId = 700 + Index;
			Effect.SpellId = 1000 + Index;
			Effect.Classification = Index % 3 == 1 ? EAcMagicEffectClassification::Harmful
				: EAcMagicEffectClassification::Beneficial;
			Effect.Name = FString::Printf(TEXT("Test effect %d"), Index);
			Effect.Description = Spells[0].Description;
		}
		FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells), MoveTemp(Effects));
		// Opened with no paint between: the first step's paint is the window's first.
		UAcMagicWidget* Magic = OpenMagic(Test, Viewport, *Domain);
		if (Magic == nullptr)
		{
			return false;
		}
		ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
		UAcUiTabStrip* Filter = nullptr;
		TArray<AcUiSettleTests::FStep> Steps;
		Steps.Add({TEXT("open on the Spellbook"), []() {}});
		Steps.Add({TEXT("select a spell"), [&]() { Magic->ActivateRow(1003, false); }});
		Steps.Add({TEXT("the Effects tab"), [&]()
		{
			Magic->SetActiveTabForVerification(1);
			Filter = Cast<UAcUiTabStrip>(Magic->WidgetTree->FindWidget(TEXT("MagicEffectFilter")));
		}});
		Steps.Add({TEXT("select an effect"), [&]() { Magic->ActivateRow(704, true); }});
		Steps.Add({TEXT("the Harmful filter"), [&]()
		{
			if (Filter != nullptr)
			{
				Filter->GetTabButton(2)->OnClicked.Broadcast();
			}
		}});
		Steps.Add({TEXT("back to the Spellbook"), [&]() { Magic->SetActiveTabForVerification(0); }});
		TUniquePtr<AcUiPointerTests::FUiPointerTestWindow> Window;
		if (bFastPath)
		{
			Window = MakeUnique<AcUiPointerTests::FUiPointerTestWindow>(Viewport.Layer, FIntPoint(1920, 1080));
			Window->Window->SetAllowFastUpdate(true);
		}
		AcUiSettleTests::CheckSteps(Test, *Magic, [&]()
		{
			if (Window.IsValid())
			{
				Window->Paint();
			}
			else
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
		}, Steps);
		return true;
	}
}

// #2475: Magic lays out on its first paint, opened and through each tab, selection and filter.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleMagicTest,
	"Mattekar.UI.Settle.Magic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleMagicTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	return AcMagicWidgetTests::RunMagicSettleSteps(*this, false);
}

// #2475's spike: the same steps painted on Slate's global invalidation (fast) path.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleMagicFastPathTest,
	"Mattekar.UI.Settle.MagicFastPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleMagicFastPathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	return AcMagicWidgetTests::RunMagicSettleSteps(*this, true);
}

#endif // WITH_DEV_AUTOMATION_TESTS
