#include "AcActionBar.h"
#include "AcUiHudZones.h"
#include "AcTextStyle.h"

#include "AcActionBarDomain.h"
#include "AcActionBarMetrics.h"
#include "AcActionBarSpellDrop.h"
#include "AcSpellBarCells.h"
#include "AcSpellBarWindows.h"
#include "AcSpellDragOperation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinBorder.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiContextMenu.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiSlotGrid.h"
#include "AcUiTheme.h"
#include "UObject/Package.h"
#include "Styling/CoreStyle.h"

static constexpr float SpellSlotSize = AcActionBarMetrics::SlotSize;
static constexpr float SpellBarSidePadding = AcActionBarMetrics::SidePadding;

/** Retail's eight favorite tabs (AC_ACTION_BAR_TAB_COUNT). */
static constexpr int32 SpellTabCount = 8;

static UTextBlock* MakeText(UWidgetTree* Tree, FName Name, const FText& Text, int32 Size,
	const FLinearColor& Color)
{
	UTextBlock* Result = Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
	Result->SetText(Text);
	AcTextStyle::RegisterText(Result, AcTextStyle::EAcTextRole::Badge,
		AcTextStyle::EAcTextSurface::Hud, Size);
	Result->SetColorAndOpacity(FSlateColor(Color));
	Result->SetVisibility(ESlateVisibility::HitTestInvisible);
	return Result;
}

UAcActionBarWidget::UAcActionBarWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("ActionBar");
}

UWidget* UAcActionBarWidget::GetSpellCells() const
{
	return SpellSlots;
}

void UAcActionBarWidget::NativeConstruct()
{
	Super::NativeConstruct();
	BoundModel = GetUiModel();
	if (BoundModel != nullptr)
	{
		BoundModel->OnActionBarChanged.AddUniqueDynamic(
			this, &UAcActionBarWidget::HandleActionBarChanged);
		ApplyActionBar(BoundModel->GetActionBar());
	}
	else
	{
		ApplyActionBar(FAcUiActionBarState());
	}
	BindCombatHits();
	if (SpellScroll != nullptr)
	{
		RegisterHudPointerBlocker(SpellScroll);
	}
	if (CombatPane != nullptr)
	{
		RegisterHudPointerBlocker(CombatPane);
	}
	if (EndowmentBox != nullptr)
	{
		RegisterHudPointerBlocker(EndowmentBox);
	}
	for (UAcUiButton* Arrow : {PreviousTabButton.Get(), NextTabButton.Get(), PreviousSpellButton.Get(), NextSpellButton.Get()})
	{
		if (Arrow != nullptr)
		{
			RegisterHudPointerBlocker(Arrow);
		}
	}
	if (PreviousTabButton != nullptr)
	{
		PreviousTabButton->OnClicked.AddUniqueDynamic(this, &UAcActionBarWidget::HandlePreviousTabClicked);
	}
	if (NextTabButton != nullptr)
	{
		NextTabButton->OnClicked.AddUniqueDynamic(this, &UAcActionBarWidget::HandleNextTabClicked);
	}
	if (PreviousSpellButton != nullptr)
	{
		PreviousSpellButton->OnClicked.AddUniqueDynamic(this, &UAcActionBarWidget::HandlePreviousSpellClicked);
	}
	if (NextSpellButton != nullptr)
	{
		NextSpellButton->OnClicked.AddUniqueDynamic(this, &UAcActionBarWidget::HandleNextSpellClicked);
	}
	if (PowerSlider != nullptr)
	{
		PowerSlider->OnValueChanged.AddUniqueDynamic(
			this, &UAcActionBarWidget::HandlePowerChanged);
	}
	if (HighButton != nullptr)
	{
		HighButton->OnPressed.AddUniqueDynamic(this, &UAcActionBarWidget::HandleHighPressed);
		HighButton->OnReleased.AddUniqueDynamic(this, &UAcActionBarWidget::HandleHighReleased);
	}
	if (MediumButton != nullptr)
	{
		MediumButton->OnPressed.AddUniqueDynamic(this, &UAcActionBarWidget::HandleMediumPressed);
		MediumButton->OnReleased.AddUniqueDynamic(this, &UAcActionBarWidget::HandleMediumReleased);
	}
	if (LowButton != nullptr)
	{
		LowButton->OnPressed.AddUniqueDynamic(this, &UAcActionBarWidget::HandleLowPressed);
		LowButton->OnReleased.AddUniqueDynamic(this, &UAcActionBarWidget::HandleLowReleased);
	}
	// The power slider's bar/handle colours are set once, and the attack-height/tab/slot
	// tints go through direct setters; repaint them on a live high-contrast toggle.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		if (PowerSlider != nullptr)
		{
			const bool bSkinnedPowerBar = AcUiSkin::Find(TEXT("power_bar"), TEXT("empty")) != nullptr &&
				AcUiSkin::Find(TEXT("power_marker")) != nullptr;
			PowerSlider->SetSliderBarColor(FLinearColor::Transparent);
			PowerSlider->SetSliderHandleColor(bSkinnedPowerBar ? FLinearColor::Transparent : AcTextStyle::Accent());
		}
		if (SpellScroll != nullptr)
		{
			AcUiKitStyle::ApplyScrollBar(*SpellScroll, AcUiPresentation::IsHighContrast());
		}
		ApplyActionBar(BoundModel != nullptr
			? BoundModel->GetActionBar() : FAcUiActionBarState());
		// A Text Scale change resizes the tab strip, which may change the header's layout (#2528 S2).
		MeasureTabStrip();
		ApplyGridShape();
		PlaceInsertMarker();
	});
}

void UAcActionBarWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	SyncActionBarExtentAbove(true);
	SetAttackHeld(HeldAttackHeight, false);
	UnbindCombatHits();
	if (SpellScroll != nullptr)
	{
		UnregisterHudPointerBlocker(SpellScroll);
	}
	if (CombatPane != nullptr)
	{
		UnregisterHudPointerBlocker(CombatPane);
	}
	if (BoundModel != nullptr)
	{
		BoundModel->OnActionBarChanged.RemoveDynamic(
			this, &UAcActionBarWidget::HandleActionBarChanged);
		BoundModel = nullptr;
	}
	if (SpellTabs != nullptr)
	{
		UnregisterHudPointerBlocker(SpellTabs);
	}
	if (TabNumberBox != nullptr)
	{
		UnregisterHudPointerBlocker(TabNumberBox);
	}
	if (SpellTabMenu != nullptr)
	{
		SpellTabMenu->Close();
	}
	for (UAcUiButton* Arrow : {PreviousTabButton.Get(), NextTabButton.Get(), PreviousSpellButton.Get(), NextSpellButton.Get()})
	{
		if (Arrow != nullptr)
		{
			UnregisterHudPointerBlocker(Arrow);
		}
	}
	SlotWidgets.Reset();
	Super::NativeDestruct();
}

void UAcActionBarWidget::SetActionBarDomain(UAcActionBarDomain* InDomain)
{
	ActionBarDomain = InDomain;
	if (BoundModel != nullptr)
	{
		ApplyActionBar(BoundModel->GetActionBar());
	}
}

