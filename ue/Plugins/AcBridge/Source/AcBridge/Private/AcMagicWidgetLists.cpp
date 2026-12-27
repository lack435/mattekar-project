// The Magic window's lists: the pooled spell and effect rows, their state blocks, the filters and
// the details (AcMagicWidget.cpp builds the window).

#include "AcMagicWidget.h"

#include "AcMagicComponentView.h"

#include "AcHoverCardBuilder.h"
#include "AcMagicDomain.h"
#include "AcMagicEffectOrder.h"
#include "AcMagicModel.h"
#include "AcMagicWidgetParts.h"
#include "AcBridgeSubsystem.h"
#include "AcServerFeatures.h"
#include "AcActionBarSpellDrop.h"
#include "AcSpellDragOperation.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBoxSlot.h"
#include "HAL/PlatformTime.h"

// The payload keys the window's rows, filters and state actions carry.
static const FName GAcMagicSpellKey(TEXT("Spell"));
static const FName GAcMagicEffectKey(TEXT("Effect"));
static const FName GAcMagicSchoolKey(TEXT("School"));
static const FName GAcMagicLevelKey(TEXT("Level"));
static const FName GAcMagicClearFiltersKey(TEXT("ClearFilters"));
static const FName GAcMagicShowAllEffectsKey(TEXT("ShowAllEffects"));
// The space under each row of a list.
static constexpr float GAcMagicRowGap = 2.0f;

