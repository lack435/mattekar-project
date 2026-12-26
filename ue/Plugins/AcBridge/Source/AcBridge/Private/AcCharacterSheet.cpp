#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcTooltipWidget.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"

#include "AcCharacterDomain.h"
#include "AcCharacterCantrips.h"
#include "AcHousingDomain.h"
#include "AcMagicModel.h"
#include "AcServerFeatures.h"
#include "AcSocialModel.h"
#include "AcUiInventoryModel.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSection.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Misc/ConfigCacheIni.h"
#include "Widgets/SWidget.h"

// The window's size before the registry gives one, and the smallest a resize allows.
static const FVector2D GAcCharacterSheetFallbackSize(820.0, 640.0);
static const FVector2D GAcCharacterSheetFallbackMinSize(540.0, 420.0);
// Version 3 has Information (6), Cantrips (7), Luminance (8).
// Unversioned (<2) had Information (6), Luminance (7); version 2 had Cantrips (6), Luminance (7).
static constexpr int32 GAcCharacterSheetLastTabVersion = 3;

void UAcCharacterSheetWidget::SetCharacterDomain(UAcCharacterDomain* InDomain)
{
	Domain = InDomain;
	TitleModel = Domain != nullptr ? Domain->GetTitleModel() : nullptr;
	HousingModel = Domain != nullptr ? Domain->GetHousingModel() : nullptr;
}

void UAcCharacterSheetWidget::SetCharacterSheetOpen(bool bOpen)
{
	if (!bOpen && WidgetTree != nullptr)
	{
		// A closing sheet answers its pending questions no (each releases its own keyboard claim;
		// the training proposal ends with it, silently).
		UAcUiConfirmation::DismissAllIn(*WidgetTree);
	}
	const bool bWasOpen = bCharacterSheetOpen;
	bCharacterSheetOpen = bOpen;
	ClearSelection();
	if (bOpen)
	{
		// Only the frame takes clicks; the viewport-sized root passes the rest through, and
		// opening takes no keyboard focus: the keyboard stays with the game (ADR 0046 section 6).
		SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		RefreshOfferedTabs();
		// #2418: an open sheet follows the models as they change; opened again (a tab shown through
		// ac_ui or the domain) it shows its page as it is.
		if (!bWasOpen)
		{
			ApplyModel();
		}
	}
	else
	{
		SetVisibility(ESlateVisibility::Collapsed);
		// The search is kept on close, not on every keystroke.
		SavePreferences();
	}
}

UAcCharacterSheetWidget::UAcCharacterSheetWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("CharacterSheet");
	PreferencesSection = AcCharacterSheetPrivate::CharacterSheetConfigSection;
}

void UAcCharacterSheetWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// #2475: the tab's content keeps its scroll bar's room, so a tab that scrolls and one that does not share a width.
	if (ContentScroll != nullptr)
	{
		KeepScrollBarRoom(*ContentScroll);
	}
	LoadPreferences();
	Model = Domain != nullptr ? Domain->GetModel() : nullptr;
	TitleModel = Domain != nullptr ? Domain->GetTitleModel() : nullptr;
	HousingModel = Domain != nullptr ? Domain->GetHousingModel() : nullptr;
	if (Model != nullptr)
	{
		Model->OnCharacterChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleModelChanged);
	}
	if (TitleModel != nullptr)
	{
		TitleModel->OnTitlesChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleTitleModelChanged);
	}
	if (HousingModel != nullptr)
	{
		HousingModel->OnHousingChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleHousingModelChanged);
	}
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	SocialModel = Bridge != nullptr ? Bridge->GetSocialModel() : nullptr;
	if (SocialModel != nullptr)
	{
		SocialModel->OnSocialChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleSocialModelChanged);
	}
	InventoryModel = Bridge != nullptr ? Bridge->GetInventoryModel() : nullptr;
	if (InventoryModel != nullptr)
	{
		InventoryModel->OnInventoryChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleInventoryModelChanged);
		InventoryModel->OnDetailChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleInventoryDetailChanged);
	}
	MagicModel = Bridge != nullptr ? Bridge->GetMagicModel() : nullptr;
	if (MagicModel != nullptr)
	{
		MagicModel->OnMagicChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleMagicModelChanged);
	}
	LastCantripIconResidencyGeneration = Domain != nullptr ? Domain->GetSpellIconResidencyGeneration() : 0u;
	if (const UAcHousingDomain* Housing = FindHousingDomain())
	{
		bKnownOutsideAllegiance = Housing->IsKnownOutsideAllegiance();
	}
	SetVisibility(bCharacterSheetOpen
		? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	ApplyModel();
	// The kit controls repaint themselves; the scroll bar and the content's own text and level
	// meter (colours set when built) are repainted here on a contrast toggle or theme reload.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		if (ContentScroll != nullptr)
		{
			AcUiKitStyle::ApplyScrollBar(*ContentScroll, AcUiPresentation::IsHighContrast());
		}
		ApplyModel();
	});
}

void UAcCharacterSheetWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (WidgetTree != nullptr)
	{
		UAcUiConfirmation::DismissAllIn(*WidgetTree);
	}
	if (AbandonPrompt != nullptr)
	{
		// Off the Property tab it is out of the tree (the walk above does not reach it).
		AbandonPrompt->Dismiss();
	}
	if (Model != nullptr)
	{
		Model->OnCharacterChanged.RemoveDynamic(
			this, &UAcCharacterSheetWidget::HandleModelChanged);
	}
	if (TitleModel != nullptr)
	{
		TitleModel->OnTitlesChanged.RemoveDynamic(
			this, &UAcCharacterSheetWidget::HandleTitleModelChanged);
	}
	if (HousingModel != nullptr)
	{
		HousingModel->OnHousingChanged.RemoveDynamic(
			this, &UAcCharacterSheetWidget::HandleHousingModelChanged);
	}
	if (SocialModel != nullptr)
	{
		SocialModel->OnSocialChanged.RemoveDynamic(
			this, &UAcCharacterSheetWidget::HandleSocialModelChanged);
	}
	if (InventoryModel != nullptr)
	{
		InventoryModel->OnInventoryChanged.RemoveDynamic(
			this, &UAcCharacterSheetWidget::HandleInventoryModelChanged);
		InventoryModel->OnDetailChanged.RemoveDynamic(
			this, &UAcCharacterSheetWidget::HandleInventoryDetailChanged);
	}
	if (MagicModel != nullptr)
	{
		MagicModel->OnMagicChanged.RemoveDynamic(
			this, &UAcCharacterSheetWidget::HandleMagicModelChanged);
	}
	// The search is kept on close, not on every keystroke.
	SavePreferences();
	Model = nullptr;
	TitleModel = nullptr;
	HousingModel = nullptr;
	SocialModel = nullptr;
	InventoryModel = nullptr;
	MagicModel = nullptr;
	CachedCantripReport.Reset();
	Domain = nullptr;
	Super::NativeDestruct();
}

void UAcCharacterSheetWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (bCharacterSheetOpen && ActiveTab == EAcCharacterSheetTab::Information)
	{
		// #8978: a Society change reaches the qualities with no model change; check it twice a second.
		InformationSocietyCheckSeconds -= InDeltaTime;
		if (InformationSocietyCheckSeconds <= 0.0f)
		{
			InformationSocietyCheckSeconds = 0.5f;
			RefreshInformationIfSocietyChanged();
		}
		return;
	}
	if (!bCharacterSheetOpen || ActiveTab != EAcCharacterSheetTab::Cantrips || Domain == nullptr)
	{
		return;
	}
	const uint64 IconGeneration = Domain->GetSpellIconResidencyGeneration();
	if (IconGeneration != LastCantripIconResidencyGeneration)
	{
		LastCantripIconResidencyGeneration = IconGeneration;
		RefreshCantripIcons();
	}
}

bool UAcCharacterSheetWidget::DismissForEscape()
{
	if (!bCharacterSheetOpen)
	{
		return false;
	}
	// The window manager answers a pending kit question first; a direct call does the same.
	if (WidgetTree != nullptr && UAcUiConfirmation::DismissAllIn(*WidgetTree) > 0)
	{
		return true;
	}
	SetCharacterSheetOpen(false);
	return true;
}

bool UAcCharacterSheetWidget::HasSearchField() const
{
	// Not while a question is pending: it holds the keyboard.
	return bCharacterSheetOpen && SearchBox != nullptr &&
		(WidgetTree == nullptr || !UAcUiConfirmation::IsAnyPendingIn(*WidgetTree));
}

bool UAcCharacterSheetWidget::FocusSearchField()
{
	if (!HasSearchField())
	{
		return false;
	}
	// The field filters the Skills and Titles tabs; from any other tab, search skills.
	if (ActiveTab != EAcCharacterSheetTab::Skills && ActiveTab != EAcCharacterSheetTab::Titles)
	{
		SelectTab(EAcCharacterSheetTab::Skills);
	}
	SearchBox->SetKeyboardFocus();
	return SearchBox->HasKeyboardFocus();
}

FVector2D UAcCharacterSheetWidget::GetFrameSize() const
{
	FVector2D Size = FVector2D::ZeroVector;
	return GetResizableSize(Size) ? Size : FVector2D::ZeroVector;
}

bool UAcCharacterSheetWidget::IsTabOffered(EAcCharacterSheetTab Tab) const
{
	switch (Tab)
	{
	case EAcCharacterSheetTab::Titles:
		return AcServerFeatures::IsSupportedIn(*this, AcCore::EServerFeature::Titles);
	case EAcCharacterSheetTab::Augmentations:
	case EAcCharacterSheetTab::Luminance:
		return AcServerFeatures::IsSupportedIn(*this, AcCore::EServerFeature::LaterAdvancement);
	default:
		return true;
	}
}

