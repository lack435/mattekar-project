#include "AcMagicWidget.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"

#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidgetParts.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiHeadedList.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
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
#include "Components/WidgetSwitcher.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"
#include "HAL/PlatformTime.h"
#include "AcUiInventoryModel.h"

// The window's size when the registry has no row for it (it always has one; a test build may not).
static const FVector2D GAcMagicFallbackSize(540.0, 650.0);
// The space under the search and each filter row, over a list, and between rows.
static constexpr float GAcMagicControlGap = 6.0f;
static constexpr float GAcMagicFilterSpacing = 12.0f;
static constexpr float GAcMagicHeaderGap = 2.0f;
static constexpr float GAcMagicDetailPadding = 8.0f;
// A detail well: the inset panel at this opacity, on the window's panel.
static constexpr float GAcMagicDetailAlpha = 0.6f;

namespace AcMagicWidgetParts
{
	TArray<FAcUiListColumn> SpellColumns()
	{
		TArray<FAcUiListColumn> Columns;
		Columns.SetNum(SpellColumnCount);
		// Retail's composed spell icon (#2334) on a kit item slot at the list's item size.
		Columns[SpellIcon].Kind = EAcUiCellKind::Item;
		Columns[SpellIcon].FixedWidth = 32.0f;
		Columns[SpellName].FillWeight = 1.0f;
		Columns[SpellSchool].FixedWidth = 76.0f;
		Columns[SpellLevel].FixedWidth = 40.0f;
		return Columns;
	}

	TArray<FAcUiListColumn> EffectColumns()
	{
		TArray<FAcUiListColumn> Columns;
		Columns.SetNum(EffectColumnCount);
		Columns[EffectIcon].Kind = EAcUiCellKind::Item;
		Columns[EffectIcon].FixedWidth = 32.0f;
		Columns[EffectName].FillWeight = 1.0f;
		Columns[EffectRemaining].FixedWidth = 84.0f;
		Columns[EffectRemaining].Align = HAlign_Right;
		Columns[EffectRemaining].Kind = EAcUiCellKind::Number;
		return Columns;
	}

	FText SchoolText(int32 School)
	{
		switch (School)
		{
		case 1: return NSLOCTEXT("MattekarMagic", "SchoolWar", "War");
		case 2: return NSLOCTEXT("MattekarMagic", "SchoolLife", "Life");
		case 3: return NSLOCTEXT("MattekarMagic", "SchoolItem", "Item");
		case 4: return NSLOCTEXT("MattekarMagic", "SchoolCreature", "Creature");
		case 5: return NSLOCTEXT("MattekarMagic", "SchoolVoid", "Void");
		default: return NSLOCTEXT("MattekarMagic", "SchoolOther", "Other");
		}
	}

	FText LevelText(int32 Level)
	{
		static const TCHAR* const Numerals[] = {TEXT("I"), TEXT("II"), TEXT("III"), TEXT("IV"), TEXT("V"), TEXT("VI"),
			TEXT("VII"), TEXT("VIII")};
		return Level >= 1 && Level <= LevelCount ? FText::AsCultureInvariant(Numerals[Level - 1]) : FText::AsNumber(Level);
	}

	FText DurationText(float Seconds)
	{
		const int32 Total = FMath::Max(0, FMath::CeilToInt(Seconds));
		const int32 Hours = Total / 3600;
		const int32 Minutes = (Total % 3600) / 60;
		const int32 Remaining = Total % 60;
		return FText::AsCultureInvariant(Hours > 0
			? FString::Printf(TEXT("%d:%02d:%02d"), Hours, Minutes, Remaining)
			: FString::Printf(TEXT("%d:%02d"), Minutes, Remaining));
	}

	FText EffectKindText(EAcMagicEffectClassification Classification)
	{
		switch (Classification)
		{
		case EAcMagicEffectClassification::Beneficial: return NSLOCTEXT("MattekarMagic", "Beneficial", "Beneficial");
		case EAcMagicEffectClassification::Harmful: return NSLOCTEXT("MattekarMagic", "Harmful", "Harmful");
		default: return NSLOCTEXT("MattekarMagic", "Unclassified", "Neither Helpful nor Harmful");
		}
	}

	FText EffectMetaText(EAcMagicEffectClassification Classification, bool bTimed, float RemainingSeconds)
	{
		const FText Kind = EffectKindText(Classification);
		return bTimed ? FText::Format(NSLOCTEXT("MattekarMagic", "EffectMetaTimed", "{0}, {1} left"), Kind,
			DurationText(RemainingSeconds)) : Kind;
	}