/** Shown (collapsed otherwise), passing the pointer to its children only. */
static void ShowMagicPart(UWidget* Widget, bool bShown)
{
	if (Widget != nullptr)
	{
		Widget->SetVisibility(bShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
}

/** A column header: shown (taking no clicks, it or its labels), or collapsed. */
static void ShowMagicHeader(UWidget* Header, bool bShown)
{
	if (Header != nullptr)
	{
		Header->SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

/** A line of the detail: shown with its text, collapsed when it has none. */
static void SetMagicDetailLine(UTextBlock* Line, const FText& Text)
{
	if (Line != nullptr)
	{
		Line->SetText(Text);
		Line->SetVisibility(Text.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
}

/** A row's tooltip: the name, then what it does. */
static FText MagicRowTooltip(const FString& Name, const FString& Description)
{
	return FText::FromString(Description.IsEmpty() ? Name : Name + TEXT("\n") + Description);
}

/** Seconds since the client took the model's countdowns (#2370), which a timed effect's time left counts down by. */
static float MagicElapsedSince(const UAcMagicModel* Model)
{
	return Model != nullptr
		? static_cast<float>(FMath::Max(0.0, FPlatformTime::Seconds() - Model->GetObservedSeconds()))
		: 0.0f;
}

/** An effect is shown under the effect filter (0 All, 1 Beneficial, 2 Harmful). */
static bool MagicEffectPasses(const FAcMagicEffectValue& Effect, int32 Filter)
{
	return Filter == 0 || (Filter == 1 && Effect.Classification == EAcMagicEffectClassification::Beneficial) ||
		(Filter == 2 && Effect.Classification == EAcMagicEffectClassification::Harmful);
}

void UAcMagicWidget::ActivateRow(int64 Identity, bool bEffect)
{
	// #2475: the selection's detail changes; its next paint lays it out (the second-by-second duration refresh
	// does not ask: it changes no layout).
	RequestLayoutSettle();
	if (bEffect)
	{
		SelectedEffectId = Identity;
		for (UAcUiListRow* Row : EffectRowPool)
		{
			Row->SetSelected(Row->IsVisible() && Row->GetPayload().Id == Identity);
		}
		UpdateEffectDetail();
	}
	else
	{
		SelectedSpellId = Identity;
		for (UAcUiListRow* Row : SpellRowPool)
		{
			Row->SetSelected(Row->IsVisible() && Row->GetPayload().Id == Identity);
		}
		UpdateSpellDetail();
	}
}

void UAcMagicWidget::SetFilter(bool bSchool, int32 Value, bool bEnabled)
{
	TSet<int32>& Set = bSchool ? EnabledSchools : EnabledLevels;
	if (bEnabled)
	{
		Set.Add(Value);
	}
	else
	{
		Set.Remove(Value);
	}
	SyncFilterChecks();
	SaveSpellFilters();
	PageIndex = 0;
	if (SpellRows != nullptr)
	{
		SpellRows->ScrollToStart();
	}
	RebuildSpellRows();
}

void UAcMagicWidget::SetTargetFilter(EAcSpellTargetFilter Filter)
{
	TargetFilter = Filter;
	if (TargetFilterStrip)
	{
		TargetFilterStrip->SetSelectedIndex(static_cast<int32>(TargetFilter));
	}
	if (Domain)
	{
		Domain->SaveSpellTargetFilter(TargetFilter);
	}
	PageIndex = 0;
	if (SpellRows)
	{
		SpellRows->ScrollToStart();
	}
	RebuildSpellRows();
	RequestLayoutSettle();
}

void UAcMagicWidget::FollowSavedSpellFilters()
{
	TArray<int32> HiddenSchools;
	TArray<int32> HiddenLevels;
	if (Domain)
	{
		Domain->GetSavedSpellFilters(HiddenSchools, HiddenLevels);
	}
	TargetFilter = Domain ? Domain->GetSavedSpellTargetFilter() : EAcSpellTargetFilter::All;
	EnabledSchools.Reset();
	EnabledLevels.Reset();
	for (int32 School = 1; School <= AcMagicWidgetParts::SchoolCount; ++School)
	{
		if (!HiddenSchools.Contains(School))
		{
			EnabledSchools.Add(School);
		}
	}
	for (int32 Level = 1; Level <= AcMagicWidgetParts::LevelCount; ++Level)
	{
		if (!HiddenLevels.Contains(Level))
		{
			EnabledLevels.Add(Level);
		}
	}
	SyncFilterChecks();
	if (TargetFilterStrip)
	{
		TargetFilterStrip->SetSelectedIndex(static_cast<int32>(TargetFilter));
	}
	PageIndex = 0;
	RebuildSpellRows();
}

void UAcMagicWidget::RefreshOfferedFilters()
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	for (UAcUiCheckBox* Check : FilterChecks)
	{
		const FAcUiPayload& Payload = Check->GetPayload();
		const int32 Value = static_cast<int32>(Payload.Id);
		const bool bOffered = Payload.Key == GAcMagicSchoolKey ? AcServerFeatures::IsSpellSchoolSupported(Subsystem, Value)
			: AcServerFeatures::IsSpellLevelSupported(Subsystem, Value);
		Check->SetVisibility(bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
}

void UAcMagicWidget::SyncFilterChecks()
{
	// Setting a check box is not a click: no change event comes back.
	for (UAcUiCheckBox* Check : FilterChecks)
	{
		const FAcUiPayload& Payload = Check->GetPayload();
		const TSet<int32>& Enabled = Payload.Key == GAcMagicSchoolKey ? EnabledSchools : EnabledLevels;
		const bool bShown = Enabled.Contains(static_cast<int32>(Payload.Id));
		if (Check->IsChecked() != bShown)
		{
			Check->SetIsChecked(bShown);
		}
	}
}

void UAcMagicWidget::SaveSpellFilters() const
{
	if (!Domain)
	{
		return;
	}
	// A saved value this window has no check box for (a later build's school) stays as saved.
	TArray<int32> HiddenSchools;
	TArray<int32> HiddenLevels;
	Domain->GetSavedSpellFilters(HiddenSchools, HiddenLevels);
	HiddenSchools.RemoveAll([](int32 School) { return School >= 1 && School <= AcMagicWidgetParts::SchoolCount; });
	HiddenLevels.RemoveAll([](int32 Level) { return Level >= 1 && Level <= AcMagicWidgetParts::LevelCount; });
	for (int32 School = 1; School <= AcMagicWidgetParts::SchoolCount; ++School)
	{
		if (!EnabledSchools.Contains(School))
		{
			HiddenSchools.Add(School);
		}
	}
	for (int32 Level = 1; Level <= AcMagicWidgetParts::LevelCount; ++Level)
	{
		if (!EnabledLevels.Contains(Level))
		{
			HiddenLevels.Add(Level);
		}
	}
	Domain->SaveSpellFilters(HiddenSchools, HiddenLevels);
}

void UAcMagicWidget::HandleSpellRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	ActivateRow(Payload.Id, false);
}

void UAcMagicWidget::HandleEffectRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	ActivateRow(Payload.Id, true);
}

void UAcMagicWidget::HandleFilterChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	SetFilter(Payload.Key == GAcMagicSchoolKey, static_cast<int32>(Payload.Id), bChecked);
}

void UAcMagicWidget::HandleStateAction(UAcUiStateBlock& Block, const FAcUiPayload& Payload)
{
	(void)Block;
	if (Payload.Key == GAcMagicClearFiltersKey)
	{
		ClearSearchAndFilters();
	}
	else if (Payload.Key == GAcMagicShowAllEffectsKey)
	{
		SetEffectFilter(0);
	}
	else if (Payload.Key == AcMagicComponentView::ShowAllActionKey)
	{
		SetComponentView(0, ComponentSort);
	}
}

void UAcMagicWidget::ClearSearchAndFilters()
{
	for (int32 School = 1; School <= AcMagicWidgetParts::SchoolCount; ++School)
	{
		EnabledSchools.Add(School);
	}
	for (int32 Level = 1; Level <= AcMagicWidgetParts::LevelCount; ++Level)
	{
		EnabledLevels.Add(Level);
	}
	TargetFilter = EAcSpellTargetFilter::All;
	SyncFilterChecks();
	if (TargetFilterStrip)
	{
		TargetFilterStrip->SetSelectedIndex(static_cast<int32>(TargetFilter));
	}
	SaveSpellFilters();
	if (Domain)
	{
		Domain->SaveSpellTargetFilter(TargetFilter);
	}
	// Setting the field's text is not typing: the search is cleared here too.
	SearchText.Reset();
	if (SearchBox != nullptr)
	{
		SearchBox->SetText(FText::GetEmpty());
	}
	PageIndex = 0;
	RebuildSpellRows();
}

UAcUiListRow* UAcMagicWidget::AcquireSpellRow(int32 SlotIndex)
{
	while (SpellRowPool.Num() <= SlotIndex)
	{
		// Named by slot; the payload says which spell the row shows now.
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("MagicSpellRow%d"), SpellRowPool.Num())));
		Row->SetColumns(AcMagicWidgetParts::SpellColumns());
		Row->SetCellTone(AcMagicWidgetParts::SpellSchool, EAcUiTone::Muted);
		Row->SetCellTone(AcMagicWidgetParts::SpellLevel, EAcUiTone::Muted);
		Row->OnPayloadClicked().AddUObject(this, &UAcMagicWidget::HandleSpellRowClicked);
		// ADR 0035 P1: a learned spell drags onto the action bar (the payload says which spell).
		Row->SetDragProvider(FAcUiListRowDragProvider::CreateWeakLambda(this,
			[this](UAcUiListRow& Dragged, const FPointerEvent& Event) -> UDragDropOperation*
			{
				(void)Event;
				return MakeSpellDrag(Dragged);
			}));
		if (UScrollBoxSlot* RowSlot = Cast<UScrollBoxSlot>(SpellRows->AddChild(Row)))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcMagicRowGap));
		}
		SpellRowPool.Add(Row);
	}
	return SpellRowPool[SlotIndex];
}