void UAcCharacterSheetWidget::RefreshOfferedTabs()
{
	if (WindowChrome == nullptr || WindowChrome->GetTabStrip() == nullptr)
	{
		return;
	}
	for (const EAcCharacterSheetTab Tab : {EAcCharacterSheetTab::Augmentations, EAcCharacterSheetTab::Titles,
		EAcCharacterSheetTab::Luminance})
	{
		WindowChrome->GetTabStrip()->SetTabShown(AcCharacterSheetPrivate::TabStripIndex(Tab), IsTabOffered(Tab));
	}
	if (!IsTabOffered(ActiveTab))
	{
		SelectTab(ActiveTab); // Shows Attributes instead.
	}
	else if (ReplacedTab && IsTabOffered(*ReplacedTab))
	{
		SelectTab(*ReplacedTab);
	}
}

void UAcCharacterSheetWidget::SelectTab(EAcCharacterSheetTab InTab)
{
	EAcCharacterSheetTab Tab = AcCharacterSheetPrivate::ShownTab(InTab);
	const bool bOffered = IsTabOffered(Tab);
	ReplacedTab.Reset();
	if (!bOffered)
	{
		ReplacedTab = Tab;
		Tab = EAcCharacterSheetTab::Attributes;
	}
	if (ActiveTab != Tab)
	{
		// A tab change answers a pending question no before its prompt leaves the view.
		if (WidgetTree != nullptr)
		{
			UAcUiConfirmation::DismissAllIn(*WidgetTree);
		}
		// The page left keeps its place (its scroll and selection) for when it shows again: the player goes back and
		// forth between Attributes and Skills to weigh where to spend experience.
		const int32 LeftPage = static_cast<int32>(ActiveTab);
		if (PageStates.IsValidIndex(LeftPage))
		{
			FAcCharacterSheetPageState& Left = PageStates[LeftPage];
			Left.ScrollOffset = ContentScroll != nullptr
				? FMath::Min(ContentScroll->GetScrollOffset(), ContentScroll->GetScrollOffsetOfEnd()) : 0.0f;
			Left.SelectedKind = SelectedKind;
			Left.SelectedId = SelectedId;
		}
		ActiveTab = Tab;
		ClearSelection();
		if (bOffered)
		{
			// Not what stands in for a tab this server lacks: the player's own choice is kept for the next server.
			NoteTabChanged();
			// #2418: to the config now, to disk on close (as the search): a tab click writes no file.
			SavePreferences(false);
		}
		RefreshTabs();
		// #2418: the tab's kept page, refreshed only when what it shows changed since it last showed.
		ShowActivePage();
		RestorePagePlace();
		return;
	}
	RefreshTabs();
	ShowActivePage();
}

void UAcCharacterSheetWidget::RestorePagePlace()
{
	const int32 Tab = static_cast<int32>(ActiveTab);
	if (!PageStates.IsValidIndex(Tab))
	{
		return;
	}
	const FAcCharacterSheetPageState& Page = PageStates[Tab];
	if (ContentScroll != nullptr)
	{
		// The scroll box clamps it to the page's height when it lays the page out.
		ContentScroll->SetScrollOffset(Page.ScrollOffset);
	}
	// A row the refresh left out (a search, a change of class) is not selected again.
	if (Page.SelectedKind != EAcCharacterSheetRowKind::None &&
		Page.ShownRows.Contains(AcCharacterSheetPrivate::RowKey(Page.SelectedKind, Page.SelectedId)))
	{
		SelectRow(Page.SelectedKind, Page.SelectedId);
	}
}

void UAcCharacterSheetWidget::SetSkillSearchText(const FString& SearchText)
{
	const bool bTitles = ActiveTab == EAcCharacterSheetTab::Titles;
	FString& ActiveSearch = bTitles ? TitleSearchText : SkillSearchText;
	if (!ActiveSearch.Equals(SearchText))
	{
		// The page it filters refreshes when it shows.
		MarkPageStale(bTitles ? EAcCharacterSheetTab::Titles : EAcCharacterSheetTab::Skills);
	}
	ActiveSearch = SearchText;
	ClearSelection();
	if (SearchBox != nullptr &&
		!SearchBox->GetText().ToString().Equals(SearchText))
	{
		SearchBox->SetText(FText::FromString(SearchText));
	}
	// The search string remains live in the widget and is persisted on close or the
	// next discrete preference action. Do not force a durable two-file transaction on
	// every keystroke.
	NoteSearchChanged();
	const int32 Tab = static_cast<int32>(ActiveTab);
	if ((ActiveTab == EAcCharacterSheetTab::Skills || bTitles) && PageStates.IsValidIndex(Tab) && PageStates[Tab].bStale)
	{
		// #2418: the kept rows are filtered in place (hidden, not rebuilt).
		RebuildContent();
	}
}

