#include "AcInventoryWidget.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryItemGrid.h"
#include "AcInventoryRetailLayout.h"
#include "AcInventoryWidgetParts.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPlayerOptionCatalog.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/GridPanel.h"
#include "Components/GridSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/InvalidationBox.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace InvParts = AcInventoryWidgetParts;

TSharedRef<SWidget> UAcInventoryWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;
		// ADR 0046 P3: the registry gives the window's outer size and its minimum.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Inventory"));
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : InvParts::FallbackSize;
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0
			? Descriptor->MinSize : DefaultSize;
		InventoryFrame = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("InventoryFrame"));
		InventoryFrame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		InventoryFrame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameCanvasSlot = Canvas->AddChildToCanvas(InventoryFrame))
		{
			// Only where the window manager has no placement for it (the window band places it).
			FrameCanvasSlot->SetAnchors(FAnchors(0.98f, 0.08f));
			FrameCanvasSlot->SetAlignment(FVector2D(1.0f, 0.0f));
			FrameCanvasSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(InventoryFrame);
		SetHudResizableRoot(InventoryFrame, MinSize);
		// The kit's window frame carries the title, the settings and the close control (no tabs: the
		// paper doll is above the grid); the panel adopts it (UAcHudPanel::RebuildWidget) and drags by
		// its title bar.
		WindowChrome = WidgetTree->ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			TEXT("InventoryWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Inventory"));
		WindowChrome->SetHeaderActions(BuildHeaderActions());
		InventoryFrame->AddChild(WindowChrome);

		// #2427: the body (the doll, the toolbar, the grid, the packs, the selection bar and the prompt) paints from
		// Slate's cache while nothing in it changes, so an idle open Inventory does not repaint every slot each frame.
		// Its widgets invalidate themselves on a real change (a slot's state, a text, a hover, a scroll), and only
		// those repaint; a move or resize of the window repaints the whole body once.
		UInvalidationBox* BodyCache = WidgetTree->ConstructWidget<UInvalidationBox>(
			UInvalidationBox::StaticClass(), TEXT("InventoryBodyCache"));
		WindowChrome->AddChild(BodyCache);
		SettleThroughCache(*BodyCache);
		UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("InventoryRoot"));
		BodyCache->SetContent(Root);
		UGridPanel* Body = WidgetTree->ConstructWidget<UGridPanel>(UGridPanel::StaticClass(), TEXT("InventoryBody"));
		if (UVerticalBoxSlot* BodySlot = Root->AddChildToVerticalBox(Body))
		{
			BodySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		Body->SetColumnFill(0, 1.0f);
		Body->SetRowFill(0, 1.0f);
		ItemsColumnSlot = Body->AddChildToGrid(BuildGridColumn(), 0, 0);
		PacksColumnSlot = Body->AddChildToGrid(BuildPackColumn(), 0, 1);
		if (PacksColumnSlot)
		{
			PacksColumnSlot->SetPadding(FMargin(InvParts::PackColumnGap, 0.0f, 0.0f, 0.0f));
		}
		if (UVerticalBoxSlot* SelectionSlot = Root->AddChildToVerticalBox(BuildSelectionBar()))
		{
			SelectionSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
		}
		// One question at a time, under the body: give or drop how many, force a protected item,
		// compact a pack, move a selection. It holds nothing while it does not ask.
		Prompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
			TEXT("InventoryPrompt"));
		Prompt->OnPayloadConfirmed().AddUObject(this, &UAcInventoryWidget::HandlePromptConfirmed);
		Prompt->OnPayloadDismissed().AddUObject(this, &UAcInventoryWidget::HandlePromptDismissed);
		if (UVerticalBoxSlot* PromptSlot = Root->AddChildToVerticalBox(Prompt))
		{
			PromptSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
		}
		// The window's menus (P3-20d): zero-size anchors in its tree, so the walks and ac_ui reach their
		// entries; each shows above every window while open. One item menu serves every grid and doll slot.
		ItemMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("InventoryItemMenu"));
		ItemMenu->OnItemChosen().AddUObject(this, &UAcInventoryWidget::HandleItemMenuChosen);
		SettingsMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("InventorySettingsMenu"));
		SettingsMenu->SetContent(SettingsMenuContent);
		for (UAcUiContextMenu* Menu : {ItemMenu.Get(), SettingsMenu.Get()})
		{
			if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(Menu))
			{
				MenuSlot->SetAutoSize(false);
				MenuSlot->SetSize(FVector2D::ZeroVector);
			}
		}
	}
	if (!IsDesignTime() && !IsTemplate())
	{
		ApplyTheme();
	}
	return Super::RebuildWidget();
}