	bool MatchesSpellTargetFilter(const FAcMagicSpellValue& Spell, EAcSpellTargetFilter Filter)
	{
		if (Filter == EAcSpellTargetFilter::All)
		{
			return true;
		}
		// CSpellBase::bitfield flags (0x04 Beneficial, 0x08 SelfTargeted) and NonComponentTargetType:
		//   0x10   Creature
		//   0x8107 Player-redirectable equipment: MeleeWeapon (0x1) | Armor (0x2) | Clothing (0x4) |
		//          MissileWeapon (0x100) | Caster (0x8000).
		static constexpr uint32 CreatureMask = 0x10u;
		static constexpr uint32 RedirectableItemMask = 0x8107u;

		const uint32 Flags = static_cast<uint32>(Spell.Bitfield);
		const uint32 TargetMask = static_cast<uint32>(Spell.TargetType);
		const bool bHelpful = Spell.bHelpful || (Flags & 0x04u) != 0u;
		if (!bHelpful)
		{
			// War, Void, debuffs, dispels, self-debuffs, harmful item spells (Brittlemail, lures), locks, portals, recalls.
			return Filter == EAcSpellTargetFilter::CombatAndUtility;
		}
		const bool bSelfTargeted = (Flags & 0x08u) != 0u;
		const bool bCreatureTarget = (TargetMask & CreatureMask) != 0u;
		if (bSelfTargeted)
		{
			// Self buffs, self heals, weapon-aura self buffs, and fellowship buffs/heals.
			// All retail Self+Helpful spells carry Creature (0x10); allow 0 when a synthetic spell omits TargetType.
			const bool bIsSelf = TargetMask == 0u || bCreatureTarget;
			return Filter == (bIsSelf ? EAcSpellTargetFilter::Self : EAcSpellTargetFilter::CombatAndUtility);
		}
		if (bCreatureTarget)
		{
			// Beneficial spells cast on another creature or player (including weapon-aura other buffs).
			return Filter == EAcSpellTargetFilter::Other;
		}
		// Helpful armor/clothing/weapon/caster enchantments (Impenetrability, banes, Defender, Hermetic Link,
		// older weapon buffs) redirect onto worn armor or wielded gear when cast on a player, so they belong in
		// both Self and Other.
		const bool bRedirectableItemBuff = TargetMask != 0u && (TargetMask & ~RedirectableItemMask) == 0u;
		if (bRedirectableItemBuff)
		{
			return Filter == EAcSpellTargetFilter::Self || Filter == EAcSpellTargetFilter::Other;
		}
		return Filter == EAcSpellTargetFilter::CombatAndUtility;
	}
}

/** A text block of the window's own, painted by PaintTexts (never the legacy colour registry). */
static UTextBlock* MakeMagicText(UWidgetTree& Tree, FName Name, const FText& Value, bool bWrap)
{
	UTextBlock* Text = Tree.ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
	Text->SetText(Value);
	Text->SetAutoWrapText(bWrap);
	Text->SetVisibility(ESlateVisibility::HitTestInvisible);
	return Text;
}

/** A kit button (Secondary) under its tooling name, MagicNext and the like. */
static UAcUiButton* MakeMagicButton(UWidgetTree& Tree, FName Name, const FText& Label)
{
	UAcUiButton* Button = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
	Button->SetRole(EAcUiButtonRole::Secondary);
	Button->SetLabel(Label);
	return Button;
}

static void PaintMagicText(UTextBlock* Text, AcTextStyle::EAcTextRole Role, EAcUiTone Tone, bool bHighContrast)
{
	if (Text != nullptr)
	{
		Text->SetFont(AcTextStyle::Font(Role, AcTextStyle::EAcTextSurface::Hud));
		Text->SetColorAndOpacity(FSlateColor(AcUiKitStyle::ToneColor(Tone, bHighContrast)));
	}
}

UAcMagicWidget::UAcMagicWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Magic");
}

void UAcMagicWidget::SetMagicDomain(UAcMagicDomain* InDomain)
{
	if (Model != nullptr)
	{
		Model->OnMagicChanged.RemoveDynamic(this, &UAcMagicWidget::HandleModelChanged);
	}
	if (InventoryModel)
	{
		InventoryModel->OnInventoryChanged.RemoveDynamic(this, &UAcMagicWidget::HandleInventoryChanged);
	}
	if (Domain && EffectPinsChangedHandle.IsValid())
	{
		Domain->OnEffectPinsChanged().Remove(EffectPinsChangedHandle);
	}
	EffectPinsChangedHandle.Reset();
	Domain = InDomain;
	if (Domain)
	{
		// #2190: a pin made anywhere (here, the HUD's Unpin, a profile push) flips the Pin button.
		EffectPinsChangedHandle = Domain->OnEffectPinsChanged().AddWeakLambda(this, [this]() { UpdateEffectDetail(); });
	}
	Model = Domain != nullptr ? Domain->GetModel() : nullptr;
	LastIconResidencyGeneration = Domain != nullptr ? Domain->GetSpellIconResidencyGeneration() : 0u;
	if (Model != nullptr)
	{
		Model->OnMagicChanged.AddUniqueDynamic(this, &UAcMagicWidget::HandleModelChanged);
	}
	// #7798: what the player carries is the Components tab's In inventory count.
	InventoryModel = Domain ? Domain->GetInventoryModel() : nullptr;
	if (InventoryModel)
	{
		InventoryModel->OnInventoryChanged.AddUniqueDynamic(this, &UAcMagicWidget::HandleInventoryChanged);
	}
	if (Domain)
	{
		// The character's saved school and level filters (the profile may have been pushed before this window was made).
		FollowSavedSpellFilters();
		FollowSavedComponentView();
	}
	ApplyModel();
}