UAcUiListRow* UAcMagicWidget::AcquireEffectRow(int32 SlotIndex)
{
	while (EffectRowPool.Num() <= SlotIndex)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("MagicEffectRow%d"), EffectRowPool.Num())));
		Row->SetColumns(AcMagicWidgetParts::EffectColumns());
		Row->OnPayloadClicked().AddUObject(this, &UAcMagicWidget::HandleEffectRowClicked);
		if (UScrollBoxSlot* RowSlot = Cast<UScrollBoxSlot>(EffectRows->AddChild(Row)))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcMagicRowGap));
		}
		EffectRowPool.Add(Row);
	}
	return EffectRowPool[SlotIndex];
}

UAcSpellDragOperation* UAcMagicWidget::MakeSpellDrag(const UAcUiListRow& Row)
{
	const FAcUiPayload Payload = Row.GetPayload();
	if (Payload.Key != GAcMagicSpellKey || Payload.Id <= 0 || !Row.IsVisible() || Model == nullptr ||
		!Model->IsValid())
	{
		return nullptr;
	}
	const FAcMagicSpellValue* Spell = Model->FindSpell(Payload.Id);
	if (Spell == nullptr || !Spell->bLearned)
	{
		return nullptr;
	}
	const FAcUiItemArt Art = Domain != nullptr
		? Domain->SpellArt(Spell->IconId, Spell->ScarabLevel, Spell->Bitfield) : FAcUiItemArt();
	UAcSpellDragOperation* Drag = AcSpellDrag::MakeOperation(*this, GetWorld(), Spell->SpellId, Spell->IconId, 0,
		Spell->Name, Art);
	Drag->Source = EAcSpellDragSource::Spellbook;
	return Drag;
}