bool UAcCharacterSheetWidget::SelectFirstVisibleRow()
{
	const int32 Tab = static_cast<int32>(ActiveTab);
	const TObjectPtr<UAcUiListRow>* First = PageStates.IsValidIndex(Tab) && PageStates[Tab].ShownRows.Num() > 0
		? RowPool.Find(PageStates[Tab].ShownRows[0]) : nullptr;
	if (First == nullptr || *First == nullptr)
	{
		return false;
	}
	const FAcUiPayload Payload = (*First)->GetPayload();
	SelectRow(static_cast<EAcCharacterSheetRowKind>(Payload.Aux), static_cast<int32>(Payload.Id));
	return true;
}

void UAcCharacterSheetWidget::SelectRow(
	EAcCharacterSheetRowKind Kind, int32 Id)
{
	if (Kind == EAcCharacterSheetRowKind::Cantrip)
	{
		// Cantrips rows are read-only summaries; never open the empty selection footer for them.
		ClearSelection();
		return;
	}
	SelectedKind = Kind;
	SelectedId = Id;
	const uint64 Selected = AcCharacterSheetPrivate::RowKey(Kind, Id);
	for (const TPair<uint64, TObjectPtr<UAcUiListRow>>& Row : RowPool)
	{
		Row.Value->SetSelected(Row.Key == Selected);
	}
	RefreshFooter();
}

void UAcCharacterSheetWidget::ToggleSection(FName Section)
{
	ApplySectionExpansion(Section, IsSectionCollapsed(Section));
}

void UAcCharacterSheetWidget::ApplySectionExpansion(FName Section, bool bExpanded)
{
	SectionCollapsed.FindOrAdd(Section) = !bExpanded;
	NoteSectionChanged(Section);
	SavePreferences(false);
	RebuildContent();
}

void UAcCharacterSheetWidget::HandleModelChanged()
{
	ApplyModel();
}

void UAcCharacterSheetWidget::HandleTitleModelChanged()
{
	ApplyModel();
}

void UAcCharacterSheetWidget::HandleInventoryModelChanged()
{
	MarkPageStale(EAcCharacterSheetTab::Cantrips);
	bool bInformationChanged = false;
	if (InventoryModel != nullptr)
	{
		const int32 Weight = InventoryModel->GetCurrentBurden();
		const int32 Capacity = InventoryModel->GetMaximumBurden();
		if (Weight != LastInformationBurdenWeight || Capacity != LastInformationBurdenCapacity)
		{
			MarkPageStale(EAcCharacterSheetTab::Information);
			bInformationChanged = true;
		}
	}
	if (bCharacterSheetOpen &&
		(ActiveTab == EAcCharacterSheetTab::Cantrips ||
			(bInformationChanged && ActiveTab == EAcCharacterSheetTab::Information)))
	{
		ShowActivePage();
	}
}

void UAcCharacterSheetWidget::HandleInventoryDetailChanged(const FAcUiInventoryDetail& Detail)
{
	if (InventoryModel != nullptr)
	{
		FAcUiInventoryItem Item;
		if (!InventoryModel->FindItem(Detail.Iid, Item) || !Item.bWielded)
		{
			return;
		}
	}
	MarkPageStale(EAcCharacterSheetTab::Cantrips);
	if (bCharacterSheetOpen && ActiveTab == EAcCharacterSheetTab::Cantrips)
	{
		ShowActivePage();
	}
}

void UAcCharacterSheetWidget::HandleMagicModelChanged()
{
	MarkPageStale(EAcCharacterSheetTab::Cantrips);
	if (bCharacterSheetOpen && ActiveTab == EAcCharacterSheetTab::Cantrips)
	{
		ShowActivePage();
	}
}

void UAcCharacterSheetWidget::HandleTabSelected(int32 TabIndex)
{
	if (TabIndex >= 0 && TabIndex <= AcCharacterSheetPrivate::TabStripIndex(AcCharacterSheetPrivate::LastCharacterSheetTab))
	{
		SelectTab(AcCharacterSheetPrivate::TabAtStripIndex(TabIndex));
	}
}

void UAcCharacterSheetWidget::HandleSearchChanged(const FText& Text)
{
	SetSkillSearchText(Text.ToString());
}

void UAcCharacterSheetWidget::HandleRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	SelectRow(static_cast<EAcCharacterSheetRowKind>(Payload.Aux), static_cast<int32>(Payload.Id));
}

void UAcCharacterSheetWidget::HandleSectionExpansionChanged(UAcUiSection& Section, bool bExpanded,
	const FAcUiPayload& Payload)
{
	(void)Section;
	ApplySectionExpansion(Payload.Key, bExpanded);
}

void UAcCharacterSheetWidget::ClearSelection()
{
	SelectedKind = EAcCharacterSheetRowKind::None;
	SelectedId = 0;
	for (const TPair<uint64, TObjectPtr<UAcUiListRow>>& Row : RowPool)
	{
		Row.Value->SetSelected(false);
	}
	RefreshFooter();
}

