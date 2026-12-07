#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Kit/AcUiRichTooltip.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "MattekarPlayerSettings.h"

/**
 * #2209 (ADR 0046 P4, WT-1): the world tooltip's pure units. The hover state decides which object
 * the tooltip names on an explicit clock; the content builder turns what is known about it into the
 * kit's rich tooltip lines; the placement puts the tooltip on the viewport for the player's anchor.
 * None of them touches a widget or the bridge, so the tests drive each with plain values.
 */

/**
 * Which object the world tooltip names, on an explicit clock (seconds). A new object shows after a
 * short dwell, so a pointer sweeping across the world does not flicker names; once one shows,
 * another replaces it at once. The hover pick misses for a frame now and then (it is throttled and
 * coarse), so a shown name stays through a short grace. Suppressed (the pointer over the HUD, an
 * item drag, mouse-look, Original View, out of world or the bridge lost) hides it at once.
 */
struct ACBRIDGE_API FAcWorldTooltipHover
{
	static constexpr double DwellSeconds = 0.12;
	static constexpr double GraceSeconds = 0.3;

	/** One observation: the hover pick's object (0: nothing) at Now. Returns the object to name (0: none). */
	uint32 Update(double Now, uint32 CandidateIid, bool bSuppressed);
	void Reset();
	uint32 GetShownIid() const { return ShownIid; }

private:
	uint32 ShownIid = 0u;
	uint32 PendingIid = 0u;
	double PendingSince = 0.0;
	double ShownLastSeen = 0.0;
};

/** What the world tooltip knows an object is (a fact only: no line shows it since review 17). */
enum class EAcWorldTooltipKind : uint8
{
	/** Not in this frame's object table, and no flag or item type says. */
	Unknown,
	/** The player's own character. */
	Self,
	Creature,
	Door,
	Item,
};

/** A vital's current and maximum, as an appraisal or the player's vitals give it. */
struct FAcWorldTooltipVital
{
	int32 Current = 0;
	int32 Maximum = 0;

	bool IsKnown() const { return Maximum > 0; }
};

/** Everything the world tooltip may say about one object, gathered by its domain. */
struct ACBRIDGE_API FAcWorldTooltipFacts
{
	uint32 Iid = 0u;
	/** The name the player knows it by; empty when none resolves (then the tooltip shows nothing). */
	FString Name;
	EAcWorldTooltipKind Kind = EAcWorldTooltipKind::Unknown;
	/** The object is the player's selection. */
	bool bSelected = false;
	/** The selection's last health response (only for the selection). */
	bool bHealthKnown = false;
	float HealthFraction = 0.0f;
	/** From a matching creature appraisal, or the player's own vitals for Self. */
	FAcWorldTooltipVital Health;
	FAcWorldTooltipVital Stamina;
	FAcWorldTooltipVital Mana;
	/** Its level, from a matching appraisal or, for Self, the character sheet (0: unknown, no frame). */
	int32 Level = 0;
	/** It has a level (a creature or a player): the box shows "???" until Level is known. */
	bool bLevelExpected = false;
	/** #2345: the estimated effects on it, worded for the tooltip (empty: none, or the feature is off). */
	TArray<FString> EstimatedEffects;
	/** v163: a portal's level restriction in words ("Level 180 or greater"; empty: none, or not appraised yet). */
	FText LevelRestriction;
	/** The player's level falls outside LevelRestriction (the portal will not take them). */
	bool bOutsideLevelRestriction = false;
	/** v163: the portal cannot be summoned, or recalled and linked to (its PortalBitmask, from an appraisal). */
	bool bNoSummon = false;
	bool bNoRecall = false;

	bool operator==(const FAcWorldTooltipFacts& Other) const;
	bool operator!=(const FAcWorldTooltipFacts& Other) const { return !(*this == Other); }
};

namespace AcWorldTooltipContent
{
	/**
	 * The glance tier (WT-1): the name, then for the selection "Selected" and its health, then the
	 * vitals a matching appraisal (or, for the player, the vitals) gives; then (#2345) its estimated effects under
	 * their own heading; then (v163) a portal's level restriction and whether it can be summoned or recalled. No kind line (review 17: the name says what it is). Empty when no name resolves: the tooltip never shows a raw id. No
	 * distance and no use hint.
	 */
	ACBRIDGE_API FAcUiRichTooltipContent Build(const FAcWorldTooltipFacts& Facts);
	/** A health fraction's tone: Normal from a half up, Warning from a quarter, Negative under it. */
	ACBRIDGE_API EAcUiTone HealthTone(float Fraction);
}

namespace AcWorldTooltipPlacement
{
	/** The tooltip's widest frame, in layout units (its HUD zone's width). */
	ACBRIDGE_API double GetZoneWidth();
	/** The narrowest the fixed tooltip is squeezed to before it may overlap the combat cluster. */
	inline constexpr double MinWidth = 160.0;
	/** Cursor mode: the tooltip's top-left from the pointer, below and to the right of the arrow. */
	inline const FVector2D CursorOffset(16.0, 20.0);

	/**
	 * The widest the tooltip may be on a viewport of ViewportUnits for Anchor: the zone's width, but in
	 * Bottom Right narrowed (never under MinWidth) to keep clear of the combat cluster where a narrow
	 * viewport slides the cluster under the zone (1280x720 at UI Scale 1.25).
	 */
	ACBRIDGE_API double GetMaxWidth(EAcWorldTooltipAnchor Anchor, const FVector2D& ViewportUnits);

	/**
	 * Where a tooltip of Size goes, in layout units: Bottom Right pivots at its bottom-right corner on
	 * the WorldTooltip zone (AcUiHudZones), so it grows up above the menu bar; At Cursor sits
	 * CursorOffset from the pointer, flipped to the pointer's other side at the right and bottom edges.
	 * Both are clamped inside the viewport. Off has no place (an empty box). In Bottom Right, a HUD panel
	 * the player placed over the zone (Avoid: the shown HUD panels' rects) lifts it to just above that
	 * panel, still right-aligned, so it never covers a bar.
	 */
	ACBRIDGE_API FBox2D Place(EAcWorldTooltipAnchor Anchor, const FVector2D& ViewportUnits, const FVector2D& Size,
		const FVector2D& CursorUnits, TConstArrayView<FBox2D> Avoid = TConstArrayView<FBox2D>());
}
