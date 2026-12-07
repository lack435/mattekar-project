#include "AcWorldTooltipModel.h"

#include "AcPortalGlyphs.h"
#include "AcUiHudZones.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"

static const FName GAcWorldTooltipZone(TEXT("WorldTooltip"));
/** The room the fixed tooltip keeps from the combat cluster beside it (the zones' cluster clearance). */
static constexpr double GAcWorldTooltipClusterClearance = 16.0;
/** Cursor mode: the gap from the pointer when the tooltip flips to its left or above it. */
static constexpr double GAcWorldTooltipFlipGap = 8.0;

uint32 FAcWorldTooltipHover::Update(double Now, uint32 CandidateIid, bool bSuppressed)
{
	if (bSuppressed)
	{
		Reset();
		return 0u;
	}
	if (CandidateIid == 0u)
	{
		PendingIid = 0u;
		if (ShownIid != 0u && Now - ShownLastSeen >= GraceSeconds)
		{
			ShownIid = 0u;
		}
		return ShownIid;
	}
	if (ShownIid != 0u)
	{
		// One name shows: another object replaces it at once, with no second dwell.
		ShownIid = CandidateIid;
		ShownLastSeen = Now;
		PendingIid = 0u;
		return ShownIid;
	}
	if (PendingIid != CandidateIid)
	{
		PendingIid = CandidateIid;
		PendingSince = Now;
	}
	if (Now - PendingSince >= DwellSeconds)
	{
		ShownIid = CandidateIid;
		ShownLastSeen = Now;
		PendingIid = 0u;
	}
	return ShownIid;
}

void FAcWorldTooltipHover::Reset()
{
	ShownIid = 0u;
	PendingIid = 0u;
	PendingSince = 0.0;
	ShownLastSeen = 0.0;
}

bool FAcWorldTooltipFacts::operator==(const FAcWorldTooltipFacts& Other) const
{
	const auto SameVital = [](const FAcWorldTooltipVital& Left, const FAcWorldTooltipVital& Right)
	{
		return Left.Current == Right.Current && Left.Maximum == Right.Maximum;
	};
	return Iid == Other.Iid && Name.Equals(Other.Name, ESearchCase::CaseSensitive) && Kind == Other.Kind &&
		bSelected == Other.bSelected && bHealthKnown == Other.bHealthKnown &&
		FMath::IsNearlyEqual(HealthFraction, Other.HealthFraction, 0.001f) && SameVital(Health, Other.Health) &&
		SameVital(Stamina, Other.Stamina) && SameVital(Mana, Other.Mana) && Level == Other.Level && bLevelExpected == Other.bLevelExpected &&
		EstimatedEffects == Other.EstimatedEffects && LevelRestriction.EqualTo(Other.LevelRestriction) &&
		bOutsideLevelRestriction == Other.bOutsideLevelRestriction && bNoSummon == Other.bNoSummon && bNoRecall == Other.bNoRecall;
}

EAcUiTone AcWorldTooltipContent::HealthTone(float Fraction)
{
	return Fraction >= 0.5f ? EAcUiTone::Normal : Fraction >= 0.25f ? EAcUiTone::Warning : EAcUiTone::Negative;
}

static FText AcWorldTooltipVitalText(const FAcWorldTooltipVital& Vital)
{
	return FText::Format(NSLOCTEXT("MattekarWorldTooltip", "VitalValue", "{0} / {1}"), FText::AsNumber(Vital.Current),
		FText::AsNumber(Vital.Maximum));
}

static float AcWorldTooltipVitalFraction(const FAcWorldTooltipVital& Vital)
{
	return Vital.Maximum > 0 ? FMath::Clamp(static_cast<float>(Vital.Current) / static_cast<float>(Vital.Maximum), 0.0f, 1.0f)
		: 0.0f;
}

