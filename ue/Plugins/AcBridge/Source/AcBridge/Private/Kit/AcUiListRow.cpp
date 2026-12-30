#include "Kit/AcUiListRow.h"

#include "AcAudioDomain.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "Kit/AcUiCurrency.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinScrollBar.h"
#include "Kit/AcUiTextWrap.h"
#include "Kit/SAcUiListRowButton.h"
#include "MattekarCursorSubsystem.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/DragDropOperation.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/ButtonSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Slate/SObjectWidget.h"
#include "Slate/UMGDragDropOp.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** A row that acts asks for the action cursor at the item slot's priority (ADR 0023). */
static constexpr int32 AcUiListRowCursorPriority = 500;

namespace
{
	/** ACUI thin lines use whole screen pixels. Keep the row layout at its usual height. */
	class SAcUiHeaderRule final : public SImage
	{
	public:
		int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
			FSlateWindowElementList& Elements, int32 LayerId, const FWidgetStyle& Style, bool bParentEnabled) const override
		{
			const float Pixels = Geometry.GetAbsoluteSize().Y;
			if (AcUiTheme::GetStyle() == EAcUiStyle::Acui && Pixels > 0.0f)
			{
				// Otherwise the two edges can snap to the same pixel below 1:1.
				FVector2f Size = Geometry.GetLocalSize();
				Size.Y *= FMath::Max(1, FMath::RoundToInt(Pixels)) / Pixels;
				return SImage::OnPaint(Args, Geometry.MakeChild(Size, FSlateLayoutTransform()), CullingRect,
					Elements, LayerId, Style, bParentEnabled);
			}
			return SImage::OnPaint(Args, Geometry, CullingRect, Elements, LayerId, Style, bParentEnabled);
		}
	};
}

/**
 * #8689: true when the skin in effect has every state of the row family (ready, hover, held, selected). The row's
 * Slate button then paints them through AcUiSkin::Draw at the skin's density instead of SButton's style plates.
 */
static bool AcUiHasSkinRowPlates()
{
	static const FName Family(TEXT("row"));
	return AcUiSkin::Find(Family, FName(TEXT("ready")))
		&& AcUiSkin::Find(Family, FName(TEXT("hover")))
		&& AcUiSkin::Find(Family, FName(TEXT("held")))
		&& AcUiSkin::Find(Family, FName(TEXT("selected")));
}

static ETextJustify::Type AcUiListRowJustify(EHorizontalAlignment Align)
{
	switch (Align)
	{
	case HAlign_Center: return ETextJustify::Center;
	case HAlign_Right: return ETextJustify::Right;
	default: return ETextJustify::Left;
	}
}

UAcUiListRow::UAcUiListRow(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Kit controls never take the keyboard: in-world it stays with the game (ADR 0046 section 6).
	InitIsFocusable(false);
}

void UAcUiListRow::SetColumns(const TArray<FAcUiListColumn>& InColumns)
{
	Columns = InColumns;
	SyncCellState();
	if (MyButton.IsValid())
	{
		BuildCells();
	}
	ApplyTheme();
}

void UAcUiListRow::SetShellFocusable(bool bInShellFocusable)
{
	if (ensure(!MyButton.IsValid()))
	{
		InitIsFocusable(bInShellFocusable);
	}
}

void UAcUiListRow::SetPadFocusable(bool bInPadFocusable)
{
	bPadFocusable = bInPadFocusable;
	if (MyButton.IsValid())
	{
		StaticCastSharedPtr<SAcUiListRowButton>(MyButton)->SetPadFocusable(bPadFocusable);
	}
}

void UAcUiListRow::SetTextSize(int32 InTextSize)
{
	if (TextSize != InTextSize)
	{
		TextSize = InTextSize;
		ApplyTheme();
	}
}

void UAcUiListRow::SetFlat(bool bInFlat)
{
	if (bFlat != bInFlat)
	{
		bFlat = bInFlat;
		ApplyTheme();
	}
}

void UAcUiListRow::SetQuiet(bool bInQuiet, int32 InHeadlineSize)
{
	if (bQuiet != bInQuiet || HeadlineSize != InHeadlineSize)
	{
		bQuiet = bInQuiet;
		HeadlineSize = InHeadlineSize;
		ApplyTheme();
	}
}

void UAcUiListRow::SetStackPrimaryColumn(bool bStack)
{
	if (bStackPrimaryColumn == bStack)
	{
		return;
	}
	bStackPrimaryColumn = bStack;
	if (MyButton.IsValid())
	{
		BuildCells();
	}
	ApplyTheme();
}

void UAcUiListRow::SetCells(const TArray<FText>& InCells)
{
	Cells = InCells;
	SyncCellState();
	for (int32 Column = 0; Column < Columns.Num(); ++Column)
	{
		ApplyCell(Column);
	}
}

void UAcUiListRow::SetCellText(int32 Column, const FText& Text)
{
	if (!Columns.IsValidIndex(Column))
	{
		return;
	}
	SyncCellState();
	Cells[Column] = Text;
	if (Columns[Column].Kind == EAcUiCellKind::Currency)
	{
		// Text in a currency cell is not an amount: no icon beside it.
		CellBrushes[Column] = FSlateBrush();
		CellBrushes[Column].DrawAs = ESlateBrushDrawType::NoDrawType;
	}
	ApplyCell(Column);
}

FText UAcUiListRow::GetCellText(int32 Column) const
{
	return Cells.IsValidIndex(Column) ? Cells[Column] : FText::GetEmpty();
}

