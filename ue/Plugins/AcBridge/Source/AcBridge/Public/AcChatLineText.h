#pragma once

#include "Components/TextBlock.h"
#include "Layout/SlateRect.h"
#include "AcChatLineText.generated.h"

class FSlateTextLayout;
class SAcChatLineHighlight;
class SAcChatLineTimestampText;

/**
 * One line of Chat's log (ADR 0046 P3-27c): a text block that also shows a selection (a range of its
 * characters, drawn behind its text in color.textHighlight) and finds the character under a
 * point. Both come from a text layout built as the block's own (STextBlock's wrap rule, font, shadow, margin
 * and scale), so the highlight and the hit test agree with what the block draws.
 */
UCLASS()
class ACBRIDGE_API UAcChatLineText final : public UTextBlock
{
	GENERATED_BODY()

public:
	/**
	 * Show [Begin, End) of the line's characters as selected (Begin == End: nothing), and with bBreak the line's end
	 * too (the selection runs on to the next line, so its copy holds this line's break: a narrow mark after its last row).
	 */
	void SetSelectionRange(int32 Begin, int32 End, bool bBreak = false);
	void GetSelectionRange(int32& OutBegin, int32& OutEnd) const { OutBegin = SelectionBegin; OutEnd = SelectionEnd; }
	bool HasSelection() const { return SelectionEnd > SelectionBegin || bSelectionBreak; }
	/**
	 * The character boundary nearest ScreenPosition (absolute) on the line laid out at Geometry (its arranged
	 * place): 0 at its start to its length at its end, a point above or below its rows taking the nearest row.
	 */
	int32 FindCharacterAt(const FGeometry& Geometry, const FVector2D& ScreenPosition) const;
	/** The selection's rectangles, one per row it covers, in Geometry's local space (what the highlight paints). */
	void GetSelectionRects(const FGeometry& Geometry, TArray<FSlateRect>& OutRects) const;

	/** The line's links (#5489): each [Begin, End) of its characters, underlined in color.accent behind the text. */
	void SetLinkRanges(TArray<TPair<int32, int32>> Ranges);
	bool HasLinks() const { return !LinkRanges.IsEmpty(); }
	/** The link under ScreenPosition (absolute) on the line laid out at Geometry, by its painted rows; INDEX_NONE off every link. */
	int32 FindLinkAt(const FGeometry& Geometry, const FVector2D& ScreenPosition) const;
	/** Every link's row rectangles, in Geometry's local space (what the underline paints along their bottoms). */
	void GetLinkRects(const FGeometry& Geometry, TArray<FSlateRect>& OutRects) const;

	/** #7805: the line's first Length characters are its timestamp, drawn muted (0: none). */
	void SetTimestampLength(int32 Length);
	int32 GetTimestampLength() const { return TimestampLength; }
	/** The timestamp's rectangle on its first row, in Geometry's local space; false with none. */
	bool GetTimestampRect(const FGeometry& Geometry, FSlateRect& OutRect) const;

	void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	/** The line laid out as its block lays it out at Geometry (rebuilt when the text, font, width or scale change). */
	const FSlateTextLayout* LayOut(const FGeometry& Geometry) const;
	/** The flat character offset of the layout's line LineIndex, offset Offset (the layout splits at line breaks). */
	int32 ToFlatOffset(int32 LineIndex, int32 Offset) const;
	/** [Begin, End) of the laid-out line as one rectangle per row it covers, in Geometry's local space. */
	void AddRangeRects(const FSlateTextLayout& Laid, int32 Begin, int32 End, TArray<FSlateRect>& OutRects) const;

	TArray<TPair<int32, int32>> LinkRanges;
	int32 TimestampLength = 0;
	int32 SelectionBegin = 0;
	int32 SelectionEnd = 0;
	bool bSelectionBreak = false;
	TSharedPtr<SAcChatLineHighlight> Highlight;
	TSharedPtr<SAcChatLineTimestampText> TimestampText;
	mutable TSharedPtr<FSlateTextLayout> Layout;
	/** What Layout was built from (LayOut rebuilds when any differs). */
	mutable FString LayoutText;
	mutable FSlateFontInfo LayoutFont;
	mutable FVector2D LayoutShadowOffset = FVector2D::ZeroVector;
	mutable float LayoutWrapWidth = -1.0f;
	mutable float LayoutScale = 0.0f;
	/** Each layout line's first character in the flat text (FTextRange::CalculateLineRangesFromString). */
	mutable TArray<int32> LayoutLineStarts;
};