void UAcActionBarWidget::SetActionBarVisible(bool bVisible)
{
	if (!bVisible)
	{
		SetAttackHeld(HeldAttackHeight, false);
	}
	if (!bVisible && SpellScroll != nullptr)
	{
		// The registered pointer blocker must own the clipped scroll viewport bounds and
		// collapse explicitly. ApplyActionBar alone restores the mutually exclusive child;
		// a domain visibility tick must never re-enable the hidden spell blocker in combat.
		SpellScroll->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (bVisible && IsDragPreview())
	{
		// #2590: a split window following a tab's drag passes the pointer through until it is released.
		return;
	}
	SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible
		: ESlateVisibility::Collapsed);
	if (!bVisible)
	{
		// #8836: collapsed, it no longer ticks, so it gives the jump meter its room back now.
		SyncActionBarExtentAbove(true);
	}
}

void UAcActionBarWidget::RefreshSpellIcons()
{
	if (IsSplitView())
	{
		// #2590: the split view's own tab, not retail's open one.
		RefreshSplitView();
		return;
	}
	if (BoundModel)
	{
		// #3209: the endowment's art (its spell's icon, the caster's) loads as the spells' does.
		ApplyEndowment(BoundModel->GetActionBar());
		RebuildSpellSlots(BoundModel->GetActionBar());
	}
}

void UAcActionBarWidget::CastSlot(int32 SlotIndex)
{
	if (IsSplitView())
	{
		CastSplitSlot(SlotIndex);
		return;
	}
	if (BoundModel != nullptr)
	{
		BoundModel->CastActionBarSlot(SlotIndex);
	}
}

void UAcActionBarWidget::SelectSlot(int32 SlotIndex)
{
	if (IsSplitView())
	{
		// PR6: a click on a slot makes this window the one the spell-selection keys act on.
		NoteSplitWindowUsed();
		SelectSplitSlot(SlotIndex);
		return;
	}
	if (BoundModel != nullptr)
	{
		BoundModel->SelectActionBarSlot(SlotIndex);
	}
}

void UAcActionBarWidget::SetAttackHeld(int32 Height, bool bHeld)
{
	if (bHeld)
	{
		HeldAttackHeight = Height;
		bAttackHeld = true;
	}
	else if (!bAttackHeld)
	{
		return;
	}
	else
	{
		bAttackHeld = false;
	}
	if (ActionBarDomain != nullptr)
	{
		ActionBarDomain->SetCombatAttackHeld(Height, bHeld);
	}
}

void UAcActionBarWidget::HandlePowerChanged(float Power)
{
	// #8553: a tooling pose (ac.ActionBar.Preview combat) sends nothing, even when the slider is dragged under it.
	if (!bApplyingCombatState && !CombatMeterPreview.IsSet() && ActionBarDomain != nullptr)
	{
		ActionBarDomain->RequestAttackPower(FMath::Clamp(Power, 0.0f, 1.0f));
	}
}

void UAcActionBarWidget::HandleHighPressed() { SetAttackHeld(1, true); }
void UAcActionBarWidget::HandleHighReleased() { SetAttackHeld(1, false); }
void UAcActionBarWidget::HandleMediumPressed() { SetAttackHeld(2, true); }
void UAcActionBarWidget::HandleMediumReleased() { SetAttackHeld(2, false); }
void UAcActionBarWidget::HandleLowPressed() { SetAttackHeld(3, true); }
void UAcActionBarWidget::HandleLowReleased() { SetAttackHeld(3, false); }

void UAcActionBarWidget::HandleActionBarChanged(const FAcUiActionBarState& ActionBar)
{
	ApplyActionBar(ActionBar);
}

void UAcActionBarWidget::ApplyActionBar(const FAcUiActionBarState& NewActionBar)
{
	const FAcUiActionBarState& ActionBar = ActionBarDomain ? ActionBarDomain->AsShown(NewActionBar) : NewActionBar;
	bNoTabHasSpells = ActionBar.bValid && ActionBar.bSpellsValid &&
		ActionBar.Presentation == EAcUiActionBarPresentation::Spell && !ActionBar.Tabs.ContainsByPredicate(
		[](const FAcUiActionBarTab& Tab) { return !Tab.Spells.IsEmpty(); });
	RefreshSpellTip();
	if (!IsSplitView())
	{
		bSplitViewShown = false;
		bShownCellsValid = false;
		ShownCells.Reset();
		ApplyActionBarView(ActionBar);
		return;
	}
	// #2590: the split view shows this window's own tab where retail's open tab would be; PR5: as its cells.
	SplitView = ActionBar;
	SplitView.ActiveTab = ResolveShownTab(ActionBar);
	bSplitViewShown = true;
	SyncShownCells();
	ApplyActionBarView(SplitView);
}