void UAcCharacterSheetWidget::SetDefaultSectionStates()
{
	SectionCollapsed.Reset();
	SectionCollapsed.Add(AcCharacterSheetPrivate::SectionAugNotAcquired, true);
}

void UAcCharacterSheetWidget::LoadPreferences()
{
	if (bPreferencesLoaded)
	{
		return;
	}
	bPreferencesLoaded = true;
	SetDefaultSectionStates();
	SavedPreferences.SectionCollapsed = SectionCollapsed;
	if (GConfig == nullptr)
	{
		return;
	}
	int32 StoredTab = 0;
	if (GConfig->GetInt(
		*PreferencesSection, TEXT("LastTab"), StoredTab,
		UMattekarPlayerSettings::GetUserConfigFilename()))
	{
		int32 StoredTabVersion = 0;
		GConfig->GetInt(
			*PreferencesSection, TEXT("LastTabVersion"), StoredTabVersion,
			UMattekarPlayerSettings::GetUserConfigFilename());
		if (StoredTabVersion < 2 && StoredTab == 7)
		{
			StoredTab = static_cast<int32>(EAcCharacterSheetTab::Luminance);
		}
		else if (StoredTabVersion == 2 && StoredTab == 6)
		{
			StoredTab = static_cast<int32>(EAcCharacterSheetTab::Cantrips);
		}
		else if (StoredTabVersion == 2 && StoredTab == 7)
		{
			StoredTab = static_cast<int32>(EAcCharacterSheetTab::Luminance);
		}
		ActiveTab = AcCharacterSheetPrivate::ShownTab(static_cast<EAcCharacterSheetTab>(
			FMath::Clamp(StoredTab, 0,
				static_cast<int32>(AcCharacterSheetPrivate::LastCharacterSheetTab))));
	}
	GConfig->GetString(
		*PreferencesSection, TEXT("SkillSearch"),
		SkillSearchText, UMattekarPlayerSettings::GetUserConfigFilename());
	GConfig->GetString(
		*PreferencesSection, TEXT("TitleSearch"),
		TitleSearchText, UMattekarPlayerSettings::GetUserConfigFilename());
	for (TPair<FName, bool>& Pair : SectionCollapsed)
	{
		bool Stored = Pair.Value;
		const FString Key = TEXT("Section.") + Pair.Key.ToString();
		if (GConfig->GetBool(
			*PreferencesSection, *Key, Stored,
			UMattekarPlayerSettings::GetUserConfigFilename()))
		{
			Pair.Value = Stored;
		}
	}
	if (SearchBox != nullptr)
	{
		SearchBox->SetText(FText::FromString(
			ActiveTab == EAcCharacterSheetTab::Titles
				? TitleSearchText : SkillSearchText));
	}
	SavedPreferences.LastTab = ActiveTab;
	SavedPreferences.SkillSearch = SkillSearchText;
	SavedPreferences.TitleSearch = TitleSearchText;
	SavedPreferences.SectionCollapsed = SectionCollapsed;
}

bool UAcCharacterSheetWidget::IsPreferenceWriteBlocked() const
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		return true;
	}
	const UAcUiWindowManager* WindowManager = GetPresentingWindowManager();
	if (WindowManager == nullptr)
	{
		WindowManager = UAcUiWindowManager::Get(GetWorld());
	}
	return WindowManager != nullptr && WindowManager->GetLayoutProfiles().IsSessionReadOnly();
}

void UAcCharacterSheetWidget::NoteTabChanged()
{
	// What tooling does to the sheet (ac_ui, the UI gallery) lasts this session only.
	if (!IsPreferenceWriteBlocked())
	{
		SavedPreferences.LastTab = ActiveTab;
		bPreferencesDirty = true;
	}
}

void UAcCharacterSheetWidget::NoteSearchChanged()
{
	if (!IsPreferenceWriteBlocked())
	{
		// The field shows one search at a time: the Titles tab's, else the skills'.
		if (ActiveTab == EAcCharacterSheetTab::Titles)
		{
			SavedPreferences.TitleSearch = TitleSearchText;
		}
		else
		{
			SavedPreferences.SkillSearch = SkillSearchText;
		}
		bPreferencesDirty = true;
	}
}

void UAcCharacterSheetWidget::NoteSectionChanged(FName Section)
{
	if (!IsPreferenceWriteBlocked())
	{
		SavedPreferences.SectionCollapsed.FindOrAdd(Section) = IsSectionCollapsed(Section);
		bPreferencesDirty = true;
	}
}

void UAcCharacterSheetWidget::SavePreferences(bool bFlush)
{
	if (!bPreferencesLoaded || GConfig == nullptr || IsPreferenceWriteBlocked())
	{
		return;
	}
	if (bPreferencesDirty)
	{
		WritePreferencesToConfig();
	}
	if (bFlush && bPreferencesUnflushed)
	{
		bPreferencesUnflushed = false;
		if (bFlushPreferences)
		{
			FString FlushError;
			if (!UMattekarPlayerSettings::FlushUserConfig(FlushError))
			{
				// Keep the change pending so the next save tries again (#9058).
				bPreferencesUnflushed = true;
				UE_LOG(LogAcUi, Warning, TEXT("Character sheet: preferences not saved: %s"), *FlushError);
			}
		}
	}
}