void UAcMagicWidget::RebuildSpellRows()
{
	// #2475: what the list or detail shows changed; its next paint lays it out.
	RequestLayoutSettle();
	using namespace AcMagicWidgetParts;
	if (SpellRows == nullptr)
	{
		return;
	}
	const bool bAvailable = Model != nullptr && Model->IsValid();
	TArray<const FAcMagicSpellValue*> Filtered;
	int32 LearnedCount = 0;
	bool bSelectionLearned = false;
	if (bAvailable)
	{
		// The book's order: by spell line, each line's spells by level (AcMagicSpellOrder).
		for (const int32 Index : Model->GetSpellbookOrder())
		{
			const FAcMagicSpellValue& Spell = Model->GetSpellValues()[Index];
			++LearnedCount;
			bSelectionLearned = bSelectionLearned || Spell.SpellId == SelectedSpellId;
			if (PassesSpellFilters(Spell))
			{
				Filtered.Add(&Spell);
			}
		}
	}
	// A selection whose spell left the book is cleared; one the search or filters hide stays.
	if (!bSelectionLearned)
	{
		SelectedSpellId = 0;
	}
	const int32 PageCount = FMath::Max(1, FMath::DivideAndRoundUp(Filtered.Num(), PageSize));
	PageIndex = FMath::Clamp(PageIndex, 0, PageCount - 1);
	const int32 First = PageIndex * PageSize;
	const int32 Last = FMath::Min(Filtered.Num(), First + PageSize);
	SpellIconBindings.Reset();
	for (int32 Index = First; Index < Last; ++Index)
	{
		const FAcMagicSpellValue& Spell = *Filtered[Index];
		UAcUiListRow* Row = AcquireSpellRow(Index - First);
		Row->SetCells({FText::GetEmpty(), FText::FromString(Spell.Name), SchoolText(Spell.School), LevelText(Spell.Level)});
		// Retail's composed icon (#2334). A pooled row never keeps another spell's art: none until this
		// one's icon is resident.
		const FAcMagicIconBinding Binding{Spell.IconId, Spell.ScarabLevel, Spell.Bitfield, Row};
		ApplyIconBinding(Binding, SpellIcon);
		SpellIconBindings.Add(Binding);
		FAcUiPayload Payload;
		Payload.Key = GAcMagicSpellKey;
		Payload.Id = Spell.SpellId;
		Row->SetPayload(Payload);
		Row->SetSelected(Spell.SpellId == SelectedSpellId);
		if (AcUiTheme::UsesHoverCardLayout())
		{
			const int64 BoundSpellId = Spell.SpellId;
			const TWeakObjectPtr<UAcMagicWidget> WeakThis(this);
			Row->SetRowRichTooltip(FAcUiListRowTooltipProvider::CreateLambda([WeakThis, BoundSpellId]()
			{
				const UAcMagicWidget* Self = WeakThis.Get();
				const FAcMagicSpellValue* LiveSpell = Self != nullptr && Self->Model != nullptr
					? Self->Model->FindSpell(BoundSpellId) : nullptr;
				if (LiveSpell == nullptr)
				{
					return FAcUiRichTooltipContent();
				}
				const FAcUiItemArt Art = Self->Domain != nullptr
					? Self->Domain->SpellArt(LiveSpell->IconId, LiveSpell->ScarabLevel, LiveSpell->Bitfield)
					: FAcUiItemArt();
				return AcHoverCardBuilder::BuildSpellCard(*LiveSpell, Art, FText::GetEmpty(),
					UAcTooltipWidget::GetRichTooltipRoom(*Self));
			}));
		}
		else
		{
			Row->SetRowTooltip(MagicRowTooltip(Spell.Name, Spell.Description));
		}
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	bUsingHoverCardTooltips = AcUiTheme::UsesHoverCardLayout();
	for (int32 SlotIndex = Last - First; SlotIndex < SpellRowPool.Num(); ++SlotIndex)
	{
		SpellRowPool[SlotIndex]->SetSelected(false);
		SpellRowPool[SlotIndex]->SetVisibility(ESlateVisibility::Collapsed);
	}
	const bool bRows = Last > First;
	const bool bBook = bAvailable && LearnedCount > 0;
	if (SpellState != nullptr)
	{
		if (!bAvailable)
		{
			const FString Reason = Model != nullptr ? Model->GetStatusMessage() : FString();
			SpellState->SetState(EAcUiStateKind::Unavailable, NSLOCTEXT("MattekarMagic", "UnavailableTitle",
				"Magic is unavailable"), Reason.IsEmpty() ? NSLOCTEXT("MattekarMagic", "UnavailableDetail",
				"Your spells will show here once the game sends them.") : FText::FromString(Reason));
			SpellState->SetAction(FText::GetEmpty(), FAcUiPayload());
		}
		else if (LearnedCount == 0)
		{
			SpellState->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarMagic", "NoSpellsTitle",
				"No learned spells"), NSLOCTEXT("MattekarMagic", "NoSpellsDetail", "Spells you learn appear here."));
			SpellState->SetAction(FText::GetEmpty(), FAcUiPayload());
		}
		else if (!bRows)
		{
			SpellState->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarMagic", "NoMatchTitle",
				"No matching spells"), NSLOCTEXT("MattekarMagic", "NoMatchDetail",
				"No learned spell matches this search and these filters."));
			FAcUiPayload Clear;
			Clear.Key = GAcMagicClearFiltersKey;
			SpellState->SetAction(NSLOCTEXT("MattekarMagic", "ClearFilters", "Clear Search and Filters"), Clear);
		}
		ShowMagicPart(SpellState, !bRows);
	}
	ShowMagicHeader(SpellHeader, bRows);
	ShowMagicPart(SpellControls, bBook);
	ShowMagicPart(SpellDetail, bBook);
	ShowMagicPart(PagingRow, PageCount > 1);
	if (PageText != nullptr)
	{
		PageText->SetText(bRows ? FText::Format(NSLOCTEXT("MattekarMagic", "PageRange", "{0}-{1} of {2}"),
			FText::AsNumber(First + 1), FText::AsNumber(Last), FText::AsNumber(Filtered.Num())) : FText::GetEmpty());
	}
	if (PreviousButton != nullptr)
	{
		PreviousButton->SetIsEnabled(PageIndex > 0);
	}
	if (NextButton != nullptr)
	{
		NextButton->SetIsEnabled(PageIndex + 1 < PageCount);
	}
	UpdateSpellDetail();
}