static const AcCore::FUiLayoutElement* FindInventoryElement(
	const std::vector<AcCore::FUiLayoutElement>& Elements, uint32 Key)
{
	for (const AcCore::FUiLayoutElement& Element : Elements)
	{
		if (Element.Key == Key)
		{
			return &Element;
		}
	}
	return nullptr;
}

static bool HasInventoryRegion(const AcCore::FUiLayoutElement* Element)
{
	return Element && Element->X && Element->Y && Element->Width.value_or(0) > 0;
}

void UAcInventoryWidget::UpdateOriginalViewLayout(const AcCore::FUiLayoutDat* Layout,
	TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
{
	if (ResolveOriginalViewAppearance(Layout, Appearance))
	{
		ApplyOriginalViewAppearance(MoveTemp(Appearance));
	}
}

void UAcInventoryWidget::StageOriginalViewLayout(const AcCore::FUiLayoutDat* Layout,
	TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
{
	if (bInventoryOpen)
	{
		bOriginalViewAppearancePending = false;
		PendingOriginalViewAppearance.Reset();
		UpdateOriginalViewLayout(Layout, MoveTemp(Appearance));
		return;
	}
	// #6113: a closed window entering Original View does not build retail's window (columns, fonts, icons) on the switch
	// frame, which the switch already pays for: it does on the next frame, so the paper doll's closed-window prewarm
	// (#6453) starts a frame later, or as it opens if that comes first. Pick-ups route by IsRetailWindowMode meanwhile.
	// Leaving restyles at once: a retail window left in place could still be reopened as a hosted page.
	if (!ResolveOriginalViewAppearance(Layout, Appearance))
	{
		return;
	}
	if (Appearance && !OriginalViewAppearance && !(bOriginalViewAppearancePending
		&& PendingOriginalViewAppearance == Appearance && PendingOriginalViewFrame != GFrameCounter))
	{
		if (!bOriginalViewAppearancePending || PendingOriginalViewAppearance != Appearance)
		{
			PendingOriginalViewFrame = GFrameCounter;
		}
		PendingOriginalViewAppearance = MoveTemp(Appearance);
		bOriginalViewAppearancePending = true;
		return;
	}
	bOriginalViewAppearancePending = false;
	PendingOriginalViewAppearance.Reset();
	ApplyOriginalViewAppearance(MoveTemp(Appearance));
}

void UAcInventoryWidget::ApplyPendingOriginalViewAppearance()
{
	if (bOriginalViewAppearancePending)
	{
		bOriginalViewAppearancePending = false;
		ApplyOriginalViewAppearance(MoveTemp(PendingOriginalViewAppearance));
		PendingOriginalViewAppearance.Reset();
	}
}

bool UAcInventoryWidget::ResolveOriginalViewAppearance(const AcCore::FUiLayoutDat* Layout,
	TSharedPtr<const IAcOriginalViewUiAppearance>& InOutAppearance)
{
	if (!PacksColumnSlot || !Cast<UGridPanel>(PacksColumnSlot->Parent) || !ItemsColumnSlot)
	{
		return false;
	}
	if (Layout && (!bOriginalViewLayoutResolved || OriginalViewLayoutAppearance.Pin() != InOutAppearance))
	{
		bOriginalViewLayoutResolved = true;
		OriginalViewLayoutAppearance = InOutAppearance;
		OriginalViewPackColumn = INDEX_NONE;
		// Keys in classic_inventory's element table. Keep the paper doll and item region
		// together where the descriptor stacks them, with the pack rail on its own side.
		const AcCore::FUiLayoutElement* Root = FindInventoryElement(Layout->Elements, 0x100001CCu);
		const AcCore::FUiLayoutElement* Doll = Root ? FindInventoryElement(Root->Children, 0x100001CDu) : nullptr;
		const AcCore::FUiLayoutElement* Packs = Root ? FindInventoryElement(Root->Children, 0x100001CEu) : nullptr;
		const AcCore::FUiLayoutElement* Items = Root ? FindInventoryElement(Root->Children, 0x100001CFu) : nullptr;
		if (HasInventoryRegion(Doll) && HasInventoryRegion(Packs) && HasInventoryRegion(Items) && *Doll->Y < *Items->Y)
		{
			const int64 ContentLeft = FMath::Min(*Doll->X, *Items->X);
			const int64 ContentRight = FMath::Max(static_cast<int64>(*Doll->X) + *Doll->Width,
				static_cast<int64>(*Items->X) + *Items->Width);
			const int64 RightGap = static_cast<int64>(*Packs->X) - ContentRight;
			const int64 LeftGap = ContentLeft - (static_cast<int64>(*Packs->X) + *Packs->Width);
			if (RightGap >= 0 || LeftGap >= 0)
			{
				OriginalViewPackColumn = RightGap >= 0 ? 1 : 0;
				OriginalViewPackGap = static_cast<float>(FMath::Clamp(FMath::Max(RightGap, LeftGap), 4ll, 16ll));
			}
		}
	}

	if (!Layout || OriginalViewPackColumn == INDEX_NONE)
	{
		InOutAppearance.Reset();
	}
	return true;
}

void UAcInventoryWidget::ApplyOriginalViewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
{
	UGridPanel* Body = PacksColumnSlot ? Cast<UGridPanel>(PacksColumnSlot->Parent) : nullptr;
	if (!Body || !ItemsColumnSlot)
	{
		return;
	}
	if (OriginalViewAppearance == Appearance)
	{
		ApplyRetailInventory();
		return;
	}
	const bool bUseLayout = Appearance.IsValid();
	OriginalViewAppearance = MoveTemp(Appearance);
	// An appearance with retail art draws the whole window; the native window keeps the rest.
	ShowRetailWindow(OriginalViewAppearance
		? OriginalViewAppearance->CreateRetailWindow(AcInventoryRetail::LayoutId, AcInventoryRetail::RootKey) : nullptr);
	const int32 PackColumn = bUseLayout ? OriginalViewPackColumn : 1;
	const float Gap = bUseLayout ? OriginalViewPackGap : InvParts::PackColumnGap;
	ItemsColumnSlot->SetColumn(1 - PackColumn);
	PacksColumnSlot->SetColumn(PackColumn);
	PacksColumnSlot->SetPadding(PackColumn == 0 ? FMargin(0, 0, Gap, 0) : FMargin(Gap, 0, 0, 0));
	Body->SetColumnFill(PackColumn, 0.0f);
	Body->SetColumnFill(1 - PackColumn, 1.0f);
	ApplyOriginalViewFonts();
	RefreshItemIcons();
}

void UAcInventoryWidget::ApplyOriginalViewFonts()
{
	const auto Apply = [this](UTextBlock* Block, AcTextStyle::EAcTextRole Role)
	{
		if (Block)
		{
			const FSlateFontInfo StockFont = AcTextStyle::Font(Role, AcTextStyle::EAcTextSurface::Hud);
			Block->SetFont(OriginalViewAppearance
				? OriginalViewAppearance->ResolveFont(Block->GetFName(), StockFont) : StockFont);
		}
	};
	Apply(PackCaption, AcTextStyle::EAcTextRole::Caption);
	Apply(BurdenLabel, AcTextStyle::EAcTextRole::Caption);
	Apply(BurdenPercent, AcTextStyle::EAcTextRole::Body);
}

UWidget* UAcInventoryWidget::BuildHeaderActions()
{
	// The settings control: an Icon-role kit button whose glyph is three slider marks.
	SettingsButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("InventorySettings"));
	SettingsButton->SetRole(EAcUiButtonRole::Icon);
	SettingsButton->SetAccessibleLabel(LOCTEXT("SettingsLabel", "Inventory settings"));
	SettingsButton->OnClicked.AddUniqueDynamic(this, &UAcInventoryWidget::HandleSettingsClicked);
	SettingsButton->AddChild(AcInventoryHelpers::MakeSettingsGlyph(*WidgetTree, TEXT("Inventory")));

	// The settings menu's content (the kit menu shows it, InventorySettingsMenu): the grid's look,
	// whether every pack shows as one, and the pack-wide actions.
	UVerticalBox* Items = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("InventorySettingsItems"));
	SettingsMenuContent = Items;
	auto AddItem = [&](UWidget* Widget, EHorizontalAlignment Align = HAlign_Fill)
	{
		if (UVerticalBoxSlot* ItemSlot = Items->AddChildToVerticalBox(Widget))
		{
			ItemSlot->SetPadding(FMargin(0.0f, 2.0f));
			ItemSlot->SetHorizontalAlignment(Align);
		}
	};
	auto MakeMenuButton = [&](const TCHAR* Name, const FName& Key)
	{
		UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Name));
		Button->SetRole(EAcUiButtonRole::Ghost);
		FAcUiPayload Payload;
		Payload.Key = Key;
		Button->SetPayload(Payload);
		Button->OnPayloadClicked().AddUObject(this, &UAcInventoryWidget::HandleSettingsButton);
		// A menu reads down its left edge.
		AddItem(Button, HAlign_Left);
		return Button;
	};
	ViewStyleButton = MakeMenuButton(TEXT("InventoryViewStyle"), InvParts::ViewStyleKey);
	UTextBlock* IconSizeLabel = AcTextStyle::MakeText(WidgetTree, TEXT("InventoryIconSizeLabel"),
		LOCTEXT("IconSizeLabel", "Icon size"), AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
	AcTextStyle::RegisterTextColor(IconSizeLabel, AcTextStyle::EAcPaletteRole::TextMuted);
	AddItem(IconSizeLabel);
	IconSizeStrip = WidgetTree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("InventoryIconSize"));
	IconSizeStrip->SetStyle(EAcUiTabStripStyle::Segmented);
	IconSizeStrip->SetLabels({LOCTEXT("IconSmall", "Small"), LOCTEXT("IconMedium", "Medium"),
		LOCTEXT("IconLarge", "Large")});
	IconSizeStrip->OnTabSelected.AddUniqueDynamic(this, &UAcInventoryWidget::HandleIconSizeTab);
	AddItem(IconSizeStrip);
	OneBagCheck = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("InventoryOneBag"));
	OneBagCheck->SetLabel(LOCTEXT("OneBag", "Show all packs as one"));
	OneBagCheck->OnPayloadCheckChanged().AddUObject(this, &UAcInventoryWidget::HandleOneBagChanged);
	AddItem(OneBagCheck);
	// Retail's "Use Crafting Chance of Success Dialog" (option 26), here too because mundane crafts ask
	// it every time; the Settings page stays its owner.
	CraftChanceCheck = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("InventoryCraftChance"));
	if (const FAcPlayerOptionDefinition* Option = AcPlayerOptionCatalog::Find(InvParts::CraftChanceOptionId))
	{
		CraftChanceCheck->SetLabel(Option->DisplayName);
	}
	CraftChanceCheck->OnPayloadCheckChanged().AddUObject(this, &UAcInventoryWidget::HandleCraftChanceChanged);
	AddItem(CraftChanceCheck);
	CompactButton = MakeMenuButton(TEXT("InventoryCompact"), InvParts::CompactKey);
	SelectModeButton = MakeMenuButton(TEXT("InventorySelectMode"), InvParts::SelectModeKey);
	SelectModeButton->SetLabel(LOCTEXT("SelectMode", "Select several items"));
	return SettingsButton;
}

