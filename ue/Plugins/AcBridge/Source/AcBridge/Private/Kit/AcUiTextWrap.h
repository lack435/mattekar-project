#pragma once

#include "Containers/Array.h"
#include "Kit/AcUiLayoutSettleSeed.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

struct FGeometry;
class SWidget;
class UScrollBox;
class UTextBlock;
class UUserWidget;
class UWidget;

/**
 * ADR 0046 kit: layout that is right on its first paint (#2468, review 26: "when first opening a UI it does a
 * re-layout across a couple frames which makes all the elements inside of it jump around").
 *
 * Two engine behaviours settle a page over several frames. A text block's AutoWrapText wraps at the width of its
 * last paint, so a new block's first frame does not wrap at all: it asks for one line, overlaps the row below it and
 * spreads out a frame later. And a scroll box shows or collapses its bar from the last frame's geometry, beside the
 * content, so the content's width changes a frame after it starts or stops scrolling. A window whose wrapping text
 * sits in a column of known width gives it that width (SetKnownWrapWidth, SetKnownWrapWidthUnder), and a scroll box
 * whose content should not move keeps its bar's room (ReserveScrollBarRoom).
 *
 * A HUD panel does this for every window without a column of known width (#2475): SettleLayout, run from the panel's
 * tick inside the paint that is about to arrange it, gives each visible wrapping text block the width it is arranged
 * at this frame, so the same paint's layout is the settled one.
 */
namespace AcUiTextWrap
{
	/**
	 * Wrap Text at Width layout units from its first paint: the column it sits in, never wider (a wider width
	 * rewraps a frame later, at the column's). AutoWrapText stays on, so a column narrower than expected still
	 * wraps (a frame late, as before). A width under one unit leaves Text as it was.
	 */
	void SetKnownWrapWidth(UTextBlock& Text, float Width);

	/**
	 * SetKnownWrapWidth on every wrapping text block at or under Root, at the width each is given: through vertical
	 * boxes (less each slot's padding), size boxes with a width override (less their padding) and borders (less
	 * theirs). A horizontal box or any other widget ends the walk: its columns are its owner's to measure.
	 */
	void SetKnownWrapWidthUnder(UWidget& Root, float Width);

	/**
	 * Keep ScrollBox's bar's room beside its content whether or not the content scrolls: the bar is hidden, not
	 * collapsed, while there is nothing to scroll (an invisible track), so the content's width never depends on its
	 * height. Builds ScrollBox's Slate widget when it has none yet; call again whenever it is rebuilt (a user
	 * widget's NativeConstruct). Returns the room the bar keeps, its slot's padding included, in layout units; 0
	 * when there is no vertical bar to keep.
	 */
	float ReserveScrollBarRoom(UScrollBox& ScrollBox);

	/** The wrap widths SettleLayout gave, held until each block has painted at its width. */
	using FSettleSeeds = TArray<FAcUiLayoutSettleSeed>;

	/**
	 * Lay Root (Owner's Slate content) out for Geometry, the geometry it paints at this frame, before it arranges its
	 * children: every visible text block in Owner's tree (nested user widgets' trees included) under Root that wraps
	 * automatically and has no wrap width of its own gets the width it is arranged at, and Root's desired sizes are
	 * computed again. A block with a width of its own (SetKnownWrapWidth) is left alone. A kit composite's own text (a
	 * confirmation's question) is Owner's too, and a wrap box that wraps at its allotted width gets that width as well
	 * (it would wrap at its last paint's, 100 units on its first), as does a kit state block's title and detail
	 * (UAcUiStateBlock::ForEachWrappingText, #2495). While seeded a block wraps at
	 * its seed alone (AutoWrapText would also take its last paint's size, which is stale for a block whose words or
	 * column changed). Earlier seeds are released first. Returns how many blocks were seeded.
	 */
	int32 SettleLayout(const UUserWidget& Owner, SWidget& Root, const FGeometry& Geometry, FSettleSeeds& InOutSeeds);

	/**
	 * Where Target is laid out under Root (laid out in Geometry) in this paint, from Root's current desired sizes:
	 * Root's children arranged, theirs in turn, down to Target. False when Target is not arranged (under a collapsed
	 * parent, or not under Root). Lay Root out first (SlatePrepass) after a change.
	 */
	bool FindArrangedGeometry(const SWidget& Root, const FGeometry& Geometry, const SWidget& Target, FGeometry& OutGeometry);

	/**
	 * Give each seeded block back to plain AutoWrapText once it has painted at its seed (a later change of column then
	 * behaves as it always did); with bAll, every block. A block that has not painted since (scrolled out of view)
	 * keeps its seed, since AutoWrapText would wrap it at a stale size. A wrap width the owner set since is kept.
	 */
	void ReleaseSettleSeeds(FSettleSeeds& Seeds, bool bAll = false);

	/** What a settle box runs on every tick: its one child, and the geometry the child is laid out in this paint. */
	using FOnSettle = TFunction<void(SWidget&, const FGeometry&)>;

	/**
	 * Content inside a box whose tick runs OnSettle. Slate ticks a widget inside its paint, after its owner's tick and
	 * before it arranges its children, so OnSettle sees the geometry this paint lays Content out in, and what it
	 * changes (after a prepass) is what the same paint shows. The box takes no hits itself. A HUD panel's outermost box
	 * is one (UAcHudPanel); so is the pre-world screen's, which is not a HUD panel (#2475 S3).
	 */
	TSharedRef<SWidget> MakeLayoutSettleBox(const TSharedRef<SWidget>& Content, FOnSettle OnSettle);
}