void UAcMagicWidget::SetMagicOpen(bool bOpen)
{
	bMagicOpen = bOpen;
	if (bOpen)
	{
		RefreshOfferedFilters();
	}
	else
	{
		UAcUiConfirmation::DismissAllIn(*WidgetTree);
		if (SpellMenu)
		{
			SpellMenu->Close();
		}
	}
	// Only the frame takes clicks; the viewport-sized root passes the rest through (ADR 0046 P2).
	SetVisibility(bOpen ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bOpen)
	{
		ApplyModel();
	}
}

bool UAcMagicWidget::DismissForEscape()
{
	if (!bMagicOpen)
	{
		return false;
	}
	if (UAcUiConfirmation::DismissAllIn(*WidgetTree) > 0)
	{
		return true;
	}
	SetMagicOpen(false);
	return true;
}

void UAcMagicWidget::SetActiveTabForVerification(int32 Index)
{
	SetActiveTab(Index);
}

void UAcMagicWidget::ShowEffects(int32 Filter)
{
	SetActiveTab(1);
	if (Filter != EffectFilter)
	{
		SetEffectFilter(Filter);
	}
	SetMagicOpen(true);
}

bool UAcMagicWidget::IsShowingEffects(int32 Filter) const
{
	return bMagicOpen && ActiveTab == 1 && EffectFilter == Filter;
}

void UAcMagicWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// #2475: the lists keep their scroll bar's room whether or not they scroll, so a list growing past the view
	// moves nothing (under ACUI, #8689 F04, a list in list_box gives it up while nothing scrolls); each header
	// follows its list's bar (UAcUiHeadedList).
	for (UScrollBox* List : {SpellRows.Get(), EffectRows.Get(), ComponentRows.Get()})
	{
		if (List)
		{
			KeepScrollBarRoom(*List);
		}
	}
	SetMagicDomain(Domain);
	SetMagicOpen(bMagicOpen);
	if (!IsTemplate())
	{
		if (PresentationRefreshHandle.IsValid())
		{
			AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		}
		// Text Scale, High Contrast and a theme reload repaint the window's own text and row tooltips.
		// Bound after Super::NativeConstruct() because UAcHudPanel::NativeConstruct() calls RemoveAll(this).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { PaintTexts(); });
	}
}

void UAcMagicWidget::NativeDestruct()
{
	if (PresentationRefreshHandle.IsValid())
	{
		AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		PresentationRefreshHandle.Reset();
	}
	SetMagicOpen(false);
	SetMagicDomain(nullptr);
	Super::NativeDestruct();
}

void UAcMagicWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (!bMagicOpen)
	{
		return;
	}
	const int32 CurrentSecond = FMath::FloorToInt(FPlatformTime::Seconds());
	if (ActiveTab == 1 && CurrentSecond != LastEffectRefreshSecond)
	{
		LastEffectRefreshSecond = CurrentSecond;
		UpdateEffectDurations();
	}
	const uint64 IconGeneration = Domain != nullptr ? Domain->GetSpellIconResidencyGeneration() : 0u;
	if (IconGeneration != LastIconResidencyGeneration)
	{
		LastIconResidencyGeneration = IconGeneration;
		RefreshVisibleIcons();
	}
}

TSharedRef<SWidget> UAcMagicWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		using AcMagicWidgetParts::LevelCount;
		using AcMagicWidgetParts::SchoolCount;
		for (int32 School = 1; School <= SchoolCount; ++School)
		{
			EnabledSchools.Add(School);
		}
		for (int32 Level = 1; Level <= LevelCount; ++Level)
		{
			EnabledLevels.Add(Level);
		}
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("MagicCanvas"));
		WidgetTree->RootWidget = Canvas;
		// ADR 0046 P3: the registry gives the window's size, and its minimum (today's size).
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Magic"));
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcMagicFallbackSize;
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0
			? Descriptor->MinSize : DefaultSize;
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MagicFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* CanvasSlot = Canvas->AddChildToCanvas(Frame))
		{
			CanvasSlot->SetAnchors(FAnchors(0.62f, 0.10f));
			CanvasSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		// The frame draws the grip; a resize never goes below the registry's minimum.
		SetHudResizableRoot(Frame, MinSize);
		// ADR 0046 P2: the kit's window frame carries the title, the close control and the
		// tabs; the panel adopts it (UAcHudPanel::RebuildWidget) and drags by its title bar.
		WindowChrome = WidgetTree->ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			TEXT("MagicWindowFrame"));
		WindowChrome->SetTitle(NSLOCTEXT("MattekarMagic", "WindowTitle", "Magic"));
		TArray<FText> Tabs{
			NSLOCTEXT("MattekarMagic", "SpellbookTab", "Spellbook"),
			NSLOCTEXT("MattekarMagic", "EffectsTab", "Effects")};
		const bool bNative = Domain && Domain->UsesNativeCasting();
		if (bNative)
		{
			Tabs.Add(NSLOCTEXT("MattekarMagic", "ComponentsTab", "Components"));
		}
		WindowChrome->GetTabStrip()->SetLabels(Tabs);
		WindowChrome->GetTabStrip()->SetSelectedIndex(ActiveTab);
		WindowChrome->GetTabStrip()->OnTabSelected.AddUniqueDynamic(this, &UAcMagicWidget::HandleTabSelected);
		Frame->AddChild(WindowChrome);
		UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MagicRoot"));
		WindowChrome->AddChild(Root);
		TabSwitcher = WidgetTree->ConstructWidget<UWidgetSwitcher>(UWidgetSwitcher::StaticClass(), TEXT("MagicSwitcher"));
		if (UVerticalBoxSlot* SwitcherSlot = Root->AddChildToVerticalBox(TabSwitcher))
		{
			SwitcherSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		TabSwitcher->AddChild(BuildSpellbookPage());
		TabSwitcher->AddChild(BuildEffectsPage());
		if (bNative)
		{
			TabSwitcher->AddChild(BuildComponentsPage());
		}
		PaintTexts();
	}
	return Super::RebuildWidget();
}