void UAcActionBarWidget::ApplyActionBarView(const FAcUiActionBarState& ActionBar)
{
	const bool bShowSpell = ActionBar.bValid && ActionBar.bSpellsValid &&
		ActionBar.Presentation == EAcUiActionBarPresentation::Spell;
	// #2590: a split window shows spells only, in magic stance only; the spell bar keeps the combat pane.
	const bool bShowCombat = !bSpellBarWindow && ActionBar.bValid && ActionBar.bCombatValid &&
		(ActionBar.Presentation == EAcUiActionBarPresentation::Melee ||
		 ActionBar.Presentation == EAcUiActionBarPresentation::Missile);
	SetActionBarVisible(bShowSpell || bShowCombat);
	if (ActionBarFrame != nullptr)
	{
		// #2528 S2: the spell pane sizes the frame to the bar's grid; the combat pane keeps its 720, centred where the
		// bar is placed (a placement is its centre) and kept on screen.
		if (bShowSpell)
		{
			ActionBarFrame->ClearWidthOverride();
		}
		else
		{
			ActionBarFrame->SetWidthOverride(AcActionBarMetrics::CombatWidth);
		}
	}
	if (SpellPane != nullptr)
	{
		SpellPane->SetVisibility(bShowSpell ? ESlateVisibility::SelfHitTestInvisible
			: ESlateVisibility::Collapsed);
	}
	if (SpellScroll != nullptr)
	{
		SpellScroll->SetVisibility(bShowSpell ? ESlateVisibility::Visible
			: ESlateVisibility::Collapsed);
	}
	if (CombatPane != nullptr)
	{
		CombatPane->SetVisibility(bShowCombat ? ESlateVisibility::Visible
			: ESlateVisibility::Collapsed);
	}
	if (!bShowCombat)
	{
		SetAttackHeld(HeldAttackHeight, false);
	}
	if (bShowCombat)
	{
		const bool bMelee = ActionBar.Presentation == EAcUiActionBarPresentation::Melee;
		const bool bAcui = AcUiTheme::GetStyle() == EAcUiStyle::Acui;
		const bool bSkinHeightButtons = AcUiKitSkin::HasFamily(TEXT("button_grey_low")) &&
			AcUiKitSkin::HasFamily(TEXT("button_red_low"));
		if (CombatModeText != nullptr)
		{
			CombatModeText->SetText(FText::FromString(
				bAcui ? (bMelee ? TEXT("Melee") : TEXT("Missile"))
					: (bMelee ? TEXT("MELEE") : TEXT("MISSILE"))));
		}
		if (SpeedLabel != nullptr)
		{
			SpeedLabel->SetText(FText::FromString(bAcui ? TEXT("Speed") : TEXT("SPEED")));
		}
		if (PowerRightLabel != nullptr)
		{
			PowerRightLabel->SetText(FText::FromString(
				bAcui ? (bMelee ? TEXT("Strength") : TEXT("Accuracy"))
					: (bMelee ? TEXT("STRENGTH") : TEXT("ACCURACY"))));
		}
		if (HeightLabel != nullptr)
		{
			HeightLabel->SetText(FText::FromString(bAcui ? TEXT("Attack Height") : TEXT("ATTACK HEIGHT")));
		}
		if (PowerSlider != nullptr)
		{
			const bool bSkinnedPowerBar = AcUiSkin::Find(TEXT("power_bar"), TEXT("empty")) != nullptr &&
				AcUiSkin::Find(TEXT("power_marker")) != nullptr;
			PowerSlider->SetSliderHandleColor(bSkinnedPowerBar ? FLinearColor::Transparent : AcTextStyle::Accent());
		}
		bApplyingCombatState = true;
		if (PowerSlider != nullptr)
		{
			PowerSlider->SetValue(ActionBar.Combat.DesiredPower);
		}
		bApplyingCombatState = false;
		ApplyCombatMeter(ActionBar);
		const bool bHighContrast = AcUiPresentation::IsHighContrast();
		const FLinearColor Selected = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::AccentStrong, 1.0f);
		const FLinearColor Idle = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::PanelRaised, 1.0f);
		const auto StyleHeightButton = [bAcui, bSkinHeightButtons, bHighContrast, Selected, Idle](
			UButton* Button, UBorder* SkinHolder, UTextBlock* Label, bool bSelected,
			const TCHAR* AcuiLabel, const TCHAR* StockLabel)
		{
			if (!Button)
			{
				return;
			}
			if (Label)
			{
				Label->SetText(FText::FromString(bAcui ? AcuiLabel : StockLabel));
			}
			if (bSkinHeightButtons)
			{
				FButtonStyle NoPlate = Button->GetStyle();
				const FSlateBrush None = AcUiKitSkin::MakeNoDrawBrush();
				NoPlate.SetNormal(None);
				NoPlate.SetHovered(None);
				NoPlate.SetPressed(None);
				NoPlate.SetDisabled(None);
				NoPlate.SetNormalPadding(FMargin(0.0f));
				NoPlate.SetPressedPadding(FMargin(0.0f));
				Button->SetStyle(NoPlate);
				Button->SetBackgroundColor(FLinearColor::White);
				if (UButtonSlot* Slot = Cast<UButtonSlot>(Button->GetContentSlot()))
				{
					Slot->SetPadding(FMargin(0.0f));
					Slot->SetHorizontalAlignment(HAlign_Fill);
					Slot->SetVerticalAlignment(VAlign_Fill);
				}
				if (UAcUiSkinBorder* SkinBorder = Cast<UAcUiSkinBorder>(SkinHolder))
				{
					SkinBorder->SetButtonSkinFamily(bSelected ? FName(TEXT("button_red_low")) : FName(TEXT("button_grey_low")));
					SkinBorder->SetPadding(FMargin(10.0f, 3.0f));
				}
				if (Label)
				{
					Label->SetColorAndOpacity(FSlateColor(bSelected
						? AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, bHighContrast)
						: AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text, bHighContrast)));
					AcTextStyle::ApplyTextShadow(Label, AcTextStyle::EAcTextRole::Button, AcTextStyle::EAcTextSurface::Hud);
					const float CapNudge = AcTextStyle::CapHeightOffsetY(Label->GetFont());
					Label->SetRenderTransform(CapNudge != 0.0f
						? FWidgetTransform(FVector2D(0.0, static_cast<double>(CapNudge)), FVector2D::UnitVector,
							FVector2D::ZeroVector, 0.0f)
						: FWidgetTransform());
				}
			}
			else
			{
				Button->SetStyle(GetDefault<UButton>()->GetStyle());
				Button->SetBackgroundColor(bSelected ? Selected : Idle);
				if (UButtonSlot* Slot = Cast<UButtonSlot>(Button->GetContentSlot()))
				{
					Slot->SetPadding(FMargin(4.0f, 2.0f));
				}
				if (UAcUiSkinBorder* SkinBorder = Cast<UAcUiSkinBorder>(SkinHolder))
				{
					SkinBorder->SetButtonSkinFamily(NAME_None);
					SkinBorder->SetPadding(FMargin(0.0f));
				}
				if (Label)
				{
					Label->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
					Label->SetShadowColorAndOpacity(FLinearColor::Transparent);
					Label->SetRenderTransform(FWidgetTransform());
				}
			}
		};
		StyleHeightButton(HighButton, HighButtonSkin, HighButtonText, ActionBar.Combat.AttackHeight == 1,
			TEXT("High"), TEXT("HIGH"));
		StyleHeightButton(MediumButton, MediumButtonSkin, MediumButtonText, ActionBar.Combat.AttackHeight == 2,
			TEXT("Med"), TEXT("MED"));
		StyleHeightButton(LowButton, LowButtonSkin, LowButtonText, ActionBar.Combat.AttackHeight == 3,
			TEXT("Low"), TEXT("LOW"));
		bCombatRepeating = ActionBar.Combat.bRepeating;
		RefreshCombatOptions(FPlatformTime::Seconds());
	}
	// #3209: the wielded caster's spell at the row's left (collapsed outside the spell pane).
	ApplyEndowment(ActionBar);
	if (!bShowSpell)
	{
		return;
	}
	if (TabIndicators != nullptr)
	{
		// #2227: the tab numbers are buttons. The open tab is the snapshot's: a click asks the client (the
		// domain) and the strip moves only when a later snapshot shows the tab open.
		if (SpellTabs == nullptr)
		{
			TabIndicators->ClearChildren();
			SpellTabs = WidgetTree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("SpellTabs"));
			SpellTabs->SetStyle(EAcUiTabStripStyle::Segmented);
			TArray<FText> Labels;
			for (int32 TabIndex = 0; TabIndex < SpellTabCount; ++TabIndex)
			{
				Labels.Add(FText::AsNumber(TabIndex + 1));
			}
			SpellTabs->SetLabels(Labels);
			StripTabs.Reset();
			StripTabIds.Reset();
			for (int32 TabIndex = 0; TabIndex < SpellTabCount; ++TabIndex)
			{
				StripTabs.Add(TabIndex);
				StripTabIds.Add(UAcSpellBarWindows::TabId(TabIndex));
			}
			SpellTabs->OnTabSelected.AddUniqueDynamic(this, &UAcActionBarWidget::HandleSpellTabSelected);
			TabIndicators->AddChildToHorizontalBox(SpellTabs);
			RegisterHudPointerBlocker(SpellTabs);
			// The strip's width decides whether the header is the strip or the compact stepper (#2528 S2).
			MeasureTabStrip();
			ApplyGridShape();
		}
		// #2590: the split view's strip shows this window's own tabs.
		SyncStripTabs();
		const int32 PreviousTab = ShownSpellTab;
		ShownSpellTab = ActionBar.ActiveTab >= 0 && ActionBar.ActiveTab < SpellTabCount ? ActionBar.ActiveTab : INDEX_NONE;
		if (SpellScroll != nullptr && ShownSpellTab != PreviousTab)
		{
			// Another tab opens at its first spell.
			SpellScroll->ScrollToStart();
		}
		if (StripIndexOfTab(ShownSpellTab) != INDEX_NONE)
		{
			SpellTabs->SetSelectedIndex(StripIndexOfTab(ShownSpellTab));
		}
		if (TabNumberText != nullptr)
		{
			// #2528 S2: the compact stepper's "< n >".
			TabNumberText->SetText(ShownSpellTab != INDEX_NONE ? FText::AsNumber(ShownSpellTab + 1) : FText::GetEmpty());
		}
	}
	// The compact stepper wraps as the tab keys do (retail's GetNextTabID / GetPrevTabID: 7 -> 0, 0 -> 7), so either
	// arrow is off only without an open tab to step from; the spell arrows (#2536) wrap too, so they are off only on a
	// tab with no spell to select. Out of magic stance the spell pane, arrows and all, is not shown.
	const bool bCanStep = ActionBar.Tabs.IsValidIndex(ActionBar.ActiveTab);
	// #3209: the endowment is a place to step to as well.
	const bool bCanSelect = bCanStep && (ActionBar.Tabs[ActionBar.ActiveTab].Spells.Num() > 0 || IsEndowmentShown());
	for (UAcUiButton* Arrow : {PreviousTabButton.Get(), NextTabButton.Get()})
	{
		if (Arrow != nullptr)
		{
			Arrow->SetIsEnabled(bCanStep);
		}
	}
	for (UAcUiButton* Arrow : {PreviousSpellButton.Get(), NextSpellButton.Get()})
	{
		if (Arrow != nullptr)
		{
			Arrow->SetIsEnabled(bCanSelect);
		}
	}
	RebuildSpellSlots(ActionBar);
}