void UAcUiListRow::SetCellIcon(int32 Column, UTexture2D* Texture)
{
	if (!Columns.IsValidIndex(Column))
	{
		return;
	}
	SyncCellState();
	FSlateBrush& Brush = CellBrushes[Column];
	const bool bWasSwatch = CellSwatches.IsValidIndex(Column) && CellSwatches[Column];
	if (Brush.GetResourceObject() == Texture && !bWasSwatch)
	{
		return;
	}
	if (bWasSwatch)
	{
		CellSwatches[Column] = false;
	}
	Brush = FSlateBrush();
	if (Texture != nullptr)
	{
		Brush.SetResourceObject(Texture);
		Brush.ImageSize = FVector2D(AcUiKitMetrics::ListIconSize, AcUiKitMetrics::ListIconSize);
	}
	else
	{
		// Nothing drawn: a pooled row rebound to data whose icon is not resident yet shows none.
		Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
	}
	ApplyCell(Column);
}

void UAcUiListRow::SetCellSwatch(int32 Column, const FLinearColor& Color)
{
	if (!Columns.IsValidIndex(Column))
	{
		return;
	}
	SyncCellState();
	const FLinearColor Edge = AcUiTheme::GetShared()->Get(TEXT("control.fieldEdge"), AcUiPresentation::IsHighContrast());
	constexpr float SwatchSize = AcUiKitMetrics::ListIconSize - 6.0f;
	CellBrushes[Column] = FSlateRoundedBoxBrush(Color, 2.0f, Edge, 1.0f, FVector2f(SwatchSize, SwatchSize));
	CellSwatches.SetNum(Columns.Num());
	CellSwatches[Column] = true;
	ApplyCell(Column);
}

bool UAcUiListRow::GetCellSwatch(int32 Column, FLinearColor& OutColor) const
{
	if (!CellSwatches.IsValidIndex(Column) || !CellSwatches[Column] || !CellBrushes.IsValidIndex(Column))
	{
		return false;
	}
	OutColor = CellBrushes[Column].TintColor.GetSpecifiedColor();
	return true;
}

UTexture2D* UAcUiListRow::GetCellIcon(int32 Column) const
{
	return CellBrushes.IsValidIndex(Column) ? Cast<UTexture2D>(CellBrushes[Column].GetResourceObject()) : nullptr;
}

void UAcUiListRow::SetCellCurrency(int32 Column, int64 Amount, UTexture2D* Icon)
{
	if (!Columns.IsValidIndex(Column))
	{
		return;
	}
	SyncCellState();
	Cells[Column] = UAcUiCurrency::FormatAmount(Amount);
	FSlateBrush& Brush = CellBrushes[Column];
	if (Brush.GetResourceObject() != Icon || (Icon == nullptr && Brush.DrawAs != ESlateBrushDrawType::NoDrawType))
	{
		Brush = FSlateBrush();
		if (Icon != nullptr)
		{
			Brush.SetResourceObject(Icon);
			Brush.ImageSize = FVector2D(AcUiKitMetrics::CurrencyIconSize, AcUiKitMetrics::CurrencyIconSize);
		}
		else
		{
			Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
		}
	}
	ApplyCell(Column);
}

void UAcUiListRow::SetCellItem(int32 Column, const FAcUiItemArt& Art, bool bFavorite, bool bProtected)
{
	if (!Columns.IsValidIndex(Column) || Columns[Column].Kind != EAcUiCellKind::Item)
	{
		return;
	}
	SyncCellState();
	EnsureItemSlots();
	if (UAcUiItemSlot* ItemSlot = ItemSlots[Column])
	{
		if (Art.Base == nullptr && !Art.bMissingBase)
		{
			ItemSlot->ClearArt();
		}
		else
		{
			ItemSlot->SetArt(Art);
		}
		ItemSlot->SetMarks(bFavorite, bProtected);
	}
}

UAcUiItemSlot* UAcUiListRow::GetCellItemSlot(int32 Column) const
{
	return ItemSlots.IsValidIndex(Column) ? ItemSlots[Column].Get() : nullptr;
}

void UAcUiListRow::SetDragProvider(FAcUiListRowDragProvider InProvider)
{
	DragProvider = MoveTemp(InProvider);
	SetAllowDragDrop(DragProvider.IsBound());
}

FReply UAcUiListRow::HandleSlateDragDetected(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (!DragProvider.IsBound())
	{
		return SlateHandleDragDetected(Geometry, Event);
	}
	// The drag belongs to the user widget the row is built in (its cancellation reaches it), as an
	// item slot's does.
	UUserWidget* Source = GetTypedOuter<UUserWidget>();
	const TSharedPtr<SObjectWidget> SourceWidget = Source
		? StaticCastSharedPtr<SObjectWidget>(Source->GetCachedWidget()) : nullptr;
	if (!SourceWidget.IsValid())
	{
		return FReply::Unhandled();
	}
	UDragDropOperation* Operation = DragProvider.Execute(*this, Event);
	if (!Operation)
	{
		return FReply::Unhandled();
	}
	ReleaseCursorLease();
	const TSharedRef<FUMGDragDropOp> DragDrop = FUMGDragDropOp::New(Operation, Event.GetPointerIndex(),
		Event.GetScreenSpacePosition(), Geometry.GetAbsolutePosition(), UWidgetLayoutLibrary::GetViewportScale(Source),
		SourceWidget);
	return FReply::Handled().BeginDragDrop(DragDrop);
}

void UAcUiListRow::SetActionCursor(bool bInActionCursor)
{
	bActionCursor = bInActionCursor;
	if (!bActionCursor)
	{
		ReleaseCursorLease();
	}
	else if (IsHovered())
	{
		TakeCursorLease();
	}
}

