#include "AcUiHudZones.h"

#include "AcUiWindowManagerPlacementInternal.h"
#include "Components/CanvasPanelSlot.h"
#include "Math/UnrealMathUtility.h"

// ADR 0046 section 4's HUD zones. The reserved sizes are the shipped frames measured live (ac_ui list
// rect_units, 2026-10-01: Vitals 260x131.9, Radar with its coordinates 280x304 (313.3 at Text Scale 1.5,
// so the target frame under it stays clear), the native target frame 320x130.3 with a health bar and its
// Details collapsed (#2211; its open Details grow down, capped above the world tooltip's zone), the item
// shortcuts 362x66, the spell bar 720x85, Chat 430x250) and rounded up. The vitals keep their Text Scale 1.5 height (160), so the effects indicator
// under them (#2220: two 72x28 indicators) stays clear at every Text Scale; its row is 28 tall, so the chat
// lifted at 1280x720 still clears it. The menu bar (#2225, icons #2247, Edit HUD #2304) is one row of eight
// 36-unit glyph buttons 3 units apart (309x40 at every Text Scale: its names are tooltips); the item shortcuts sit
// over it, right-aligned (the user's call, 2026-11-16: the bar's default home is the lower right, above the menu bar),
// and the world tooltip's zone over them; the world tooltip's own size (#2209: it is as tall as its lines, growing up
// from the zone's bottom) is an estimate, 148 tall. At 720 units tall its zone reaches into the target frame's (a
// documented gap: the tooltip shows only on a hover). The stacked places follow from the sizes, so a size changes in
// one place.

static const FName GAcZoneVitals(TEXT("Vitals"));
static const FName GAcZoneEffects(TEXT("Effects"));
static const FName GAcZoneEffectPins(TEXT("EffectPins"));
static const FName GAcZoneFellowship(TEXT("Fellowship"));
static const FName GAcZoneRadar(TEXT("Radar"));
static const FName GAcZoneLinkStatus(TEXT("LinkStatus"));
static const FName GAcZoneTarget(TEXT("Target"));
static const FName GAcZoneNotifications(TEXT("Notifications"));
static const FName GAcZoneChat(TEXT("Chat"));
static const FName GAcZoneActionBar(TEXT("ActionBar"));
static const FName GAcZoneItemShortcuts(TEXT("ItemShortcuts"));
static const FName GAcZoneJumpBar(TEXT("JumpBar"));
static const FName GAcZoneMenuBar(TEXT("MenuBar"));
static const FName GAcZoneWorldTooltip(TEXT("WorldTooltip"));
static const FName GAcZoneExperience(TEXT("Experience"));

/** The gap between two panels stacked in a column. */
static constexpr double GAcZoneColumnGap = 8.0;
/** The gap between the combat cluster's rows. */
static constexpr double GAcZoneClusterGap = 6.0;
/** The room the combat cluster keeps from the chat and the menu bar beside it. */
static constexpr double GAcZoneClusterClearance = 16.0;

/** The player column: the vitals frame, the effects row under it. */
static const FVector2D GAcZoneVitalsAnchor(0.015, 0.025);
static const FVector2D GAcZoneVitalsSize(260.0, 160.0);
/**
 * #2402: the vitals' Horizontal row, its three bars side by side, each its name over its numbers over the bar: as
 * wide as this at most (each bar's numbers fit at Text Scale 1.5), 96 tall (its Text Scale 1.5 height, 93, rounded up).
 */
static const FVector2D GAcZoneVitalsRowSize(426.0, 96.0);
/**
 * #2454: the vitals' Compact style, the numbers inside each bar and no name row: the stacked column and the row at their
 * Text Scale 1.5 heights (#2465: 30-unit bars, 2 apart, in a 2-unit rim; the widths are the Standard ones).
 */
static constexpr double GAcZoneVitalsCompactHeight = 98.0;
static constexpr double GAcZoneVitalsCompactRowHeight = 34.0;
static const FVector2D GAcZoneEffectsSize(260.0, 28.0);
/**
 * #2190: the pinned effects, a row of up to eight 32-unit tiles under the effects indicator. The lifted chat clears it
 * since the item shortcuts left the combat cluster (decision 4b(a)'s gap closed).
 */