void UAcActionBarWidget::RebuildSpellSlots(const FAcUiActionBarState& ActionBar)
{
	if (SpellSlots == nullptr || !ActionBar.Tabs.IsValidIndex(ActionBar.ActiveTab))
	{
		return;
	}
	const FAcUiActionBarTab& Tab = ActionBar.Tabs[ActionBar.ActiveTab];
	while (SlotWidgets.Num() > Tab.Spells.Num())
	{
		const int32 LastIndex = SlotWidgets.Num() - 1;
		UAcActionBarSlotWidget* Removed = SlotWidgets[LastIndex];
		SpellSlots->RemoveChild(Removed);
		SlotWidgets.RemoveAt(LastIndex);
		// #2227: a later slot takes this one's name (SpellSlot<n>, how tooling reaches it). While this object
		// still lives under that name, NewObject would rebuild it in place and the new slot would show the
		// removed one's last Slate tree, its art frozen. Move it out of the tree so the name is free.
		if (Removed != nullptr)
		{
			Removed->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		}
	}
	while (SlotWidgets.Num() < Tab.Spells.Num())
	{
		const int32 Index = SlotWidgets.Num();
		UAcActionBarSlotWidget* SlotWidget = WidgetTree->ConstructWidget<UAcActionBarSlotWidget>(
			UAcActionBarSlotWidget::StaticClass(), *FString::Printf(TEXT("SpellSlot%d"), Index));
		SlotWidget->InitializeSlot(this, Index);
		SlotWidgets.Add(SlotWidget);
		SpellSlots->AddChildToCanvas(SlotWidget);
	}
	for (int32 Index = 0; Index < Tab.Spells.Num(); ++Index)
	{
		const FAcUiActionBarSpell& Spell = Tab.Spells[Index];
		// The bar's own scarab level (AcActionBarSpell::icon_power_level) keys the bubble (#2334).
		const FAcUiItemArt Art = ActionBarDomain != nullptr
			? ActionBarDomain->SpellArt(Spell.IconId, Spell.IconPowerLevel, Spell.Bitfield) : FAcUiItemArt();
		SlotWidgets[Index]->ApplySpell(Spell, Spell.SpellId == Tab.SelectedSpellId, Art);
	}
	// #2590 PR5: each slot's cell (its own index on the dense bar), and the key of that cell in its corner (PR6: the
	// shown tab's slot key where no action bar key is).
	SlotLabelTab = ActionBar.ActiveTab;
	ApplySlotCells(Tab);
	// #2528 S2: the slots in the grid's cells by its fill order, then (#2248) empty wells, so a tab with few spells,
	// or none, keeps its places to drop on.
	LayoutCells();
}

void UAcActionBarWidget::SetHotkeyLabels(const TArray<FText>& Labels)
{
	HotkeyLabels = Labels;
	for (int32 Index = 0; Index < SlotWidgets.Num(); ++Index)
	{
		if (SlotWidgets[Index])
		{
			// #2590 PR5: a slot key casts the spell in its cell, so the label is its cell's.
			SlotWidgets[Index]->SetHotkeyLabel(GetCellKeyLabel(GetSlotCell(Index)));
		}
	}
}