FAcUiRichTooltipContent AcWorldTooltipContent::Build(const FAcWorldTooltipFacts& Facts)
{
	FAcUiRichTooltipContent Content;
	const FString Name = Facts.Name.TrimStartAndEnd();
	if (Name.IsEmpty())
	{
		return Content;
	}
	Content.AddTitle(FText::FromString(Name));
	if (Facts.bSelected)
	{
		Content.AddSubtitle(NSLOCTEXT("MattekarWorldTooltip", "Selected", "Selected"));
	}
	const FText HealthLabel = NSLOCTEXT("MattekarWorldTooltip", "Health", "Health");
	if (Facts.Health.IsKnown())
	{
		Content.AddRow(HealthLabel, AcWorldTooltipVitalText(Facts.Health),
			HealthTone(AcWorldTooltipVitalFraction(Facts.Health)));
	}
	else if (Facts.bSelected && Facts.bHealthKnown)
	{
		const float Fraction = FMath::Clamp(Facts.HealthFraction, 0.0f, 1.0f);
		FNumberFormattingOptions Whole;
		Whole.SetMaximumFractionalDigits(0);
		Content.AddRow(HealthLabel, FText::Format(NSLOCTEXT("MattekarWorldTooltip", "HealthPercent", "{0}%"),
			FText::AsNumber(FMath::RoundToInt(Fraction * 100.0f), &Whole)), HealthTone(Fraction));
	}
	if (Facts.Stamina.IsKnown())
	{
		Content.AddRow(NSLOCTEXT("MattekarWorldTooltip", "Stamina", "Stamina"), AcWorldTooltipVitalText(Facts.Stamina));
	}
	if (Facts.Mana.IsKnown())
	{
		Content.AddRow(NSLOCTEXT("MattekarWorldTooltip", "Mana", "Mana"), AcWorldTooltipVitalText(Facts.Mana));
	}
	if (!Facts.EstimatedEffects.IsEmpty())
	{
		// #2345: what the player's own casts are estimated to have left on it (each line says it is an estimate).
		Content.AddSection(NSLOCTEXT("MattekarWorldTooltip", "EstimatedEffects", "Estimated effects"));
		for (const FString& Line : Facts.EstimatedEffects)
		{
			Content.AddNote(FText::FromString(Line), EAcUiTone::Normal);
		}
	}
	// v163: what a portal asks of whoever uses it, as its examine lines say it.
	if (!Facts.LevelRestriction.IsEmpty())
	{
		Content.AddRow(NSLOCTEXT("MattekarWorldTooltip", "RestrictedTo", "Restricted to"), Facts.LevelRestriction,
			Facts.bOutsideLevelRestriction ? EAcUiTone::Warning : EAcUiTone::Normal);
	}
	// Badges, not words, where the glyphs loaded (the user's call: no text for these on the tooltip).
	TArray<FAcUiRichTooltipBadge> Badges;
	FAcUiRichTooltipBadge Badge;
	const bool bSummonBadge = Facts.bNoSummon && AcPortalGlyphs::NoSummon(Badge);
	if (bSummonBadge)
	{
		Badges.Add(Badge);
	}
	const bool bRecallBadge = Facts.bNoRecall && AcPortalGlyphs::NoRecall(Badge);
	if (bRecallBadge)
	{
		Badges.Add(Badge);
	}
	if ((!Facts.bNoSummon || bSummonBadge) && (!Facts.bNoRecall || bRecallBadge))
	{
		Content.AddBadges(Badges);
	}
	else if (Facts.bNoSummon || Facts.bNoRecall)
	{
		Content.AddNote(Facts.bNoSummon && Facts.bNoRecall
			? NSLOCTEXT("MattekarWorldTooltip", "NoSummonNoRecall", "Can't be summoned, recalled or linked to.")
			: Facts.bNoSummon ? NSLOCTEXT("MattekarWorldTooltip", "NoSummon", "Can't be summoned.")
			: NSLOCTEXT("MattekarWorldTooltip", "NoRecall", "Can't be recalled or linked to."), EAcUiTone::Muted);
	}
	return Content;
}

double AcWorldTooltipPlacement::GetZoneWidth()
{
	FAcUiHudZoneSlot Slot;
	AcUiHudZones::FindSlot(GAcWorldTooltipZone, AcUiHudZones::GReferenceViewport, Slot);
	return Slot.Reserved.X;
}