static const FVector2D GAcZoneEffectPinsSize(260.0, 32.0);
/**
 * #2401: the fellowship, under the pinned effects: the room the player column has above the combat cluster at 1280x720
 * (about six members' rows, each its name over its health meter, on a plate). A fuller fellowship, each member's
 * stamina and mana meters (Edit HUD options, off by default) and Text Scale 1.5 grow it down past its zone, over the
 * cluster's left end at 1280x720; wherever the chat is lifted it reaches into it too (documented gaps: it shows only in a
 * fellowship, and Edit HUD flags the overlap).
 */
static const FVector2D GAcZoneFellowshipSize(260.0, 200.0);
/**
 * The awareness column, from the top-right corner: the radar, the link status dot in the empty top-right corner of
 * its square (#2248: the round plate leaves it free), the target under it. The dot's plate sits 2 in from the
 * corner, so it clears the plate's rim by 21 units (the compass letters ride inside the rim).
 */
static const FVector2D GAcZoneRadarSize(280.0, 316.0);
static const FVector2D GAcZoneLinkStatusSize(24.0, 24.0);
static constexpr double GAcZoneLinkStatusInset = 2.0;
/** The gap between the dot and the radar's drag grip beside it, unlocked. */
static constexpr double GAcZoneLinkStatusGripGap = 4.0;
static const FVector2D GAcZoneTargetSize(320.0, 132.0);
/** Retail's centre-screen lines, top centre. */
static const FVector2D GAcZoneNotificationsSize(600.0, 120.0);
/** The chat, bottom-left, 16 in from the corner. */
static constexpr double GAcZoneChatInset = 16.0;
static const FVector2D GAcZoneChatSize(430.0, 250.0);
/** The combat cluster, bottom centre: the action bar, the jump meter on top. */
static constexpr double GAcZoneClusterBottom = 28.0;
static const FVector2D GAcZoneActionBarSize(720.0, 108.0);
static const FVector2D GAcZoneJumpBarSize(720.0, 34.0);
/**
 * The window band keeps the bottom it had while the item shortcuts were a row of the combat cluster (their 66-unit row
 * and its 6-unit gap over the action bar): moving the shortcut bar moved no window, and at 1080 tall the band still
 * clears the chat in its corner.
 */
static constexpr double GAcZoneWindowBandClusterLift = 72.0;
/**
 * The bottom-right corner: the menu bar, the item shortcuts over it, the world tooltip over them; right-aligned. The menu
 * bar is nine 36-unit buttons 3 apart since the stance button (#7432).
 */
static const FVector2D GAcZoneMenuBarSize(348.0, 40.0);
static const FVector2D GAcZoneItemShortcutsSize(362.0, 66.0);
static const FVector2D GAcZoneWorldTooltipSize(309.0, 148.0);
/**
 * #2624: the experience bar, centred at the very bottom, two thirds of the viewport's width (#2660: or the share its
 * grip set, FAcUiHudZoneOptions) and 8 tall, 4 above the bottom edge: under everything else's bottom (the chat's 16
 * in, the menu bar's 24 margin, the cluster's 28), so it clears them at every width.
 */
static constexpr double GAcZoneExperienceHeight = 8.0;
static constexpr double GAcZoneExperienceBottom = 4.0;

static const FName GAcZonedIds[] = {GAcZoneVitals, GAcZoneEffects, GAcZoneEffectPins, GAcZoneFellowship, GAcZoneRadar, GAcZoneLinkStatus, GAcZoneTarget,
	GAcZoneNotifications, GAcZoneChat, GAcZoneActionBar, GAcZoneItemShortcuts, GAcZoneJumpBar, GAcZoneMenuBar,
	GAcZoneWorldTooltip, GAcZoneExperience};

/**
 * The vitals' reserved size: the stacked frame, or the row as wide as fits a column gap left of the notifications'
 * zone (centred at the top), up to its full width.
 */
static FVector2D AcZoneVitalsSize(const FVector2D& ViewportUnits, const FAcUiHudZoneOptions& Options)
{
	if (!Options.bVitalsHorizontal)
	{
		return Options.bVitalsCompact ? FVector2D(GAcZoneVitalsSize.X, GAcZoneVitalsCompactHeight) : GAcZoneVitalsSize;
	}
	const double Room = (ViewportUnits.X - GAcZoneNotificationsSize.X) * 0.5 - GAcZoneColumnGap -
		GAcZoneVitalsAnchor.X * ViewportUnits.X;
	return FVector2D(FMath::Max(1.0, FMath::Min(GAcZoneVitalsRowSize.X, Room)),
		Options.bVitalsCompact ? GAcZoneVitalsCompactRowHeight : GAcZoneVitalsRowSize.Y);
}