TSharedRef<SWidget> UAcActionBarWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// #2528 S2: as wide as the spell pane's grid (720 at the default 12x1), the combat pane's 720 otherwise.
		ActionBarFrame = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("ActionBarFrame"));
		ActionBarFrame->SetWidthOverride(AcActionBarMetrics::CombatWidth);
		ActionBarFrame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(ActionBarFrame))
		{
			// The combat cluster's bottom row (ADR 0046 P4 zones; the narrow rule slides it per viewport).
			// #2590: a split window with no place of its own starts at the spell bar's.
			AcUiHudZones::ApplySlot(*FrameSlot, bSpellBarWindow ? FName(TEXT("ActionBar")) : GetHudPanelId(),
				AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(ActionBarFrame);
		// #2590: the split view's tab menu, a zero-size anchor in the tree (SpellBarTabMenu/Item0 for tooling).
		SpellTabMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("SpellBarTabMenu"));
		SpellTabMenu->OnItemChosen().AddUObject(this, &UAcActionBarWidget::HandleSpellTabMenuChosen);
		if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(SpellTabMenu))
		{
			MenuSlot->SetAutoSize(false);
			MenuSlot->SetSize(FVector2D::ZeroVector);
		}

		UAcUiSkinBorder* Panel = WidgetTree->ConstructWidget<UAcUiSkinBorder>(UAcUiSkinBorder::StaticClass(), TEXT("Panel"));
		Panel->SetThinBorder(true);
		AcTextStyle::RegisterBrushColor(Panel, AcTextStyle::EAcPaletteRole::PanelInset, 0.94f);
		Panel->SetPadding(FMargin(SpellBarSidePadding, 5.0f));
		Panel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		ActionBarFrame->AddChild(Panel);

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("Stack"));
		Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Panel->AddChild(Stack);

		SpellPane = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("SpellPane"));
		SpellPane->SetVisibility(ESlateVisibility::Collapsed);
		Stack->AddChildToVerticalBox(SpellPane);

		SpellHeader = WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(), TEXT("Header"));
		SpellHeader->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		SpellPane->AddChildToVerticalBox(SpellHeader);
		// P4-4 (#2217): the header is the tab indicators alone (with the arrows when they leave the row, #2528 S2). No
		// "SPELLS n / 8" caption (StatusText stays a skin name the native tree does not build), and a refused edit is a
		// centre-screen line, not a label here.
		TabIndicators = WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(), TEXT("TabIndicators"));
		TabIndicators->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		// #2528 S2: the compact stepper's number, between the arrows when the bar is narrower than the strip.
		TabNumberBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ActionBarTabNumberBox"));
		TabNumberBox->SetWidthOverride(AcActionBarMetrics::TabNumberWidth);
		TabNumberBox->SetVisibility(ESlateVisibility::Collapsed);
		TabNumberText = MakeText(WidgetTree, TEXT("ActionBarTabNumber"), FText::GetEmpty(), 11, AcTextStyle::Accent());
		TabNumberText->SetJustification(ETextJustify::Center);
		TabNumberBox->AddChild(TabNumberText);
		if (USizeBoxSlot* NumberSlot = Cast<USizeBoxSlot>(TabNumberText->Slot))
		{
			NumberSlot->SetHorizontalAlignment(HAlign_Fill);
			NumberSlot->SetVerticalAlignment(VAlign_Center);
		}

		// #2536: a compact bar's spell arrows, on their own line under its stepper.
		SpellArrowRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("SpellArrowRow"));
		SpellArrowRow->SetVisibility(ESlateVisibility::Collapsed);
		if (UVerticalBoxSlot* ArrowRowSlot = SpellPane->AddChildToVerticalBox(SpellArrowRow))
		{
			ArrowRowSlot->SetHorizontalAlignment(HAlign_Center);
			ArrowRowSlot->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
		}

		// #2528 S2: the view (SpellRow: the scroll box, between the arrows on a classic row) and, over it, the slot
		// area: the resizable root, a spacer the size of the cells the bar shows (its saved `size`).
		UOverlay* SpellBody = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("SpellBody"));
		SpellBody->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* BodySlot = SpellPane->AddChildToVerticalBox(SpellBody))
		{
			BodySlot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
		}
		SpellRow = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SpellRow"));
		SpellRow->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UOverlaySlot* RowSlot = SpellBody->AddChildToOverlay(SpellRow))
		{
			RowSlot->SetHorizontalAlignment(HAlign_Center);
			RowSlot->SetVerticalAlignment(VAlign_Top);
		}
		const FVector2D DefaultSlotArea = AcUiSlotGrid::SizeOfShape(
			FIntPoint(AcActionBarMetrics::DefaultColumns, 1), SpellSlotSize);
		SpellSlotArea = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SpellSlotArea"));
		SpellSlotArea->SetWidthOverride(DefaultSlotArea.X);
		SpellSlotArea->SetHeightOverride(DefaultSlotArea.Y);
		SpellSlotArea->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UOverlaySlot* AreaSlot = SpellBody->AddChildToOverlay(SpellSlotArea))
		{
			AreaSlot->SetHorizontalAlignment(HAlign_Left);
			AreaSlot->SetVerticalAlignment(VAlign_Top);
		}
		BuildSpellTip(*SpellBody);
		// #2412, #2536: an arrow at each end of the bar selects the previous or next spell. On a classic row they sit
		// level with the slots, outside the scroll box, so they stay put while a long tab scrolls; otherwise they flank
		// the strip in the header, or on a compact bar take the line under its stepper (ArrangeTabControls).
		SpellRowBox = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("SpellRowBox"));
		SpellRowBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		SpellRow->AddChild(SpellRowBox);
		if (USizeBoxSlot* RowBoxSlot = Cast<USizeBoxSlot>(SpellRowBox->Slot))
		{
			RowBoxSlot->SetHorizontalAlignment(HAlign_Fill);
			RowBoxSlot->SetVerticalAlignment(VAlign_Fill);
		}
		auto MakeTabArrow = [this](FName Name, const TCHAR* Glyph, FName SkinFamily, TObjectPtr<USizeBox>& OutBox) -> UAcUiButton*
		{
			OutBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
				FName(*FString::Printf(TEXT("%sBox"), *Name.ToString())));
			UAcUiButton* Arrow = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
			Arrow->SetRole(EAcUiButtonRole::Compact);
			Arrow->SetLabel(FText::AsCultureInvariant(Glyph));
			// #8689: ACUI page arrows draw their own chevron so narrow vertical/grid layouts stay legible.
			Arrow->SetSkinFamily(SkinFamily, true);
			OutBox->AddChild(Arrow);
			return Arrow;
		};
		PreviousSpellButton = MakeTabArrow(TEXT("ActionBarPreviousSpell"), TEXT("<"), TEXT("page_arrow_left"), PreviousSpellBox);
		NextSpellButton = MakeTabArrow(TEXT("ActionBarNextSpell"), TEXT(">"), TEXT("page_arrow_right"), NextSpellBox);
		// #2528 S2: the compact stepper's own arrows, which step the open tab.
		PreviousTabButton = MakeTabArrow(TEXT("ActionBarPreviousTab"), TEXT("<"), TEXT("page_arrow_left"), PreviousTabBox);
		NextTabButton = MakeTabArrow(TEXT("ActionBarNextTab"), TEXT(">"), TEXT("page_arrow_right"), NextTabBox);
		PreviousTabBox->SetWidthOverride(AcActionBarMetrics::HeaderArrowWidth);
		NextTabBox->SetWidthOverride(AcActionBarMetrics::HeaderArrowWidth);
		ApplyTabStepLabels();

		// #3209: the endowment's fixed slot at the row's left (ArrangeTabControls puts it there; collapsed without one).
		EndowmentBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SpellEndowmentBox"));
		EndowmentBox->SetWidthOverride(SpellSlotSize);
		EndowmentBox->SetHeightOverride(SpellSlotSize);
		EndowmentBox->SetVisibility(ESlateVisibility::Collapsed);
		EndowmentSlot = WidgetTree->ConstructWidget<UAcActionBarSlotWidget>(UAcActionBarSlotWidget::StaticClass(),
			TEXT("SpellEndowmentSlot"));
		EndowmentSlot->InitializeSlot(this, UAcActionBarSlotWidget::EndowmentSlotIndex);
		EndowmentBox->AddChild(EndowmentSlot);

		SpellScroll = WidgetTree->ConstructWidget<UScrollBox>(
			UScrollBox::StaticClass(), TEXT("SpellScroll"));
		SpellScroll->SetOrientation(Orient_Horizontal);
		// #2248: a tab with more spells than the bar shows scrolls, by the kit's scroll bar (shown only then) and
		// the wheel over the bar. #2318: the view is one fixed size, the cells plus the scroll bar's room, whether or
		// not the bar shows: the scroll bar follows its content a frame behind (SScrollBox sets its state as it ticks),
		// so a view sized by it grew or shrank for the frame after a tab switch and the whole bar jumped.
		SpellScroll->SetScrollBarVisibility(ESlateVisibility::Visible);
		AcUiKitStyle::ApplyScrollBar(*SpellScroll, AcUiPresentation::IsHighContrast());
		// #2528 S2: the grid's cells sit on a canvas at their pitch (LayoutCells), in a box as big as the cells laid out.
		SpellGridBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SpellGrid"));
		SpellGridBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UScrollBoxSlot* GridSlot = Cast<UScrollBoxSlot>(SpellScroll->AddChild(SpellGridBox)))
		{
			GridSlot->SetHorizontalAlignment(HAlign_Left);
			GridSlot->SetVerticalAlignment(VAlign_Top);
		}
		SpellSlots = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("SpellSlots"));
		SpellSlots->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		SpellGridBox->AddChild(SpellSlots);
		// ADR 0035 P1: where a drop inserts, over the cells (hidden at rest); PlaceInsertMarker places and paints it.
		InsertMarker = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ActionBarInsertMarker"));
		InsertMarker->SetBrush(*FCoreStyle::Get().GetBrush("WhiteBrush"));
		InsertMarker->SetPadding(FMargin(0.0f));
		InsertMarker->SetVisibility(ESlateVisibility::Hidden);
		if (UCanvasPanelSlot* MarkerSlot = SpellSlots->AddChildToCanvas(InsertMarker))
		{
			MarkerSlot->SetZOrder(1);
		}
		// #2528 S2: the slot area is what a resize sizes (from the top-right grip), in whole slots; the grid follows.
		SetHudResizableRoot(SpellSlotArea, FVector2D(SpellSlotSize, SpellSlotSize));
		ApplyGridShape();
		CombatPane = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("CombatPane"));
		CombatPane->SetVisibility(ESlateVisibility::Collapsed);
		Stack->AddChildToVerticalBox(CombatPane);

		UHorizontalBox* CombatHeader = WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(), TEXT("CombatHeader"));
		CombatPane->AddChildToVerticalBox(CombatHeader);
		CombatModeText = MakeText(WidgetTree, TEXT("CombatModeText"),
			FText::FromString(TEXT("MELEE")), 11,
			AcTextStyle::Accent());
		CombatHeader->AddChildToHorizontalBox(CombatModeText);
		BuildCombatOptions(*CombatHeader);

		UHorizontalBox* CombatBody = WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(), TEXT("CombatBody"));
		if (UVerticalBoxSlot* BodySlot = CombatPane->AddChildToVerticalBox(CombatBody))
		{
			BodySlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
		}

		UVerticalBox* PowerColumn = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("PowerColumn"));
		if (UHorizontalBoxSlot* PowerColumnSlot = CombatBody->AddChildToHorizontalBox(PowerColumn))
		{
			PowerColumnSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			PowerColumnSlot->SetVerticalAlignment(VAlign_Center);
		}

		UHorizontalBox* PowerRow = WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(), TEXT("PowerRow"));
		if (UVerticalBoxSlot* PowerRowSlot = PowerColumn->AddChildToVerticalBox(PowerRow))
		{
			PowerRowSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		SpeedLabel = MakeText(WidgetTree, TEXT("SpeedLabel"),
			FText::FromString(TEXT("SPEED")), 9,
			AcTextStyle::TextMuted());
		PowerRow->AddChildToHorizontalBox(SpeedLabel);

		USizeBox* PowerTrack = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("PowerTrack"));
		// The combat body's fill column has no intrinsic width of its own. Keep a real minimum
		// track width so melee/missile mode cannot collapse the slider to its handle.
		PowerTrack->SetMinDesiredWidth(360.0f);
		PowerTrack->SetHeightOverride(22.0f);
		if (UHorizontalBoxSlot* TrackSlot = PowerRow->AddChildToHorizontalBox(PowerTrack))
		{
			TrackSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			TrackSlot->SetPadding(FMargin(10.0f, 0.0f));
		}
		UOverlay* TrackOverlay = WidgetTree->ConstructWidget<UOverlay>(
			UOverlay::StaticClass(), TEXT("PowerTrackOverlay"));
		PowerTrack->AddChild(TrackOverlay);
		BuildCombatMeter(*TrackOverlay);
		PowerSlider = WidgetTree->ConstructWidget<USlider>(
			USlider::StaticClass(), TEXT("PowerSlider"));
		PowerSlider->SetMinValue(0.0f);
		PowerSlider->SetMaxValue(1.0f);
		PowerSlider->SetStepSize(0.01f);
		PowerSlider->SetIndentHandle(false);
		// #8553: the meter under it is the bar; the slider keeps only its thumb.
		PowerSlider->SetSliderBarColor(FLinearColor::Transparent);
		PowerSlider->SetSliderHandleColor(AcTextStyle::Accent());
		if (UOverlaySlot* SliderSlot = TrackOverlay->AddChildToOverlay(PowerSlider))
		{
			SliderSlot->SetHorizontalAlignment(HAlign_Fill);
			SliderSlot->SetVerticalAlignment(VAlign_Fill);
		}
		PowerRightLabel = MakeText(WidgetTree, TEXT("PowerRightLabel"),
			FText::FromString(TEXT("STRENGTH")), 9,
			AcTextStyle::Accent());
		PowerRow->AddChildToHorizontalBox(PowerRightLabel);
		BuildCombatReadout(*PowerColumn);

		UVerticalBox* HeightStack = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("HeightStack"));
		if (UHorizontalBoxSlot* HeightStackSlot = CombatBody->AddChildToHorizontalBox(HeightStack))
		{
			HeightStackSlot->SetPadding(FMargin(14.0f, 0.0f, 0.0f, 0.0f));
			HeightStackSlot->SetVerticalAlignment(VAlign_Top);
		}
		HeightLabel = MakeText(WidgetTree, TEXT("HeightLabel"),
			FText::FromString(TEXT("ATTACK HEIGHT")), 8,
			AcTextStyle::TextMuted());
		HeightLabel->SetJustification(ETextJustify::Center);
		HeightStack->AddChildToVerticalBox(HeightLabel);
		auto MakeHeightButton = [this, HeightStack](FName Name, const TCHAR* Label,
			TObjectPtr<UBorder>& OutSkin, TObjectPtr<UTextBlock>& OutText) -> UButton*
		{
			UButton* Button = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), Name);
			Button->SetBackgroundColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::PanelRaised, 1.0f));
			UAcUiSkinBorder* SkinBorder = WidgetTree->ConstructWidget<UAcUiSkinBorder>(UAcUiSkinBorder::StaticClass(),
				FName(*FString::Printf(TEXT("%sSkin"), *Name.ToString())));
			SkinBorder->SetBrush(AcUiKitSkin::MakeNoDrawBrush());
			SkinBorder->SetPadding(FMargin(0.0f));
			SkinBorder->SetHorizontalAlignment(HAlign_Center);
			SkinBorder->SetVerticalAlignment(VAlign_Center);
			SkinBorder->SetVisibility(ESlateVisibility::HitTestInvisible);
			OutSkin = SkinBorder;
			OutText = MakeText(WidgetTree, FName(*FString::Printf(TEXT("%sText"), Label)),
				FText::FromString(Label), 9, AcTextStyle::Text());
			OutText->SetJustification(ETextJustify::Center);
			SkinBorder->SetContent(OutText);
			Button->AddChild(SkinBorder);
			if (UVerticalBoxSlot* ButtonSlot = HeightStack->AddChildToVerticalBox(Button))
			{
				ButtonSlot->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
				ButtonSlot->SetHorizontalAlignment(HAlign_Fill);
			}
			return Button;
		};
		HighButton = MakeHeightButton(TEXT("HighButton"), TEXT("HIGH"), HighButtonSkin, HighButtonText);
		MediumButton = MakeHeightButton(TEXT("MediumButton"), TEXT("MED"), MediumButtonSkin, MediumButtonText);
		LowButton = MakeHeightButton(TEXT("LowButton"), TEXT("LOW"), LowButtonSkin, LowButtonText);
	}
	return Super::RebuildWidget();
}

