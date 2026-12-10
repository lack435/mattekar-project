// Content and display helpers for UAcCharacterSheetWidget: applying the model, the status line, the
// tab state and the content rebuild, the state block, the pooled sections and rows, the footer, and
// the rows' rich tooltips. The per-tab builders are in AcCharacterSheetTabs.cpp (Property:
// AcCharacterSheetHousing.cpp). Split out of AcCharacterSheet.cpp; shared helpers live in
// AcCharacterSheetInternal.h.

#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcTooltipWidget.h"
#include "AcTextStyle.h"
#include "MattekarPlayerSettings.h"

#include "AcCharacterDomain.h"
#include "AcUiNumberFormat.h"
#include "AcUiClassicArt.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiRichTooltip.h"
#include "Kit/AcUiSection.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/UObjectGlobals.h"

/** A primary attribute's name for a skill's formula, or empty when the id is not one. */
static FText CharacterAttributeName(int32 Id)
{
	switch (Id)
	{
	case 1: return NSLOCTEXT("MattekarCharacter", "Strength", "Strength");
	case 2: return NSLOCTEXT("MattekarCharacter", "Endurance", "Endurance");
	case 3: return NSLOCTEXT("MattekarCharacter", "Quickness", "Quickness");
	case 4: return NSLOCTEXT("MattekarCharacter", "Coordination", "Coordination");
	case 5: return NSLOCTEXT("MattekarCharacter", "Focus", "Focus");
	case 6: return NSLOCTEXT("MattekarCharacter", "Self", "Self");
	default: return FText::GetEmpty();
	}
}

static FText CharacterXp(int64 Value)
{
	return FText::Format(NSLOCTEXT("MattekarCharacter", "XpAmount", "{0} XP"),
		FText::FromString(AcUiNumberFormat::Exact(Value)));
}

static FText CharacterSkillCredits(int32 Value)
{
	return FText::Format(NSLOCTEXT("MattekarCharacter", "SkillCreditAmount",
		"{0} {0}|plural(one=skill credit,other=skill credits)"), FText::AsNumber(Value));
}

/** The raise lines of a tooltip: XP spent, then the costs to raise by 1 and 10 (or that it is at its maximum). */
static void AddCharacterRaiseRows(FAcUiRichTooltipContent& Content, int64 InvestedXp, int64 Cost1, int64 Cost10)
{
	Content.AddSeparator();
	Content.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipXpSpent", "XP spent"), CharacterXp(InvestedXp));
	if (Cost1 <= 0)
	{
		Content.AddNote(NSLOCTEXT("MattekarCharacter", "TooltipAtMaximum", "This is at its maximum."));
		return;
	}
	Content.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipRaise1", "Raise by 1"), CharacterXp(Cost1));
	if (Cost10 > 0)
	{
		Content.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipRaise10", "Raise by 10"), CharacterXp(Cost10));
	}
}

/** "+5" / "-4,281": a signed amount with grouping. */
static FText CharacterSignedAmount(int32 Amount)
{
	return FText::Format(NSLOCTEXT("MattekarCharacter", "TooltipBuffDelta", "{0}{1}"),
		FText::FromString(Amount > 0 ? TEXT("+") : TEXT("")), FText::AsNumber(Amount));
}

FText AcCharacterSheetPrivate::SplitEffectiveText(int32 EffectiveValue, int32 HelpfulBuff, int32 HarmfulBuff)
{
	// The user's words (#1926): "(-4281) (+5) 724", harmful first, a side left out when it is zero.
	FString Text;
	if (HarmfulBuff != 0)
	{
		Text += FString::Printf(TEXT("(%s) "), *CharacterSignedAmount(HarmfulBuff).ToString());
	}
	if (HelpfulBuff != 0)
	{
		Text += FString::Printf(TEXT("(%s) "), *CharacterSignedAmount(HelpfulBuff).ToString());
	}
	Text += FText::AsNumber(EffectiveValue).ToString();
	return FText::FromString(Text);
}

EAcUiTone AcCharacterSheetPrivate::SplitEffectiveTone(int32 HelpfulBuff, int32 HarmfulBuff)
{
	// One tone per row (the kit row has one value colour): both sides read plain.
	if (HelpfulBuff != 0 && HarmfulBuff == 0)
	{
		return EAcUiTone::Positive;
	}
	if (HarmfulBuff != 0 && HelpfulBuff == 0)
	{
		return EAcUiTone::Negative;
	}
	return EAcUiTone::Normal;
}

/**
 * The value lines of a tooltip: base, then the effective value with each side's enchantments
 * ("(-3) (+35) 126", the zero side left out) when the bridge split them (v107), else base, buffs
 * (when any, in their tone) and effective.
 */
static void AddCharacterValueRows(FAcUiRichTooltipContent& Content, int32 BaseValue, int32 EffectiveValue,
	bool bSplitKnown, int32 HelpfulBuff, int32 HarmfulBuff)
{
	Content.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipBase", "Base"), FText::AsNumber(BaseValue));
	if (bSplitKnown)
	{
		Content.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipEffective", "Effective"),
			AcCharacterSheetPrivate::SplitEffectiveText(EffectiveValue, HelpfulBuff, HarmfulBuff),
			AcCharacterSheetPrivate::SplitEffectiveTone(HelpfulBuff, HarmfulBuff));
		return;
	}
	const int32 Delta = EffectiveValue - BaseValue;
	if (Delta != 0)
	{
		Content.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipBuffs", "Buffs"), CharacterSignedAmount(Delta),
			Delta > 0 ? EAcUiTone::Positive : EAcUiTone::Negative);
	}
	Content.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipEffective", "Effective"), FText::AsNumber(EffectiveValue));
}