void UAcMagicWidget::RebuildEffectRows()
{
	// #2475: what the list or detail shows changed; its next paint lays it out.
	RequestLayoutSettle();
	using namespace AcMagicWidgetParts;
	if (EffectRows == nullptr)
	{
		return;
	}
	const bool bMagicAvailable = Model != nullptr && Model->IsValid();
	const bool bEffectsAvailable = bMagicAvailable && Model->AreEffectsAvailable();
	const TArray<FAcMagicEffectValue>* Effects = bEffectsAvailable ? &Model->GetEffectValues() : nullptr;
	const int32 ActiveCount = Effects != nullptr ? Effects->Num() : 0;
	const float Elapsed = MagicElapsedSince(Model);
	ShownEffects.Reset();
	EffectIconBindings.Reset();
	// Beneficial first, each group soonest-ending first (#2220).
	TArray<int32> Order;
	if (Effects)
	{
		AcMagicEffectOrder::Sort(*Effects, Order);
	}
	bool bSelectionActive = false;
	for (const int32 Index : Order)
	{
		const FAcMagicEffectValue& Effect = (*Effects)[Index];
		bSelectionActive = bSelectionActive || Effect.RawEnchantmentId == SelectedEffectId;
		if (!MagicEffectPasses(Effect, EffectFilter))
		{
			continue;
		}
		UAcUiListRow* Row = AcquireEffectRow(ShownEffects.Num());
		ShownEffects.Add(Index);
		const bool bTimed = Model->ShouldDisplayEffectDurations() && Effect.Lifetime == EAcMagicEffectLifetime::Timed;
		Row->SetCells({FText::GetEmpty(), FText::FromString(Effect.Name),
			bTimed ? DurationText(Effect.RemainingSeconds - Elapsed) : FText::GetEmpty()});
		// A harmful effect's name reads in the negative colour.
		Row->SetCellTone(EffectName, Effect.Classification == EAcMagicEffectClassification::Harmful
			? EAcUiTone::Negative : EAcUiTone::Normal);
		const FAcMagicIconBinding Binding{Effect.IconId, Effect.ScarabLevel, Effect.Bitfield, Row};
		ApplyIconBinding(Binding, EffectIcon);
		EffectIconBindings.Add(Binding);
		FAcUiPayload Payload;
		Payload.Key = GAcMagicEffectKey;
		Payload.Id = Effect.RawEnchantmentId;
		Row->SetPayload(Payload);
		Row->SetSelected(Effect.RawEnchantmentId == SelectedEffectId);
		if (AcUiTheme::UsesHoverCardLayout())
		{
			const int64 BoundEffectId = Effect.RawEnchantmentId;
			const TWeakObjectPtr<UAcMagicWidget> WeakThis(this);
			Row->SetRowRichTooltip(FAcUiListRowTooltipProvider::CreateLambda([WeakThis, BoundEffectId]()
			{
				const UAcMagicWidget* Self = WeakThis.Get();
				if (Self == nullptr || Self->Model == nullptr)
				{
					return FAcUiRichTooltipContent();
				}
				const FAcMagicEffectValue* LiveEffect = Self->Model->GetEffectValues().FindByPredicate(
					[BoundEffectId](const FAcMagicEffectValue& Candidate)
					{
						return Candidate.RawEnchantmentId == BoundEffectId;
					});
				if (LiveEffect == nullptr)
				{
					return FAcUiRichTooltipContent();
				}
				const FAcMagicSpellValue* Definition = Self->Model->FindSpell(LiveEffect->SpellId);
				const FAcUiItemArt Art = Self->Domain != nullptr
					? Self->Domain->SpellArt(LiveEffect->IconId, LiveEffect->ScarabLevel, LiveEffect->Bitfield)
					: FAcUiItemArt();
				FText RemainingNote;
				if (Self->Model->ShouldDisplayEffectDurations() && LiveEffect->Lifetime == EAcMagicEffectLifetime::Timed)
				{
					const float Remaining = LiveEffect->RemainingSeconds - MagicElapsedSince(Self->Model);
					if (Remaining > 0.0f)
					{
						RemainingNote = FText::Format(NSLOCTEXT("MattekarMagic", "EffectRemainingNote", "Remaining: {0}"),
							AcMagicWidgetParts::DurationText(Remaining));
					}
				}
				return AcHoverCardBuilder::BuildEffectCard(*LiveEffect, Definition, Art, RemainingNote,
					UAcTooltipWidget::GetRichTooltipRoom(*Self));
			}));
		}
		else
		{
			Row->SetRowTooltip(MagicRowTooltip(Effect.Name, Effect.Description));
		}
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	bUsingHoverCardTooltips = AcUiTheme::UsesHoverCardLayout();
	// A selection whose effect ended is cleared; one the filter hides stays.
	if (!bSelectionActive)
	{
		SelectedEffectId = 0;
	}
	for (int32 SlotIndex = ShownEffects.Num(); SlotIndex < EffectRowPool.Num(); ++SlotIndex)
	{
		EffectRowPool[SlotIndex]->SetSelected(false);
		EffectRowPool[SlotIndex]->SetVisibility(ESlateVisibility::Collapsed);
	}
	const bool bRows = !ShownEffects.IsEmpty();
	if (EffectState != nullptr)
	{
		if (!bMagicAvailable)
		{
			const FString Reason = Model != nullptr ? Model->GetStatusMessage() : FString();
			EffectState->SetState(EAcUiStateKind::Unavailable, NSLOCTEXT("MattekarMagic", "UnavailableTitle",
				"Magic is unavailable"), Reason.IsEmpty() ? NSLOCTEXT("MattekarMagic", "UnavailableDetail",
				"Your spells will show here once the game sends them.") : FText::FromString(Reason));
			EffectState->SetAction(FText::GetEmpty(), FAcUiPayload());
		}
		else if (!bEffectsAvailable)
		{
			EffectState->SetState(EAcUiStateKind::Unavailable, NSLOCTEXT("MattekarMagic", "EffectsUnavailableTitle",
				"Active effects are unavailable"), NSLOCTEXT("MattekarMagic", "NativeEffectsUnavailableDetail",
				"The native client does not display active effects yet."));
			EffectState->SetAction(FText::GetEmpty(), FAcUiPayload());
		}
		else if (ActiveCount == 0)
		{
			EffectState->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarMagic", "NoEffectsTitle",
				"No active effects"), NSLOCTEXT("MattekarMagic", "NoEffectsDetail",
				"Spells cast on you appear here while they last."));
			EffectState->SetAction(FText::GetEmpty(), FAcUiPayload());
		}
		else if (!bRows)
		{
			EffectState->SetState(EAcUiStateKind::Empty, EffectFilter == 1
				? NSLOCTEXT("MattekarMagic", "NoBeneficialTitle", "No beneficial effects")
				: NSLOCTEXT("MattekarMagic", "NoHarmfulTitle", "No harmful effects"),
				NSLOCTEXT("MattekarMagic", "NoFilteredDetail", "None of your active effects are of this kind."));
			FAcUiPayload ShowAll;
			ShowAll.Key = GAcMagicShowAllEffectsKey;
			EffectState->SetAction(NSLOCTEXT("MattekarMagic", "ShowAllEffects", "Show All Effects"), ShowAll);
		}
		ShowMagicPart(EffectState, !bRows);
	}
	ShowMagicHeader(EffectHeader, bRows);
	ShowMagicPart(EffectFilterStrip, ActiveCount > 0);
	ShowMagicPart(EffectDetail, ActiveCount > 0);
	UpdateEffectDetail();
}

