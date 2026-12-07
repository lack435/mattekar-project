// ADR 0046 P3-14: the Inventory's pack column, after retail's backpack column: burden on top
// (the load as a percentage over a three-segment meter), then the main pack, then a slot for each
// unlocked side-pack slot, filled or not.
//
// P3-20b (retail's cells, A1): each pack is a bare kit item slot, its 32 px art centred in a 36 cell
// with no plate or frame at rest; retail's fullness bar lies over the art's trailing edge, and only
// while the pack has item room and holds something; the open pack is ringed in the 2 px margin. An
// unlocked slot with no pack is an empty slot that takes a container's pack.

#include "AcInventoryWidget.h"
#include "AcCraftingDomain.h"
#include "AcInventoryDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryPackDragOperation.h"
#include "MattekarCursorSubsystem.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidgetParts.h"
#include "AcUiInventoryModel.h"
#include "AcVendorWidgetParts.h"
#include "AcTextStyle.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace InvParts = AcInventoryWidgetParts;

namespace AcInventoryPackColumn
{
	/** The segment colours, bottom first: to a full load, to twice it, to three times it. */
	const EAcUiTone SegmentTones[3] = {EAcUiTone::Positive, EAcUiTone::Warning, EAcUiTone::Negative};
	/** How strongly a segment's outline shows its colour, so the breakpoints read at any load. */
	constexpr float SegmentEdgeAlpha = 0.75f;
	/** The retail main-pack icon, when the player object has no icon of its own here. */
	constexpr int64 MainPackIconDid = 0x0600127E;
}

UWidget* UAcInventoryWidget::BuildPackColumn()
{
	using namespace AcInventoryPackColumn;
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("InventoryPackColumn"));
	// The burden block is one tooltip source: the label, the percentage and the meter.
	UBorder* Burden = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("InventoryBurden"));
	Burden->SetBrushColor(FLinearColor::Transparent);
	Burden->SetPadding(FMargin(0.0f));
	Burden->SetVisibility(ESlateVisibility::Visible);
	BurdenBlock = Burden;
	UVerticalBox* BurdenStack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("InventoryBurdenStack"));
	Burden->SetContent(BurdenStack);
	BurdenLabel = AcTextStyle::MakeText(WidgetTree, TEXT("InventoryBurdenLabel"), LOCTEXT("BurdenLabel", "Burden"),
		AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
	AcTextStyle::RegisterTextColor(BurdenLabel, AcTextStyle::EAcPaletteRole::TextMuted);
	BurdenPercent = AcTextStyle::MakeText(WidgetTree, TEXT("InventoryBurdenPercent"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	for (UTextBlock* Text : {BurdenLabel.Get(), BurdenPercent.Get()})
	{
		Text->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UVerticalBoxSlot* TextSlot = BurdenStack->AddChildToVerticalBox(Text))
		{
			TextSlot->SetHorizontalAlignment(HAlign_Center);
		}
	}
	UVerticalBox* Meter = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("InventoryBurdenMeter"));
	Meter->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UVerticalBoxSlot* MeterSlot = BurdenStack->AddChildToVerticalBox(Meter))
	{
		MeterSlot->SetHorizontalAlignment(HAlign_Center);
		MeterSlot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 6.0f));
	}
	BurdenTracks.Reset();
	BurdenFillSizes.Reset();
	BurdenFills.Reset();
	// Top down in the box: the segment to three times a full load first.
	for (int32 Segment = 2; Segment >= 0; --Segment)
	{
		USizeBox* SegmentSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			*FString::Printf(TEXT("InventoryBurdenSegment%d"), Segment));
		SegmentSize->SetWidthOverride(InvParts::BurdenMeterWidth);
		SegmentSize->SetHeightOverride(InvParts::BurdenSegmentHeight);
		if (UVerticalBoxSlot* SegmentSlot = Meter->AddChildToVerticalBox(SegmentSize))
		{
			SegmentSlot->SetPadding(FMargin(0.0f, Segment == 2 ? 0.0f : InvParts::BurdenSegmentGap, 0.0f, 0.0f));
		}
		UBorder* Track = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(),
			*FString::Printf(TEXT("InventoryBurdenTrack%d"), Segment));
		Track->SetPadding(FMargin(0.0f));
		SegmentSize->AddChild(Track);
		UOverlay* Layers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
		Track->SetContent(Layers);
		USizeBox* FillSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			*FString::Printf(TEXT("InventoryBurdenFillSize%d"), Segment));
		FillSize->SetHeightOverride(0.0f);
		if (UOverlaySlot* FillSlot = Layers->AddChildToOverlay(FillSize))
		{
			FillSlot->SetHorizontalAlignment(HAlign_Fill);
			FillSlot->SetVerticalAlignment(VAlign_Bottom);
		}
		UBorder* Fill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(),
			*FString::Printf(TEXT("InventoryBurdenFill%d"), Segment));
		FillSize->AddChild(Fill);
		// Stored bottom first, so index N is the segment from N to N+1 full loads.
		BurdenTracks.Insert(Track, 0);
		BurdenFillSizes.Insert(FillSize, 0);
		BurdenFills.Insert(Fill, 0);
	}
	if (UVerticalBoxSlot* BurdenSlot = Column->AddChildToVerticalBox(Burden))
	{
		BurdenSlot->SetHorizontalAlignment(HAlign_Fill);
	}
	const TWeakObjectPtr<UAcInventoryWidget> WeakThis(this);
	UAcTooltipWidget::ApplyRich(Burden, FAcUiRichTooltipProvider::CreateWeakLambda(this, [WeakThis]()
	{
		const UAcInventoryWidget* Self = WeakThis.Get();
		return Self != nullptr ? Self->BuildBurdenTooltip() : FAcUiRichTooltipContent();
	}));

	PackScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("InventoryPackScroll"));
	// Its thin kit bar shows when the packs do not all fit (retail's column scrolls too).
	PackScroll->SetScrollBarVisibility(ESlateVisibility::Visible);
	if (UVerticalBoxSlot* ScrollSlot = Column->AddChildToVerticalBox(PackScroll))
	{
		ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	PackList = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("InventoryPackList"));
	PackScroll->AddChild(PackList);
	return Column;
}