static FText CharacterSkillClassSubtitle(EAcCharacterAdvancementClass Value)
{
	switch (Value)
	{
	case EAcCharacterAdvancementClass::Specialized:
		return NSLOCTEXT("MattekarCharacter", "SpecializedSkill", "Specialized skill");
	case EAcCharacterAdvancementClass::Trained:
		return NSLOCTEXT("MattekarCharacter", "TrainedSkill", "Trained skill");
	case EAcCharacterAdvancementClass::Untrained:
		return NSLOCTEXT("MattekarCharacter", "UntrainedSkill", "Untrained skill");
	default:
		return NSLOCTEXT("MattekarCharacter", "UnavailableSkill", "Unavailable skill");
	}
}

/** A name no object in Outer has yet: Base itself, else Base with a number. */
static FName UnusedCharacterWidgetName(UObject* Outer, const UClass* Class, const FString& Base)
{
	const FName Name(*Base);
	return FindObjectFast<UObject>(Outer, Name) == nullptr ? Name : MakeUniqueObjectName(Outer, Class, Name);
}

void UAcCharacterSheetWidget::ApplyModel()
{
	if (Content == nullptr)
	{
		return;
	}
	// #2418: every page may show something that changed; the shown one refreshes now, the others when they show.
	for (FAcCharacterSheetPageState& Page : PageStates)
	{
		Page.bStale = true;
	}
	ApplyStatus();
	RefreshTabs();
	ShowActivePage();
}

int32 UAcCharacterSheetWidget::GetVisibleRowCount() const
{
	const int32 Tab = static_cast<int32>(ActiveTab);
	return PageStates.IsValidIndex(Tab) ? PageStates[Tab].ShownRows.Num() : 0;
}

void UAcCharacterSheetWidget::MarkPageStale(EAcCharacterSheetTab Tab)
{
	if (PageStates.IsValidIndex(static_cast<int32>(Tab)))
	{
		PageStates[static_cast<int32>(Tab)].bStale = true;
	}
}