static double AcZoneClusterWidth()
{
	return FMath::Max(GAcZoneActionBarSize.X, GAcZoneJumpBarSize.X);
}

static double AcZoneClusterHeight()
{
	return GAcZoneActionBarSize.Y + GAcZoneClusterGap + GAcZoneJumpBarSize.Y;
}

/**
 * The bottom-right stack's width beside the cluster: the item shortcuts over the menu bar share the action bar's rows,
 * so the wider of the two bounds it.
 */
static double AcZoneCornerWidth()
{
	return FMath::Max(GAcZoneMenuBarSize.X, GAcZoneItemShortcutsSize.X);
}

/** The narrowest cluster centre that clears the chat at its corner, and the widest that clears the bottom-right stack. */
static double AcZoneClusterLowestCentre()
{
	return GAcZoneChatInset + GAcZoneChatSize.X + GAcZoneClusterClearance + AcZoneClusterWidth() * 0.5;
}

static double AcZoneClusterHighestCentre(double ViewportWidth)
{
	return ViewportWidth - GAcUiZoneMargin - AcZoneCornerWidth() - GAcZoneClusterClearance - AcZoneClusterWidth() * 0.5;
}

TConstArrayView<FName> AcUiHudZones::GetZonedIds()
{
	return GAcZonedIds;
}

bool AcUiHudZones::IsReservedId(FName Id)
{
	// Every zone's panel has landed (the menu bar last, #2225); a zone added ahead of its panel goes here.
	(void)Id;
	return false;
}

FName AcUiHudZones::GetHostId(FName Id)
{
	return Id == GAcZoneLinkStatus ? GAcZoneRadar : NAME_None;
}

double AcUiHudZones::GetRadarCornerReserve()
{
	return GAcZoneLinkStatusInset + GAcZoneLinkStatusSize.X + GAcZoneLinkStatusGripGap;
}

bool AcUiHudZones::IsChatLifted(const FVector2D& ViewportUnits)
{
	return AcZoneClusterLowestCentre() > AcZoneClusterHighestCentre(ViewportUnits.X);
}

double AcUiHudZones::GetClusterCentre(const FVector2D& ViewportUnits)
{
	const double Middle = ViewportUnits.X * 0.5;
	const double Highest = AcZoneClusterHighestCentre(ViewportUnits.X);
	if (!IsChatLifted(ViewportUnits))
	{
		// Centred, slid right as far as it must to clear the chat (as at 1600 units).
		return FMath::Clamp(Middle, AcZoneClusterLowestCentre(), Highest);
	}
	// The chat is above it: only the viewport's margin and the bottom-right stack bound it. Under 1146 units
	// the two meet and it keeps the margin, giving up its clearance from the stack; under 1130 it runs over
	// the item shortcuts, and under 1077 over the menu bar (the documented gap).
	return FMath::Max(GAcUiZoneMargin + AcZoneClusterWidth() * 0.5, FMath::Min(Middle, Highest));
}