FAcUiRichTooltipContent UAcInventoryWidget::BuildBurdenTooltip() const
{
	FAcUiRichTooltipContent Content;
	if (BoundModel == nullptr)
	{
		return Content;
	}
	const InvParts::FBurden Burden = InvParts::DescribeBurden(BoundModel->GetCurrentBurden(), BoundModel->GetMaximumBurden());
	Content.AddTitle(FText::Format(LOCTEXT("BurdenTitle", "Burden {0}%"), FText::AsNumber(Burden.Percent)));
	Content.AddRow(LOCTEXT("BurdenCarrying", "Carrying"), FText::Format(LOCTEXT("BurdenOfCapacity", "{0} of {1}"),
		FText::AsNumber(BoundModel->GetCurrentBurden()), FText::AsNumber(BoundModel->GetMaximumBurden())));
	Content.AddSeparator();
	if (!Burden.bEncumbered)
	{
		Content.AddNote(LOCTEXT("BurdenFine", "You carry this much without penalty. Past 100% you run slower, and your jump, melee defense and missile defense drop."));
		return Content;
	}
	const int64 Over = FMath::Max<int64>(0, static_cast<int64>(BoundModel->GetCurrentBurden()) - BoundModel->GetMaximumBurden());
	Content.AddNote(FText::Format(LOCTEXT("BurdenOver", "You're {0} over your capacity: your jump, melee defense and missile defense are reduced by {1}%, and you run slower."),
		FText::AsNumber(Over), FText::AsNumber(Burden.PenaltyPercent)), EAcUiTone::Warning);
	if (Burden.bHeavilyEncumbered)
	{
		Content.AddNote(LOCTEXT("BurdenHeavy", "You can't jump, you run at your slowest, and you have no melee or missile defense."), EAcUiTone::Negative);
	}
	if (Burden.Load >= InvParts::BurdenMeterFullLoad)
	{
		Content.AddNote(LOCTEXT("BurdenFull", "You can't pick anything else up."), EAcUiTone::Negative);
	}
	return Content;
}

