// The Vendor window's rows (ADR 0046 P3-19): the goods' kit list rows and the trade list's plain rows,
// pooled by slot and rebound when what they show changes, and the money they show.

#include "AcVendorWidget.h"

#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidget.h"
#include "AcTooltipWidget.h"
#include "AcTextStyle.h"
#include "AcVendorWidgetParts.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCurrency.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextField.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"

#define LOCTEXT_NAMESPACE "MattekarVendor"

using AcInventoryHelpers::MakeInventoryText;

/** The gap under each row of a list or the trade list. */
static constexpr float GAcVendorRowGap = 2.0f;
/** Room above a group's first line kept in view for its label, when the label has no measure yet. */
static constexpr float GAcVendorLabelReveal = 28.0f;
/** The remove glyph: the multiplication sign, as the frame's close (every shipped face has it). */
static constexpr TCHAR GAcVendorRemoveGlyph = static_cast<TCHAR>(0x00D7);

FAcUiItemArt UAcVendorWidget::ResolveArt(const FAcUiVendorItem& Item, TObjectPtr<UMaterialInstanceDynamic>& Rim)
{
	const FAcUiInventoryItem ArtItem = AcVendorWidgetParts::ArtItem(Item);
	FAcUiItemArt Art = AcInventoryHelpers::ItemArt(ArtItem,
		[this](int64 Did, bool bRequired) -> UTexture2D*
		{
			return Domain != nullptr ? Domain->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
		}, Domain);
	AcInventoryHelpers::ApplyEffectRim(Art, *this, Rim);
	return Art;
}

int64 UAcVendorWidget::CurrencyIconDid(int64 Wcid)
{
	if (BoundModel == nullptr || Wcid <= 0)
	{
		return 0;
	}
	// The player's coins, else the vendor's own; remembered, so spending the last of a currency
	// keeps its icon for the rest of the session.
	int64 Did = AcVendorWidgetParts::FindCurrencyIconDid(*BoundModel, Wcid);
	if (Did > 0)
	{
		CurrencyIconDids.Add(Wcid, Did);
	}
	else if (const int64* Seen = CurrencyIconDids.Find(Wcid))
	{
		Did = *Seen;
	}
	return Did;
}

UTexture2D* UAcVendorWidget::ResolveCurrencyIcon(int64 Wcid)
{
	const int64 Did = CurrencyIconDid(Wcid);
	return Domain != nullptr && Did > 0 && Did <= 0xFFFFFFFFll
		? Domain->ResolveItemIcon(static_cast<uint32>(Did), false) : nullptr;
}

void UAcVendorWidget::ApplyCurrency(UAcUiCurrency& Currency, int64 Amount, bool bPyreals, const FAcUiVendor& Vendor,
	bool bUnitLabel)
{
	const bool bVendorPyreals = bPyreals || !Vendor.bAlternateCurrency;
	Currency.SetAmount(Amount);
	Currency.SetIcon(ResolveCurrencyIcon(bVendorPyreals ? AcInventoryHelpers::PyrealWcid : Vendor.CurrencyWcid));
	Currency.SetUnitLabel(bUnitLabel ? AcInventoryHelpers::VendorCurrencyUnit(Vendor, bPyreals, Amount) : FText::GetEmpty());
	Currency.SetCurrencyName(AcVendorWidgetParts::CurrencyName(Vendor, bPyreals));
}

UAcUiListRow* UAcVendorWidget::AcquireListRow(int32 SlotIndex)
{
	while (StockRows.Num() <= SlotIndex)
	{
		// Named by slot; the payload says which item the row shows now.
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("VendorStockRow%d"), StockRows.Num())));
		Row->SetColumns(AcVendorWidgetParts::ListColumns());
		Row->OnPayloadClicked().AddUObject(this, &UAcVendorWidget::HandleRowClicked);
		Row->OnPayloadDoubleClicked().AddUObject(this, &UAcVendorWidget::HandleRowDoubleClicked);
		Row->OnPayloadRightPressed().AddUObject(this, &UAcVendorWidget::HandleRowRightPressed);
		Row->OnPayloadHovered().AddUObject(this, &UAcVendorWidget::HandleRowHovered);
		Row->OnPayloadUnhovered().AddUObject(this, &UAcVendorWidget::HandleRowUnhovered);
		// #2321: the item tooltip, built as it shows from what the row shows now (its payload), so an
		// appraisal that lands while it is up appears.
		UAcTooltipWidget::ApplyRich(Row, FAcUiRichTooltipProvider::CreateWeakLambda(this,
			[this, WeakRow = TWeakObjectPtr<UAcUiListRow>(Row)]()
			{
				return WeakRow.IsValid() ? BuildRowTooltip(WeakRow->GetPayload().Id) : FAcUiRichTooltipContent();
			}));
		if (UScrollBoxSlot* RowSlot = Cast<UScrollBoxSlot>(StockList->AddChild(Row)))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcVendorRowGap));
		}
		StockRows.Add(Row);
	}
	return StockRows[SlotIndex];
}