bool AcUiHudZones::FindSlot(FName Id, const FVector2D& ViewportUnits, FAcUiHudZoneSlot& OutSlot,
	const FAcUiHudZoneOptions& Options)
{
	OutSlot = FAcUiHudZoneSlot();
	const FVector2D TopLeft(0.0, 0.0);
	const FVector2D TopRight(1.0, 0.0);
	const FVector2D BottomRight(1.0, 1.0);
	const FVector2D BottomCentre(0.5, 1.0);
	const auto Set = [&OutSlot](const FVector2D& Anchor, const FVector2D& Offset, const FVector2D& Alignment,
		const FVector2D& Reserved)
	{
		OutSlot = FAcUiHudZoneSlot{Anchor, Offset, Alignment, Reserved};
		return true;
	};
	const double Margin = GAcUiZoneMargin;
	// The player column stacks under the vitals as their layout makes them (#2402).
	const FVector2D VitalsSize = AcZoneVitalsSize(ViewportUnits, Options);
	if (Id == GAcZoneVitals)
	{
		return Set(GAcZoneVitalsAnchor, FVector2D::ZeroVector, TopLeft, VitalsSize);
	}
	if (Id == GAcZoneEffects)
	{
		return Set(GAcZoneVitalsAnchor, FVector2D(0.0, VitalsSize.Y + GAcZoneColumnGap), TopLeft, GAcZoneEffectsSize);
	}
	if (Id == GAcZoneEffectPins)
	{
		return Set(GAcZoneVitalsAnchor, FVector2D(0.0, VitalsSize.Y + GAcZoneColumnGap + GAcZoneEffectsSize.Y +
			GAcZoneColumnGap), TopLeft, GAcZoneEffectPinsSize);
	}
	if (Id == GAcZoneFellowship)
	{
		return Set(GAcZoneVitalsAnchor, FVector2D(0.0, VitalsSize.Y + GAcZoneColumnGap + GAcZoneEffectsSize.Y +
			GAcZoneColumnGap + GAcZoneEffectPinsSize.Y + GAcZoneColumnGap), TopLeft, GAcZoneFellowshipSize);
	}
	if (Id == GAcZoneRadar)
	{
		return Set(TopRight, FVector2D(-Margin, Margin), TopRight, GAcZoneRadarSize);
	}
	if (Id == GAcZoneLinkStatus)
	{
		return Set(TopRight, FVector2D(-(Margin + GAcZoneLinkStatusInset), Margin + GAcZoneLinkStatusInset), TopRight,
			GAcZoneLinkStatusSize);
	}
	if (Id == GAcZoneTarget)
	{
		return Set(TopRight, FVector2D(-Margin, Margin + GAcZoneRadarSize.Y + GAcZoneColumnGap), TopRight,
			GAcZoneTargetSize);
	}
	if (Id == GAcZoneNotifications)
	{
		return Set(FVector2D(0.5, 0.0), FVector2D(0.0, Margin), FVector2D(0.5, 0.0), GAcZoneNotificationsSize);
	}
	if (Id == GAcZoneChat)
	{
		// Lifted, its bottom a column gap above the cluster's top.
		const double Bottom = IsChatLifted(ViewportUnits)
			? GAcZoneClusterBottom + AcZoneClusterHeight() + GAcZoneColumnGap : GAcZoneChatInset;
		return Set(FVector2D(0.0, 1.0), FVector2D(GAcZoneChatInset, -Bottom), FVector2D(0.0, 1.0), GAcZoneChatSize);
	}
	const double ClusterOffset = GetClusterCentre(ViewportUnits) - ViewportUnits.X * 0.5;
	if (Id == GAcZoneActionBar)
	{
		return Set(BottomCentre, FVector2D(ClusterOffset, -GAcZoneClusterBottom), BottomCentre, GAcZoneActionBarSize);
	}
	if (Id == GAcZoneJumpBar)
	{
		const double Bottom = GAcZoneClusterBottom + GAcZoneActionBarSize.Y + GAcZoneClusterGap;
		return Set(BottomCentre, FVector2D(ClusterOffset, -Bottom), BottomCentre, GAcZoneJumpBarSize);
	}
	// The bottom-right stack, each a column gap over the one under it.
	const double ShortcutsBottom = Margin + GAcZoneMenuBarSize.Y + GAcZoneColumnGap;
	if (Id == GAcZoneMenuBar)
	{
		return Set(BottomRight, FVector2D(-Margin, -Margin), BottomRight, GAcZoneMenuBarSize);
	}
	if (Id == GAcZoneItemShortcuts)
	{
		return Set(BottomRight, FVector2D(-Margin, -ShortcutsBottom), BottomRight, GAcZoneItemShortcutsSize);
	}
	if (Id == GAcZoneWorldTooltip)
	{
		return Set(BottomRight, FVector2D(-Margin, -(ShortcutsBottom + GAcZoneItemShortcutsSize.Y + GAcZoneColumnGap)),
			BottomRight, GAcZoneWorldTooltipSize);
	}
	if (Id == GAcZoneExperience)
	{
		const double Width = GetExperienceWidth(Options.ExperienceWidthShare, ViewportUnits.X);
		return Set(BottomCentre, FVector2D(0.0, -GAcZoneExperienceBottom), BottomCentre,
			FVector2D(Width, GAcZoneExperienceHeight));
	}
	return false;
}

double AcUiHudZones::ClampExperienceWidthShare(double Share, double ViewportWidth)
{
	const double Wanted = FMath::IsFinite(Share) && Share > 0.0 ? Share : GExperienceDefaultWidthShare;
	// A margin clear of either edge, as every zone keeps.
	const double Widest = ViewportWidth > 1.0 ? (ViewportWidth - 2.0 * GAcUiZoneMargin) / ViewportWidth : 1.0;
	return FMath::Clamp(Wanted, GExperienceMinimumWidthShare, FMath::Max(GExperienceMinimumWidthShare, Widest));
}