void UAcCharacterSheetWidget::WritePreferencesToConfig()
{
	bPreferencesDirty = false;
	bPreferencesUnflushed = true;
	GConfig->SetInt(
		*PreferencesSection, TEXT("LastTab"),
		static_cast<int32>(SavedPreferences.LastTab), UMattekarPlayerSettings::GetUserConfigFilename());
	GConfig->SetInt(
		*PreferencesSection, TEXT("LastTabVersion"),
		GAcCharacterSheetLastTabVersion, UMattekarPlayerSettings::GetUserConfigFilename());
	GConfig->SetString(
		*PreferencesSection, TEXT("SkillSearch"),
		*SavedPreferences.SkillSearch, UMattekarPlayerSettings::GetUserConfigFilename());
	GConfig->SetString(
		*PreferencesSection, TEXT("TitleSearch"),
		*SavedPreferences.TitleSearch, UMattekarPlayerSettings::GetUserConfigFilename());
	for (const TPair<FName, bool>& Pair : SavedPreferences.SectionCollapsed)
	{
		const FString Key = TEXT("Section.") + Pair.Key.ToString();
		GConfig->SetBool(
			*PreferencesSection, *Key, Pair.Value,
			UMattekarPlayerSettings::GetUserConfigFilename());
	}
}

bool UAcCharacterSheetWidget::IsSectionCollapsed(FName Section) const
{
	if (const bool* Found = SectionCollapsed.Find(Section))
	{
		return *Found;
	}
	return false;
}

TSharedRef<SWidget> UAcCharacterSheetWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("CharacterSheetCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// ADR 0046 P3: the registry gives the window's size, and the smallest a resize allows.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("CharacterSheet"));
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcCharacterSheetFallbackSize;
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0
			? Descriptor->MinSize : GAcCharacterSheetFallbackMinSize;
		Frame = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("CharacterSheetFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			FrameSlot->SetAnchors(FAnchors(0.5f, 0.5f));
			FrameSlot->SetAlignment(FVector2D(0.5f, 0.5f));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		// The frame draws the grip; a resize never goes below the registry's minimum.
		SetHudResizableRoot(Frame, MinSize);

		// ADR 0046 P2: the kit's window frame carries the title, the close control, the tabs and
		// the status line; the panel adopts it (UAcHudPanel::RebuildWidget) and drags by its
		// title bar, and its close closes through the window manager.
		WindowChrome = WidgetTree->ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			TEXT("CharacterSheetWindowFrame"));
		WindowChrome->SetTitle(NSLOCTEXT("MattekarCharacter", "WindowTitle", "Character"));
		// No Summary tab: the Attributes tab's header says who the character is (AcCharacterSheetPrivate::TabStripIndex).
		WindowChrome->GetTabStrip()->SetLabels({
			NSLOCTEXT("MattekarCharacter", "AttributesTab", "Attributes"),
			NSLOCTEXT("MattekarCharacter", "SkillsTab", "Skills"),
			NSLOCTEXT("MattekarCharacter", "AugmentationsTab", "Augmentations"),
			NSLOCTEXT("MattekarCharacter", "TitlesTab", "Titles"),
			NSLOCTEXT("MattekarCharacter", "PropertyTab", "Property"),
			NSLOCTEXT("MattekarCharacter", "InformationTab", "Information"),
			NSLOCTEXT("MattekarCharacter", "CantripsTab", "Cantrips"),
			NSLOCTEXT("MattekarCharacter", "LuminanceTab", "Luminance")});
		WindowChrome->GetTabStrip()->SetSelectedIndex(AcCharacterSheetPrivate::TabStripIndex(ActiveTab));
		WindowChrome->GetTabStrip()->OnTabSelected.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleTabSelected);
		Frame->AddChild(WindowChrome);
		UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("CharacterSheetRoot"));
		WindowChrome->AddChild(Root);
		// Retail's header over the Attributes and Skills pages: who the character is, the experience and the level.
		BuildHeader(Root);

		// ADR 0046 P3 kit: the search is a Search-role text field; ui.window_search focuses it.
		SearchBox = WidgetTree->ConstructWidget<UAcUiTextField>(
			UAcUiTextField::StaticClass(), TEXT("CharacterSearch"));
		SearchBox->SetRole(EAcUiTextFieldRole::Search);
		SearchBox->SetPlaceholder(NSLOCTEXT("MattekarCharacter", "SkillSearchPlaceholder", "Search Skills"));
		UAcTooltipWidget::Apply(SearchBox, NSLOCTEXT("MattekarCharacter", "SkillSearchTooltip",
			"Filters skill names and descriptions without changing their order."));
		SearchBox->OnTextChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleSearchChanged);
		if (UVerticalBoxSlot* SearchSlot =
			Root->AddChildToVerticalBox(SearchBox))
		{
			SearchSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
		}

		BuildLuminanceBar(Root);

		ContentScroll = WidgetTree->ConstructWidget<UScrollBox>(
			UScrollBox::StaticClass(), TEXT("CharacterSheetScroll"));
		ContentScroll->SetConsumeMouseWheel(
			EConsumeMouseWheel::WhenScrollingPossible);
		AcUiKitStyle::ApplyScrollBar(*ContentScroll, AcUiPresentation::IsHighContrast());
		if (UVerticalBoxSlot* ContentSlot =
			Root->AddChildToVerticalBox(ContentScroll))
		{
			ContentSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			ContentSlot->SetPadding(FMargin(0.0f, 2.0f));
		}
		PagesBox = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("CharacterSheetContent"));
		ContentScroll->AddChild(PagesBox);
		// #2418: a page per tab, built when it first shows and kept; ShowActivePage shows the active one.
		Pages.Reset();
		PageStates.Reset();
		for (int32 Tab = 0; Tab <= static_cast<int32>(AcCharacterSheetPrivate::LastCharacterSheetTab); ++Tab)
		{
			UVerticalBox* Page = WidgetTree->ConstructWidget<UVerticalBox>(
				UVerticalBox::StaticClass(), FName(*FString::Printf(TEXT("CharacterPage%d"), Tab)));
			Page->SetVisibility(ESlateVisibility::Collapsed);
			PagesBox->AddChild(Page);
			Pages.Add(Page);
		}
		PageStates.SetNum(Pages.Num());
		Content = Pages[static_cast<int32>(ActiveTab)];

		BuildFooter(Root);
	}
	LoadPreferences();
	RefreshTabs();
	return Super::RebuildWidget();
}