UWidget* UAcInventoryWidget::BuildToolbar()
{
	// The search takes the rest of its line; a narrow window or a large Text Scale moves the
	// dropdowns to a line of their own rather than squeezing the search.
	Toolbar = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("InventoryToolbar"));
	Toolbar->SetInnerSlotPadding(FVector2D(6.0f, 6.0f));
	SearchField = WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("InventorySearch"));
	SearchField->SetRole(EAcUiTextFieldRole::Search);
	SearchField->SetPlaceholder(LOCTEXT("SearchPlaceholder", "Search items"));
	// Narrow enough that the search and both dropdowns share one line in the grid's column at the
	// default width (the toolbar sits beside the pack column, under the paper doll). The text's own minimum:
	// the clear control's room (about 24) comes on top of it, and the placeholder spans both.
	SearchField->SetMinDesiredWidth(86.0f);
	SearchField->OnTextChanged.AddUniqueDynamic(this, &UAcInventoryWidget::HandleSearchChanged);
	if (UWrapBoxSlot* SearchSlot = Toolbar->AddChildToWrapBox(SearchField))
	{
		SearchSlot->SetFillEmptySpace(true);
		SearchSlot->SetVerticalAlignment(VAlign_Center);
	}
	SortDropdown = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("InventorySort"));
	SortDropdown->SetAccessibleLabel(LOCTEXT("SortLabel", "Sort items"));
	SortDropdown->OnDropdownKeyChanged().AddUObject(this, &UAcInventoryWidget::HandleSortChanged);
	FilterDropdown = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("InventoryFilter"));
	FilterDropdown->SetAccessibleLabel(LOCTEXT("FilterLabel", "Show only"));
	FilterDropdown->SetOptions({
		{InvParts::FilterAllKey, LOCTEXT("FilterAll", "All items")},
		{InvParts::FilterFavoritesKey, LOCTEXT("FilterFavorites", "Favorites")},
		{InvParts::FilterProtectedKey, LOCTEXT("FilterProtected", "Protected")},
		{InvParts::FilterUsableKey, LOCTEXT("FilterUsable", "Usable")}});
	FilterDropdown->OnDropdownKeyChanged().AddUObject(this, &UAcInventoryWidget::HandleFilterChanged);
	for (UAcUiDropdown* Dropdown : {SortDropdown.Get(), FilterDropdown.Get()})
	{
		if (UWrapBoxSlot* DropdownSlot = Toolbar->AddChildToWrapBox(Dropdown))
		{
			DropdownSlot->SetVerticalAlignment(VAlign_Center);
		}
	}
	return Toolbar;
}