void UAcUiListRow::EnsureItemSlots()
{
	// A header labels its columns: an item column there holds no slot.
	if (IsTemplate() || bHeader)
	{
		return;
	}
	ItemSlots.SetNum(Columns.Num());
	int32 ItemIndex = 0;
	for (int32 Column = 0; Column < Columns.Num(); ++Column)
	{
		if (Columns[Column].Kind != EAcUiCellKind::Item)
		{
			ItemSlots[Column] = nullptr;
			continue;
		}
		if (ItemSlots[Column] == nullptr)
		{
			// The row's own control (tooling reaches it as <Row>/Item); the row keeps every press.
			const FName Name = ItemIndex == 0 ? FName(TEXT("Item")) : FName(*FString::Printf(TEXT("Item%d"), ItemIndex));
			UAcUiItemSlot* ItemSlot = NewObject<UAcUiItemSlot>(this, Name, RF_Transient);
			ItemSlot->SetTileSize(AcUiKitMetrics::ListItemTileSize);
			ItemSlot->SetVisibility(ESlateVisibility::HitTestInvisible);
			ItemSlots[Column] = ItemSlot;
		}
		++ItemIndex;
	}
}

void UAcUiListRow::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	for (UAcUiItemSlot* ItemSlot : ItemSlots)
	{
		if (ItemSlot != nullptr)
		{
			Visitor(*ItemSlot);
		}
	}
}

void UAcUiListRow::ArrangePlainRow(UHorizontalBox& Row, TConstArrayView<FAcUiListColumn> InColumns,
	TConstArrayView<UWidget*> InCells)
{
	const float TextScale = AcUiPresentation::GetTextScale();
	const int32 Count = FMath::Min(InColumns.Num(), InCells.Num());
	int32 Last = -1;
	for (int32 Column = 0; Column < Count; ++Column)
	{
		Last = InCells[Column] != nullptr ? Column : Last;
	}
	bool bFirst = true;
	for (int32 Column = 0; Column < Count; ++Column)
	{
		UWidget* Cell = InCells[Column];
		if (Cell == nullptr)
		{
			continue;
		}
		UHorizontalBoxSlot* CellSlot = Cell->GetParent() == &Row
			? Cast<UHorizontalBoxSlot>(Cell->Slot) : Row.AddChildToHorizontalBox(Cell);
		if (CellSlot == nullptr)
		{
			continue;
		}
		const FAcUiListColumn& Spec = InColumns[Column];
		// As BuildCells: the row's padding at its ends and the column gap between cells.
		CellSlot->SetPadding(FMargin(bFirst ? AcUiKitMetrics::ListRowPaddingX : AcUiKitMetrics::ListColumnGap,
			AcUiKitMetrics::ListRowPaddingY, Column == Last ? AcUiKitMetrics::ListRowPaddingX : 0.0f,
			AcUiKitMetrics::ListRowPaddingY));
		CellSlot->SetVerticalAlignment(VAlign_Center);
		if (Spec.FixedWidth > 0.0f)
		{
			CellSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
			if (USizeBox* Box = Cast<USizeBox>(Cell))
			{
				Box->SetWidthOverride(FixedColumnWidth(Spec, TextScale));
			}
		}
		else
		{
			FSlateChildSize Fill(ESlateSizeRule::Fill);
			Fill.Value = FMath::Max(0.0f, Spec.FillWeight);
			CellSlot->SetSize(Fill);
		}
		bFirst = false;
	}
}

void UAcUiListRow::SetCellTone(int32 Column, EAcUiTone Tone)
{
	if (!Columns.IsValidIndex(Column))
	{
		return;
	}
	SyncCellState();
	if (CellTones[Column] != Tone)
	{
		CellTones[Column] = Tone;
		ApplyCell(Column);
	}
}

EAcUiTone UAcUiListRow::GetCellTone(int32 Column) const
{
	return CellTones.IsValidIndex(Column) ? CellTones[Column] : EAcUiTone::Normal;
}

void UAcUiListRow::SetNote(int32 Column, const FText& Note, EAcUiTone Tone, TOptional<float> Share)
{
	const bool bSameParts = NoteColumn == Column && NoteText.IsEmpty() == Note.IsEmpty() && NoteShare.IsSet() == Share.IsSet();
	if (bSameParts && NoteText.EqualTo(Note) && NoteTone == Tone && NoteShare == Share)
	{
		return;
	}
	NoteColumn = Column;
	NoteText = Note;
	NoteTone = Tone;
	NoteShare = Share;
	if (!bSameParts && MyButton.IsValid())
	{
		BuildCells();
		ApplyTheme();
		return;
	}
	ApplyNote();
}

void UAcUiListRow::SetSelected(bool bInSelected)
{
	if (bSelected != bInSelected)
	{
		bSelected = bInSelected;
		ApplyTheme();
	}
}

void UAcUiListRow::SetUnavailable(bool bInUnavailable)
{
	if (bUnavailable != bInUnavailable)
	{
		bUnavailable = bInUnavailable;
		ApplyTheme();
	}
}

void UAcUiListRow::SetPayload(const FAcUiPayload& InPayload)
{
	Payload = InPayload;
}

void UAcUiListRow::SetRowTooltip(const FText& Text)
{
	if (!IsTemplate())
	{
		UAcTooltipWidget::Apply(this, Text);
	}
}

void UAcUiListRow::SetRowRichTooltip(FAcUiListRowTooltipProvider Provider)
{
	if (!IsTemplate())
	{
		UAcTooltipWidget::ApplyRich(this, Provider.IsBound()
			? FAcUiRichTooltipProvider::CreateLambda([Bound = MoveTemp(Provider)]()
			{
				return Bound.Execute();
			})
			: FAcUiRichTooltipProvider());
	}
}