UWidget* UAcMagicWidget::BuildSpellbookPage()
{
	using AcMagicWidgetParts::LevelCount;
	using AcMagicWidgetParts::SchoolCount;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("SpellbookPage"));
	UVerticalBox* Controls = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("SpellControls"));
	SpellControls = Controls;
	if (UVerticalBoxSlot* ControlsSlot = Page->AddChildToVerticalBox(Controls))
	{
		ControlsSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcMagicControlGap));
	}
	// ADR 0046 P3 kit: the search is a Search-role text field; ui.window_search focuses it.
	SearchBox = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("MagicSearch"));
	SearchBox->SetRole(EAcUiTextFieldRole::Search);
	SearchBox->SetPlaceholder(NSLOCTEXT("MattekarMagic", "SearchPlaceholder", "Search Learned Spells"));
	SearchBox->OnTextChanged.AddUniqueDynamic(this, &UAcMagicWidget::HandleSearchChanged);
	if (UVerticalBoxSlot* SearchSlot = Controls->AddChildToVerticalBox(SearchBox))
	{
		SearchSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcMagicControlGap));
	}
	// #9857: one-click target filter (All, Self, Other, Combat & Utility), matching the Effects and Components strips.
	// Tooling reaches a segment as MagicTargetFilter/Tab<n>.
	TargetFilterStrip = Tree.ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("MagicTargetFilter"));
	TargetFilterStrip->SetStyle(EAcUiTabStripStyle::Segmented);
	TargetFilterStrip->SetLabels({
		NSLOCTEXT("MattekarMagic", "TargetFilterAll", "All"),
		NSLOCTEXT("MattekarMagic", "TargetFilterSelf", "Self"),
		NSLOCTEXT("MattekarMagic", "TargetFilterOther", "Other"),
		NSLOCTEXT("MattekarMagic", "TargetFilterCombatUtility", "Combat & Utility")});
	TargetFilterStrip->SetTabTooltip(0, NSLOCTEXT("MattekarMagic", "TargetFilterAllTip", "Show all learned spells."));
	TargetFilterStrip->SetTabTooltip(1, NSLOCTEXT("MattekarMagic", "TargetFilterSelfTip",
		"Beneficial spells cast on yourself, including heals, buffs, fellowship spells, and helpful armor or weapon enchantments."));
	TargetFilterStrip->SetTabTooltip(2, NSLOCTEXT("MattekarMagic", "TargetFilterOtherTip",
		"Beneficial spells cast on another creature or player, including helpful armor or weapon enchantments."));
	TargetFilterStrip->SetTabTooltip(3, NSLOCTEXT("MattekarMagic", "TargetFilterCombatUtilityTip",
		"War, Void, debuffs, harmful item spells, lock spells, portals, and recalls."));
	TargetFilterStrip->SetSelectedIndex(static_cast<int32>(TargetFilter));
	TargetFilterStrip->OnTabSelected.AddUniqueDynamic(this, &UAcMagicWidget::HandleTargetFilterSelected);
	if (UVerticalBoxSlot* TargetSlot = Controls->AddChildToVerticalBox(TargetFilterStrip))
	{
		TargetSlot->SetHorizontalAlignment(HAlign_Left);
		TargetSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcMagicControlGap));
	}
	// Two rows of check boxes, each after its caption; a row wraps rather than overflow.
	const auto AddFilterRow = [this, &Tree, Controls](FName RowName, FName CaptionName, const FText& Caption,
		bool bSchool, int32 Count)
	{
		UWrapBox* Row = Tree.ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), RowName);
		Row->SetInnerSlotPadding(FVector2D(GAcMagicFilterSpacing, 2.0f));
		UTextBlock* Label = MakeMagicText(Tree, CaptionName, Caption, false);
		Captions.Add(Label);
		if (UWrapBoxSlot* LabelSlot = Row->AddChildToWrapBox(Label))
		{
			LabelSlot->SetVerticalAlignment(VAlign_Center);
		}
		for (int32 Value = 1; Value <= Count; ++Value)
		{
			UAcUiCheckBox* Check = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(),
				FName(*FString::Printf(TEXT("%s%d"), bSchool ? TEXT("MagicSchool") : TEXT("MagicLevel"), Value)));
			Check->SetLabel(bSchool ? AcMagicWidgetParts::SchoolText(Value) : AcMagicWidgetParts::LevelText(Value));
			FAcUiPayload Payload;
			Payload.Key = bSchool ? FName(TEXT("School")) : FName(TEXT("Level"));
			Payload.Id = Value;
			Check->SetPayload(Payload);
			Check->SetIsChecked(true);
			Check->OnPayloadCheckChanged().AddUObject(this, &UAcMagicWidget::HandleFilterChanged);
			FilterChecks.Add(Check);
			if (UWrapBoxSlot* CheckSlot = Row->AddChildToWrapBox(Check))
			{
				CheckSlot->SetVerticalAlignment(VAlign_Center);
			}
		}
		if (UVerticalBoxSlot* RowSlot = Controls->AddChildToVerticalBox(Row))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
		}
	};
	AddFilterRow(TEXT("SchoolFilters"), TEXT("MagicSchoolCaption"),
		NSLOCTEXT("MattekarMagic", "SchoolsCaption", "Schools"), true, SchoolCount);
	AddFilterRow(TEXT("LevelFilters"), TEXT("MagicLevelCaption"),
		NSLOCTEXT("MattekarMagic", "LevelsCaption", "Levels"), false, LevelCount);
	RefreshOfferedFilters();

	SpellHeader = UAcUiListRow::MakeHeader(Tree, TEXT("MagicSpellHeader"), AcMagicWidgetParts::SpellColumns(),
		{FText::GetEmpty(), NSLOCTEXT("MattekarMagic", "SpellColumn", "Spell"),
			NSLOCTEXT("MattekarMagic", "SchoolColumn", "School"), NSLOCTEXT("MattekarMagic", "LevelColumn", "Level")});
	SpellRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("SpellRows"));
	SpellRows->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	// #8779: the header stands over its rows (inside their list_box under ACUI) and keeps the bar's room (#2475).
	UAcUiHeadedList* ListArea = UAcUiHeadedList::Make(Tree, TEXT("SpellListArea"), *SpellHeader, *SpellRows,
		GAcMagicHeaderGap, true);
	if (UVerticalBoxSlot* AreaSlot = Page->AddChildToVerticalBox(ListArea))
	{
		AreaSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	SpellState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("MagicSpellState"));
	SpellState->OnPayloadActionClicked().AddUObject(this, &UAcMagicWidget::HandleStateAction);
	ListArea->AddOverlay(*SpellState);

	PagingRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("SpellPaging"));
	if (UVerticalBoxSlot* PagingSlot = Page->AddChildToVerticalBox(PagingRow))
	{
		PagingSlot->SetPadding(FMargin(0.0f, GAcMagicControlGap, 0.0f, 0.0f));
	}
	PreviousButton = MakeMagicButton(Tree, TEXT("MagicPrevious"), NSLOCTEXT("MattekarMagic", "PreviousPage", "Previous"));
	NextButton = MakeMagicButton(Tree, TEXT("MagicNext"), NSLOCTEXT("MattekarMagic", "NextPage", "Next"));
	PageText = MakeMagicText(Tree, TEXT("MagicPageText"), FText::GetEmpty(), false);
	PageText->SetJustification(ETextJustify::Center);
	PagingRow->AddChildToHorizontalBox(PreviousButton);
	if (UHorizontalBoxSlot* TextSlot = PagingRow->AddChildToHorizontalBox(PageText))
	{
		TextSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		TextSlot->SetVerticalAlignment(VAlign_Center);
	}
	PagingRow->AddChildToHorizontalBox(NextButton);
	PreviousButton->OnClicked.AddUniqueDynamic(this, &UAcMagicWidget::PreviousPage);
	NextButton->OnClicked.AddUniqueDynamic(this, &UAcMagicWidget::NextPage);

	SpellDetail = BuildDetail(TEXT("MagicSpellDetail"), SpellDetailName, SpellDetailMeta, SpellDetailBody);
	if (UVerticalBoxSlot* DetailSlot = Page->AddChildToVerticalBox(SpellDetail))
	{
		DetailSlot->SetPadding(FMargin(0.0f, GAcMagicControlGap, 0.0f, 0.0f));
	}
	CastButton = MakeMagicButton(Tree, TEXT("MagicCast"), NSLOCTEXT("MattekarMagic", "Cast", "Cast"));
	CastButton->SetVisibility(ESlateVisibility::Collapsed);
	CastButton->OnClicked.AddUniqueDynamic(this, &UAcMagicWidget::HandleCastClicked);
	if (Domain && Domain->UsesNativeCasting())
	{
		UHorizontalBox* Buttons = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MagicSpellActions"));
		Buttons->AddChildToHorizontalBox(CastButton);
		ForgetButton = MakeMagicButton(Tree, TEXT("MagicForget"), NSLOCTEXT("MattekarMagic", "Forget", "Forget"));
		ForgetButton->SetRole(EAcUiButtonRole::Destructive);
		ForgetButton->SetVisibility(ESlateVisibility::Collapsed);
		ForgetButton->OnClicked.AddUniqueDynamic(this, &UAcMagicWidget::HandleForgetClicked);
		Buttons->AddChildToHorizontalBox(ForgetButton)->SetPadding(FMargin(GAcMagicControlGap, 0.0f, 0.0f, 0.0f));
		ForgetPrompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("MagicForgetPrompt"));
		ForgetPrompt->OnPayloadConfirmed().AddUObject(this, &UAcMagicWidget::HandleForgetConfirmed);
		ForgetPrompt->SetContent(Buttons);
		Page->AddChildToVerticalBox(ForgetPrompt)->SetPadding(FMargin(0.0f, GAcMagicControlGap, 0.0f, 0.0f));
	}
	else if (UVerticalBoxSlot* CastSlot = Page->AddChildToVerticalBox(CastButton))
	{
		CastSlot->SetHorizontalAlignment(HAlign_Right);
		CastSlot->SetPadding(FMargin(0.0f, GAcMagicControlGap, 0.0f, 0.0f));
	}
	return Page;
}