UWidget* UAcInventoryWidget::BuildGridColumn()
{
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("InventoryGridColumn"));
	// The paper doll on top, then the grid's search and order (the pack column runs the full height).
	if (UVerticalBoxSlot* DollSlot = Column->AddChildToVerticalBox(BuildDollBand()))
	{
		DollSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	}
	if (UVerticalBoxSlot* ToolbarSlot = Column->AddChildToVerticalBox(BuildToolbar()))
	{
		ToolbarSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	}
	// What the grid holds: the open pack's name (retail's "Contents of" caption).
	PackCaption = AcTextStyle::MakeText(WidgetTree, TEXT("InventoryPackCaption"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
	AcTextStyle::RegisterTextColor(PackCaption, AcTextStyle::EAcPaletteRole::TextMuted);
	PackCaption->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UVerticalBoxSlot* CaptionSlot = Column->AddChildToVerticalBox(PackCaption))
	{
		CaptionSlot->SetPadding(FMargin(2.0f, 0.0f, 0.0f, 4.0f));
	}
	ItemScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("InventoryItemScroll"));
	if (UVerticalBoxSlot* ScrollSlot = Column->AddChildToVerticalBox(ItemScroll))
	{
		ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	// It paints every slot, scrolled out of view or not, so a slot's painted place follows it (UAcInventoryItemGrid).
	ItemGrid = WidgetTree->ConstructWidget<UAcInventoryItemGrid>(UAcInventoryItemGrid::StaticClass(), TEXT("InventoryItemGrid"));
	ItemGrid->SetSlotPadding(FMargin(InvParts::GridSlotPadding));
	ItemGrid->SetMinDesiredSlotWidth(static_cast<float>(InvParts::DefaultIconSize));
	ItemGrid->SetMinDesiredSlotHeight(static_cast<float>(InvParts::DefaultIconSize));
	ItemScroll->AddChild(ItemGrid);
	if (UScrollBoxSlot* GridScrollSlot = Cast<UScrollBoxSlot>(ItemGrid->Slot))
	{
		GridScrollSlot->SetHorizontalAlignment(HAlign_Left);
	}
	// A search or filter that leaves nothing to show says so, in the grid's place.
	NoMatchState = WidgetTree->ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("InventoryNoMatch"));
	NoMatchState->SetState(EAcUiStateKind::Empty, LOCTEXT("NoMatchTitle", "No items match"),
		LOCTEXT("NoMatchDetail", "Try another search or filter."));
	NoMatchState->SetVisibility(ESlateVisibility::Collapsed);
	if (UVerticalBoxSlot* StateSlot = Column->AddChildToVerticalBox(NoMatchState))
	{
		StateSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	return Column;
}