UAcUiListRow* UAcUiListRow::MakeHeader(UWidgetTree& Tree, FName Name, const TArray<FAcUiListColumn>& InColumns,
	const TArray<FText>& Labels)
{
	UAcUiListRow* Header = Tree.ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(), Name);
	Header->bHeader = true;
	// Labels only: the pointer passes through to the window, and nothing hovers or presses.
	Header->SetVisibility(ESlateVisibility::HitTestInvisible);
	Header->SetColumns(InColumns);
	Header->SetCells(Labels);
	return Header;
}

void UAcUiListRow::FollowScrollBarRoom(UScrollBox& ScrollBox, bool bOnlyInListBox)
{
	ensure(bHeader);
	ScrollBarRoomSource = &ScrollBox;
	bScrollBarRoomOnlyInListBox = bOnlyInListBox;
}

float UAcUiListRow::FixedColumnWidth(const FAcUiListColumn& Column, float TextScale)
{
	const bool bArt = Column.Kind == EAcUiCellKind::Icon || Column.Kind == EAcUiCellKind::Item;
	const float Scale = bArt ? 1.0f : FMath::Max(TextScale, 0.1f);
	return FMath::Max(0.0f, Column.FixedWidth) * Scale;
}

float UAcUiListRow::ColumnWidth(TConstArrayView<FAcUiListColumn> InColumns, int32 Index, float RowWidth)
{
	return ColumnWidthAt(InColumns, Index, RowWidth, AcUiPresentation::GetTextScale());
}

float UAcUiListRow::ColumnWidthAt(TConstArrayView<FAcUiListColumn> InColumns, int32 Index, float RowWidth,
	float TextScale)
{
	if (!InColumns.IsValidIndex(Index))
	{
		return 0.0f;
	}
	if (InColumns[Index].FixedWidth > 0.0f)
	{
		return FixedColumnWidth(InColumns[Index], TextScale);
	}
	// The shared columns split what the fixed columns and the gaps between columns leave.
	float Taken = AcUiKitMetrics::ListColumnGap * static_cast<float>(FMath::Max(0, InColumns.Num() - 1));
	float Weights = 0.0f;
	for (const FAcUiListColumn& Column : InColumns)
	{
		if (Column.FixedWidth > 0.0f)
		{
			Taken += FixedColumnWidth(Column, TextScale);
		}
		else
		{
			Weights += FMath::Max(0.0f, Column.FillWeight);
		}
	}
	const float Shared = FMath::Max(0.0f, RowWidth - Taken);
	return Weights > 0.0f ? Shared * FMath::Max(0.0f, InColumns[Index].FillWeight) / Weights : 0.0f;
}

TSharedPtr<SWidget> UAcUiListRow::GetCellWidget(int32 Column) const
{
	return CellBoxes.IsValidIndex(Column) ? TSharedPtr<SWidget>(CellBoxes[Column]) : TSharedPtr<SWidget>();
}

TSharedRef<SWidget> UAcUiListRow::RebuildWidget()
{
	// UButton::RebuildWidget's button, argument for argument (a row that nobody double-clicks
	// behaves and lays out as before), as an SAcUiListRowButton that offers the row its double-click.
	// Hover goes through the row for the action cursor, and on to UButton's handler.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SButton::FArguments Args;
	Args.OnClicked(BIND_UOBJECT_DELEGATE(FOnClicked, SlateHandleClicked))
		.OnPressed(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandlePressed))
		.OnReleased(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandleReleased))
		.OnHovered_UObject(this, &ThisClass::HandleSlateHovered)
		.OnUnhovered_UObject(this, &ThisClass::HandleSlateUnhovered)
		.OnReceivedFocus_UObject(this, &ThisClass::SlateHandleOnReceivedFocus)
		.OnLostFocus_UObject(this, &ThisClass::SlateHandleOnLostFocus)
		.OnSlateButtonDragDetected(BIND_UOBJECT_DELEGATE(FOnDragDetected, HandleSlateDragDetected))
		.OnSlateButtonDragEnter(BIND_UOBJECT_DELEGATE(FOnDragEnter, SlateHandleDragEnter))
		.OnSlateButtonDragLeave(BIND_UOBJECT_DELEGATE(FOnDragLeave, SlateHandleDragLeave))
		.OnSlateButtonDragOver(BIND_UOBJECT_DELEGATE(FOnDragOver, SlateHandleDragOver))
		.OnSlateButtonDrop(BIND_UOBJECT_DELEGATE(FOnDrop, SlateHandleDrop))
		.ButtonStyle(&WidgetStyle)
		.ContentPadding(FMargin(AcUiKitMetrics::ListRowButtonPaddingX, AcUiKitMetrics::ListRowButtonPaddingY))
		.ClickMethod(ClickMethod)
		.TouchMethod(TouchMethod)
		.PressMethod(PressMethod)
		.IsFocusable(IsFocusable)
		.AllowDragDrop(bAllowDragDrop);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	// Built as SNew builds a widget (#2508, as the item slot since #2427): only a widget Slate has marked constructed
	// invalidates itself, and under an invalidation box a row that did not would keep painting its last state.
	TSharedRef<SAcUiListRowButton> SlateButton = SArgumentNew(Args, SAcUiListRowButton,
		FPointerEventHandler::CreateUObject(this, &ThisClass::HandleSlateDoubleClicked),
		FPointerEventHandler::CreateUObject(this, &ThisClass::HandleSlateRightPressed));
	MyButton = SlateButton;
	SlateButton->SetRow(this);
	SlateButton->SetPadFocusable(bPadFocusable);
	if (GetChildrenCount() > 0)
	{
		CastChecked<UButtonSlot>(GetContentSlot())->BuildSlot(MyButton.ToSharedRef());
	}
	TSharedRef<SWidget> Built = MyButton.ToSharedRef();
	// Every real click comes through the built Slate button; AddUnique keeps one binding
	// however often the widget is rebuilt.
	OnClicked.AddUniqueDynamic(this, &UAcUiListRow::HandleClicked);
	// The kit control carries its own interface cue, however late its panel adds it (#2424).
	UAcAudioDomain::BindInterfaceControlInWorld(*this);
	SyncCellState();
	BuildCells();
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the row (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Built;
}