void UAcCharacterSheetWidget::ShowActivePage()
{
	const int32 Tab = static_cast<int32>(ActiveTab);
	if (!Pages.IsValidIndex(Tab) || !PageStates.IsValidIndex(Tab))
	{
		return;
	}
	for (int32 Index = 0; Index < Pages.Num(); ++Index)
	{
		Pages[Index]->SetVisibility(Index == Tab ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	Content = Pages[Tab];
	if (PageStates[Tab].bStale)
	{
		RebuildContent();
		return;
	}
	// The kept page shows as it was left: nothing is built, but what the tab shows changed, so its next paint
	// lays it out (#2475).
	RequestLayoutSettle();
	RefreshFooter();
}

void UAcCharacterSheetWidget::PlaceChild(UPanelWidget& Parent, UWidget& Child, const FMargin& ChildPadding)
{
	int32& Placed = PlacedCounts.FindOrAdd(&Parent, 0);
	if (Parent.GetChildAt(Placed) != &Child)
	{
		// What follows here is placed again when it comes (a moved row, a search's new order): only from here on
		// is anything taken out of the tree and rebuilt.
		for (int32 Index = Parent.GetChildrenCount() - 1; Index >= Placed; --Index)
		{
			Parent.RemoveChildAt(Index);
		}
		Parent.AddChild(&Child);
	}
	if (UVerticalBoxSlot* ChildSlot = Cast<UVerticalBoxSlot>(Child.Slot))
	{
		if (ChildSlot->GetPadding() != ChildPadding)
		{
			ChildSlot->SetPadding(ChildPadding);
		}
	}
	++Placed;
}

UTextBlock* UAcCharacterSheetWidget::PlaceTitlesText(FName Name, const FText& Text, int32 Size,
	const FLinearColor& Color, const FMargin& ChildPadding)
{
	TObjectPtr<UTextBlock>& Block = TitlesTextPool.FindOrAdd(Name);
	if (Block == nullptr)
	{
		Block = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree, Name, Text, Size, Color);
	}
	if (!Block->GetText().IdenticalTo(Text) && !Block->GetText().EqualTo(Text))
	{
		Block->SetText(Text);
	}
	Block->SetColorAndOpacity(FSlateColor(Color));
	PlaceChild(*Content, *Block, ChildPadding);
	return Block;
}

void UAcCharacterSheetWidget::ApplyStatus()
{
	if (WindowChrome == nullptr)
	{
		return;
	}
	if (Model == nullptr || !Model->IsValid() || !Model->IsComplete())
	{
		WindowChrome->SetStatus(NSLOCTEXT("MattekarCharacter", "StatusUnavailable", "Waiting for the game"),
			EAcUiTone::Warning);
		WindowChrome->SetStatusTooltip(FText::GetEmpty());
		return;
	}
	// The line rounds large XP (ADR 0018 section 8: exact on hover); the total is on Summary.
	WindowChrome->SetStatus(FText::Format(NSLOCTEXT("MattekarCharacter", "Status",
		"Level {0} | {1} unassigned XP | {2} {2}|plural(one=skill credit,other=skill credits)"),
		FText::AsNumber(Model->GetLevel()),
		FText::FromString(AcUiNumberFormat::Dense(Model->GetAvailableXp())),
		FText::AsNumber(Model->GetAvailableSkillCredits())), EAcUiTone::Normal);
	WindowChrome->SetStatusTooltip(FText::Format(NSLOCTEXT("MattekarCharacter", "StatusTooltip",
		"Unassigned XP: {0}\nTotal XP: {1}"),
		FText::FromString(AcUiNumberFormat::Exact(Model->GetAvailableXp())),
		FText::FromString(AcUiNumberFormat::Exact(Model->GetTotalXp()))));
}

void UAcCharacterSheetWidget::RefreshTabs()
{
	if (WindowChrome != nullptr && WindowChrome->GetTabStrip() != nullptr)
	{
		WindowChrome->GetTabStrip()->SetSelectedIndex(static_cast<int32>(ActiveTab));
	}
	if (SearchBox != nullptr)
	{
		const bool bSearchable = ActiveTab == EAcCharacterSheetTab::Skills ||
			ActiveTab == EAcCharacterSheetTab::Titles;
		const bool bTitles = ActiveTab == EAcCharacterSheetTab::Titles;
		SearchBox->SetVisibility(bSearchable
			? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		SearchBox->SetPlaceholder(bTitles
			? NSLOCTEXT("MattekarCharacter", "TitleSearchPlaceholder", "Search titles")
			: NSLOCTEXT("MattekarCharacter", "SkillSearchPlaceholder", "Search skills"));
		UAcTooltipWidget::Apply(SearchBox, bTitles
			? NSLOCTEXT("MattekarCharacter", "TitleSearchTooltip", "Filters your earned titles by name.")
			: NSLOCTEXT("MattekarCharacter", "SkillSearchTooltip",
				"Filters skill names and descriptions without changing their order."));
		const FString& ActiveSearch = bTitles ? TitleSearchText : SkillSearchText;
		if (!SearchBox->GetText().ToString().Equals(ActiveSearch))
		{
			SearchBox->SetText(FText::FromString(ActiveSearch));
		}
	}
}

void UAcCharacterSheetWidget::RebuildContent()
{
	if (Content == nullptr || ContentRebuild.DeferWhileRoutingInput(*this, [this]() { RebuildContent(); }))
	{
		return;
	}
	const int32 Tab = static_cast<int32>(ActiveTab);
	if (!Pages.IsValidIndex(Tab) || !PageStates.IsValidIndex(Tab))
	{
		return;
	}
	Content = Pages[Tab];
	FAcCharacterSheetPageState& Page = PageStates[Tab];
	Page.bStale = false;
	Page.ShownRows.Reset();
	++ContentRebuildCount;
	// #2475: what the tab shows changed; its next paint lays it out.
	RequestLayoutSettle();
	// #2418: the Summary and Property pages are built afresh (their lines are made for each build). The other
	// pages keep their sections, rows and text: each is placed again in the order this refresh shows it, so a
	// refresh with nothing moved builds no Slate, and what a placed panel holds past this refresh's children is
	// taken out at the end. A collapsed section's rows box is not placed into: it keeps its rows, hidden.
	const bool bKeptPage = ActiveTab != EAcCharacterSheetTab::Summary && ActiveTab != EAcCharacterSheetTab::Property;
	PlacedCounts.Reset();
	if (bKeptPage)
	{
		PlacedCounts.Add(Content, 0);
	}
	else
	{
		Content->ClearChildren();
	}
	const bool bTitlesReady = TitleModel != nullptr && TitleModel->IsValid() &&
		TitleModel->IsComplete();
	const bool bHousingReady = HousingModel != nullptr && HousingModel->IsValid() &&
		HousingModel->IsComplete();
	const bool bCharacterReady = Model != nullptr && Model->IsValid() &&
		Model->IsComplete();
	if (ActiveTab == EAcCharacterSheetTab::Titles && !bTitlesReady)
	{
		ShowState(EAcUiStateKind::Loading, NSLOCTEXT("MattekarCharacter", "LoadingTitles", "Loading your titles"),
			FText::GetEmpty());
	}
	else if (ActiveTab == EAcCharacterSheetTab::Property && !bHousingReady)
	{
		ShowState(EAcUiStateKind::Loading, NSLOCTEXT("MattekarCharacter", "LoadingProperty", "Loading your property"),
			FText::GetEmpty());
	}
	else if (ActiveTab != EAcCharacterSheetTab::Titles && ActiveTab != EAcCharacterSheetTab::Property &&
		!bCharacterReady)
	{
		ShowState(EAcUiStateKind::Loading, NSLOCTEXT("MattekarCharacter", "LoadingCharacter",
			"Loading your character"), FText::GetEmpty());
	}
	else
	{
		switch (ActiveTab)
		{
		case EAcCharacterSheetTab::Summary: BuildSummary(); break;
		case EAcCharacterSheetTab::Attributes: BuildAttributes(); break;
		case EAcCharacterSheetTab::Skills: BuildSkills(); break;
		case EAcCharacterSheetTab::Augmentations: BuildAugmentations(); break;
		case EAcCharacterSheetTab::Titles: BuildTitles(); break;
		case EAcCharacterSheetTab::Property: BuildProperty(); break;
		default: break;
		}
	}
	for (const TPair<UPanelWidget*, int32>& Placed : PlacedCounts)
	{
		for (int32 Index = Placed.Key->GetChildrenCount() - 1; Index >= Placed.Value; --Index)
		{
			Placed.Key->RemoveChildAt(Index);
		}
	}
	PlacedCounts.Reset();
	if (SelectedKind != EAcCharacterSheetRowKind::None &&
		!Page.ShownRows.Contains(AcCharacterSheetPrivate::RowKey(SelectedKind, SelectedId)))
	{
		// A selection whose row went is cleared, not described.
		ClearSelection();
	}
	if (AbandonPrompt != nullptr && AbandonPrompt->IsPending() && AbandonPrompt->GetParent() == nullptr)
	{
		// A question whose prompt this build left out (no house, not loaded, another tab) is
		// answered no, so no keyboard claim waits for a prompt nobody can see.
		AbandonPrompt->Dismiss();
	}
	RefreshFooter();
}

void UAcCharacterSheetWidget::ShowState(EAcUiStateKind Kind, const FText& Title, const FText& Detail,
	const FText& ActionLabel)
{
	if (StateBlock == nullptr)
	{
		StateBlock = WidgetTree->ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(),
			TEXT("CharacterState"));
		StateBlock->OnPayloadActionClicked().AddUObject(this, &UAcCharacterSheetWidget::HandleStateActionClicked);
	}
	StateBlock->SetState(Kind, Title, Detail);
	StateBlock->SetAction(ActionLabel, FAcUiPayload());
	// One state block serves every page: the kept page it leaves no longer shows its state, so it refreshes
	// (and places it again) when it next shows.
	if (UPanelWidget* Previous = StateBlock->GetParent(); Previous && Previous != Content)
	{
		const int32 PreviousPage = Pages.IndexOfByPredicate(
			[Previous](const TObjectPtr<UVerticalBox>& Page) { return Page.Get() == Previous; });
		if (PageStates.IsValidIndex(PreviousPage))
		{
			PageStates[PreviousPage].bStale = true;
		}
	}
	const FMargin StatePadding(0.0f, 8.0f, 0.0f, 0.0f);
	if (PlacedCounts.Contains(Content))
	{
		// Among a kept page's placed children.
		PlaceChild(*Content, *StateBlock, StatePadding);
	}
	else if (UVerticalBoxSlot* StateSlot = Content->AddChildToVerticalBox(StateBlock))
	{
		// On a page built afresh (Summary, Property), added as its other lines are.
		StateSlot->SetPadding(StatePadding);
	}
}

void UAcCharacterSheetWidget::HandleStateActionClicked(UAcUiStateBlock& State, const FAcUiPayload& Payload)
{
	(void)State;
	(void)Payload;
	// The only action is the no-match state's "Clear search".
	SetSkillSearchText(FString());
}

UVerticalBox* UAcCharacterSheetWidget::AddSection(
	UVerticalBox* Parent, FName Key, const FText& Title, int32 Count, bool bForcedOpen)
{
	if (Parent == nullptr)
	{
		return nullptr;
	}
	if (!SectionCollapsed.Contains(Key))
	{
		// A section first seen now (an augmentation category) reads its stored state once.
		bool bCollapsedByPreference = false;
		if (bPreferencesLoaded && GConfig != nullptr)
		{
			const FString PreferenceKey = TEXT("Section.") + Key.ToString();
			GConfig->GetBool(
				*PreferencesSection, *PreferenceKey, bCollapsedByPreference,
				UMattekarPlayerSettings::GetUserConfigFilename());
		}
		SectionCollapsed.Add(Key, bCollapsedByPreference);
		SavedPreferences.SectionCollapsed.FindOrAdd(Key) = bCollapsedByPreference;
	}
	// Kept per section, not reset per refresh: a page that shows again unrefreshed keeps what its search opened.
	if (bForcedOpen)
	{
		SearchForcedSections.Add(Key);
	}
	else
	{
		SearchForcedSections.Remove(Key);
	}
	// A search opens a section with matches unless the player collapsed it for this search.
	const bool bExpanded = bForcedOpen ? !SearchCollapsedSections.Contains(Key) : !IsSectionCollapsed(Key);
	UAcUiSection* Section = AcquireSection(Key);
	if (!Section->GetTitle().EqualTo(Title))
	{
		Section->SetTitle(Title);
	}
	if (Section->GetCount() != Count)
	{
		Section->SetCount(Count);
	}
	if (Section->IsExpanded() != bExpanded)
	{
		Section->SetExpanded(bExpanded);
	}
	// More room above a section than its rule leaves below it, so the heading starts its group (#2532).
	PlaceChild(*Parent, *Section, FMargin(0.0f, 10.0f, 0.0f, 2.0f));
	UVerticalBox* Rows = Cast<UVerticalBox>(Section->GetContent());
	if (!bExpanded || Rows == nullptr)
	{
		return nullptr;
	}
	// An expanded section holds exactly the rows this refresh places in it.
	PlacedCounts.FindOrAdd(Rows, 0);
	return Rows;
}

UAcUiSection* UAcCharacterSheetWidget::AcquireSection(FName Key)
{
	if (const TObjectPtr<UAcUiSection>* Found = SectionPool.Find(Key))
	{
		if (*Found != nullptr)
		{
			return *Found;
		}
	}
	// Named from its key (CharacterSectionSkillsTrained), each over its own rows box.
	const FString Base = AcCharacterSheetPrivate::SectionWidgetName(Key);
	UAcUiSection* Section = WidgetTree->ConstructWidget<UAcUiSection>(UAcUiSection::StaticClass(),
		UnusedCharacterWidgetName(WidgetTree, UAcUiSection::StaticClass(), Base));
	UVerticalBox* Rows = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		UnusedCharacterWidgetName(WidgetTree, UVerticalBox::StaticClass(), Section->GetName() + TEXT("Rows")));
	Section->AddChild(Rows);
	FAcUiPayload Payload;
	Payload.Key = Key;
	Section->SetPayload(Payload);
	Section->OnSectionExpansionChanged().AddUObject(this, &UAcCharacterSheetWidget::HandleSectionExpansionChanged);
	SectionPool.Add(Key, Section);
	return Section;
}