void UAcMagicWidget::UpdateEffectDurations()
{
	if (Model == nullptr || !Model->IsValid())
	{
		return;
	}
	const TArray<FAcMagicEffectValue>& Effects = Model->GetEffectValues();
	const float Elapsed = MagicElapsedSince(Model);
	for (int32 SlotIndex = 0; SlotIndex < ShownEffects.Num() && SlotIndex < EffectRowPool.Num(); ++SlotIndex)
	{
		if (Effects.IsValidIndex(ShownEffects[SlotIndex]))
		{
			const FAcMagicEffectValue& Effect = Effects[ShownEffects[SlotIndex]];
			const bool bTimed = Model->ShouldDisplayEffectDurations() && Effect.Lifetime == EAcMagicEffectLifetime::Timed;
			EffectRowPool[SlotIndex]->SetCellText(AcMagicWidgetParts::EffectRemaining,
				bTimed ? AcMagicWidgetParts::DurationText(Effect.RemainingSeconds - Elapsed) : FText::GetEmpty());
		}
	}
	UpdateEffectDetail();
}

void UAcMagicWidget::RefreshVisibleIcons()
{
	if (Domain == nullptr)
	{
		return;
	}
	for (const TArray<FAcMagicIconBinding>* Bindings : {&SpellIconBindings, &EffectIconBindings})
	{
		for (const FAcMagicIconBinding& Binding : *Bindings)
		{
			// Both lists' art column is their first.
			ApplyIconBinding(Binding, 0);
		}
	}
}

