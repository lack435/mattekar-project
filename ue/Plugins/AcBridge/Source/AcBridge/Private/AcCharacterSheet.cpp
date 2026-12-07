#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcTooltipWidget.h"
#include "AcBridgeSubsystem.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"

#include "AcCharacterDomain.h"
#include "AcHousingDomain.h"
#include "AcSocialModel.h"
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
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Misc/ConfigCacheIni.h"
#include "Widgets/SWidget.h"

// The window's size before the registry gives one, and the smallest a resize allows.
static const FVector2D GAcCharacterSheetFallbackSize(820.0, 640.0);
static const FVector2D GAcCharacterSheetFallbackMinSize(640.0, 460.0);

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
			ContentScroll->SetWidgetBarStyle(AcUiKitStyle::MakeScrollBarStyle(AcUiPresentation::IsHighContrast()));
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
	// The search is kept on close, not on every keystroke.
	SavePreferences();
	Model = nullptr;
	TitleModel = nullptr;
	HousingModel = nullptr;
	SocialModel = nullptr;
	Domain = nullptr;
	Super::NativeDestruct();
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

void UAcCharacterSheetWidget::SelectTab(EAcCharacterSheetTab Tab)
{
	if (ActiveTab != Tab)
	{
		// A tab change answers a pending question no before its prompt leaves the view.
		if (WidgetTree != nullptr)
		{
			UAcUiConfirmation::DismissAllIn(*WidgetTree);
		}
		ActiveTab = Tab;
		ClearSelection();
		NoteTabChanged();
		// #2418: to the config now, to disk on close (as the search): a tab click writes no file.
		SavePreferences(false);
	}
	RefreshTabs();
	// #2418: the tab's kept page, refreshed only when what it shows changed since it last showed.
	ShowActivePage();
}