void UAcUiListRow::SyncCellState()
{
	const int32 Count = Columns.Num();
	if (Cells.Num() < Count)
	{
		Cells.SetNum(Count);
	}
	CellTones.SetNum(Count);
	if (CellBrushes.Num() != Count)
	{
		const int32 Previous = CellBrushes.Num();
		CellBrushes.SetNum(Count);
		for (int32 Column = Previous; Column < Count; ++Column)
		{
			CellBrushes[Column].DrawAs = ESlateBrushDrawType::NoDrawType;
		}
		// The Slate images point into this array: they are rebuilt with it.
		if (MyButton.IsValid() && CellImages.Num() > 0)
		{
			BuildCells();
		}
	}
}

TSharedRef<SWidget> UAcUiListRow::BuildNote(const TSharedRef<STextBlock>& Text)
{
	// Short of room, a name gives way to its note and any smaller fact keeps its own.
	const bool bNameGives = NoteColumn == 0;
	SAssignNew(NoteBlock, STextBlock)
		.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		.Clipping(EWidgetClipping::ClipToBounds);
	NoteBlock->AddMetadata(MakeShared<FTagMetaData>(FName(AcUiTextCheck::ElidingTextTag)));
	const TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillContentWidth(0.0f, bNameGives ? 1.0f : 0.0f).VAlign(VAlign_Center)[Text]
		+ SHorizontalBox::Slot().FillContentWidth(0.0f, bNameGives ? 0.0f : 1.0f).VAlign(VAlign_Center)
			.Padding(FMargin(AcUiKitMetrics::ListNoteGap, 0.0f, 0.0f, 0.0f))[NoteBlock.ToSharedRef()];
	if (NoteShare)
	{
		NoteBarStyle = AcUiKitStyle::MakeProgressStyle(AcUiKitMetrics::ListNoteBarHeight, AcUiPresentation::IsHighContrast());
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(AcUiKitMetrics::ListNoteGap * 0.5f, 0.0f, 0.0f, 0.0f))
		[
			SNew(SBox).WidthOverride(AcUiKitMetrics::ListNoteBarWidth).HeightOverride(AcUiKitMetrics::ListNoteBarHeight)
			[
				SAssignNew(NoteBar, SProgressBar).Style(&NoteBarStyle).BorderPadding(FVector2D(1.0, 1.0))
			]
		];
	}
	return Line;
}

void UAcUiListRow::ApplyNote()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	if (NoteBlock)
	{
		NoteBlock->SetText(NoteText);
		NoteBlock->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud, TextSize));
		NoteBlock->SetColorAndOpacity(FSlateColor(AcUiKitStyle::ToneColor(NoteTone, bHighContrast)));
	}
	if (NoteBar)
	{
		NoteBarStyle = AcUiKitStyle::MakeProgressStyle(AcUiKitMetrics::ListNoteBarHeight, bHighContrast);
		NoteBar->SetStyle(&NoteBarStyle);
		NoteBar->SetPercent(NoteShare);
	}
}