void UAcMagicWidget::HandleCastClicked()
{
	if (Domain && SelectedSpellId)
	{
		Domain->CastLearnedSpell(SelectedSpellId);
	}
}

void UAcMagicWidget::HandleForgetClicked()
{
	const FAcMagicSpellValue* Spell = Model ? Model->FindSpell(SelectedSpellId) : nullptr;
	if (ForgetPrompt && Spell && Spell->bLearned)
	{
		FAcUiPayload Payload;
		Payload.Id = SelectedSpellId;
		ForgetPrompt->Ask(FText::Format(NSLOCTEXT("MattekarMagic", "ForgetQuestion",
			"Forget {0}?"), FText::FromString(Spell->Name)),
			NSLOCTEXT("MattekarMagic", "Forget", "Forget"), EAcUiButtonRole::Destructive, Payload);
		RequestLayoutSettle();
	}
}

void UAcMagicWidget::HandleForgetConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	if (Domain && !Domain->ForgetNativeSpell(Payload.Id) && WindowChrome)
	{
		WindowChrome->SetStatus(NSLOCTEXT("MattekarMagic", "ForgetUnavailable",
			"The character session could not send the request."), EAcUiTone::Negative);
	}
	RequestLayoutSettle();
}

UWidget* UAcMagicWidget::BuildEffectsPage()
{
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("EffectPage"));
	// ADR 0046 P3 kit: the filter is a segmented strip; the selected segment says what shows.
	// Tooling reaches a segment as MagicEffectFilter/Tab<n>.
	EffectFilterStrip = Tree.ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("MagicEffectFilter"));
	EffectFilterStrip->SetStyle(EAcUiTabStripStyle::Segmented);
	EffectFilterStrip->SetLabels({
		NSLOCTEXT("MattekarMagic", "EffectFilterAll", "All"),
		NSLOCTEXT("MattekarMagic", "EffectFilterBeneficial", "Beneficial"),
		NSLOCTEXT("MattekarMagic", "EffectFilterHarmful", "Harmful")});
	EffectFilterStrip->SetSelectedIndex(EffectFilter);
	EffectFilterStrip->OnTabSelected.AddUniqueDynamic(this, &UAcMagicWidget::HandleEffectFilterSelected);
	if (UVerticalBoxSlot* FilterSlot = Page->AddChildToVerticalBox(EffectFilterStrip))
	{
		FilterSlot->SetHorizontalAlignment(HAlign_Left);
		FilterSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcMagicControlGap));
	}
	EffectHeader = UAcUiListRow::MakeHeader(Tree, TEXT("MagicEffectHeader"), AcMagicWidgetParts::EffectColumns(),
		{FText::GetEmpty(), NSLOCTEXT("MattekarMagic", "EffectColumn", "Effect"),
			NSLOCTEXT("MattekarMagic", "RemainingColumn", "Time Left")});
	EffectRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("EffectRows"));
	EffectRows->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	UAcUiHeadedList* ListArea = UAcUiHeadedList::Make(Tree, TEXT("EffectListArea"), *EffectHeader, *EffectRows,
		GAcMagicHeaderGap, true);
	if (UVerticalBoxSlot* AreaSlot = Page->AddChildToVerticalBox(ListArea))
	{
		AreaSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	EffectState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("MagicEffectState"));
	EffectState->OnPayloadActionClicked().AddUObject(this, &UAcMagicWidget::HandleStateAction);
	ListArea->AddOverlay(*EffectState);
	EffectDetail = BuildDetail(TEXT("MagicEffectDetail"), EffectDetailName, EffectDetailMeta, EffectDetailBody);
	if (UVerticalBoxSlot* DetailSlot = Page->AddChildToVerticalBox(EffectDetail))
	{
		DetailSlot->SetPadding(FMargin(0.0f, GAcMagicControlGap, 0.0f, 0.0f));
	}
	// #2190: pin the selected effect to the HUD (under the effects indicator), or unpin it.
	PinButton = MakeMagicButton(Tree, TEXT("MagicEffectPin"), NSLOCTEXT("MattekarMagic", "PinEffect", "Pin to HUD"));
	PinButton->OnClicked.AddUniqueDynamic(this, &UAcMagicWidget::HandlePinClicked);
	if (UVerticalBox* Lines = Cast<UVerticalBox>(EffectDetail->GetContent()))
	{
		if (UVerticalBoxSlot* PinSlot = Lines->AddChildToVerticalBox(PinButton))
		{
			PinSlot->SetHorizontalAlignment(HAlign_Left);
			PinSlot->SetPadding(FMargin(0.0f, GAcMagicControlGap, 0.0f, 0.0f));
		}
	}
	return Page;
}