double AcUiHudZones::GetExperienceWidth(double Share, double ViewportWidth)
{
	// Whole units, so the bar's ends sit on pixels at UI Scale 1.0.
	return FMath::RoundToDouble(FMath::Max(0.0, ViewportWidth) * ClampExperienceWidthShare(Share, ViewportWidth));
}

FBox2D AcUiHudZones::PlaceFrame(const FAcUiHudZoneSlot& Slot, const FVector2D& Size, const FVector2D& ViewportUnits)
{
	const FVector2D TopLeft = Slot.Anchor * ViewportUnits + Slot.Offset - Slot.Alignment * Size;
	return FBox2D(TopLeft, TopLeft + Size);
}

bool AcUiHudZones::FindReservedRect(FName Id, const FVector2D& ViewportUnits, FBox2D& OutRect,
	const FAcUiHudZoneOptions& Options)
{
	FAcUiHudZoneSlot Slot;
	if (!FindSlot(Id, ViewportUnits, Slot, Options))
	{
		OutRect = FBox2D(ForceInit);
		return false;
	}
	OutRect = PlaceFrame(Slot, Slot.Reserved, ViewportUnits);
	return true;
}

FBox2D AcUiHudZones::ComputeWindowZone(const FVector2D& ViewportUnits)
{
	double Left = 0.0;
	double Right = ViewportUnits.X;
	double ClusterTop = ViewportUnits.Y;
	FBox2D Rect(ForceInit);
	// The stacked column's band whatever the vitals' layout (#2402): a HUD option never moves a window.
	for (const FName Id : {GAcZoneVitals, GAcZoneEffects, GAcZoneEffectPins, GAcZoneFellowship})
	{
		FindReservedRect(Id, ViewportUnits, Rect);
		Left = FMath::Max(Left, Rect.Max.X);
	}
	for (const FName Id : {GAcZoneRadar, GAcZoneLinkStatus, GAcZoneTarget})
	{
		FindReservedRect(Id, ViewportUnits, Rect);
		Right = FMath::Min(Right, Rect.Min.X);
	}
	for (const FName Id : {GAcZoneActionBar, GAcZoneJumpBar})
	{
		FindReservedRect(Id, ViewportUnits, Rect);
		ClusterTop = FMath::Min(ClusterTop, Rect.Min.Y);
	}
	const double ZoneLeft = Left + GAcUiZoneMargin;
	const double ZoneRight = Right - GAcUiZoneMargin;
	const double ZoneTop = GAcUiZoneMargin;
	const double ZoneBottom = ClusterTop - GAcZoneWindowBandClusterLift - GAcUiZoneMargin;
	// A viewport too small for a band still has a (degenerate) zone at its left and top.
	return FBox2D(FVector2D(ZoneLeft, ZoneTop), FVector2D(FMath::Max(ZoneLeft, ZoneRight), FMath::Max(ZoneTop, ZoneBottom)));
}

bool AcUiHudZones::IsZonePlaceable(const FAnchors& Anchors)
{
	// A stretched slot's offsets are margins, not a size: re-anchoring it to a point would collapse it.
	return Anchors.Minimum == Anchors.Maximum;
}

bool AcUiHudZones::ApplySlot(UCanvasPanelSlot& CanvasSlot, FName Id, const FVector2D& ViewportUnits,
	const FAcUiHudZoneOptions& Options)
{
	FAcUiHudZoneSlot Slot;
	if (!IsZonePlaceable(CanvasSlot.GetAnchors()) || !FindSlot(Id, ViewportUnits, Slot, Options))
	{
		return false;
	}
	const FAnchors Anchors(static_cast<float>(Slot.Anchor.X), static_cast<float>(Slot.Anchor.Y));
	if (CanvasSlot.GetAnchors() != Anchors)
	{
		CanvasSlot.SetAnchors(Anchors);
	}
	if (!CanvasSlot.GetAlignment().Equals(Slot.Alignment, 0.0001))
	{
		CanvasSlot.SetAlignment(Slot.Alignment);
	}
	if (!CanvasSlot.GetPosition().Equals(Slot.Offset, 0.001))
	{
		CanvasSlot.SetPosition(Slot.Offset);
	}
	return true;
}