void UAcUiListRow::BuildCells()
{
	if (!MyButton.IsValid())
	{
		return;
	}
	CellBoxes.Reset();
	CellTextBlocks.Reset();
	CellImages.Reset();
	NoteBlock.Reset();
	NoteBar.Reset();
	CellBoxes.SetNum(Columns.Num());
	CellTextBlocks.SetNum(Columns.Num());
	CellImages.SetNum(Columns.Num());
	EnsureItemSlots();
	const float TextScale = AcUiPresentation::GetTextScale();
	const bool bStack = bStackPrimaryColumn && !bHeader && Columns.Num() > 1;
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	TSharedPtr<SVerticalBox> Stacked = bStack ? SNew(SVerticalBox) : TSharedPtr<SVerticalBox>();
	for (int32 Column = 0; Column < Columns.Num(); ++Column)
	{
		const FAcUiListColumn& Spec = Columns[Column];
		TSharedRef<SWidget> Content = SNullWidget::NullWidget;
		EHorizontalAlignment Align = HAlign_Fill;
		if (Spec.Kind == EAcUiCellKind::Icon)
		{
			const float Icon = AcUiKitMetrics::ListIconSize;
			Content = SNew(SBox)
				.WidthOverride(Icon)
				.HeightOverride(Icon)
				[
					SAssignNew(CellImages[Column], SImage)
					.Image(&CellBrushes[Column])
				];
			Align = Spec.Align == HAlign_Fill ? HAlign_Left : Spec.Align.GetValue();
		}
		else if (Spec.Kind == EAcUiCellKind::Item)
		{
			const float Tile = static_cast<float>(AcUiKitMetrics::ListItemTileSize);
			UAcUiItemSlot* ItemSlot = ItemSlots.IsValidIndex(Column) ? ItemSlots[Column].Get() : nullptr;
			Content = SNew(SBox)
				.WidthOverride(Tile)
				.HeightOverride(Tile)
				[
					ItemSlot != nullptr ? ItemSlot->TakeWidget() : SNullWidget::NullWidget
				];
			Align = Spec.Align == HAlign_Fill ? HAlign_Left : Spec.Align.GetValue();
		}
		else if (Spec.Kind == EAcUiCellKind::Currency)
		{
			// The amount, right-aligned, then its currency's icon (collapsed while there is none).
			const float Icon = AcUiKitMetrics::CurrencyIconSize;
			// An amount fits its column; text there (a reason) ends in an ellipsis, the tooltip says it all.
			TSharedRef<STextBlock> Text = SNew(STextBlock)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Justification(ETextJustify::Right)
				.Clipping(EWidgetClipping::ClipToBounds);
			Text->AddMetadata(MakeShared<FTagMetaData>(FName(AcUiTextCheck::ElidingTextTag)));
			CellTextBlocks[Column] = Text;
			Content = SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					Text
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(AcUiKitMetrics::CurrencyIconGap, 0.0f, 0.0f, 0.0f))
				[
					SNew(SBox)
					.WidthOverride(Icon)
					.HeightOverride(Icon)
					[
						SAssignNew(CellImages[Column], SImage)
						.Image(&CellBrushes[Column])
					]
				];
		}
		else
		{
			const EHorizontalAlignment CellAlign = bStack && Column == 1 ? HAlign_Left : Spec.Align.GetValue();
			TSharedRef<STextBlock> Text = SNew(STextBlock)
				.OverflowPolicy(Spec.bEllipsis ? ETextOverflowPolicy::Ellipsis : ETextOverflowPolicy::Clip)
				.Justification(AcUiListRowJustify(CellAlign))
				// Slate draws the ellipsis where the text meets its clip, so every cell clips to
				// its column (text without one is simply cut there).
				.Clipping(EWidgetClipping::ClipToBounds);
			if (Spec.bEllipsis)
			{
				// Shortened on purpose (the tooltip and detail carry the rest): the text check
				// reports it elided, not cut off.
				Text->AddMetadata(MakeShared<FTagMetaData>(FName(AcUiTextCheck::ElidingTextTag)));
			}
			CellTextBlocks[Column] = Text;
			Content = Text;
			if (Column == NoteColumn && !NoteText.IsEmpty() && !bHeader)
			{
				Content = BuildNote(Text);
			}
		}
		TSharedRef<SBox> Box = SAssignNew(CellBoxes[Column], SBox)
			.HAlign(Align)
			.VAlign(VAlign_Center)
			[
				Content
			];
		if (bStack && Column == 0)
		{
			Stacked->AddSlot().AutoHeight()[Box];
			continue;
		}
		const int32 FirstInRow = bStack ? 1 : 0;
		const FMargin Gap(Column == FirstInRow ? 0.0f : AcUiKitMetrics::ListColumnGap, 0.0f, 0.0f, 0.0f);
		if (bStack && Column == 1)
		{
			Row->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(Gap)[Box];
		}
		else if (Spec.FixedWidth > 0.0f)
		{
			Box->SetWidthOverride(FixedColumnWidth(Spec, TextScale));
			Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(Gap)[Box];
		}
		else
		{
			Row->AddSlot().FillWidth(FMath::Max(0.0f, Spec.FillWeight)).VAlign(VAlign_Center).Padding(Gap)[Box];
		}
	}
	HeaderRule.Reset();
	if (bHeader)
	{
		HeaderRule = SNew(SBox)
			.HeightOverride(AcUiKitMetrics::ListHeaderRuleHeight)
			[
				SNew(SAcUiHeaderRule).Image(&HeaderRuleBrush)
			];
		// #8689 (F04): the labels and the rule step in by the room the list's bar takes this frame (FollowScrollBarRoom).
		const TWeakObjectPtr<UAcUiListRow> WeakThis(this);
		MyButton->SetContent(
			SNew(SBox)
			.Padding(TAttribute<FMargin>::CreateLambda([WeakThis]()
				{
					const UAcUiListRow* Self = WeakThis.Get();
					const UScrollBox* Source = Self ? Self->ScrollBarRoomSource.Get() : nullptr;
					const bool bFollows = Source &&
						(!Self->bScrollBarRoomOnlyInListBox || AcUiSkinScrollBar::HasListBoxFrame(*Source));
					return FMargin(0.0f, 0.0f, bFollows ? AcUiTextWrap::ScrollBarRoomNow(*Source) : 0.0f, 0.0f);
				}))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Row]
				+ SVerticalBox::Slot().AutoHeight().Padding(TAttribute<FMargin>::CreateLambda([WeakThis]()
					{
						// ACUI rules span the row and button padding even without a list_box (gvbz 05_controls).
						// In a frame, also span the scrollbar padding up to the bar.
						const UAcUiListRow* Self = WeakThis.Get();
						const UScrollBox* Source = Self ? Self->ScrollBarRoomSource.Get() : nullptr;
						const bool bFramed = Source && Self->bHeadsListBox && AcUiSkinScrollBar::HasListBoxFrame(*Source);
						if (!bFramed && AcUiTheme::GetStyle() != EAcUiStyle::Acui)
						{
							return FMargin(0.0f, AcUiKitMetrics::ListHeaderRuleGap, 0.0f, 0.0f);
						}
						const float Out = AcUiKitMetrics::ListRowPaddingX + AcUiKitMetrics::ListRowButtonPaddingX;
						const float BarGap = bFramed && AcUiTextWrap::ScrollBarRoomNow(*Source) > 0.0f
							? Source->GetScrollbarPadding().Left : 0.0f;
						return FMargin(-Out, AcUiKitMetrics::ListHeaderRuleGap, -(Out + BarGap), 0.0f);
					}))
				[
					HeaderRule.ToSharedRef()
				]
			]);
	}
	else if (bStack)
	{
		Stacked->AddSlot().AutoHeight().Padding(FMargin(0.0f, 2.0f, 0.0f, 0.0f))[Row];
		MyButton->SetContent(Stacked.ToSharedRef());
	}
	else
	{
		MyButton->SetContent(Row);
	}
}