void UAcCharacterSheetWidget::SetSkillSearchText(const FString& SearchText)
{
	const bool bTitles = ActiveTab == EAcCharacterSheetTab::Titles;
	FString& ActiveSearch = bTitles ? TitleSearchText : SkillSearchText;
	if (!ActiveSearch.Equals(SearchText))
	{
		// A new search opens the sections it has matches in again (only Skills has sections); the page it filters
		// refreshes when it shows.
		if (!bTitles)
		{
			SearchCollapsedSections.Reset();
		}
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
	const bool bExpanded = SearchForcedSections.Contains(Section)
		? SearchCollapsedSections.Contains(Section) : IsSectionCollapsed(Section);
	ApplySectionExpansion(Section, bExpanded);
}

void UAcCharacterSheetWidget::ApplySectionExpansion(FName Section, bool bExpanded)
{
	if (SearchForcedSections.Contains(Section))
	{
		// The search opened it: collapsing it lasts this search only, and is never saved.
		if (bExpanded)
		{
			SearchCollapsedSections.Remove(Section);
		}
		else
		{
			SearchCollapsedSections.Add(Section);
		}
	}
	else
	{
		SectionCollapsed.FindOrAdd(Section) = !bExpanded;
		NoteSectionChanged(Section);
		SavePreferences(false);
	}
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

void UAcCharacterSheetWidget::HandleTabSelected(int32 TabIndex)
{
	if (TabIndex >= 0 && TabIndex <= static_cast<int32>(EAcCharacterSheetTab::Property))
	{
		SelectTab(static_cast<EAcCharacterSheetTab>(TabIndex));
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
	SectionCollapsed.Add(AcCharacterSheetPrivate::SectionPrimaries, false);
	SectionCollapsed.Add(AcCharacterSheetPrivate::SectionVitals, false);
	SectionCollapsed.Add(AcCharacterSheetPrivate::SectionSpecialized, false);
	SectionCollapsed.Add(AcCharacterSheetPrivate::SectionTrained, false);
	SectionCollapsed.Add(AcCharacterSheetPrivate::SectionUntrained, true);
	SectionCollapsed.Add(AcCharacterSheetPrivate::SectionUnavailable, true);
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
		ActiveTab = static_cast<EAcCharacterSheetTab>(
			FMath::Clamp(StoredTab, 0,
				static_cast<int32>(EAcCharacterSheetTab::Property)));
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
			UMattekarPlayerSettings::FlushUserConfig(FlushError);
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
		WindowChrome->GetTabStrip()->SetLabels({
			NSLOCTEXT("MattekarCharacter", "SummaryTab", "Summary"),
			NSLOCTEXT("MattekarCharacter", "AttributesTab", "Attributes"),
			NSLOCTEXT("MattekarCharacter", "SkillsTab", "Skills"),
			NSLOCTEXT("MattekarCharacter", "AugmentationsTab", "Augmentations"),
			NSLOCTEXT("MattekarCharacter", "TitlesTab", "Titles"),
			NSLOCTEXT("MattekarCharacter", "PropertyTab", "Property")});
		WindowChrome->GetTabStrip()->SetSelectedIndex(static_cast<int32>(ActiveTab));
		WindowChrome->GetTabStrip()->OnTabSelected.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleTabSelected);
		Frame->AddChild(WindowChrome);
		UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("CharacterSheetRoot"));
		WindowChrome->AddChild(Root);

		// ADR 0046 P3 kit: the search is a Search-role text field; ui.window_search focuses it.
		SearchBox = WidgetTree->ConstructWidget<UAcUiTextField>(
			UAcUiTextField::StaticClass(), TEXT("CharacterSearch"));
		SearchBox->SetRole(EAcUiTextFieldRole::Search);
		SearchBox->SetPlaceholder(NSLOCTEXT("MattekarCharacter", "SkillSearchPlaceholder", "Search skills"));
		UAcTooltipWidget::Apply(SearchBox, NSLOCTEXT("MattekarCharacter", "SkillSearchTooltip",
			"Filters skill names and descriptions without changing their order."));
		SearchBox->OnTextChanged.AddUniqueDynamic(
			this, &UAcCharacterSheetWidget::HandleSearchChanged);
		if (UVerticalBoxSlot* SearchSlot =
			Root->AddChildToVerticalBox(SearchBox))
		{
			SearchSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
		}

		ContentScroll = WidgetTree->ConstructWidget<UScrollBox>(
			UScrollBox::StaticClass(), TEXT("CharacterSheetScroll"));
		ContentScroll->SetConsumeMouseWheel(
			EConsumeMouseWheel::WhenScrollingPossible);
		ContentScroll->SetScrollbarThickness(FVector2D(AcUiKitMetrics::ListScrollBarThickness));
		ContentScroll->SetWidgetBarStyle(AcUiKitStyle::MakeScrollBarStyle(AcUiPresentation::IsHighContrast()));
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
		for (int32 Tab = 0; Tab <= static_cast<int32>(EAcCharacterSheetTab::Property); ++Tab)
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
	FooterText = AcCharacterSheetPrivate::MakeCharacterText(
		WidgetTree, TEXT("CharacterSheetFooterText"),
		FText::GetEmpty(), 10);
	FooterText->SetAutoWrapText(true);
	if (UHorizontalBoxSlot* FooterTextSlot =
		FooterRow->AddChildToHorizontalBox(FooterText))
	{
		FooterTextSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		FooterTextSlot->SetVerticalAlignment(VAlign_Center);
	}
	// ADR 0046 P3 kit: the selection's actions are kit buttons, named <Window><Control>.
	auto AddAction = [&](const TCHAR* Name, const FText& Label, EAcUiButtonRole Role)
	{
		UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(
			UAcUiButton::StaticClass(), FName(Name));
		Button->SetRole(Role);
		Button->SetLabel(Label);
		if (UHorizontalBoxSlot* ActionSlot =
			FooterRow->AddChildToHorizontalBox(Button))
		{
			ActionSlot->SetPadding(FMargin(4.0f, 0.0f, 0.0f, 0.0f));
			ActionSlot->SetVerticalAlignment(VAlign_Center);
		}
		return Button;
	};
	Raise1Button = AddAction(TEXT("CharacterRaise1"),
		NSLOCTEXT("MattekarCharacter", "Raise1", "+1"), EAcUiButtonRole::Secondary);
	Raise10Button = AddAction(TEXT("CharacterRaise10"),
		NSLOCTEXT("MattekarCharacter", "Raise10", "+10"), EAcUiButtonRole::Secondary);
	TrainButton = AddAction(TEXT("CharacterTrain"),
		NSLOCTEXT("MattekarCharacter", "Train", "Train"), EAcUiButtonRole::Primary);
	SetTitleButton = AddAction(TEXT("CharacterSetTitle"),
		NSLOCTEXT("MattekarCharacter", "SetTitle", "Set as title"), EAcUiButtonRole::Secondary);
	Raise1Button->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleRaise1Clicked);
	Raise10Button->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleRaise10Clicked);
	TrainButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleTrainClicked);
	SetTitleButton->OnClicked.AddUniqueDynamic(
		this, &UAcCharacterSheetWidget::HandleSetTitleClicked);
}