UAcUiListRow* UAcCharacterSheetWidget::AcquireRow(EAcCharacterSheetRowKind Kind, int32 Id)
{
	TObjectPtr<UAcUiListRow>& Row = RowPool.FindOrAdd(AcCharacterSheetPrivate::RowKey(Kind, Id));
	if (Row != nullptr)
	{
		return Row;
	}
	// #2418: a row is for one stat, skill, augmentation or title for the sheet's life, named for it
	// (CharacterSkillRow14), so a refresh updates it where it is.
	const FString KindName = StaticEnum<EAcCharacterSheetRowKind>()->GetNameStringByValue(static_cast<int64>(Kind));
	Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
		FName(*FString::Printf(TEXT("Character%sRow%d"), *KindName, Id)));
	Row->SetColumns(AcCharacterSheetPrivate::RowColumns());
	Row->SetCellTone(AcCharacterSheetPrivate::RowDetail, EAcUiTone::Muted);
	Row->OnPayloadClicked().AddUObject(this, &UAcCharacterSheetWidget::HandleRowClicked);
	FAcUiPayload Payload;
	Payload.Key = FName(*KindName);
	Payload.Id = Id;
	Payload.Aux = static_cast<int32>(Kind);
	Row->SetPayload(Payload);
	// The rich tooltip reads the model when it shows, so it follows a change while it is open.
	UAcTooltipWidget::ApplyRich(Row, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this, Kind, Id]()
	{
		return BuildRowTooltip(Kind, Id);
	}));
	return Row;
}