void UAcUiListRow::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	if (bHeader)
	{
		bSkinDrawn = false;
		// No plate: the labels sit where a row's cells do, over a muted rule.
		FButtonStyle Style = AcUiKitStyle::MakeListRowStyle(AcUiKitStyle::ResolveListRow(false, bHighContrast));
		FSlateBrush None;
		None.DrawAs = ESlateBrushDrawType::NoDrawType;
		Style.SetNormal(None);
		Style.SetHovered(None);
		Style.SetPressed(None);
		Style.SetDisabled(None);
		SetStyle(Style);
		if (MyButton.IsValid())
		{
			StaticCastSharedPtr<SAcUiListRowButton>(MyButton)->SetSkinRow(false, false);
		}
		// A solid brush keeps ACUI's single pixel at full tint even at fractional scales.
		HeaderRuleBrush = FSlateBrush();
		HeaderRuleBrush.DrawAs = AcUiTheme::GetStyle() == EAcUiStyle::Acui
			? ESlateBrushDrawType::Image : ESlateBrushDrawType::RoundedBox;
		HeaderRuleBrush.TintColor = FSlateColor(AcUiKitStyle::ListHeaderRule(bHighContrast));
		HeaderRuleBrush.OutlineSettings.CornerRadii = FVector4(0.0f, 0.0f, 0.0f, 0.0f);
		HeaderRuleBrush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		if (HeaderRule.IsValid())
		{
			HeaderRule->Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	else
	{
		FButtonStyle Style = AcUiKitStyle::MakeListRowStyle(AcUiKitStyle::ResolveListRow(bSelected, bHighContrast));
		if (bFlat && !bSelected)
		{
			Style.SetNormal(AcUiKitSkin::MakeNoDrawBrush());
		}
		bSkinDrawn = AcUiHasSkinRowPlates();
		const bool bPaintQuiet = bQuiet && !bSkinDrawn && !bHighContrast && AcUiTheme::GetStyle() == EAcUiStyle::Mattekar;
		if (bSkinDrawn || bPaintQuiet)
		{
			// #8689: SAcUiListRowButton paints the skin's row piece at density; SButton's own plates draw nothing.
			const FSlateBrush NoPlate = AcUiKitSkin::MakeNoDrawBrush();
			Style.SetNormal(NoPlate);
			Style.SetHovered(NoPlate);
			Style.SetPressed(NoPlate);
			Style.SetDisabled(NoPlate);
		}
		SetStyle(Style);
		if (MyButton.IsValid())
		{
			const TSharedPtr<SAcUiListRowButton> RowButton = StaticCastSharedPtr<SAcUiListRowButton>(MyButton);
			RowButton->SetSkinRow(bSkinDrawn, bSelected);
			RowButton->SetQuiet(bPaintQuiet, bSelected);
			RowButton->SetChosen(bSelected);
		}
	}
	SetBackgroundColor(FLinearColor::White);
	SetColorAndOpacity(FLinearColor::White);
	const float TextScale = AcUiPresentation::GetTextScale();
	const bool bStack = bStackPrimaryColumn && !bHeader && Columns.Num() > 1;
	for (int32 Column = 0; Column < Columns.Num(); ++Column)
	{
		if (CellBoxes.IsValidIndex(Column) && CellBoxes[Column].IsValid() && Columns[Column].FixedWidth > 0.0f &&
			!(bStack && Column == 1))
		{
			// A text column's fixed width follows Text Scale.
			CellBoxes[Column]->SetWidthOverride(FixedColumnWidth(Columns[Column], TextScale));
		}
		ApplyCell(Column);
	}
	ApplyNote();
}

void UAcUiListRow::ApplyCell(int32 Column)
{
	if (!Columns.IsValidIndex(Column))
	{
		return;
	}
	if (CellImages.IsValidIndex(Column) && CellImages[Column].IsValid())
	{
		// Re-point the image at its brush, which also repaints it with the new picture.
		CellImages[Column]->SetImage(&CellBrushes[Column]);
		if (Columns[Column].Kind == EAcUiCellKind::Currency)
		{
			// A currency cell shows its icon only with one (text there is a reason, not a price).
			const bool bIcon = CellBrushes[Column].GetResourceObject() != nullptr;
			if (const TSharedPtr<SWidget> IconBox = CellImages[Column]->GetParentWidget())
			{
				IconBox->SetVisibility(bIcon ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
			}
		}
	}
	if (!CellTextBlocks.IsValidIndex(Column) || !CellTextBlocks[Column].IsValid())
	{
		return;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const TSharedPtr<STextBlock>& Text = CellTextBlocks[Column];
	FLinearColor Color;
	bool bSelectedSkinGold = false;
	if (bHeader)
	{
		Text->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud));
		Color = AcUiKitStyle::ListHeaderLabel(bHighContrast);
	}
	else
	{
		const bool bHeadline = Column == 0 && bQuiet && HeadlineSize > 0 && bStackPrimaryColumn && Columns.Num() > 1;
		Text->SetFont(bHeadline
			? AcTextStyle::Font(AcTextStyle::EAcTextRole::Identity, AcTextStyle::EAcTextSurface::Shell, HeadlineSize)
			: AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud, TextSize));
		// An unavailable row reads muted throughout; otherwise each cell keeps its tone.
		// #8689: under ACUI's row skin, selected normal-tone row text is gold (#F6EAB3) with a [0, 1] black shadow.
		const EAcUiTone CellTone = bUnavailable ? EAcUiTone::Muted : GetCellTone(Column);
		bSelectedSkinGold = bSkinDrawn && bSelected && !bUnavailable && CellTone == EAcUiTone::Normal;
		Color = bSelectedSkinGold
			? AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, bHighContrast)
			: AcUiKitStyle::ToneColor(CellTone, bHighContrast);
	}
	Text->SetColorAndOpacity(FSlateColor(Color));
	Text->SetShadowOffset(FVector2D(0.0, 1.0));
	Text->SetShadowColorAndOpacity(bSelectedSkinGold ? FLinearColor(0.0f, 0.0f, 0.0f, 0.85f) : FLinearColor::Transparent);
	Text->SetText(GetCellText(Column));
}