void UAcInventoryWidget::ApplyBurden()
{
	using namespace AcInventoryPackColumn;
	if (BurdenPercent == nullptr)
	{
		return;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const InvParts::FBurden Burden = BoundModel != nullptr
		? InvParts::DescribeBurden(BoundModel->GetCurrentBurden(), BoundModel->GetMaximumBurden()) : InvParts::FBurden();
	const bool bKnown = BoundModel != nullptr && BoundModel->GetMaximumBurden() > 0;
	BurdenPercent->SetText(bKnown ? FText::Format(LOCTEXT("BurdenPercent", "{0}%"), FText::AsNumber(Burden.Percent))
		: FText::GetEmpty());
	BurdenPercent->SetColorAndOpacity(FSlateColor(AcUiKitStyle::ToneColor(Burden.bHeavilyEncumbered
		? EAcUiTone::Negative : Burden.bEncumbered ? EAcUiTone::Warning : EAcUiTone::Normal, bHighContrast)));
	const FLinearColor Track = AcUiTheme::Get().Get(TEXT("control.trackFill"), bHighContrast);
	for (int32 Segment = 0; Segment < BurdenTracks.Num() && Segment < 3; ++Segment)
	{
		const FLinearColor Tone = AcUiKitStyle::ToneColor(SegmentTones[Segment], bHighContrast);
		// An empty segment is the plain track in its colour's outline, so the 100% and 200% marks
		// read at any load without an empty segment looking filled.
		FLinearColor Edge = Tone;
		Edge.A = SegmentEdgeAlpha;
		FSlateBrush TrackBrush;
		TrackBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
		TrackBrush.TintColor = FSlateColor(Track);
		TrackBrush.OutlineSettings.Color = FSlateColor(Edge);
		TrackBrush.OutlineSettings.Width = 1.0f;
		TrackBrush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		TrackBrush.OutlineSettings.CornerRadii = FVector4(1.0f, 1.0f, 1.0f, 1.0f);
		BurdenTracks[Segment]->SetBrush(TrackBrush);
		BurdenFills[Segment]->SetBrushColor(Tone);
		const double Fraction = FMath::Clamp(Burden.Load - Segment, 0.0, 1.0);
		BurdenFillSizes[Segment]->SetHeightOverride(static_cast<float>(Fraction * InvParts::BurdenSegmentHeight));
		BurdenFillSizes[Segment]->SetVisibility(bKnown && Fraction > 0.0
			? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

FAcUiItemArt UAcInventoryWidget::ResolvePackArt(const FAcUiInventoryItem& Pack) const
{
	if (OriginalViewAppearance)
	{
		return OriginalViewAppearance->ResolveItemArt(Pack, EAcOriginalViewItemArtUse::Slot);
	}
	return AcInventoryHelpers::ItemArt(Pack, [this](int64 Did, bool bRequired)
	{
		return ResolveItemIcon(Did, bRequired);
	}, Domain);
}

void UAcInventoryWidget::RebuildPacks()
{
	using namespace AcInventoryPackColumn;
	if (PackList == nullptr || BoundModel == nullptr)
	{
		return;
	}
	PackList->ClearChildren();
	const int64 MainPackIid = static_cast<int64>(BoundModel->GetPlayerIid());
	TArray<FAcUiInventoryItem> Packs;
	for (const FAcUiInventoryItem& Item : BoundModel->GetItems())
	{
		// A side pack sits in one of the main pack's container slots; nothing nested takes a slot.
		if (Item.bContainerSlot && !Item.bWielded && Item.ParentIid == MainPackIid)
		{
			Packs.Add(Item);
		}
	}
	// Retail lists side packs in the order they sit in the main pack's container slots.
	Packs.StableSort([](const FAcUiInventoryItem& A, const FAcUiInventoryItem& B) { return A.Ordinal < B.Ordinal; });
	// The main pack first: the player object has no pack icon of its own here, so it is made up.
	FAcUiInventoryItem MainPack;
	MainPack.Iid = MainPackIid;
	MainPack.ItemType = 0x200;
	MainPack.BaseIconDid = MainPackIconDid;
	MainPack.ItemCapacity = BoundModel->GetItemCapacity();
	PackItems.Reset();
	PackItems.Add(MainPack);
	PackItems.Append(Packs);

	auto AddToList = [this](UWidget* Widget)
	{
		if (UVerticalBoxSlot* EntrySlot = PackList->AddChildToVerticalBox(Widget))
		{
			EntrySlot->SetHorizontalAlignment(HAlign_Center);
			EntrySlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, InvParts::PackSlotGap));
		}
	};
	for (int32 Index = 0; Index < PackItems.Num(); ++Index)
	{
		const FAcUiInventoryItem& Pack = PackItems[Index];
		if (!PackSlots.IsValidIndex(Index))
		{
			UAcUiItemSlot* Created = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
				*FString::Printf(TEXT("InventoryPack%d"), Index));
			Created->SetTileSize(InvParts::PackSlotSize);
			Created->SetArtInset(InvParts::PackArtInset);
			Created->OnSlotClicked().AddUObject(this, &UAcInventoryWidget::HandlePackSlotClicked);
			Created->SetDropHandler(FAcUiItemSlotDropHandler::CreateUObject(this, &UAcInventoryWidget::HandlePackSlotDrop));
			// P3-23: a pack (the main pack too) drags to the salvage window, which stages its contents.
			Created->SetDragProvider(FAcUiItemSlotDragProvider::CreateUObject(this, &UAcInventoryWidget::HandlePackSlotDrag));
			PackSlots.Add(Created);
		}
		UAcUiItemSlot* PackSlot = PackSlots[Index];
		// A pooled slot carries no verdict from a drag over the pack it showed before.
		PackSlot->SetDropFeedback(EAcUiItemSlotDrop::None);
		int32 Used = 0;
		for (const FAcUiInventoryItem& Child : BoundModel->GetChildren(Pack.Iid))
		{
			Used += !Child.bContainerSlot && !Child.bWielded ? 1 : 0;
		}
		const bool bMain = Index == 0;
		const bool bStorageTarget = bMain || Pack.ItemCapacity > 0 || Pack.ContainerCapacity > 0;
		FAcUiPayload Payload;
		Payload.Id = Pack.Iid;
		Payload.Aux = bStorageTarget ? 1 : 0;
		PackSlot->SetPayload(Payload);
		PackSlot->SetArt(ResolvePackArt(Pack));
		// Retail's fullness bar (UpdateCapacityDisplay): none for a pack with no item room (a focus)
		// or one that holds nothing; full is the negative tone.
		const int32 Capacity = Pack.ItemCapacity;
		PackSlot->SetFullness(Capacity > 0 && Used > 0 ? static_cast<float>(Used) / static_cast<float>(Capacity) : -1.0f,
			Used >= Capacity ? EAcUiTone::Negative : EAcUiTone::Positive);
		const FText Name = bMain ? LOCTEXT("MainPack", "Main pack")
			: Pack.Name.IsEmpty() ? LOCTEXT("UnnamedPack", "Pack") : FText::FromString(Pack.Name);
		UAcTooltipWidget::Apply(PackSlot, bStorageTarget
			? FText::Format(LOCTEXT("PackTooltip", "{0}\n{1} of {2} items"), Name, FText::AsNumber(Used), FText::AsNumber(Capacity))
			: FText::Format(LOCTEXT("PackFocus", "{0}\nA spellcasting focus: it holds no items"), Name));
		AddToList(PackSlot);
		if (bMain)
		{
			// The main pack stands apart from the side packs, as in retail.
			if (UVerticalBoxSlot* MainSlot = Cast<UVerticalBoxSlot>(PackSlot->Slot))
			{
				MainSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, InvParts::PackSlotGap * 3.0f));
			}
		}
	}
	ActivePackCount = PackItems.Num();

	// An empty slot for each unlocked slot with no pack in it: room for another, and a place to drop one.
	const int32 EmptySlots = FMath::Max(0, BoundModel->GetContainerCapacity() - Packs.Num());
	for (int32 Index = 0; Index < EmptySlots; ++Index)
	{
		if (!EmptyPackSlots.IsValidIndex(Index))
		{
			UAcUiItemSlot* Created = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
				*FString::Printf(TEXT("InventoryPackSlotEmpty%d"), Index));
			Created->SetTileSize(InvParts::PackSlotSize);
			Created->SetArtInset(InvParts::PackArtInset);
			Created->ClearArt();
			Created->SetDropHandler(FAcUiItemSlotDropHandler::CreateUObject(this, &UAcInventoryWidget::HandleEmptyPackSlotDrop));
			UAcTooltipWidget::Apply(Created, LOCTEXT("EmptyPackSlot", "Empty pack slot"));
			EmptyPackSlots.Add(Created);
		}
		EmptyPackSlots[Index]->SetDropFeedback(EAcUiItemSlotDrop::None);
		AddToList(EmptyPackSlots[Index]);
	}
	ActiveEmptySlotCount = EmptySlots;
	// Every pack shown as one: no pack to choose, so the column keeps only burden.
	PackScroll->SetVisibility(Domain != nullptr && Domain->IsOneBag()
		? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	ApplyPackSelection();
	ApplySellStagedMarks();
}