UAcUiListRow* UAcCharacterSheetWidget::AddRow(
	UVerticalBox* Parent, EAcCharacterSheetRowKind Kind, int32 Id,
	const FText& Name, const FText& Detail, const FText& Value, EAcUiTone ValueTone,
	bool bUnavailable, bool bShown)
{
	if (Parent == nullptr)
	{
		return nullptr;
	}
	using AcCharacterSheetPrivate::RowCell;
	UAcUiListRow* Row = AcquireRow(Kind, Id);
	// #7636: the Colorful and Classic themes lead each row with retail's icon, read from the player's DATs (a theme
	// change runs this again, so the columns follow it). Moving the columns moves the cells, so all are set again.
	const EAcUiStyle Style = AcUiTheme::GetStyle();
	const bool bIcons = Style != EAcUiStyle::Mattekar && (Kind == EAcCharacterSheetRowKind::Skill ||
		Kind == EAcCharacterSheetRowKind::Primary || Kind == EAcCharacterSheetRowKind::Vital);
	bool bCellsChanged = Row->GetColumns().Num() != AcCharacterSheetPrivate::RowColumns(bIcons).Num();
	if (bCellsChanged)
	{
		Row->SetColumns(AcCharacterSheetPrivate::RowColumns(bIcons));
	}
	// Only what changed is set: a refresh of an unchanged row touches none of its Slate.
	const FText Cells[] = {Name, Detail, Value};
	for (int32 Column = 0; Column < UE_ARRAY_COUNT(Cells) && !bCellsChanged; ++Column)
	{
		bCellsChanged = !Row->GetCellText(Column + (bIcons ? 1 : 0)).EqualTo(Cells[Column]);
	}
	if (bCellsChanged)
	{
		Row->SetCells(bIcons ? TArray<FText>{FText::GetEmpty(), Name, Detail, Value} : TArray<FText>{Name, Detail, Value});
	}
	if (bIcons)
	{
		UTexture2D* Icon = nullptr;
		if (Kind == EAcCharacterSheetRowKind::Skill)
		{
			Icon = AcUiClassicArt::FindSkillIcon(static_cast<uint32>(Id), this);
		}
		else
		{
			Icon = AcUiClassicArt::FindAttributeIcon(static_cast<uint32>(Id), Kind == EAcCharacterSheetRowKind::Vital,
				this);
		}
		Row->SetCellIcon(0, Icon);
	}
	Row->SetCellTone(RowCell(AcCharacterSheetPrivate::RowValue, bIcons), ValueTone);
	// #7636: the Colorful theme carries a buff's or debuff's tone into its "buffed +10" words too, so the
	// row reads as changed at a glance rather than by one small number.
	const bool bToneDetail = Style == EAcUiStyle::Colorful &&
		(ValueTone == EAcUiTone::Positive || ValueTone == EAcUiTone::Negative);
	Row->SetCellTone(RowCell(AcCharacterSheetPrivate::RowDetail, bIcons), bToneDetail ? ValueTone : EAcUiTone::Muted);
	Row->SetUnavailable(bUnavailable);
	Row->SetSelected(bShown && Kind == SelectedKind && Id == SelectedId);
	const ESlateVisibility RowVisibility = bShown ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	if (Row->GetVisibility() != RowVisibility)
	{
		Row->SetVisibility(RowVisibility);
	}
	PlaceChild(*Parent, *Row, FMargin(0.0f, 1.0f));
	const int32 Tab = static_cast<int32>(ActiveTab);
	if (bShown && PageStates.IsValidIndex(Tab))
	{
		PageStates[Tab].ShownRows.Add(AcCharacterSheetPrivate::RowKey(Kind, Id));
	}
	return Row;
}

void UAcCharacterSheetWidget::AddStatRow(
	UVerticalBox* Parent, const FAcCharacterStatValue& Value)
{
	AddRow(
		Parent,
		Value.Kind == EAcCharacterStatKind::Vital
			? EAcCharacterSheetRowKind::Vital
			: EAcCharacterSheetRowKind::Primary,
		Value.Id,
		FText::FromString(Value.Name),
		BaseDetail(Value.BaseValue, Value.EffectiveValue),
		FText::AsNumber(Value.EffectiveValue),
		DeltaTone(Value.BaseValue, Value.EffectiveValue));
}

void UAcCharacterSheetWidget::AddSkillRow(
	UVerticalBox* Parent, const FAcCharacterSkillValue& Value, bool bShown)
{
	// The section names the skill's class; the costs are in the tooltip and the footer.
	AddRow(
		Parent, EAcCharacterSheetRowKind::Skill, Value.Id,
		FText::FromString(Value.Name),
		BaseDetail(Value.BaseValue, Value.EffectiveValue),
		FText::AsNumber(Value.EffectiveValue),
		DeltaTone(Value.BaseValue, Value.EffectiveValue),
		Value.AdvancementClass == EAcCharacterAdvancementClass::Unavailable, bShown);
}