double AcWorldTooltipPlacement::GetMaxWidth(EAcWorldTooltipAnchor Anchor, const FVector2D& ViewportUnits)
{
	const double ZoneWidth = GetZoneWidth();
	if (Anchor != EAcWorldTooltipAnchor::BottomRight)
	{
		return ZoneWidth;
	}
	FBox2D Zone(ForceInit);
	if (!AcUiHudZones::FindReservedRect(GAcWorldTooltipZone, ViewportUnits, Zone))
	{
		return ZoneWidth;
	}
	// The combat cluster slides right on a narrow viewport; where a part of it shares the zone's rows,
	// the tooltip keeps right of it rather than over the spell bar.
	double Left = Zone.Min.X;
	for (const TCHAR* Id : {TEXT("ActionBar"), TEXT("JumpBar")})
	{
		FBox2D Cluster(ForceInit);
		if (AcUiHudZones::FindReservedRect(Id, ViewportUnits, Cluster) && Cluster.Min.Y < Zone.Max.Y &&
			Cluster.Max.Y > Zone.Min.Y)
		{
			Left = FMath::Max(Left, Cluster.Max.X + GAcWorldTooltipClusterClearance);
		}
	}
	return FMath::Clamp(Zone.Max.X - Left, MinWidth, ZoneWidth);
}

static bool AcWorldTooltipOverlaps(const FBox2D& A, const FBox2D& B)
{
	return A.Min.X < B.Max.X && B.Min.X < A.Max.X && A.Min.Y < B.Max.Y && B.Min.Y < A.Max.Y;
}

FBox2D AcWorldTooltipPlacement::Place(EAcWorldTooltipAnchor Anchor, const FVector2D& ViewportUnits, const FVector2D& Size,
	const FVector2D& CursorUnits, TConstArrayView<FBox2D> Avoid)
{
	FVector2D TopLeft = FVector2D::ZeroVector;
	if (Anchor == EAcWorldTooltipAnchor::BottomRight)
	{
		FAcUiHudZoneSlot Slot;
		if (!AcUiHudZones::FindSlot(GAcWorldTooltipZone, ViewportUnits, Slot))
		{
			return FBox2D(ForceInit);
		}
		TopLeft = AcUiHudZones::PlaceFrame(Slot, Size, ViewportUnits).Min;
		// Wider than the room right of the combat cluster (Text Scale 1.5 on a narrow viewport): the
		// cluster's zones are kept clear too, so it grows up from above the cluster instead.
		TArray<FBox2D, TInlineAllocator<16>> Keep(Avoid.GetData(), Avoid.Num());
		if (Size.X > GetMaxWidth(Anchor, ViewportUnits) + 0.01)
		{
			for (const TCHAR* Id : {TEXT("ActionBar"), TEXT("JumpBar")})
			{
				FBox2D Cluster(ForceInit);
				if (AcUiHudZones::FindReservedRect(Id, ViewportUnits, Cluster))
				{
					Keep.Add(Cluster);
				}
			}
		}
		// A HUD panel the player put over the zone: grow up from just above it instead (each lift can
		// meet another panel higher up, so at most one lift per panel). A panel it cannot clear without
		// leaving the viewport is not lifted over: on a viewport with no room it may cover that one.
		for (int32 Pass = 0; Pass < Keep.Num(); ++Pass)
		{
			const FBox2D Rect(TopLeft, TopLeft + Size);
			double Lift = TopLeft.Y;
			for (const FBox2D& Panel : Keep)
			{
				const double Above = Panel.Min.Y - GAcWorldTooltipFlipGap - Size.Y;
				if (Panel.bIsValid && Above >= 0.0 && AcWorldTooltipOverlaps(Rect, Panel))
				{
					Lift = FMath::Min(Lift, Above);
				}
			}
			if (Lift >= TopLeft.Y)
			{
				break;
			}
			TopLeft.Y = Lift;
		}
	}
	else if (Anchor == EAcWorldTooltipAnchor::AtCursor)
	{
		TopLeft = CursorUnits + CursorOffset;
		if (TopLeft.X + Size.X > ViewportUnits.X)
		{
			TopLeft.X = CursorUnits.X - GAcWorldTooltipFlipGap - Size.X;
		}
		if (TopLeft.Y + Size.Y > ViewportUnits.Y)
		{
			TopLeft.Y = CursorUnits.Y - GAcWorldTooltipFlipGap - Size.Y;
		}
	}
	else
	{
		return FBox2D(ForceInit);
	}
	TopLeft.X = FMath::Clamp(TopLeft.X, 0.0, FMath::Max(0.0, ViewportUnits.X - Size.X));
	TopLeft.Y = FMath::Clamp(TopLeft.Y, 0.0, FMath::Max(0.0, ViewportUnits.Y - Size.Y));
	return FBox2D(TopLeft, TopLeft + Size);
}