void UAcMagicWidget::ApplyIconBinding(const FAcMagicIconBinding& Binding, int32 Column) const
{
	if (UAcUiListRow* Row = Binding.Row.Get())
	{
		const FAcUiItemArt Art = Domain != nullptr
			? Domain->SpellArt(Binding.IconId, Binding.ScarabLevel, Binding.Bitfield) : FAcUiItemArt();
		Row->SetCellItem(Column, Art, false, false);
	}
}

void UAcMagicWidget::UpdateSpellDetail()
{
	if (SpellDetailMeta == nullptr)
	{
		return;
	}
	const FAcMagicSpellValue* Selected = Model != nullptr && SelectedSpellId != 0
		? Model->GetSpellValues().FindByPredicate([this](const FAcMagicSpellValue& Spell)
		{
			return Spell.bLearned && Spell.SpellId == SelectedSpellId;
		}) : nullptr;
	if (CastButton)
	{
		const bool bCanCast = Domain && Domain->UsesNativeCasting() && Selected;
		CastButton->SetVisibility(bCanCast ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (ForgetButton)
	{
		ForgetButton->SetVisibility(Selected ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (Selected == nullptr)
	{
		SetMagicDetailLine(SpellDetailName, FText::GetEmpty());
		SetMagicDetailLine(SpellDetailMeta, NSLOCTEXT("MattekarMagic", "SelectSpell", "Select a spell to see what it does."));
		SetMagicDetailLine(SpellDetailBody, FText::GetEmpty());
		return;
	}
	SetMagicDetailLine(SpellDetailName, FText::FromString(Selected->Name));
	SetMagicDetailLine(SpellDetailMeta, FText::Format(NSLOCTEXT("MattekarMagic", "SpellMeta", "{0}, level {1}"),
		AcMagicWidgetParts::SchoolText(Selected->School), AcMagicWidgetParts::LevelText(Selected->Level)));
	SetMagicDetailLine(SpellDetailBody, FText::FromString(Selected->Description));
}

const FAcMagicEffectValue* UAcMagicWidget::FindSelectedEffect() const
{
	return Model != nullptr && Model->IsValid() && SelectedEffectId != 0
		? Model->GetEffectValues().FindByPredicate([this](const FAcMagicEffectValue& Effect)
		{
			return Effect.RawEnchantmentId == SelectedEffectId;
		}) : nullptr;
}

void UAcMagicWidget::UpdateEffectDetail()
{
	if (EffectDetailMeta == nullptr)
	{
		return;
	}
	const FAcMagicEffectValue* Selected = FindSelectedEffect();
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	UpdatePinButton(Selected);
	if (Selected == nullptr)
	{
		SetMagicDetailLine(EffectDetailName, FText::GetEmpty());
		SetMagicDetailLine(EffectDetailMeta, NSLOCTEXT("MattekarMagic", "SelectEffect",
			"Select an effect to see what it does."));
		SetMagicDetailLine(EffectDetailBody, FText::GetEmpty());
		return;
	}
	const bool bHarmful = Selected->Classification == EAcMagicEffectClassification::Harmful;
	SetMagicDetailLine(EffectDetailName, FText::FromString(Selected->Name));
	if (EffectDetailName != nullptr)
	{
		EffectDetailName->SetColorAndOpacity(FSlateColor(AcUiKitStyle::ToneColor(
			bHarmful ? EAcUiTone::Negative : EAcUiTone::Normal, bHighContrast)));
	}
	SetMagicDetailLine(EffectDetailMeta, AcMagicWidgetParts::EffectMetaText(Selected->Classification,
		Model->ShouldDisplayEffectDurations() && Selected->Lifetime == EAcMagicEffectLifetime::Timed,
		Selected->RemainingSeconds - MagicElapsedSince(Model)));
	SetMagicDetailLine(EffectDetailBody, FText::FromString(Selected->Description));
}

void UAcMagicWidget::UpdatePinButton(const FAcMagicEffectValue* Selected)
{
	if (!PinButton)
	{
		return;
	}
	// Only a selected effect has something to pin.
	PinButton->SetVisibility(Selected && Domain ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (!Selected || !Domain)
	{
		return;
	}
	const bool bPinned = Domain->IsEffectPinned(*Selected);
	PinButton->SetLabel(bPinned ? NSLOCTEXT("MattekarMagic", "UnpinEffect", "Unpin from HUD")
		: NSLOCTEXT("MattekarMagic", "PinEffect", "Pin to HUD"));
	const bool bEnabled = bPinned || Domain->HasRoomForEffectPin();
	PinButton->SetIsEnabled(bEnabled);
	// A disabled Pin says why (ADR 0046 section 9); an enabled one says what it does.
	PinButton->SetTooltip(bEnabled
		? (bPinned ? NSLOCTEXT("MattekarMagic", "UnpinEffectTip", "Take this effect off the HUD.")
			: NSLOCTEXT("MattekarMagic", "PinEffectTip", "Show this effect on the HUD, under your effects."))
		: FText::Format(NSLOCTEXT("MattekarMagic", "PinEffectFull",
			"You can pin up to {0} effects. Unpin one to pin this."), AcLayoutProfileFormat::MaxEffectPins), false);
}

void UAcMagicWidget::HandlePinClicked()
{
	if (const FAcMagicEffectValue* Selected = FindSelectedEffect(); Selected && Domain)
	{
		// The domain tells every listener, this window included (OnEffectPinsChanged flips the label).
		Domain->ToggleEffectPin(*Selected);
	}
}

bool UAcMagicWidget::PassesSpellFilters(const FAcMagicSpellValue& Spell) const
{
	// A level or school with no check box (level IX, a custom server's own) cannot be hidden, so it always shows (#9042).
	const bool bSchoolShown = Spell.School < 1 || Spell.School > AcMagicWidgetParts::SchoolCount ||
		EnabledSchools.Contains(Spell.School);
	const bool bLevelShown = Spell.Level < 1 || Spell.Level > AcMagicWidgetParts::LevelCount ||
		EnabledLevels.Contains(Spell.Level);
	const bool bTargetShown = AcMagicWidgetParts::MatchesSpellTargetFilter(Spell, TargetFilter);
	// The search matches the spell's line too: "frost bolt" finds Icy Torment, Frost Bolt VII.
	return bSchoolShown && bLevelShown && bTargetShown &&
		(SearchText.IsEmpty() || Spell.Name.Contains(SearchText, ESearchCase::IgnoreCase) ||
			Spell.LineName.Contains(SearchText, ESearchCase::IgnoreCase));
}

void UAcMagicWidget::ShowEffect(int64 RawEnchantmentId)
{
	const FAcMagicEffectValue* Effect = Model && Model->IsValid()
		? Model->GetEffectValues().FindByPredicate([RawEnchantmentId](const FAcMagicEffectValue& Each)
		{
			return Each.RawEnchantmentId == RawEnchantmentId;
		}) : nullptr;
	SetMagicOpen(true);
	SetActiveTab(1);
	if (Effect && !MagicEffectPasses(*Effect, EffectFilter))
	{
		SetEffectFilter(0);
	}
	ActivateRow(Effect ? RawEnchantmentId : 0, true);
	for (UAcUiListRow* Row : EffectRowPool)
	{
		if (Effect && Row->IsVisible() && Row->GetPayload().Id == RawEnchantmentId && EffectRows)
		{
			EffectRows->ScrollWidgetIntoView(Row, false);
		}
	}
}

void UAcMagicWidget::ShowSpell(int64 SpellId)
{
	const FAcMagicSpellValue* Spell = Model && Model->IsValid() ? Model->FindSpell(SpellId) : nullptr;
	SetMagicOpen(true);
	SetActiveTab(0);
	if (!Spell || !Spell->bLearned)
	{
		return;
	}
	if (!PassesSpellFilters(*Spell))
	{
		ClearSearchAndFilters();
	}
	// The page the spell is listed on, in the list's own order.
	int32 Position = 0;
	for (const int32 Index : Model->GetSpellbookOrder())
	{
		const FAcMagicSpellValue& Each = Model->GetSpellValues()[Index];
		if (Each.SpellId == SpellId)
		{
			break;
		}
		Position += PassesSpellFilters(Each) ? 1 : 0;
	}
	SelectedSpellId = SpellId;
	PageIndex = Position / PageSize;
	RebuildSpellRows();
	for (UAcUiListRow* Row : SpellRowPool)
	{
		if (Row->IsVisible() && Row->GetPayload().Id == SpellId && SpellRows)
		{
			SpellRows->ScrollWidgetIntoView(Row, false);
		}
	}
}