void UAcCharacterSheetWidget::AddAugmentationRow(
	UVerticalBox* Parent, const FAcCharacterAugmentationValue& Value)
{
	AddRow(
		Parent, EAcCharacterSheetRowKind::Augmentation, Value.CatalogId,
		FText::FromString(Value.Name),
		Value.Category.IsEmpty()
			? NSLOCTEXT("MattekarCharacter", "AugmentationOther", "Other") : FText::FromString(Value.Category),
		FText::Format(NSLOCTEXT("MattekarCharacter", "AugmentationRank", "{0} of {1}"),
			FText::AsNumber(Value.Rank), FText::AsNumber(Value.MaximumRank)),
		Value.bAcquired ? EAcUiTone::Positive : EAcUiTone::Muted);
}

void UAcCharacterSheetWidget::RefreshFooter()
{
	if (Footer == nullptr || FooterText == nullptr ||
		Raise1Button == nullptr || Raise10Button == nullptr ||
		TrainButton == nullptr || SetTitleButton == nullptr)
	{
		return;
	}
	RequestLayoutSettle();
	const bool bSelected = SelectedKind != EAcCharacterSheetRowKind::None;
	// The training question shows here even with nothing selected (ac_character train opens the
	// sheet as it is). What came of a raise, a train or a title change is said centre-screen, never
	// here (#2533, #2550: a line for it, or for the request in flight, moved everything above the footer).
	Footer->SetVisibility(bSelected || IsTrainPromptPending() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (!bSelected)
	{
		FooterText->SetText(FText::GetEmpty());
		for (UAcUiButton* Button : {Raise1Button.Get(), Raise10Button.Get(), TrainButton.Get(), SetTitleButton.Get()})
		{
			Button->SetVisibility(ESlateVisibility::Collapsed);
		}
		return;
	}
	FooterText->SetText(SelectedDetail());
	const bool bOrdinary = SelectedKind == EAcCharacterSheetRowKind::Primary ||
		SelectedKind == EAcCharacterSheetRowKind::Vital ||
		SelectedKind == EAcCharacterSheetRowKind::Skill;
	const bool bSkill =
		SelectedKind == EAcCharacterSheetRowKind::Skill;
	const bool bTitle =
		SelectedKind == EAcCharacterSheetRowKind::Title;
	Raise1Button->SetVisibility(
		bOrdinary ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	Raise10Button->SetVisibility(
		bOrdinary ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	TrainButton->SetVisibility(
		bSkill ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	SetTitleButton->SetVisibility(
		bTitle ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	const EAcCharacterAdvancementTarget Target =
		SelectedAdvancementTarget();
	FString Raise1Reason;
	FString Raise10Reason;
	const bool bCanRaise1 = bOrdinary && Model != nullptr &&
		Model->CanRequestRaise1(Target, SelectedId, Raise1Reason);
	const bool bCanRaise10 = bOrdinary && Model != nullptr &&
		Model->CanRequestRaise10(Target, SelectedId, Raise10Reason);
	FString TrainReason;
	const bool bCanTrain = bSkill && Model != nullptr &&
		Model->CanRequestTrain(SelectedId, TrainReason);
	Raise1Button->SetIsEnabled(bCanRaise1);
	Raise10Button->SetIsEnabled(bCanRaise10);
	TrainButton->SetIsEnabled(bCanTrain);
	FString TitleReason;
	const bool bCanSetTitle = bTitle && TitleModel != nullptr &&
		TitleModel->CanSelectTitle(SelectedId, TitleReason);
	SetTitleButton->SetIsEnabled(bCanSetTitle);

	// What each button does, named and priced; a disabled one says why.
	FString Name;
	int64 Cost1 = 0;
	int64 Cost10 = 0;
	int32 TrainCost = 0;
	FAcCharacterStatValue Stat;
	FAcCharacterSkillValue Skill;
	if (Model != nullptr && ((SelectedKind == EAcCharacterSheetRowKind::Primary && Model->FindPrimary(SelectedId, Stat)) ||
		(SelectedKind == EAcCharacterSheetRowKind::Vital && Model->FindVital(SelectedId, Stat))))
	{
		Name = Stat.Name;
		Cost1 = Stat.CostToRaise1;
		Cost10 = Stat.CostToRaise10;
	}
	else if (Model != nullptr && bSkill && Model->FindSkill(SelectedId, Skill))
	{
		Name = Skill.Name;
		Cost1 = Skill.CostToRaise1;
		Cost10 = Skill.CostToRaise10;
		TrainCost = Skill.TrainCreditCost;
	}
	UAcTooltipWidget::Apply(Raise1Button, bCanRaise1
		? FText::Format(NSLOCTEXT("MattekarCharacter", "Raise1Tooltip", "Raise {0} by 1 for {1}."),
			FText::FromString(Name), CharacterXp(Cost1))
		: FText::FromString(Raise1Reason));
	UAcTooltipWidget::Apply(Raise10Button, bCanRaise10
		? FText::Format(NSLOCTEXT("MattekarCharacter", "Raise10Tooltip", "Raise {0} by up to 10 for {1}."),
			FText::FromString(Name), CharacterXp(Cost10))
		: FText::FromString(Raise10Reason));
	UAcTooltipWidget::Apply(TrainButton, bCanTrain
		? FText::Format(NSLOCTEXT("MattekarCharacter", "TrainTooltip", "Train {0} for {1}. You'll be asked first."),
			FText::FromString(Name), CharacterSkillCredits(TrainCost))
		: FText::FromString(TrainReason));
	UAcTooltipWidget::Apply(SetTitleButton, bCanSetTitle
		? NSLOCTEXT("MattekarCharacter", "SetTitleTooltip", "Show this title with your name.")
		: FText::FromString(TitleReason));
}

bool UAcCharacterSheetWidget::SkillMatchesSearch(
	const FAcCharacterSkillValue& Value) const
{
	if (SkillSearchText.IsEmpty())
	{
		return true;
	}
	return Value.Name.Contains(SkillSearchText, ESearchCase::IgnoreCase) ||
		Value.Description.Contains(SkillSearchText, ESearchCase::IgnoreCase);
}

bool UAcCharacterSheetWidget::TitleMatchesSearch(const FAcTitleValue& Value) const
{
	return TitleSearchText.IsEmpty() ||
		Value.Name.Contains(TitleSearchText, ESearchCase::IgnoreCase);
}

EAcUiTone UAcCharacterSheetWidget::DeltaTone(
	int32 BaseValue, int32 EffectiveValue) const
{
	if (EffectiveValue > BaseValue)
	{
		return EAcUiTone::Positive;
	}
	if (EffectiveValue < BaseValue)
	{
		return EAcUiTone::Negative;
	}
	return EAcUiTone::Normal;
}

FText UAcCharacterSheetWidget::BaseDetail(
	int32 BaseValue, int32 EffectiveValue) const
{
	const int32 Delta = EffectiveValue - BaseValue;
	if (Delta > 0)
	{
		return FText::Format(NSLOCTEXT("MattekarCharacter", "BaseBuffed", "Base {0}, buffed +{1}"),
			FText::AsNumber(BaseValue), FText::AsNumber(Delta));
	}
	if (Delta < 0)
	{
		return FText::Format(NSLOCTEXT("MattekarCharacter", "BaseDebuffed", "Base {0}, debuffed {1}"),
			FText::AsNumber(BaseValue), FText::AsNumber(Delta));
	}
	return FText::Format(NSLOCTEXT("MattekarCharacter", "Base", "Base {0}"), FText::AsNumber(BaseValue));
}

FAcUiRichTooltipContent UAcCharacterSheetWidget::BuildRowTooltip(EAcCharacterSheetRowKind Kind, int32 Id) const
{
	FAcUiRichTooltipContent Tooltip;
	if (Kind == EAcCharacterSheetRowKind::Title)
	{
		if (TitleModel != nullptr)
		{
			const TArray<FAcTitleValue> Titles = TitleModel->GetTitles();
			if (const FAcTitleValue* Value = Titles.FindByPredicate(
				[Id](const FAcTitleValue& Candidate) { return Candidate.Id == Id; }))
			{
				Tooltip.AddTitle(FText::FromString(Value->Name));
				Tooltip.AddSubtitle(Value->bCurrent
					? NSLOCTEXT("MattekarCharacter", "TitleIsCurrent", "Your current title")
					: NSLOCTEXT("MattekarCharacter", "TitleEarned", "Earned title"));
			}
		}
		return Tooltip;
	}
	if (Model == nullptr)
	{
		return Tooltip;
	}
	FAcCharacterStatValue Stat;
	FAcCharacterSkillValue Skill;
	FAcCharacterAugmentationValue Augmentation;
	if ((Kind == EAcCharacterSheetRowKind::Primary && Model->FindPrimary(Id, Stat)) ||
		(Kind == EAcCharacterSheetRowKind::Vital && Model->FindVital(Id, Stat)))
	{
		const bool bVital = Kind == EAcCharacterSheetRowKind::Vital;
		Tooltip.AddTitle(FText::FromString(Stat.Name));
		Tooltip.AddSubtitle(bVital ? NSLOCTEXT("MattekarCharacter", "VitalSubtitle", "Vital")
			: NSLOCTEXT("MattekarCharacter", "AttributeSubtitle", "Attribute"));
		if (!Stat.Description.IsEmpty())
		{
			Tooltip.AddNote(FText::FromString(Stat.Description));
		}
		AddCharacterValueRows(Tooltip, Stat.BaseValue, Stat.EffectiveValue, Stat.bBuffSplitKnown, Stat.HelpfulBuff,
			Stat.HarmfulBuff);
		if (bVital)
		{
			Tooltip.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipCurrent", "Current"),
				FText::AsNumber(Stat.CurrentValue));
		}
		AddCharacterRaiseRows(Tooltip, Stat.InvestedXp, Stat.CostToRaise1, Stat.CostToRaise10);
	}
	else if (Kind == EAcCharacterSheetRowKind::Skill && Model->FindSkill(Id, Skill))
	{
		Tooltip.AddTitle(FText::FromString(Skill.Name));
		Tooltip.AddSubtitle(CharacterSkillClassSubtitle(Skill.AdvancementClass));
		if (!Skill.Description.IsEmpty())
		{
			Tooltip.AddNote(FText::FromString(Skill.Description));
		}
		AddCharacterValueRows(Tooltip, Skill.BaseValue, Skill.EffectiveValue, Skill.bBuffSplitKnown, Skill.HelpfulBuff,
			Skill.HarmfulBuff);
		const FText First = CharacterAttributeName(Skill.GoverningAttribute1);
		const FText Second = CharacterAttributeName(Skill.GoverningAttribute2);
		if (Skill.FormulaDivisor > 0 && !First.IsEmpty())
		{
			Tooltip.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipFormula", "Formula"), Second.IsEmpty()
				? FText::Format(NSLOCTEXT("MattekarCharacter", "FormulaOne", "{0} / {1}"), First,
					FText::AsNumber(Skill.FormulaDivisor))
				: FText::Format(NSLOCTEXT("MattekarCharacter", "FormulaTwo", "({0} + {1}) / {2}"), First, Second,
					FText::AsNumber(Skill.FormulaDivisor)));
		}
		if (Skill.AdvancementClass == EAcCharacterAdvancementClass::Trained ||
			Skill.AdvancementClass == EAcCharacterAdvancementClass::Specialized)
		{
			AddCharacterRaiseRows(Tooltip, Skill.InvestedXp, Skill.CostToRaise1, Skill.CostToRaise10);
		}
		else if (Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained && Skill.TrainCreditCost >= 0)
		{
			Tooltip.AddSeparator();
			Tooltip.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipTrainCost", "Cost to train"),
				CharacterSkillCredits(Skill.TrainCreditCost));
		}
	}
	else if (Kind == EAcCharacterSheetRowKind::Augmentation && Model->FindAugmentation(Id, Augmentation))
	{
		Tooltip.AddTitle(FText::FromString(Augmentation.Name));
		Tooltip.AddSubtitle(Augmentation.bAcquired
			? NSLOCTEXT("MattekarCharacter", "AugmentationAcquiredSubtitle", "Augmentation, acquired")
			: NSLOCTEXT("MattekarCharacter", "AugmentationNotAcquiredSubtitle", "Augmentation, not acquired"));
		if (!Augmentation.Description.IsEmpty())
		{
			Tooltip.AddNote(FText::FromString(Augmentation.Description));
		}
		Tooltip.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipCategory", "Category"), Augmentation.Category.IsEmpty()
			? NSLOCTEXT("MattekarCharacter", "AugmentationOther", "Other") : FText::FromString(Augmentation.Category));
		Tooltip.AddRow(NSLOCTEXT("MattekarCharacter", "TooltipRank", "Rank"),
			FText::Format(NSLOCTEXT("MattekarCharacter", "AugmentationRank", "{0} of {1}"),
				FText::AsNumber(Augmentation.Rank), FText::AsNumber(Augmentation.MaximumRank)));
	}
	return Tooltip;
}

FText UAcCharacterSheetWidget::SelectedDetail() const
{
	const FText Separator = FText::FromString(TEXT("\n"));
	FAcCharacterStatValue Stat;
	FAcCharacterSkillValue Skill;
	FAcCharacterAugmentationValue Augmentation;
	// Retail's footer: the value and its base, then what raising costs (or training).
	const auto RaiseLine = [](int64 Cost1, int64 Cost10)
	{
		if (Cost1 <= 0)
		{
			return NSLOCTEXT("MattekarCharacter", "FooterAtMaximum", "This is at its maximum.");
		}
		return Cost10 > 0
			? FText::Format(NSLOCTEXT("MattekarCharacter", "FooterRaiseCosts", "Raise by 1: {0} | by 10: {1}"),
				CharacterXp(Cost1), CharacterXp(Cost10))
			: FText::Format(NSLOCTEXT("MattekarCharacter", "FooterRaiseCost", "Raise by 1: {0}"), CharacterXp(Cost1));
	};
	const auto ValueLine = [](const FString& Name, int32 Effective, int32 Base)
	{
		return FText::Format(NSLOCTEXT("MattekarCharacter", "FooterValue", "{0} {1} (base {2})"),
			FText::FromString(Name), FText::AsNumber(Effective), FText::AsNumber(Base));
	};
	if (Model != nullptr &&
		((SelectedKind == EAcCharacterSheetRowKind::Primary && Model->FindPrimary(SelectedId, Stat)) ||
		(SelectedKind == EAcCharacterSheetRowKind::Vital && Model->FindVital(SelectedId, Stat))))
	{
		return FText::Join(Separator, TArray<FText>{ValueLine(Stat.Name, Stat.EffectiveValue, Stat.BaseValue),
			RaiseLine(Stat.CostToRaise1, Stat.CostToRaise10)});
	}
	if (Model != nullptr && SelectedKind == EAcCharacterSheetRowKind::Skill && Model->FindSkill(SelectedId, Skill))
	{
		const FText First = ValueLine(Skill.Name, Skill.EffectiveValue, Skill.BaseValue);
		if (Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained && Skill.TrainCreditCost >= 0)
		{
			return FText::Join(Separator, TArray<FText>{First, FText::Format(NSLOCTEXT("MattekarCharacter",
				"FooterTrainCost", "Train for {0} (you have {1})"), CharacterSkillCredits(Skill.TrainCreditCost),
				FText::AsNumber(Model->GetAvailableSkillCredits()))});
		}
		if (Skill.AdvancementClass == EAcCharacterAdvancementClass::Trained ||
			Skill.AdvancementClass == EAcCharacterAdvancementClass::Specialized)
		{
			return FText::Join(Separator, TArray<FText>{First, RaiseLine(Skill.CostToRaise1, Skill.CostToRaise10)});
		}
		return First;
	}
	if (Model != nullptr && SelectedKind == EAcCharacterSheetRowKind::Augmentation &&
		Model->FindAugmentation(SelectedId, Augmentation))
	{
		return FText::Join(Separator, TArray<FText>{FText::FromString(Augmentation.Name),
			FText::Format(Augmentation.bAcquired
				? NSLOCTEXT("MattekarCharacter", "FooterRankAcquired", "Rank {0} of {1}")
				: NSLOCTEXT("MattekarCharacter", "FooterRankNotAcquired", "Rank {0} of {1}, not acquired"),
				FText::AsNumber(Augmentation.Rank), FText::AsNumber(Augmentation.MaximumRank))});
	}
	if (SelectedKind == EAcCharacterSheetRowKind::Title && TitleModel != nullptr)
	{
		const TArray<FAcTitleValue> Titles = TitleModel->GetTitles();
		if (const FAcTitleValue* Value = Titles.FindByPredicate(
			[this](const FAcTitleValue& Candidate) { return Candidate.Id == SelectedId; }))
		{
			// Two lines either way (#2550): a title set or unset changes the second line's words, never the
			// footer's height, so "Set as title" moves nothing. The words are the row tooltip's subtitle.
			return FText::Join(Separator, TArray<FText>{FText::FromString(Value->Name), Value->bCurrent
				? NSLOCTEXT("MattekarCharacter", "FooterTitleCurrent", "Your current title")
				: NSLOCTEXT("MattekarCharacter", "FooterTitleEarned", "Earned title")});
		}
	}
	return FText::GetEmpty();
}