void UAcVendorWidget::ApplyListRows(const FAcUiVendor& Vendor, const TArray<FAcUiVendorItem>& Items)
{
	using namespace AcVendorWidgetParts;
	// What the vendor asks, in its currency.
	UTexture2D* PriceIcon = ResolveCurrencyIcon(!Vendor.bAlternateCurrency ? AcInventoryHelpers::PyrealWcid : Vendor.CurrencyWcid);
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		const FAcUiVendorItem& Item = Items[Index];
		UAcUiListRow* Row = AcquireListRow(Index);
		StockRims.SetNum(FMath::Max(StockRims.Num(), Index + 1));
		Row->SetCellItem(ListItem, ResolveArt(Item, StockRims[Index]), Item.bFavorite, Item.bProtected);
		if (UAcUiItemSlot* ItemSlot = Row->GetCellItemSlot(ListItem))
		{
			ItemSlot->SetCount(SlotCount(Item));
			ItemSlot->SetLootTier(Domain ? Domain->GetLootTier(Item.Iid, Item.UiEffects, false) : EAcUiLootTier::None);
		}
		Row->SetCellText(ListName, ItemName(Item.Name));
		Row->SetCellCurrency(ListPrice, Item.UnitPrice, PriceIcon);
		Row->SetActionCursor(true);
		FAcUiPayload Payload;
		Payload.Key = StockKey;
		Payload.Id = Item.Iid;
		Row->SetPayload(Payload);
		// A pooled row rebound under the pointer: the appraisal follows what it shows now.
		if (Row->IsHovered() && HoveredIid != Item.Iid)
		{
			HandleRowUnhovered(*Row, Payload);
			HandleRowHovered(*Row, Payload);
		}
		Row->SetSelected(SelectedIid == Item.Iid);
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	for (int32 Index = Items.Num(); Index < StockRows.Num(); ++Index)
	{
		StockRows[Index]->SetSelected(false);
		StockRows[Index]->SetVisibility(ESlateVisibility::Collapsed);
	}
}

TArray<FAcUiVendorItem> UAcVendorWidget::FilterByCategory(const FAcUiVendor& Vendor, const TArray<FAcUiVendorItem>& ForSale)
{
	using namespace AcVendorWidgetParts;
	const TArray<FAcUiDropdownOption> Options = PresentCategories(ForSale);
	const bool bOffered = Options.ContainsByPredicate([this](const FAcUiDropdownOption& Option)
	{
		return Option.Key == ChosenCategory;
	});
	// A list still loading may not hold the choice yet; a complete one without it goes back to All.
	if (!bOffered && Vendor.bComplete)
	{
		ChosenCategory = AllCategoryKey;
	}
	if (CategoryDropdown)
	{
		CategoryDropdown->SetOptions(Options);
		CategoryDropdown->SetSelectedKey(bOffered ? ChosenCategory : AllCategoryKey);
		// Only while there are goods to filter; its room stays so the heading never moves.
		CategoryDropdown->SetVisibility(ForSale.IsEmpty() ? ESlateVisibility::Hidden : ESlateVisibility::Visible);
	}
	if (!bOffered)
	{
		return ForSale;
	}
	return ForSale.FilterByPredicate([this](const FAcUiVendorItem& Item) { return IsInCategory(Item, ChosenCategory); });
}

void UAcVendorWidget::HandleCategoryChanged(UAcUiDropdown& Dropdown, FName Key)
{
	(void)Dropdown;
	ChosenCategory = Key;
	ApplyVendor();
}

