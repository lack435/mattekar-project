#pragma once

#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"

struct FSlateFontInfo;

/**
 * ADR 0046 P4-8: where a chat line's speaker name is drawn and whether a point is on it. The log's
 * lines are wrapped text blocks with no per-run hit testing, so the name's extent is measured with
 * Slate's font measure, in the line's current font, each time it is asked (a Text Scale or contrast
 * change, a presentation refresh, is always reflected; nothing is cached to go stale).
 */
namespace AcChatNameHit
{
	/** The name's extent on its line's first row, in the line block's local units. */
	struct FExtent
	{
		float Left = 0.0f;
		float Right = 0.0f;
		float FirstLineHeight = 0.0f;
	};

	/**
	 * LocalPoint (the line block's local space) is on a name drawn from NameLeft to NameRight on the
	 * line's first row, FirstLineHeight tall. Empty extents are never hit.
	 */
	bool IsOnName(const FVector2D& LocalPoint, float NameLeft, float NameRight, float FirstLineHeight);

	/**
	 * The extent of Line's characters [Start, Start + Length) in Font for a block LineWidth wide; false
	 * when there is no name, or it would not stay on the first row (a name that wraps is not actionable):
	 * the word the name ends in must fit, as the line breaker keeps a word whole where it can.
	 */
	bool MeasureName(const FString& Line, int32 Start, int32 Length, const FSlateFontInfo& Font, float LineWidth,
		FExtent& OutExtent);
}