UBorder* UAcMagicWidget::BuildDetail(FName Name, TObjectPtr<UTextBlock>& OutName, TObjectPtr<UTextBlock>& OutMeta,
	TObjectPtr<UTextBlock>& OutBody)
{
	UWidgetTree& Tree = *WidgetTree;
	UBorder* Well = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), Name);
	Well->SetPadding(FMargin(GAcMagicDetailPadding));
	Well->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UVerticalBox* Lines = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		FName(*(Name.ToString() + TEXT("Lines"))));
	Well->SetContent(Lines);
	OutName = MakeMagicText(Tree, FName(*(Name.ToString() + TEXT("Name"))), FText::GetEmpty(), true);
	OutMeta = MakeMagicText(Tree, FName(*(Name.ToString() + TEXT("Meta"))), FText::GetEmpty(), true);
	OutBody = MakeMagicText(Tree, FName(*(Name.ToString() + TEXT("Body"))), FText::GetEmpty(), true);
	Lines->AddChildToVerticalBox(OutName);
	Lines->AddChildToVerticalBox(OutMeta);
	if (UVerticalBoxSlot* BodySlot = Lines->AddChildToVerticalBox(OutBody))
	{
		BodySlot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	}
	return Well;
}

void UAcMagicWidget::PaintTexts()
{
	using AcTextStyle::EAcTextRole;
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	for (UTextBlock* Caption : Captions)
	{
		PaintMagicText(Caption, EAcTextRole::Caption, EAcUiTone::Muted, bHighContrast);
	}
	PaintMagicText(PageText, EAcTextRole::Caption, EAcUiTone::Muted, bHighContrast);
	PaintMagicText(SpellDetailName, EAcTextRole::Heading, EAcUiTone::Normal, bHighContrast);
	PaintMagicText(SpellDetailMeta, EAcTextRole::Caption, EAcUiTone::Muted, bHighContrast);
	PaintMagicText(SpellDetailBody, EAcTextRole::Body, EAcUiTone::Normal, bHighContrast);
	PaintMagicText(EffectDetailName, EAcTextRole::Heading, EAcUiTone::Normal, bHighContrast);
	PaintMagicText(EffectDetailMeta, EAcTextRole::Caption, EAcUiTone::Muted, bHighContrast);
	PaintMagicText(EffectDetailBody, EAcTextRole::Body, EAcUiTone::Normal, bHighContrast);
	// The detail wells: the inset panel, a step below the raised rows.
	FLinearColor Inset = AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::PanelInset, bHighContrast);
	Inset.A *= GAcMagicDetailAlpha;
	FSlateBrush Well;
	Well.DrawAs = ESlateBrushDrawType::RoundedBox;
	Well.TintColor = FSlateColor(Inset);
	Well.OutlineSettings.CornerRadii = FVector4(3.0f, 3.0f, 3.0f, 3.0f);
	Well.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	for (UBorder* Detail : {SpellDetail.Get(), EffectDetail.Get()})
	{
		if (Detail != nullptr)
		{
			Detail->SetBrush(Well);
			Detail->SetBrushColor(FLinearColor::White);
		}
	}
	// The lists' scroll bars: a muted thumb and no track.
	if (SpellRows != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*SpellRows, bHighContrast);
	}
	// #8689: the effects list wears the skin's chain bar, as ACUI's does.
	if (EffectRows != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*EffectRows, bHighContrast, EAcUiSurface::Panel, EAcUiScrollLook::Chain);
	}
	if (ComponentRows != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*ComponentRows, bHighContrast);
	}
	// A selected effect's name keeps its tone (harmful reads negative).
	UpdateEffectDetail();
	if (bUsingHoverCardTooltips != AcUiTheme::UsesHoverCardLayout())
	{
		RebuildSpellRows();
		RebuildEffectRows();
	}
}