FAcUiRichTooltipContent UAcVendorWidget::BuildRowTooltip(int64 Iid)
{
	using namespace AcVendorWidgetParts;
	FAcUiVendorItem Item;
	if (!BoundModel || !BoundModel->FindVendorGoods(Iid, Item))
	{
		return FAcUiRichTooltipContent();
	}
	const FAcUiVendor Vendor = BoundModel->GetVendor();
	UTexture2D* PriceIcon = ResolveCurrencyIcon(!Vendor.bAlternateCurrency ? AcInventoryHelpers::PyrealWcid : Vendor.CurrencyWcid);
	const FAcUiRichTooltipContent Trade = TradeLines(Item, false, Vendor, PriceIcon);
	// The Inventory's item tooltip (its builder reads the appraisal), with the row's trade lines.
	if (const UAcInventoryWidget* Inventory = Domain != nullptr ? Domain->GetInventoryWidget() : nullptr)
	{
		FAcUiRichTooltipContent Content = Inventory->BuildVendorItemTooltip(Item, Trade, UAcTooltipWidget::IsFullDetailHeld());
		if (!Content.IsEmpty())
		{
			return Content;
		}
	}
	FAcUiRichTooltipContent Content;
	Content.AddTitle(ItemName(Item.Name));
	Content.Lines.Append(Trade.Lines);
	return Content;
}

void UAcVendorWidget::HandleRowHovered(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	// #2321: the item the player reads goes first in the background appraisal (the vendor's goods too).
	if (Domain != nullptr && Payload.Id > 0)
	{
		HoveredIid = Payload.Id;
		Domain->NoteItemHovered(HoveredIid, true);
	}
}

void UAcVendorWidget::HandleRowUnhovered(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	(void)Payload;
	if (Domain != nullptr && HoveredIid != 0)
	{
		Domain->NoteItemHovered(HoveredIid, false);
	}
	HoveredIid = 0;
}

FAcVendorStagedRow& UAcVendorWidget::AcquireStagedRow(int32 SlotIndex)
{
	UWidgetTree& Tree = *WidgetTree;
	while (StagedRows.Num() <= SlotIndex)
	{
		const int32 LineIndex = StagedRows.Num();
		const auto Name = [LineIndex](const TCHAR* Part) { return FName(*FString::Printf(TEXT("VendorStaged%s%d"), Part, LineIndex)); };
		FAcVendorStagedRow Line;
		Line.Heading = MakeInventoryText(&Tree, Name(TEXT("Heading")), FText::GetEmpty(), 0, AcTextStyle::TextMuted());
		Line.Row = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), Name(TEXT("Row")));
		Line.ItemBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), Name(TEXT("ItemCell")));
		Line.ItemBox->SetHeightOverride(static_cast<float>(AcUiKitMetrics::ListItemTileSize));
		Line.Item = Tree.ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), Name(TEXT("Item")));
		Line.Item->SetTileSize(AcUiKitMetrics::ListItemTileSize);
		// It shows; the row's controls take the presses.
		Line.Item->SetVisibility(ESlateVisibility::HitTestInvisible);
		Line.ItemBox->AddChild(Line.Item);
		Line.Name = MakeInventoryText(&Tree, Name(TEXT("Name")), FText::GetEmpty(), 0, AcTextStyle::Text());
		Line.QuantityBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), Name(TEXT("QuantityCell")));
		UOverlay* QuantityArea = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), Name(TEXT("QuantityArea")));
		Line.QuantityBox->AddChild(QuantityArea);
		Line.Stepper = Tree.ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(), Name(TEXT("Qty")));
		Line.Stepper->SetValueName(LOCTEXT("QuantityName", "quantity"));
		Line.Stepper->OnStepperValueChanged().AddUObject(this, &UAcVendorWidget::HandleQuantityChanged);
		if (UOverlaySlot* StepperSlot = QuantityArea->AddChildToOverlay(Line.Stepper))
		{
			StepperSlot->SetHorizontalAlignment(HAlign_Right);
			StepperSlot->SetVerticalAlignment(VAlign_Center);
		}
		Line.Quantity = MakeInventoryText(&Tree, Name(TEXT("Count")), FText::GetEmpty(), 0, AcTextStyle::TextMuted());
		Line.Quantity->SetJustification(ETextJustify::Right);
		if (UOverlaySlot* CountSlot = QuantityArea->AddChildToOverlay(Line.Quantity))
		{
			CountSlot->SetHorizontalAlignment(HAlign_Right);
			CountSlot->SetVerticalAlignment(VAlign_Center);
		}
		Line.PriceBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), Name(TEXT("PriceCell")));
		Line.Price = Tree.ConstructWidget<UAcUiCurrency>(UAcUiCurrency::StaticClass(), Name(TEXT("Price")));
		if (USizeBoxSlot* PriceSlot = Cast<USizeBoxSlot>(Line.PriceBox->AddChild(Line.Price)))
		{
			PriceSlot->SetHorizontalAlignment(HAlign_Right);
			PriceSlot->SetVerticalAlignment(VAlign_Center);
		}
		Line.RemoveBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), Name(TEXT("RemoveCell")));
		Line.Remove = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name(TEXT("Remove")));
		Line.Remove->SetRole(EAcUiButtonRole::Icon);
		Line.Remove->SetLabel(FText::FromString(FString::Chr(GAcVendorRemoveGlyph)));
		Line.Remove->OnPayloadClicked().AddUObject(this, &UAcVendorWidget::HandleRemoveClicked);
		if (USizeBoxSlot* RemoveSlot = Cast<USizeBoxSlot>(Line.RemoveBox->AddChild(Line.Remove)))
		{
			RemoveSlot->SetHorizontalAlignment(HAlign_Center);
			RemoveSlot->SetVerticalAlignment(VAlign_Center);
		}
		// In the list for good, and collapsed while unused. A row taken off and put back while something still holds its
		// Slate widget (the gamepad's mark, a press on its way) shows its old numbers from then on.
		for (UWidget* Part : {static_cast<UWidget*>(Line.Heading), static_cast<UWidget*>(Line.Row)})
		{
			Part->SetVisibility(ESlateVisibility::Collapsed);
			if (UVerticalBoxSlot* AddedSlot = TradeList->AddChildToVerticalBox(Part))
			{
				AddedSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcVendorRowGap));
			}
		}
		StagedRows.Add(MoveTemp(Line));
		ShowLineButtons(!bLineButtonsHidden);
	}
	return StagedRows[SlotIndex];
}

