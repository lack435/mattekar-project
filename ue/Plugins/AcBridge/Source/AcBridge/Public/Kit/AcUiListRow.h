#pragma once

#include "Components/Button.h"
#include "Containers/ArrayView.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"
#include "Misc/Optional.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Templates/Function.h"

#include "AcUiListRow.generated.h"

struct FAcUiRichTooltipContent;
DECLARE_DELEGATE_RetVal(FAcUiRichTooltipContent, FAcUiListRowTooltipProvider);

class SBox;
class SImage;
class SProgressBar;
class STextBlock;
class SWidget;
class UAcUiItemSlot;
class UAcUiListRow;
class UDragDropOperation;
class UHorizontalBox;
class UMattekarCursorSubsystem;
class UScrollBox;
class UTexture2D;
class UWidgetTree;
struct FAcUiItemArt;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FAcUiOnListRowClickedPayload, UAcUiListRow*, Row,
	const FAcUiPayload&, Payload);
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiListRowPayloadEvent, UAcUiListRow&, const FAcUiPayload&);
/** Makes the operation a row's drag starts with, or null for no drag (UAcUiListRow::SetDragProvider). */
DECLARE_DELEGATE_RetVal_TwoParams(UDragDropOperation*, FAcUiListRowDragProvider, UAcUiListRow&, const FPointerEvent&);