void UAcMagicWidget::HandleModelChanged()
{
	// ADR 0046 P3-14c: an appraised item's spell names ride the same channel. A snapshot that
	// changed only those leaves the spellbook and the effects as listed, so it does not re-list.
	if (bMagicOpen && (Model == nullptr || !Model->WasLastChangeCatalogOnly()))
	{
		++ModelApplyCount;
		ApplyModel();
	}
}

void UAcMagicWidget::HandleSearchChanged(const FText& Value)
{
	SearchText = Value.ToString();
	PageIndex = 0;
	if (SpellRows != nullptr)
	{
		SpellRows->ScrollToStart();
	}
	RebuildSpellRows();
}

void UAcMagicWidget::HandleTabSelected(int32 TabIndex)
{
	// A click on the tab already showing changes nothing (SetActiveTab keeps the strip in step).
	if (TabIndex != ActiveTab)
	{
		SetActiveTab(TabIndex);
	}
}

void UAcMagicWidget::HandleEffectFilterSelected(int32 Filter)
{
	if (Filter != EffectFilter)
	{
		SetEffectFilter(Filter);
	}
}

void UAcMagicWidget::HandleTargetFilterSelected(int32 Filter)
{
	const int32 Clamped = FMath::Clamp(Filter, static_cast<int32>(EAcSpellTargetFilter::All),
		static_cast<int32>(EAcSpellTargetFilter::CombatAndUtility));
	const EAcSpellTargetFilter Next = static_cast<EAcSpellTargetFilter>(Clamped);
	if (Next != TargetFilter)
	{
		SetTargetFilter(Next);
	}
}