void UAcVendorWidget::ApplyStagedRows(const FAcUiVendor& Vendor, const TArray<FAcUiVendorStageEntry>& Stage)
{
	using namespace AcVendorWidgetParts;
	// The sell list first (a commit sells before it buys), then the buy list.
	TArray<const FAcUiVendorStageEntry*> Ordered;
	for (const bool bSellPass : {true, false})
	{
		for (const FAcUiVendorStageEntry& Entry : Stage)
		{
			if (Entry.bSell == bSellPass)
			{
				Ordered.Add(&Entry);
			}
		}
	}
	const int32 Sales = Stage.FilterByPredicate([](const FAcUiVendorStageEntry& Entry) { return Entry.bSell; }).Num();
	const TArray<FAcUiVendorItem> Items = BoundModel->GetVendorItems();
	const TArray<FAcUiListColumn> Columns = TradeColumns();
	for (int32 Index = 0; Index < Ordered.Num(); ++Index)
	{
		const FAcUiVendorStageEntry& Entry = *Ordered[Index];
		FAcVendorStagedRow& Line = AcquireStagedRow(Index);
		Line.Iid = Entry.Iid;
		Line.bSell = Entry.bSell;
		const FAcUiVendorItem* Item = Items.FindByPredicate([&Entry](const FAcUiVendorItem& Candidate)
		{
			const bool bPlayers = (Candidate.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0;
			return Candidate.Iid == Entry.Iid && bPlayers == Entry.bSell;
		});
		if (Item != nullptr)
		{
			Line.Item->SetArt(ResolveArt(*Item, Line.Rim));
			Line.Item->SetLootTier(Domain ? Domain->GetLootTier(Item->Iid, Item->UiEffects, false) : EAcUiLootTier::None);
		}
		else
		{
			Line.Item->ClearArt();
		}
		Line.Item->SetMarks(Entry.bFavorite, Entry.bProtected);
		const FText Name = ItemName(Entry.Name);
		Line.Name->SetText(Name);
		MarkEliding(*Line.Name);
		if (Entry.bSell)
		{
			// A sale is the whole stack: its quantity is fixed.
			Line.Stepper->SetVisibility(ESlateVisibility::Collapsed);
			Line.Quantity->SetText(FText::AsNumber(Entry.Quantity));
			Line.Quantity->SetVisibility(ESlateVisibility::HitTestInvisible);
		}
		else
		{
			Line.Quantity->SetVisibility(ESlateVisibility::Collapsed);
			Line.Stepper->SetVisibility(ESlateVisibility::Visible);
			Line.Stepper->SetRange(1, static_cast<int32>(FMath::Clamp<int64>(
				FMath::Min(Entry.MaximumQuantity, AcVendorMaxLineQuantity), 1, AcVendorMaxLineQuantity)));
			// Never under the player's typing: the field commits what they typed itself.
			const UAcUiTextField* Field = Line.Stepper->GetField();
			if (Field == nullptr || !Field->HasKeyboardFocus())
			{
				Line.Stepper->SetValue(static_cast<int32>(Entry.Quantity));
			}
		}
		// A line's price is in its list's currency, which the list's total names.
		ApplyCurrency(*Line.Price, Entry.TotalPrice, Entry.bSell, Vendor, false);
		FAcUiPayload Payload;
		Payload.Id = Entry.Iid;
		Payload.Aux = Entry.bSell ? 1 : 0;
		Line.Remove->SetPayload(Payload);
		Line.Remove->SetAccessibleLabel(FText::Format(Entry.bSell
			? LOCTEXT("RemoveSale", "Remove {0} from the sell list")
			: LOCTEXT("RemovePurchase", "Remove {0} from the buy list"), Name));
		UAcUiListRow::ArrangePlainRow(*Line.Row, Columns,
			{Line.ItemBox.Get(), Line.Name.Get(), Line.QuantityBox.Get(), Line.PriceBox.Get(), Line.RemoveBox.Get()});
	}
	// A line just staged (by a double-click, a drop, the Inventory) scrolls into view: the first new one.
	TSet<TPair<int64, bool>> Lines;
	int32 NewLine = INDEX_NONE;
	for (int32 Index = 0; Index < Ordered.Num(); ++Index)
	{
		const TPair<int64, bool> Key(Ordered[Index]->Iid, Ordered[Index]->bSell);
		Lines.Add(Key);
		if (NewLine == INDEX_NONE && !ShownLines.Contains(Key))
		{
			NewLine = Index;
		}
	}
	ShownLines = MoveTemp(Lines);
	const int32 Buys = Ordered.Num() - Sales;
	if (Sales != ArrangedSales || Buys != ArrangedBuys)
	{
		ArrangedSales = Sales;
		ArrangedBuys = Buys;
		for (int32 Index = 0; Index < StagedRows.Num(); ++Index)
		{
			const FAcVendorStagedRow& Line = StagedRows[Index];
			const bool bShown = Index < Ordered.Num();
			// The first of each group stands under the group's label.
			const bool bHeads = bShown && (Index == 0 || Index == Sales);
			Line.Row->SetVisibility(bShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
			Line.Heading->SetVisibility(bHeads ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
			if (bHeads)
			{
				Line.Heading->SetText(Index < Sales ? LOCTEXT("Selling", "Selling") : LOCTEXT("Buying", "Buying"));
				CastChecked<UVerticalBoxSlot>(Line.Heading->Slot)->SetPadding(
					FMargin(0.0f, Index > 0 ? AcUiKitMetrics::ListRowPaddingX : 0.0f, 0.0f, GAcVendorRowGap));
			}
		}
	}
	if (NewLine != INDEX_NONE && TradeScroll)
	{
		// A group's first line brings its label ("Selling", "Buying") into view with it.
		const UTextBlock* Label = NewLine == 0 || NewLine == Sales ? StagedRows[NewLine].Heading.Get() : nullptr;
		// The label may not be measured yet (added this frame): a line of body text's room is enough.
		const float LabelRoom = Label ? FMath::Max(static_cast<float>(Label->GetDesiredSize().Y), GAcVendorLabelReveal) : 0.0f;
		TradeScroll->ScrollWidgetIntoView(StagedRows[NewLine].Row.Get(), false, EDescendantScrollDestination::IntoView,
			LabelRoom);
	}
}

void UAcVendorWidget::ShowLineButtons(bool bShow)
{
	bLineButtonsHidden = !bShow;
	// Hidden, not collapsed: the amount and the price keep their places.
	const ESlateVisibility Wanted = bShow ? ESlateVisibility::Visible : ESlateVisibility::Hidden;
	for (const FAcVendorStagedRow& Line : StagedRows)
	{
		for (UWidget* Button : {static_cast<UWidget*>(Line.Stepper->GetDecreaseButton()),
			static_cast<UWidget*>(Line.Stepper->GetIncreaseButton()), static_cast<UWidget*>(Line.Remove)})
		{
			if (Button && Button->GetVisibility() != Wanted)
			{
				Button->SetVisibility(Wanted);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