void UAcUiListRow::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the columns or cells reaches a built row here.
	SyncCellState();
	if (MyButton.IsValid() && CellBoxes.Num() != Columns.Num())
	{
		BuildCells();
	}
	ApplyTheme();
}

void UAcUiListRow::ReleaseSlateResources(bool bReleaseChildren)
{
	ReleaseCursorLease();
	Super::ReleaseSlateResources(bReleaseChildren);
	for (UAcUiItemSlot* ItemSlot : ItemSlots)
	{
		if (ItemSlot != nullptr)
		{
			ItemSlot->ReleaseSlateResources(bReleaseChildren);
		}
	}
	CellBoxes.Reset();
	CellTextBlocks.Reset();
	CellImages.Reset();
	NoteBlock.Reset();
	NoteBar.Reset();
	HeaderRule.Reset();
}

void UAcUiListRow::BeginDestroy()
{
	ReleaseCursorLease();
	Super::BeginDestroy();
}

void UAcUiListRow::HandleClicked()
{
	// A copy: a handler may rebind the row (a pooled row given new data mid-click).
	const FAcUiPayload Clicked = Payload;
	OnClickedPayload.Broadcast(this, Clicked);
	PayloadClicked.Broadcast(*this, Clicked);
}

bool UAcUiListRow::TakesDoubleClick() const
{
	return !bHeader && (OnDoubleClickedPayload.IsBound() || PayloadDoubleClicked.IsBound());
}

FReply UAcUiListRow::HandleSlateDoubleClicked(const FGeometry& Geometry, const FPointerEvent& Event)
{
	(void)Geometry;
	(void)Event;
	// Nobody listening: SButton takes it as a second press, as for any plain button.
	if (!TakesDoubleClick())
	{
		return FReply::Unhandled();
	}
	const FAcUiPayload Clicked = Payload;
	OnDoubleClickedPayload.Broadcast(this, Clicked);
	PayloadDoubleClicked.Broadcast(*this, Clicked);
	return FReply::Handled();
}

FReply UAcUiListRow::HandleSlateRightPressed(const FGeometry& Geometry, const FPointerEvent& Event)
{
	(void)Geometry;
	(void)Event;
	if (bHeader || !PayloadRightPressed.IsBound())
	{
		return FReply::Unhandled();
	}
	const FAcUiPayload Pressed = Payload;
	PayloadRightPressed.Broadcast(*this, Pressed);
	return FReply::Handled();
}

void UAcUiListRow::HandleSlateHovered()
{
	SlateHandleHovered();
	if (bActionCursor && !bHeader && GetIsEnabled())
	{
		TakeCursorLease();
	}
	if (!bHeader)
	{
		const FAcUiPayload Hovered = Payload;
		PayloadHovered.Broadcast(*this, Hovered);
	}
}

void UAcUiListRow::HandleSlateUnhovered()
{
	SlateHandleUnhovered();
	ReleaseCursorLease();
	if (!bHeader)
	{
		const FAcUiPayload Unhovered = Payload;
		PayloadUnhovered.Broadcast(*this, Unhovered);
	}
}

void UAcUiListRow::TakeCursorLease()
{
	ReleaseCursorLease();
	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	UMattekarCursorSubsystem* CursorSystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
	if (CursorSystem == nullptr)
	{
		return;
	}
	if (CursorLeaseOwner.IsNone())
	{
		static uint64 NextLeaseId = 0u;
		check(IsInGameThread());
		CursorLeaseOwner = FName(*FString::Printf(TEXT("cursor.list_row.%llu"), ++NextLeaseId));
	}
	CursorLeaseSubsystem = CursorSystem;
	CursorSystem->SetRoleLease(CursorLeaseOwner, AC_CURSOR_ROLE_ACTION, AcUiListRowCursorPriority);
	CursorSystem->SetVisibilityLease(CursorLeaseOwner, true, AcUiListRowCursorPriority);
}

void UAcUiListRow::ReleaseCursorLease()
{
	if (UMattekarCursorSubsystem* CursorSystem = CursorLeaseSubsystem.Get())
	{
		CursorSystem->ClearVisibilityLease(CursorLeaseOwner);
		CursorSystem->ClearRoleLease(CursorLeaseOwner);
	}
	CursorLeaseSubsystem.Reset();
}

#if WITH_EDITOR
const FText UAcUiListRow::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