void UAcMagicWidget::PreviousPage()
{
	PageIndex = FMath::Max(0, PageIndex - 1);
	if (SpellRows != nullptr)
	{
		SpellRows->ScrollToStart();
	}
	RebuildSpellRows();
}

void UAcMagicWidget::NextPage()
{
	++PageIndex;
	if (SpellRows != nullptr)
	{
		SpellRows->ScrollToStart();
	}
	RebuildSpellRows();
}

void UAcMagicWidget::SetActiveTab(int32 Index)
{
	const int32 Previous = ActiveTab;
	ActiveTab = FMath::Clamp(Index, 0, ComponentRows ? 2 : 1);
	if (ActiveTab != Previous)
	{
		UAcUiConfirmation::DismissAllIn(*WidgetTree);
	}
	if (TabSwitcher != nullptr)
	{
		TabSwitcher->SetActiveWidgetIndex(ActiveTab);
	}
	// A tab shown by a hook, the search shortcut or verification is marked on the strip too.
	if (WindowChrome != nullptr)
	{
		WindowChrome->GetTabStrip()->SetSelectedIndex(ActiveTab);
	}
	if (ActiveTab == 0)
	{
		RebuildSpellRows();
	}
	else if (ActiveTab == 1)
	{
		RebuildEffectRows();
	}
	else
	{
		RefreshComponentsPage();
	}
	RequestLayoutSettle();
}

void UAcMagicWidget::SetEffectFilter(int32 Filter)
{
	EffectFilter = FMath::Clamp(Filter, 0, 2);
	// A filter set other than by a click is marked on the strip too.
	if (EffectFilterStrip != nullptr)
	{
		EffectFilterStrip->SetSelectedIndex(EffectFilter);
	}
	if (EffectRows != nullptr)
	{
		EffectRows->ScrollToStart();
	}
	RebuildEffectRows();
}

void UAcMagicWidget::ApplyModel()
{
	if (WindowChrome != nullptr)
	{
		if (Model == nullptr || !Model->IsValid())
		{
			// The lists' state blocks say why; the status line has nothing to count.
			WindowChrome->SetStatus(FText::GetEmpty(), EAcUiTone::Muted);
		}
		else
		{
			int32 LearnedCount = 0;
			for (const FAcMagicSpellValue& Spell : Model->GetSpellValues())
			{
				LearnedCount += Spell.bLearned ? 1 : 0;
			}
			WindowChrome->SetStatus(FText::Format(NSLOCTEXT("MattekarMagic", "Counts",
				"{0} learned {0}|plural(one=spell,other=spells), {1} active {1}|plural(one=effect,other=effects)"),
				LearnedCount, Model->GetEffectValues().Num()), EAcUiTone::Muted);
		}
	}
	SetActiveTab(ActiveTab);
}

bool UAcMagicWidget::HasSearchField() const
{
	return bMagicOpen && SearchBox != nullptr && SearchBox->IsVisible() && SpellControls != nullptr &&
		SpellControls->IsVisible();
}

bool UAcMagicWidget::FocusSearchField()
{
	if (!HasSearchField())
	{
		return false;
	}
	// The search filters the spellbook tab.
	if (ActiveTab != 0)
	{
		SetActiveTab(0);
	}
	SearchBox->SetKeyboardFocus();
	return SearchBox->HasKeyboardFocus();
}
