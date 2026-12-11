#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Layout/Children.h"
#include "SlotBase.h"
#include "Styling/SlateBrush.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SPanel.h"

/** How a tab row fits the width it was given (SAcUiTabRow::Plan). */
enum class EAcUiTabRowFit : uint8
{
	/** One line, each tab with its full padding. */
	Roomy,
	/** One line, the padding and the gaps between tabs compressed. */
	Compact,
	/** Compressed, and whole tabs wrapped onto more lines; never elided or reordered. */
	Wrapped,
};

/** Where each tab of a row goes, in the row's own space, and the room the row takes. */
struct FAcUiTabRowLayout
{
	EAcUiTabRowFit Fit = EAcUiTabRowFit::Roomy;
	/** Each tab's top-left and size, in tab order. */
	TArray<FVector2D> Positions;
	TArray<FVector2D> Sizes;
	FVector2D Size = FVector2D::ZeroVector;
	int32 Lines = 0;
};

/** Where a tab dropped at a point would land in a row's layout, and where the insert bar shows it. */
struct FAcUiTabRowInsertPoint
{
	/** The gap: before the layout's tab Index (its tab count: after the last). */
	int32 Index = INDEX_NONE;
	/** The bar's top-left (it is SAcUiTabRow::InsertBarWidth wide) and height, in the row's space. */
	FVector2D MarkerTopLeft = FVector2D::ZeroVector;
	float MarkerHeight = 0.0f;
};

/**
 * The Slate row a UAcUiTabStrip lays its tabs out in (ADR 0046 P3-10). The tabs are built with
 * their compressed padding; while they all fit on one line, each gets its spare width back (its
 * label stays centred, so the full-padding look is unchanged). When they do not fit, the row
 * first drops the spare width and narrows the gaps, then wraps whole tabs onto more lines, in
 * order. A tab is never elided, reordered or given less than its desired width.
 *
 * It lays out against the width it was allotted last frame (as SWrapBox does with
 * UseAllottedSize), so its desired height follows the width it really has. A single-line row (a
 * segmented strip, one control) never wraps: it asks for its whole one-line width whatever it
 * was given last frame, so a host that sizes to it gives it that room.
 */
class SAcUiTabRow final : public SPanel
{
public:
	class FSlot : public TSlotBase<FSlot>
	{
	public:
		SLATE_SLOT_BEGIN_ARGS(FSlot, TSlotBase<FSlot>)
		SLATE_SLOT_END_ARGS()

		void Construct(const FChildren& SlotOwner, FSlotArguments&& InArgs)
		{
			TSlotBase<FSlot>::Construct(SlotOwner, MoveTemp(InArgs));
		}
	};

	SLATE_BEGIN_ARGS(SAcUiTabRow)
		: _Spacing(0.0f)
		, _CompactSpacing(0.0f)
		, _SpareWidth(0.0f)
		{
			_Visibility = EVisibility::SelfHitTestInvisible;
		}
		/** The gap after each tab on a roomy line. */
		SLATE_ARGUMENT(float, Spacing)
		/** The gap after each tab once compressed, and between wrapped lines. */
		SLATE_ARGUMENT(float, CompactSpacing)
		/** The width each tab gets back on a roomy line (its padding beyond the compressed). */
		SLATE_ARGUMENT(float, SpareWidth)
	SLATE_END_ARGS()

	SAcUiTabRow();
	void Construct(const FArguments& InArgs);

	void AddTab(const TSharedRef<SWidget>& Tab);
	void ClearTabs();
	int32 NumTabs() const { return Tabs.Num(); }
	void SetSpacing(float InSpacing, float InCompactSpacing, float InSpareWidth);
	/** One line always (a segmented strip): never wrapped, and never narrower than its tabs. */
	void SetSingleLine(bool bInSingleLine);
	/**
	 * A rule along the row's foot, the line of the page the tabs open onto: across the whole row, broken under the
	 * tab at OpenTab (a tab index) when it stands on the last line. Its thickness is the brush's height. A null
	 * brush draws none.
	 */
	void SetBaseline(const FSlateBrush* Brush, int32 OpenTab);

	/** How the tabs fit the width the row was last given (Roomy before it was laid out). */
	EAcUiTabRowFit GetFit() const;

	/**
	 * Lay out tabs of these desired sizes (compressed padding) in Width: roomy if they fit with
	 * their spare width and full gaps, else compact if they fit with compressed gaps, else
	 * wrapped (or, bSingleLine, compact on one line however short Width is). A single line with room
	 * to spare fills Width, its tabs sharing it equally. A Width of 0 or less is unknown: one roomy
	 * line at its own width. Pure over its arguments.
	 */
	static FAcUiTabRowLayout Plan(TConstArrayView<FVector2D> Desired, float Width, float Spacing,
		float CompactSpacing, float SpareWidth, bool bSingleLine = false);

	/** The insert bar's width (layout units). */
	static constexpr float InsertBarWidth = 2.0f;

	/**
	 * The gap a tab dropped at Local (the row's space) lands in: on the line whose band holds Local.Y
	 * (above the first line: the first; below the last: the last; between two: the nearer), before the
	 * first tab on it whose middle is right of Local.X, else after its last. The bar stands in the gap's
	 * middle on that line (Gap is the room between two tabs), so the end of one line and the start of
	 * the next are the same gap drawn in different places. Pure over its arguments; INDEX_NONE for an
	 * empty layout.
	 */
	static FAcUiTabRowInsertPoint InsertPointAt(const FAcUiTabRowLayout& Layout, const FVector2D& Local, float Gap);

	/**
	 * The gap a tab dropped at Local (the row's space) lands in, as a tab index (0..NumTabs; a collapsed
	 * tab is skipped: the gap before the next shown tab), or INDEX_NONE with no shown tab.
	 */
	int32 FindInsertIndex(const FVector2D& Local) const;
	/** Draw the insert bar for the gap at Local (the row's space), or none (unset). */
	void SetInsertMarker(TOptional<FVector2D> Local, const FLinearColor& Color = FLinearColor::White);
	/** The gap the insert bar shows, as a tab index, or INDEX_NONE while it shows none. */
	int32 GetInsertMarkerIndex() const;

	//~ SWidget
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	virtual FChildren* GetChildren() override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

protected:
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	/** The tabs' desired sizes, in order (collapsed tabs are skipped by the caller's index map). */
	FAcUiTabRowLayout PlanFor(float Width, TArray<int32>& OutShown) const;
	/** The room between two tabs in Layout (its fit decides which spacing it used). */
	float GapFor(const FAcUiTabRowLayout& Layout) const;
	/** InsertPointAt for the row laid out at Width, with its index as a tab index. */
	FAcUiTabRowInsertPoint InsertPointFor(const FVector2D& Local, float Width) const;

	TPanelChildren<FSlot> Tabs;
	float Spacing = 0.0f;
	float CompactSpacing = 0.0f;
	float SpareWidth = 0.0f;
	bool bSingleLine = false;
	/** The width the row was allotted last frame (0: not laid out yet). */
	float AllottedWidth = 0.0f;
	/** The point (the row's space) whose gap the insert bar shows, while a drag is over the row. */
	TOptional<FVector2D> InsertMarkerPoint;
	FSlateBrush InsertMarkerBrush;
	/** The page's rule along the foot (SetBaseline), and the tab it breaks under. */
	FSlateBrush BaselineBrush;
	bool bBaseline = false;
	int32 BaselineOpenTab = INDEX_NONE;
};