/**
 * ADR 0046 P3 kit: a row of a list, in columns (FAcUiListColumn: a fixed width or a share of the
 * rest, an alignment, an ellipsis, and whether it shows text, a number, an icon, an amount of money
 * or an item). One click selects: the row carries a payload back to its window (OnClickedPayload),
 * and the window marks the row it chose with SetSelected. A double-click acts (OnDoubleClickedPayload):
 * while something listens, a left double-click is the row's (one click, then one double-click, never
 * a second click); a row nobody listens to takes it as a second click, as a plain button does. It
 * never takes keyboard focus, so neither Space nor Enter presses it. SetActionCursor asks for the
 * action cursor (ADR 0023) while the pointer is over a row that acts.
 *
 * Paint (AcUiKitStyle::ResolveListRow): an idle row is the raised plate in a 1 px muted hairline,
 * a selected row the selection plate with a 2 px selection edge; the pointer strengthens the edge
 * (and in the normal variant lifts the plate). Each cell's text takes a tone (SetCellTone); an unavailable row (SetUnavailable) shows
 * all of its text muted and still selects, so the window can say why.
 *
 * A window pools its rows by slot: it names them `<Window><List>Row<n>` (MagicSpellRow0), keeps
 * them, and rebinds their cells, payload, tooltip and selection when what it shows changes; the
 * payload says which data a row stands for. MakeHeader builds the column header above the rows,
 * and ColumnWidth tells a plain row container (one holding a stepper or a remove button, which a
 * row may not) where each column falls, so it lines up under the same header; ArrangePlainRow lays
 * such a container out in the same columns.
 *
 * An Item column's slot is the row's own control (IAcUiKitChrome): tooling reaches it as
 * `<Row>/Item` (a second Item column's as `<Row>/Item1`).
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. Stable (ADR 0046 Contracts: its
 * reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "List Row (Mattekar)"))
class ACBRIDGE_API UAcUiListRow : public UButton, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiListRow(const FObjectInitializer& ObjectInitializer);

	/** Replace the columns. The cells follow them (a cell keeps its text, tone and icon by index). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetColumns(const TArray<FAcUiListColumn>& InColumns);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|List Row")
	TArray<FAcUiListColumn> GetColumns() const { return Columns; }

	/** Each column's text, by index (an icon column's entry is ignored; a missing entry is empty). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetCells(const TArray<FText>& InCells);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetCellText(int32 Column, const FText& Text);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|List Row")
	FText GetCellText(int32 Column) const;

	/** An icon column's picture; null clears it (a pooled row never keeps another row's icon). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetCellIcon(int32 Column, UTexture2D* Texture);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|List Row")
	UTexture2D* GetCellIcon(int32 Column) const;

	/**
	 * An icon column's colour swatch in place of a picture (a colour setting's row): a square of Color
	 * in a 1 px control.fieldEdge hairline. SetCellIcon clears it. Set it again after a contrast change
	 * for the hairline to follow.
	 */
	void SetCellSwatch(int32 Column, const FLinearColor& Color);
	/** The swatch an icon column shows; false when it shows none. */
	bool GetCellSwatch(int32 Column, FLinearColor& OutColor) const;

	/**
	 * A Currency column's amount (grouped, UAcUiCurrency::FormatAmount) and its currency's icon after
	 * it; a null icon shows the amount alone. SetCellText on the same column shows text, no icon.
	 */
	void SetCellCurrency(int32 Column, int64 Amount, UTexture2D* Icon);

	/** An Item column's item: its art and marks on the column's slot (created on first use). */
	void SetCellItem(int32 Column, const FAcUiItemArt& Art, bool bFavorite, bool bProtected);

	/** An Item column's slot, once the row has made it (null for another column). */
	UAcUiItemSlot* GetCellItemSlot(int32 Column) const;

	/**
	 * Ask for the action cursor (ADR 0023) while the pointer is over the row and it is enabled: for
	 * a row that acts when used (a vendor's stock), not one that only selects. Off by default.
	 */
	void SetActionCursor(bool bInActionCursor);

	bool WantsActionCursor() const { return bActionCursor; }

	/**
	 * Let the row start a UMG drag and drop: when a left press moves past Slate's drag distance, Provider
	 * makes the operation (null: no drag this time). Unbound, the default, the row never drags and a press
	 * is the button's as before. The drag belongs to the user widget the row is built in, whose
	 * NativeOnDragCancelled sees a release nothing took. A click that does not move still selects.
	 */
	void SetDragProvider(FAcUiListRowDragProvider InProvider);
	bool HasDragProvider() const { return DragProvider.IsBound(); }

	/** The meaning a cell's text carries, which decides its colour (Normal by default). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetCellTone(int32 Column, EAcUiTone Tone);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|List Row")
	EAcUiTone GetCellTone(int32 Column) const;

	/**
	 * A few words after the text of one text column, in a tone of their own, with a small bar when Share (0 to 1) is
	 * set: what goes on with the row's thing now (a server being prepared). One note a row; empty Note clears it. C++ only.
	 */
	void SetNote(int32 Column, const FText& Note, EAcUiTone Tone, TOptional<float> Share = {});
	const FText& GetNote() const { return NoteText; }

	/** Mark the row as the window's choice: the selection plate with its 2 px edge. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetSelected(bool bInSelected);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|List Row")
	bool IsSelected() const { return bSelected; }

	/** Show the row as something the player cannot use now: its text muted. It still selects. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetUnavailable(bool bInUnavailable);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|List Row")
	bool IsUnavailable() const { return bUnavailable; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetPayload(const FAcUiPayload& InPayload);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|List Row")
	FAcUiPayload GetPayload() const { return Payload; }

	/** Whether a double click on the row does something of its own (its window listens for one). */
	bool TakesDoubleClick() const;

	/** The row's tooltip, on the shared Mattekar tooltip surface; empty clears it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|List Row")
	void SetRowTooltip(const FText& Text);

	/** C++ only (#8689): rich tooltip provider for this row (e.g. a spell hover card); unbound clears it. */
	void SetRowRichTooltip(FAcUiListRowTooltipProvider Provider);

	/** The row was clicked, with the payload it carries (OnClicked fires too). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|List Row")
	FAcUiOnListRowClickedPayload OnClickedPayload;

	/** OnClickedPayload for C++ windows, whose handlers need not be UFUNCTIONs. */
	FAcUiListRowPayloadEvent& OnPayloadClicked() { return PayloadClicked; }

	/** The row was double-clicked with the left button, with the payload it carries. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|List Row")
	FAcUiOnListRowClickedPayload OnDoubleClickedPayload;

	/** OnDoubleClickedPayload for C++ windows. */
	FAcUiListRowPayloadEvent& OnPayloadDoubleClicked() { return PayloadDoubleClicked; }

	/** C++ windows: a right press on the row, with the payload it carries (#7127); handled only while bound. */
	FAcUiListRowPayloadEvent& OnPayloadRightPressed() { return PayloadRightPressed; }

	/** C++ windows: the pointer entered, or left, the row, with the payload it carries now (#2321). */
	FAcUiListRowPayloadEvent& OnPayloadHovered() { return PayloadHovered; }
	FAcUiListRowPayloadEvent& OnPayloadUnhovered() { return PayloadUnhovered; }

	/** A column header built by MakeHeader: labels, no plate, and a rule under them. */
	bool IsHeader() const { return bHeader; }

	/** True while the row paints its plate from the active interface skin through AcUiSkin::Draw. */
	bool IsSkinDrawn() const { return bSkinDrawn; }

	/**
	 * When narrow, place column 0 on its own full-width line above the remaining columns so primary labels (e.g.
	 * server names) do not collapse to a single initial beside fixed-width metadata columns.
	 */
	void SetStackPrimaryColumn(bool bStack);
	bool IsPrimaryColumnStacked() const { return bStackPrimaryColumn; }

	/** Draws no plate at rest, for a long list on a panel of its own; the pointer and a selection still draw theirs. */
	void SetFlat(bool bInFlat);

	/**
	 * For a list on a panel over a scene (#9476): no plate at rest, a soft wash for the pointer and the choice, a horn
	 * edge for the choice. HeadlineSize: a stacked first column (SetStackPrimaryColumn) in the identity face at this
	 * size; 0 leaves it as it is. High Contrast and the other themes keep their plates. C++ only.
	 */
	void SetQuiet(bool bInQuiet, int32 InHeadlineSize = 0);

	/**
	 * The row takes the keyboard, on a shell surface only (a window's row never does), as UAcUiButton::SetShellFocusable.
	 * It draws a focus edge for a gamepad only: a shell selects the row it focuses, so the plate shows the keyboard.
	 * Build time only. C++ only.
	 */
	void SetShellFocusable(bool bInShellFocusable);
	/** The same only while a gamepad may play (ac.Gamepad): a list the keyboard steps without focusing its rows. C++ only. */
	void SetPadFocusable(bool bInPadFocusable);

	/** The size its cells' text is set at, before Text Scale; 0, the default, is the HUD's body size. */
	void SetTextSize(int32 InTextSize);

	/**
	 * A column header for rows of these columns, constructed in Tree under Name (MagicSpellHeader):
	 * each label in the column it names, in muted caption text, over a rule. It takes no clicks.
	 * An icon column's label may be empty.
	 */
	static UAcUiListRow* MakeHeader(UWidgetTree& Tree, FName Name, const TArray<FAcUiListColumn>& Columns,
		const TArray<FText>& Labels);

	/**
	 * A header over the rows of ScrollBox steps in on its right by the room ScrollBox's bar takes, frame by frame
	 * (AcUiTextWrap::ScrollBarRoomNow), so its columns stand over the rows' whether or not the list scrolls (#8689
	 * F04: under ACUI a list's bar gives up its room while nothing scrolls). Only for a header row. With
	 * bOnlyInListBox it steps in only while ScrollBox is framed in ACUI's list_box, for a header that has never
	 * stepped in on the other themes.
	 */
	void FollowScrollBarRoom(UScrollBox& ScrollBox, bool bOnlyInListBox = false);

	/**
	 * Where column Index falls in a row whose cells share RowWidth (layout units, inside the row's
	 * padding) at the current Text Scale: a fixed column's width (FixedColumnWidth), or a shared
	 * column's part of what the fixed columns and the gaps between columns leave. A plain row
	 * container lays its own cells out with it to line up under a header. Pure over its arguments
	 * and the Text Scale in effect.
	 */
	static float ColumnWidth(TConstArrayView<FAcUiListColumn> InColumns, int32 Index, float RowWidth);
	/** As above, at a given Text Scale. */
	static float ColumnWidthAt(TConstArrayView<FAcUiListColumn> InColumns, int32 Index, float RowWidth, float TextScale);
	/**
	 * A fixed column's width at a Text Scale: a text, number or currency column's grows with it, an
	 * icon or item column's does not.
	 */
	static float FixedColumnWidth(const FAcUiListColumn& Column, float TextScale);

	/**
	 * Lay a plain row container out in these columns, as a row lays out its cells: Cells[i] goes in
	 * column i (added to Row when it is not there yet), a fixed column's widget is a USizeBox whose
	 * width is set to the column's (FixedColumnWidth, at the current Text Scale), a shared column
	 * fills by its weight, with the row's padding at its ends and the gap between columns. Call it
	 * again after a Text Scale change. A null cell is skipped.
	 */
	static void ArrangePlainRow(UHorizontalBox& Row, TConstArrayView<FAcUiListColumn> InColumns,
		TConstArrayView<UWidget*> Cells);

	/** A cell's Slate box (what its column arranges), once the row is built; tooling and tests measure it. */
	TSharedPtr<SWidget> GetCellWidget(int32 Column) const;

	//~ IAcUiKitChrome: each Item column's slot (Item, Item1, ...).
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual void BeginDestroy() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Size the per-cell state to the columns (a new cell is empty, Normal, with no icon). */
	void SyncCellState();
	/** Build the cells into the Slate button (one box per column, a rule under a header's). */
	void BuildCells();
	/** Paint the plate and every cell from the theme, contrast, Text Scale and the row's state. */
	void ApplyTheme();
	/** Text with the row's note after it, and the note's words, colour and bar. */
	TSharedRef<SWidget> BuildNote(const TSharedRef<STextBlock>& Text);
	void ApplyNote();
	/** Paint one cell (its font, colour, text and icon) without rebuilding the row. */
	void ApplyCell(int32 Column);

	/** Make the slot of each Item column that has none yet (never on the class default). */
	void EnsureItemSlots();
	void HandleSlateHovered();
	void HandleSlateUnhovered();
	/** A left double-click: the row's while something listens (handled), else the button's. */
	FReply HandleSlateDoubleClicked(const FGeometry& Geometry, const FPointerEvent& Event);
	/** A right press: the row's while something listens (handled), else the button's. */
	FReply HandleSlateRightPressed(const FGeometry& Geometry, const FPointerEvent& Event);
	/** A drag past Slate's distance: the provider's operation, when there is a provider and it makes one. */
	FReply HandleSlateDragDetected(const FGeometry& Geometry, const FPointerEvent& Event);
	void TakeCursorLease();
	void ReleaseCursorLease();

	UFUNCTION()
	void HandleClicked();

	UPROPERTY(EditAnywhere, Category = "List Row", meta = (AllowPrivateAccess = "true"))
	TArray<FAcUiListColumn> Columns;

	UPROPERTY(EditAnywhere, Category = "List Row", meta = (AllowPrivateAccess = "true"))
	TArray<FText> Cells;

	UPROPERTY(EditAnywhere, Category = "List Row", meta = (AllowPrivateAccess = "true"))
	FAcUiPayload Payload;

	/** Each cell's tone, by column. */
	UPROPERTY(Transient)
	TArray<EAcUiTone> CellTones;

	/** Each icon or currency cell's brush, by column (it holds the texture while the row shows it). */
	UPROPERTY(Transient)
	TArray<FSlateBrush> CellBrushes;
	/** Each icon column that shows a colour swatch (SetCellSwatch) rather than a picture, by column. */
	TArray<bool> CellSwatches;

	/** Each Item column's slot, by column (null for any other column). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiItemSlot>> ItemSlots;

	UPROPERTY(Transient)
	TWeakObjectPtr<UMattekarCursorSubsystem> CursorLeaseSubsystem;

	TArray<TSharedPtr<SBox>> CellBoxes;
	TArray<TSharedPtr<STextBlock>> CellTextBlocks;
	TArray<TSharedPtr<SImage>> CellImages;
	FText NoteText;
	TOptional<float> NoteShare;
	EAcUiTone NoteTone = EAcUiTone::Muted;
	int32 NoteColumn = 0;
	TSharedPtr<STextBlock> NoteBlock;
	TSharedPtr<SProgressBar> NoteBar;
	/** What NoteBar draws from. */
	FProgressBarStyle NoteBarStyle;
	/** A header's rule under its labels. */
	TSharedPtr<SWidget> HeaderRule;
	/** The list a header steps in for (FollowScrollBarRoom); none keeps the header's full width. */
	TWeakObjectPtr<UScrollBox> ScrollBarRoomSource;
	/** FollowScrollBarRoom's bOnlyInListBox. */
	bool bScrollBarRoomOnlyInListBox = false;
	/**
	 * #8779: the head row of a UAcUiHeadedList: while its list is framed in list_box (the header then sits inside the
	 * frame), its rule runs out through the row's padding, from the frame's rim to the bar.
	 */
	bool bHeadsListBox = false;
	friend class UAcUiHeadedList;
	/** The rule's brush, which the Slate image points at (so it lives with the row). */
	FSlateBrush HeaderRuleBrush;

	FAcUiListRowPayloadEvent PayloadClicked;
	FAcUiListRowPayloadEvent PayloadDoubleClicked;
	FAcUiListRowPayloadEvent PayloadRightPressed;
	FAcUiListRowPayloadEvent PayloadHovered;
	FAcUiListRowPayloadEvent PayloadUnhovered;
	FAcUiListRowDragProvider DragProvider;
	FDelegateHandle PresentationRefreshHandle;
	FName CursorLeaseOwner;
	bool bActionCursor = false;
	bool bSelected = false;
	bool bUnavailable = false;
	bool bHeader = false;
	bool bSkinDrawn = false;
	bool bStackPrimaryColumn = false;
	bool bFlat = false;
	bool bQuiet = false;
	int32 HeadlineSize = 0;
	bool bPadFocusable = false;
	/** SetTextSize. */
	int32 TextSize = 0;
};