UWidget* UAcInventoryWidget::BuildSelectionBar()
{
	// Shown only in selection mode (a Ctrl or Shift click, or the settings menu).
	SelectionBar = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("InventorySelectionBar"));
	SelectionBar->SetInnerSlotPadding(FVector2D(6.0f, 4.0f));
	SelectionBar->SetVisibility(ESlateVisibility::Collapsed);
	SelectionCount = AcTextStyle::MakeText(WidgetTree, TEXT("InventorySelectionCount"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	if (UWrapBoxSlot* CountSlot = SelectionBar->AddChildToWrapBox(SelectionCount))
	{
		CountSlot->SetVerticalAlignment(VAlign_Center);
	}
	auto AddButton = [&](const TCHAR* Name, const FName& Key, const FText& Label, EAcUiButtonRole Role)
	{
		UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Name));
		Button->SetRole(Role);
		Button->SetLabel(Label);
		FAcUiPayload Payload;
		Payload.Key = Key;
		Button->SetPayload(Payload);
		Button->OnPayloadClicked().AddUObject(this, &UAcInventoryWidget::HandleSelectionBarButton);
		if (UWrapBoxSlot* ButtonSlot = SelectionBar->AddChildToWrapBox(Button))
		{
			ButtonSlot->SetVerticalAlignment(VAlign_Center);
		}
		return Button;
	};
	SelectAllButton = AddButton(TEXT("InventorySelectAll"), InvParts::SelectAllKey,
		LOCTEXT("SelectAll", "Select all"), EAcUiButtonRole::Secondary);
	MoveSelectedButton = AddButton(TEXT("InventoryMoveSelected"), InvParts::MoveSelectedKey,
		LOCTEXT("MoveSelected", "Move here"), EAcUiButtonRole::Secondary);
	StoreSelectedButton = AddButton(TEXT("InventoryStoreSelected"), InvParts::StoreSelectedKey,
		LOCTEXT("StoreSelected", "Store in container"), EAcUiButtonRole::Secondary);
	StageSelectedButton = AddButton(TEXT("InventoryStageSelected"), InvParts::StageSelectedKey,
		LOCTEXT("StageSelected", "Add to sale"), EAcUiButtonRole::Secondary);
	SelectDoneButton = AddButton(TEXT("InventorySelectDone"), InvParts::SelectDoneKey,
		LOCTEXT("SelectDone", "Done"), EAcUiButtonRole::Ghost);
	return SelectionBar;
}

void UAcInventoryWidget::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FScrollBarStyle Bars = AcUiKitStyle::MakeScrollBarStyle(bHighContrast);
	for (UScrollBox* Scroll : {ItemScroll.Get(), PackScroll.Get()})
	{
		if (Scroll != nullptr)
		{
			Scroll->SetWidgetBarStyle(Bars);
		}
	}
	ApplyBurden();
	ApplyPackSelection();
	if (OriginalViewAppearance)
	{
		ApplyOriginalViewFonts();
	}
}

#undef LOCTEXT_NAMESPACE