void UAcActionBarWidget::HandleSpellTabSelected(int32 TabIndex)
{
	if (IsSplitView())
	{
		// #2590: a click shows that tab in this window; retail's open tab moves only when a request needs it.
		if (UAcSpellBarWindows* Windows = GetSpellBarWindows(); Windows != nullptr && TabOfStripIndex(TabIndex) != INDEX_NONE)
		{
			Windows->ShowTab(GetWindowKey(), TabOfStripIndex(TabIndex));
			// PR6: the window clicked is the one the spell-selection keys act on.
			Windows->NoteWindowUsed(GetWindowKey());
		}
		if (SpellTabs != nullptr && StripIndexOfTab(ShownSpellTab) != INDEX_NONE)
		{
			SpellTabs->SetSelectedIndex(StripIndexOfTab(ShownSpellTab));
		}
		return;
	}
	const int32 Shown = ShownSpellTab;
	// The domain decides even for the open tab: while a request is in flight, a click there takes back a
	// tab queued behind it (#2272), and with none in flight it asks for nothing.
	if (ActionBarDomain != nullptr)
	{
		ActionBarDomain->RequestSelectSpellTab(TabIndex);
	}
	// No optimistic switch: the strip keeps showing the open tab until a snapshot moves it.
	if (SpellTabs != nullptr && Shown >= 0 && Shown < SpellTabCount)
	{
		SpellTabs->SetSelectedIndex(Shown);
	}
}