void UAcInventoryWidget::ApplyPackSelection()
{
	// The open pack is ringed (it is never shown as a selected item: the ring says it is open).
	const bool bShowsPack = CurrentView == EAcInventoryView::PhysicalBags;
	for (int32 Index = 0; Index < ActivePackCount && Index < PackSlots.Num(); ++Index)
	{
		if (UAcUiItemSlot* PackSlot = PackSlots[Index])
		{
			PackSlot->SetOpen(bShowsPack && PackSlot->GetPayload().Id == SelectedContainerIid);
		}
	}
	if (PackCaption != nullptr)
	{
		FText Caption = LOCTEXT("AllPacks", "All packs");
		if (CurrentView == EAcInventoryView::PhysicalBags && BoundModel != nullptr)
		{
			FAcUiInventoryItem Pack;
			Caption = SelectedContainerIid == 0 || SelectedContainerIid == static_cast<int64>(BoundModel->GetPlayerIid())
				? LOCTEXT("MainPack", "Main pack")
				: BoundModel->FindItem(SelectedContainerIid, Pack) && !Pack.Name.IsEmpty()
					? FText::FromString(Pack.Name) : LOCTEXT("UnnamedPack", "Pack");
		}
		PackCaption->SetText(Caption);
		PackCaption->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
}

void UAcInventoryWidget::HandlePackSlotClicked(UAcUiItemSlot& PackSlot, const FAcUiPayload& Payload)
{
	(void)PackSlot;
	// A pack that holds nothing (a focus) is not a pack to open.
	if (Payload.Aux != 0)
	{
		SelectContainer(Payload.Id);
	}
}

UDragDropOperation* UAcInventoryWidget::HandlePackSlotDrag(UAcUiItemSlot& PackSlot, const FPointerEvent& Event)
{
	(void)Event;
	return BeginPackDrag(PackSlot.GetPayload().Id);
}

UDragDropOperation* UAcInventoryWidget::BeginPackDrag(int64 PackIid)
{
	const FAcUiInventoryItem* Pack = PackItems.FindByPredicate([PackIid](const FAcUiInventoryItem& Item) { return Item.Iid == PackIid; });
	if (PackIid <= 0 || Pack == nullptr)
	{
		return nullptr;
	}
	UAcInventoryPackDragOperation* Operation = NewObject<UAcInventoryPackDragOperation>(this);
	Operation->PackIid = PackIid;
	const bool bSidePack = BoundModel != nullptr && PackIid != static_cast<int64>(BoundModel->GetPlayerIid());
	if (bSidePack)
	{
		// #3484: a side pack is the owned item dragged, so a drop on the world drops or gives it.
		Operation->PrimaryIid = PackIid;
		Operation->SourceIids = {PackIid};
	}
	const UWorld* World = GetWorld();
	UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	if (UMattekarCursorSubsystem* CursorSystem = GameInstance != nullptr ? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
	{
		Operation->BeginCursorLease(*CursorSystem, TEXT("inventory_pack_drag"));
	}
	// Retail's picture: the pack's art at its cell's size, mostly up-left of the pointer.
	const AcInventoryHelpers::FDragPicture Picture = AcInventoryHelpers::MakeDragPicture(*Operation, MakeArrayView(Pack, 1), 1,
		[this](int64 Did, bool bRequired) { return ResolveItemIcon(Did, bRequired); },
		InvParts::PackSlotSize);
	AcInventoryHelpers::AttachDragPicture(*Operation, Picture);
	if (Domain && Picture.Root)
	{
		Domain->PrewarmDropVerdictArt();
	}
	if (bSidePack)
	{
		TrackWorldDrag(Operation);
	}
	return Operation;
}

TArray<int64> UAcInventoryPackDragOperation::ItemsForSaleOrTrade(const UAcUiInventoryModel& Model) const
{
	if (!IsSidePack())
	{
		return {};
	}
	TArray<int64> Items;
	// GetChildren is in ordinal order; a side pack holds no pack.
	for (const FAcUiInventoryItem& Child : Model.GetChildren(PackIid))
	{
		if (!Child.bWielded && !Child.bContainerSlot)
		{
			Items.Add(Child.Iid);
		}
	}
	if (Items.IsEmpty())
	{
		Items.Add(PackIid);
	}
	return Items;
}

void UAcInventoryWidget::RefreshSalvageDimming()
{
	const UAcCraftingDomain* Salvage = Domain != nullptr ? Domain->GetSalvageSource() : nullptr;
	SalvageDimRule = Salvage != nullptr ? Salvage->MakeInventoryDimRule() : TFunction<bool(const FAcUiInventoryItem&)>();
	ApplyItemDimming();
}

void UAcInventoryWidget::HandleVendorChanged()
{
	ApplyItemDimming();
	ApplySellStagedMarks();
}

void UAcInventoryWidget::ApplySellStagedMarks()
{
	const auto IsStaged = [this](int64 Iid)
	{
		return BoundModel != nullptr && BoundModel->IsStagedForSale(Iid);
	};
	// Retail's art only once something is staged (no icon load for a player who never sells); while it loads,
	// the kit's own mark, and a late load repaints through RefreshItemIcons.
	UTexture2D* Art = nullptr;
	bool bResolved = false;
	const auto Apply = [&](UAcUiItemSlot* Tile, int64 Iid)
	{
		if (Tile == nullptr)
		{
			return;
		}
		const bool bStaged = !Tile->IsEmpty() && IsStaged(Iid);
		if (bStaged && !bResolved)
		{
			Art = Domain && !OriginalViewAppearance ? Domain->ResolveSellStateArt() : nullptr;
			bResolved = true;
		}
		Tile->SetStagedMark(bStaged, Art);
	};
	for (const TArray<TObjectPtr<UAcInventoryItemWidget>>* Shown : {&ItemWidgets, &DollWidgets})
	{
		for (UAcInventoryItemWidget* Widget : *Shown)
		{
			if (Widget != nullptr)
			{
				Apply(Widget->GetTile(), Widget->GetItemIid());
			}
		}
	}
	for (int32 Index = 0; Index < PackSlots.Num(); ++Index)
	{
		Apply(PackSlots[Index], Index < ActivePackCount && PackItems.IsValidIndex(Index) ? PackItems[Index].Iid : 0);
	}
}

bool UAcInventoryWidget::IsRefusedByVendor(const FAcUiInventoryItem& Item) const
{
	if (BoundModel == nullptr || !BoundModel->GetVendor().bComplete)
	{
		return false;
	}
	FAcUiVendorItem Offer;
	return BoundModel->FindVendorItem(Item.Iid, true, Offer) && AcVendorWidgetParts::IsRefused(Offer);
}

bool UAcInventoryWidget::IsItemDimmed(const FAcUiInventoryItem& Item) const
{
	return (SalvageDimRule && SalvageDimRule(Item)) || IsRefusedByVendor(Item);
}

void UAcInventoryWidget::ApplyItemDimming()
{
	// A slot whose dim changes repaints itself (the kit slot invalidates), so the body's cache shows it (#2507).
	for (UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		FAcUiInventoryItem Item;
		if (Widget != nullptr)
		{
			Widget->SetDimmed(BoundModel != nullptr && BoundModel->FindItem(Widget->GetItemIid(), Item) &&
				IsItemDimmed(Item));
		}
	}
}

#undef LOCTEXT_NAMESPACE