void UAcCharacterSheetWidget::BuildFooter(UVerticalBox* Root)
{
	Footer = WidgetTree->ConstructWidget<UBorder>(
		UBorder::StaticClass(), TEXT("CharacterSheetFooter"));
	AcTextStyle::RegisterBrushColor(Footer, AcTextStyle::EAcPaletteRole::Panel, 1.0f);
	Footer->SetPadding(FMargin(8.0f));
	Footer->SetVisibility(ESlateVisibility::Collapsed);
	if (UVerticalBoxSlot* FooterSlot =
		Root->AddChildToVerticalBox(Footer))
	{
		FooterSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	}
	// ADR 0046 P3 kit: Train asks in place of the footer's row (CharacterTrainPrompt/Confirm answers
	// it); the prompt holds the keyboard while it asks (Enter trains, Escape answers no).
	TrainPrompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		TEXT("CharacterTrainPrompt"));
	TrainPrompt->OnPayloadConfirmed().AddUObject(this, &UAcCharacterSheetWidget::HandleTrainPromptConfirmed);
	TrainPrompt->OnPayloadDismissed().AddUObject(this, &UAcCharacterSheetWidget::HandleTrainPromptDismissed);
	Footer->AddChild(TrainPrompt);
	UHorizontalBox* FooterRow = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("CharacterSheetFooterRow"));
	TrainPrompt->SetContent(FooterRow);
	UVerticalBox* FooterColumn = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("CharacterSheetFooterColumn"));
	if (UHorizontalBoxSlot* FooterColumnSlot = FooterRow->AddChildToHorizontalBox(FooterColumn))
	{
		FooterColumnSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		FooterColumnSlot->SetVerticalAlignment(VAlign_Center);
	}
	// Retail's footer on the Attributes and Skills tabs: what to do, or the selection, over two label/value lines.
	FooterLines = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("CharacterSheetFooterLines"));
	FooterColumn->AddChildToVerticalBox(FooterLines);
	// The heading as retail's: "Health: 6/24", then what vitae takes and what enchantments add or take, each in its
	// own colour, centred together.
	UHorizontalBox* HeadingLine = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("CharacterSheetFooterHeadingLine"));
	if (UVerticalBoxSlot* HeadingSlot = FooterLines->AddChildToVerticalBox(HeadingLine))
	{
		HeadingSlot->SetHorizontalAlignment(HAlign_Center);
		HeadingSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	}
	FooterHeading = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree, TEXT("CharacterSheetFooterHeading"),
		FText::GetEmpty(), 13, AcTextStyle::Accent());
	FooterHeadingVitae = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree, TEXT("CharacterSheetFooterHeadingVitae"),
		FText::GetEmpty(), 13, AcTextStyle::Info());
	FooterHeadingModifier = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree,
		TEXT("CharacterSheetFooterHeadingModifier"), FText::GetEmpty(), 13, AcTextStyle::Positive());
	for (UTextBlock* Run : {FooterHeading.Get(), FooterHeadingVitae.Get(), FooterHeadingModifier.Get()})
	{
		HeadingLine->AddChildToHorizontalBox(Run)->SetVerticalAlignment(VAlign_Center);
	}
	FooterLabels.Reset();
	FooterValues.Reset();
	for (int32 Line = 0; Line < 2; ++Line)
	{
		UHorizontalBox* LineRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			FName(*FString::Printf(TEXT("CharacterSheetFooterLine%d"), Line)));
		UTextBlock* Label = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree,
			FName(*FString::Printf(TEXT("CharacterSheetFooterLabel%d"), Line)), FText::GetEmpty(), 11,
			AcTextStyle::TextMuted());
		UTextBlock* Value = AcCharacterSheetPrivate::MakeCharacterText(WidgetTree,
			FName(*FString::Printf(TEXT("CharacterSheetFooterValue%d"), Line)), FText::GetEmpty(), 11);
		LineRow->AddChildToHorizontalBox(Label)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		LineRow->AddChildToHorizontalBox(Value);
		FooterLines->AddChildToVerticalBox(LineRow)->SetPadding(FMargin(0.0f, 1.0f));
		FooterLabels.Add(Label);
		FooterValues.Add(Value);
	}
	FooterText = AcCharacterSheetPrivate::MakeCharacterText(
		WidgetTree, TEXT("CharacterSheetFooterText"),
		FText::GetEmpty(), 10);
	FooterText->SetAutoWrapText(true);
	FooterColumn->AddChildToVerticalBox(FooterText);
	// ADR 0046 P3 kit: the selection's actions are kit buttons, named <Window><Control>.
	auto MakeAction = [&](const TCHAR* Name, const FText& Label, EAcUiButtonRole Role)
	{
		UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(
			UAcUiButton::StaticClass(), FName(Name));
		Button->SetRole(Role);
		Button->SetLabel(Label);
		return Button;
	};
	auto AddAction = [&](const TCHAR* Name, const FText& Label, EAcUiButtonRole Role)
	{
		UAcUiButton* Button = MakeAction(Name, Label, Role);
		if (UHorizontalBoxSlot* ActionSlot =
			FooterRow->AddChildToHorizontalBox(Button))
		{
			ActionSlot->SetPadding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			ActionSlot->SetVerticalAlignment(VAlign_Center);
		}
		return Button;
	};
	// +1 over +10, at one width, always there on Attributes and Skills (off with nothing to raise), so a selection
	// never moves the lines beside them. Train takes their place for an untrained skill (the two never both apply):
	// both share one cell, the one not in use hidden but keeping its room.
	FooterActions = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("CharacterSheetFooterActions"));
	if (UHorizontalBoxSlot* ActionsSlot = FooterRow->AddChildToHorizontalBox(FooterActions))
	{
		ActionsSlot->SetPadding(FMargin(8.0f, 0.0f, 0.0f, 0.0f));
		ActionsSlot->SetVerticalAlignment(VAlign_Center);
	}
	FooterRaise = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("CharacterSheetFooterRaise"));
	if (UOverlaySlot* RaiseSlot = FooterActions->AddChildToOverlay(FooterRaise))
	{
		RaiseSlot->SetHorizontalAlignment(HAlign_Fill);
		RaiseSlot->SetVerticalAlignment(VAlign_Center);
	}
	Raise1Button = MakeAction(TEXT("CharacterRaise1"),
		NSLOCTEXT("MattekarCharacter", "Raise1", "+1"), EAcUiButtonRole::Secondary);
	Raise10Button = MakeAction(TEXT("CharacterRaise10"),
		NSLOCTEXT("MattekarCharacter", "Raise10", "+10"), EAcUiButtonRole::Secondary);
	FooterRaise->AddChildToVerticalBox(Raise1Button)->SetHorizontalAlignment(HAlign_Fill);
	if (UVerticalBoxSlot* Raise10Slot = FooterRaise->AddChildToVerticalBox(Raise10Button))
	{
		Raise10Slot->SetHorizontalAlignment(HAlign_Fill);
		Raise10Slot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	}
	TrainButton = MakeAction(TEXT("CharacterTrain"),
		NSLOCTEXT("MattekarCharacter", "Train", "Train"), EAcUiButtonRole::Primary);
	if (UOverlaySlot* TrainSlot = FooterActions->AddChildToOverlay(TrainButton))
	{
		TrainSlot->SetHorizontalAlignment(HAlign_Fill);
		TrainSlot->SetVerticalAlignment(VAlign_Center);
	}
	SetTitleButton = AddAction(TEXT("CharacterSetTitle"),
		NSLOCTEXT("MattekarCharacter", "SetTitle", "Set as Title"), EAcUiButtonRole::Secondary);
	Raise1Button->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleRaise1Clicked);
	Raise10Button->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleRaise10Clicked);
	TrainButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleTrainClicked);
	SetTitleButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleSetTitleClicked);
}