void UAcActionBarWidget::HandlePreviousTabClicked()
{
	if (UAcSpellBarWindows* Windows = IsSplitView() ? GetSpellBarWindows() : nullptr)
	{
		Windows->StepShownTab(GetWindowKey(), EAcSpellTabStep::Previous);
		Windows->NoteWindowUsed(GetWindowKey());
		return;
	}
	if (ActionBarDomain != nullptr)
	{
		ActionBarDomain->StepSpellTab(EAcSpellTabStep::Previous);
	}
}

void UAcActionBarWidget::HandleNextTabClicked()
{
	if (UAcSpellBarWindows* Windows = IsSplitView() ? GetSpellBarWindows() : nullptr)
	{
		Windows->StepShownTab(GetWindowKey(), EAcSpellTabStep::Next);
		Windows->NoteWindowUsed(GetWindowKey());
		return;
	}
	if (ActionBarDomain != nullptr)
	{
		ActionBarDomain->StepSpellTab(EAcSpellTabStep::Next);
	}
}

void UAcActionBarWidget::HandlePreviousSpellClicked()
{
	NoteSplitWindowUsed();
	StepSpellSelection(false);
}

void UAcActionBarWidget::HandleNextSpellClicked()
{
	NoteSplitWindowUsed();
	StepSpellSelection(true);
}

void UAcActionBarWidget::SetTabStepKeyLabels(const FText& PreviousKey, const FText& NextKey)
{
	PreviousTabKeyLabel = PreviousKey;
	NextTabKeyLabel = NextKey;
	ApplyTabStepLabels();
}

void UAcActionBarWidget::ApplyTabStepLabels()
{
	// The menu bar's form: "Previous tab (Insert)", the action alone while it has no key.
	const auto Apply = [](UAcUiButton* Arrow, const FText& Action, const FText& Key)
	{
		if (Arrow != nullptr)
		{
			Arrow->SetAccessibleLabel(Key.IsEmpty() ? Action
				: FText::Format(NSLOCTEXT("AcActionBar", "TabStepWithKey", "{0} ({1})"), Action, Key));
		}
	};
	Apply(PreviousTabButton, NSLOCTEXT("AcActionBar", "PreviousTab", "Previous Tab"), PreviousTabKeyLabel);
	Apply(NextTabButton, NSLOCTEXT("AcActionBar", "NextTab", "Next Tab"), NextTabKeyLabel);
	// #2590 PR6: retail's spell-selection keys (spell.select_previous / spell.select_next) step the same way.
	Apply(PreviousSpellButton, NSLOCTEXT("AcActionBar", "PreviousSpell", "Previous Spell"), PreviousSpellKeyLabel);
	Apply(NextSpellButton, NSLOCTEXT("AcActionBar", "NextSpell", "Next Spell"), NextSpellKeyLabel);
}

void UAcActionBarWidget::SetSpellStepKeyLabels(const FText& PreviousKey, const FText& NextKey)
{
	PreviousSpellKeyLabel = PreviousKey;
	NextSpellKeyLabel = NextKey;
	ApplyTabStepLabels();
}

const FAcUiActionBarState* UAcActionBarWidget::GetShownBar() const
{
	if (bSplitViewShown)
	{
		// #2590: the bar as this window shows it (its own tab where the open tab would be).
		return &SplitView;
	}
	// The domain's bar is the UI model's (its tests give it one without a model).
	if (const FAcUiActionBarState* Bar = ActionBarDomain != nullptr ? ActionBarDomain->GetActionBarState() : nullptr)
	{
		return Bar;
	}
	return BoundModel != nullptr ? &BoundModel->GetActionBar() : nullptr;
}

int32 UAcActionBarWidget::GetShownActiveTab() const
{
	const FAcUiActionBarState* Bar = GetShownBar();
	return Bar != nullptr ? Bar->ActiveTab : INDEX_NONE;
}

EAcUiItemSlotDrop UAcActionBarWidget::GetSpellDropVerdict(const UAcSpellDragOperation& Drag, int32 InsertIndex) const
{
	if (bSplitViewShown && bShownCellsValid)
	{
		// #2590 PR5: a dense insert index is the edge of its spell's cell.
		return GetSpellCellDropVerdict(Drag, AcSpellBarCells::CellOfInsertIndex(ShownCells, InsertIndex), false);
	}
	const FAcUiActionBarState Empty;
	const FAcUiActionBarState* Shown = GetShownBar();
	const FAcUiActionBarState& Bar = Shown != nullptr ? *Shown : Empty;
	// Without its domain the bar cannot send an edit: every drop is refused, as a pending one is (#2590: or a split
	// sequence still running).
	const UAcSpellBarWindows* Windows = bSplitViewShown ? GetSpellBarWindows() : nullptr;
	const bool bBlocked = ActionBarDomain == nullptr || ActionBarDomain->IsFavoriteEditPending() ||
		(Windows != nullptr && Windows->IsEditPending());
	const int32 Learned = ActionBarDomain != nullptr ? ActionBarDomain->GetSpellLearnedState(Drag.SpellId) : -1;
	return AcActionBarSpellDropVerdict(Bar, InsertIndex, &Drag, bBlocked, Learned);
}

void UAcActionBarWidget::PreviewSpellDrop(const UAcSpellDragOperation* Drag, int32 InsertIndex)
{
	if (bSplitViewShown && bShownCellsValid)
	{
		PreviewSpellCellDrop(Drag, Drag != nullptr ? AcSpellBarCells::CellOfInsertIndex(ShownCells, InsertIndex) : INDEX_NONE,
			false);
		return;
	}
	const EAcUiItemSlotDrop Verdict = Drag != nullptr ? GetSpellDropVerdict(*Drag, InsertIndex) : EAcUiItemSlotDrop::None;
	ShownInsertIndex = Verdict == EAcUiItemSlotDrop::None ? INDEX_NONE : InsertIndex;
	ShownInsertVerdict = Verdict;
	PlaceInsertMarker();
}

EAcUiItemSlotDrop UAcActionBarWidget::DeliverSpellDrop(UAcSpellDragOperation& Drag, int32 InsertIndex)
{
	if (bSplitViewShown)
	{
		// #2590 PR5: the split view drops by cell (a truncated tab, with no cells, is refused there).
		return DeliverSpellCellDrop(Drag, bShownCellsValid ? AcSpellBarCells::CellOfInsertIndex(ShownCells, InsertIndex)
			: InsertIndex, false);
	}
	EAcUiItemSlotDrop Verdict = GetSpellDropVerdict(Drag, InsertIndex);
	if (Verdict == EAcUiItemSlotDrop::Accept &&
		!(ActionBarDomain != nullptr && ActionBarDomain->RequestPlaceFavorite(Drag.SpellId, InsertIndex)))
	{
		Verdict = EAcUiItemSlotDrop::Reject;
	}
	// A refusal made here sends nothing, so no answer will come to say why: say it now.
	if (Verdict == EAcUiItemSlotDrop::Reject && ActionBarDomain != nullptr)
	{
		const FAcUiActionBarState Empty;
		const FAcUiActionBarState* Shown = GetShownBar();
		ActionBarDomain->PostFavoriteRefusal(AcActionBarSpellDropRefusal(
			Shown != nullptr ? *Shown : Empty, ActionBarDomain->IsFavoriteEditPending(),
			ActionBarDomain->GetSpellLearnedState(Drag.SpellId)));
	}
	return Verdict;
}

EAcUiItemSlotDrop UAcActionBarWidget::GetSpellTabDropVerdict(const UAcSpellDragOperation& Drag, int32 Tab) const
{
	const FAcUiActionBarState Empty;
	const FAcUiActionBarState* Shown = GetShownBar();
	const UAcSpellBarWindows* Windows = bSplitViewShown ? GetSpellBarWindows() : nullptr;
	const bool bBlocked = ActionBarDomain == nullptr || ActionBarDomain->IsFavoriteEditPending() ||
		(Windows != nullptr && Windows->IsEditPending());
	const int32 Learned = ActionBarDomain != nullptr ? ActionBarDomain->GetSpellLearnedState(Drag.SpellId) : -1;
	return AcActionBarSpellTabDropVerdict(Shown != nullptr ? *Shown : Empty, Tab, &Drag, bBlocked, Learned);
}

void UAcActionBarWidget::PreviewSpellTabDrop(const UAcSpellDragOperation* Drag, int32 Tab)
{
	if (SpellTabs == nullptr)
	{
		return;
	}
	SpellTabs->SetTabDropVerdict(StripIndexOfTab(Tab), Drag != nullptr && Tab != INDEX_NONE
		? GetSpellTabDropVerdict(*Drag, Tab) : EAcUiItemSlotDrop::None);
}

EAcUiItemSlotDrop UAcActionBarWidget::DeliverSpellTabDrop(UAcSpellDragOperation& Drag, int32 Tab)
{
	EAcUiItemSlotDrop Verdict = GetSpellTabDropVerdict(Drag, Tab);
	if (bSplitViewShown)
	{
		return DeliverSplitSpellTabDrop(Drag, Tab, Verdict);
	}
	// A spell dragged off the open tab moves, as retail's drag lifts it off the list.
	const bool bMove = Drag.Source == EAcSpellDragSource::ActionBar && Drag.SourceTab == GetShownActiveTab();
	if (Verdict == EAcUiItemSlotDrop::Accept &&
		!(ActionBarDomain != nullptr && ActionBarDomain->RequestAppendToTab(Drag.SpellId, Tab, bMove)))
	{
		Verdict = EAcUiItemSlotDrop::Reject;
	}
	if (Verdict == EAcUiItemSlotDrop::Reject && ActionBarDomain != nullptr)
	{
		const FAcUiActionBarState Empty;
		const FAcUiActionBarState* Shown = GetShownBar();
		ActionBarDomain->PostFavoriteRefusal(AcActionBarSpellTabDropRefusal(Shown != nullptr ? *Shown : Empty, Tab,
			&Drag, ActionBarDomain->IsFavoriteEditPending(), ActionBarDomain->GetSpellLearnedState(Drag.SpellId)));
	}
	return Verdict;
}

int32 UAcActionBarWidget::GetSpellTabAt(const FVector2D& ScreenPosition) const
{
	// #2528 S2: the compact stepper shows no tab numbers to drop on (a documented gap); nor does a hidden strip (#2655).
	return SpellTabs != nullptr && !AppliedLayout.bCompact && AppliedLayout.bTabs
		? TabOfStripIndex(SpellTabs->FindTabAt(ScreenPosition)) : INDEX_NONE;
}

bool UAcActionBarWidget::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	const UAcSpellDragOperation* Drag = Cast<UAcSpellDragOperation>(InOperation);
	if (Drag == nullptr)
	{
		return Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
	}
	const FVector2D Pointer = InDragDropEvent.GetScreenSpacePosition();
	// #2196: over a tab number the drop goes to that tab; the bar's own markers go meanwhile.
	const int32 Tab = GetSpellTabAt(Pointer);
	PreviewSpellTabDrop(Drag, Tab);
	if (Tab != INDEX_NONE)
	{
		PreviewSpellDrop(nullptr, INDEX_NONE);
		return true;
	}
	ScrollSpellBarForDrag(Pointer);
	int32 Cell = INDEX_NONE;
	bool bIntoGap = false;
	if (bSplitViewShown && GetSpellCellDropAt(Pointer, Cell, bIntoGap))
	{
		// #2590 PR5: into a gap, or at a spell's edge.
		PreviewSpellCellDrop(Drag, Cell, bIntoGap);
		return true;
	}
	PreviewSpellDrop(Drag, GetSpellInsertIndexAt(Pointer));
	return true;
}

void UAcActionBarWidget::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	PreviewSpellDrop(nullptr, INDEX_NONE);
	PreviewSpellTabDrop(nullptr, INDEX_NONE);
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

bool UAcActionBarWidget::NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	UAcSpellDragOperation* Drag = Cast<UAcSpellDragOperation>(InOperation);
	if (Drag == nullptr)
	{
		return Super::NativeOnDrop(InGeometry, InDragDropEvent, InOperation);
	}
	// Any spell released over the bar is the bar's, taken or refused: it never also leaves the bar.
	Drag->bDropHandled = true;
	const FVector2D Pointer = InDragDropEvent.GetScreenSpacePosition();
	const int32 Tab = GetSpellTabAt(Pointer);
	if (Tab != INDEX_NONE)
	{
		DeliverSpellTabDrop(*Drag, Tab);
	}
	else
	{
		int32 Cell = INDEX_NONE;
		bool bIntoGap = false;
		if (bSplitViewShown && GetSpellCellDropAt(Pointer, Cell, bIntoGap))
		{
			DeliverSpellCellDrop(*Drag, Cell, bIntoGap);
		}
		else
		{
			DeliverSpellDrop(*Drag, GetSpellInsertIndexAt(Pointer));
		}
	}
	PreviewSpellDrop(nullptr, INDEX_NONE);
	PreviewSpellTabDrop(nullptr, INDEX_NONE);
	return true;
}
