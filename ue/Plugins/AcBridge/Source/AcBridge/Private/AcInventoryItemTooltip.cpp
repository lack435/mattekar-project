// ADR 0046 P3-14 / P3-14c: an owned item's rich tooltip, which replaced the Inventory's details pane (and, #2321, a Vendor row's; #2325, a loot slot's).
// It follows the retail examine panel's order (re/offsets/item-examine-panel.md): the item's name and
// what it is, its value and make, its weapon and armor numbers in the panel's words and colours, its
// spells and the enchantments on it, what it takes to wield and use, its inscription, whether more is on
// its way, and then, in a column of its own, how it compares with what it would replace (#3174; only with Settings >
// Interface's Item Comparisons on, off by default). A tall
// one reads in two or three columns. Holding Ctrl shows its full detail (review F4): each listed spell's
// description under its row; without Ctrl a muted last line of the item's own says so when it would add
// something, "Ctrl" in the accent as a key is on an item slot. Every state fits the screen it
// shows on (#2238): columns grow to the room, narrow for one more, and full detail that still does not
// fit shortens its spell descriptions, then leaves them out.

#include "AcInventoryWidget.h"
#include "AcCantripTier.h"
#include "AcCharacterModel.h"
#include "AcHoverCardBuilder.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcItemExamineLines.h"
#include "AcItemTooltipText.h"
#include "AcShellGamepad.h"
#include "AcSpellIconArt.h"
#include "AcMagicModel.h"
#include "AcTooltipWidget.h"
#include "AcUiTheme.h"
#include "Kit/AcUiRichTooltip.h"
#include "AcUiPresentation.h"
#include "AcVendorWidgetParts.h"
#include "MattekarPlayerSettings.h"
#include "ac_bridge_protocol.h"

#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace AcInventoryItemTooltip
{
	using AcItemExamineLines::FContext;
	using AcItemExamineLines::MaxSpellRows;
	using AcItemExamineLines::MaxEnchantmentRows;
	using AcItemExamineLines::ProtectionLabel;
	using AcItemExamineLines::AppendBasics;
	using AcItemExamineLines::AppendWeapon;
	using AcItemExamineLines::AppendArmor;
	using AcItemExamineLines::AppendMagic;
	using AcItemExamineLines::AppendRequirements;
	using AcItemExamineLines::AppendUsage;
	using AcItemExamineLines::AppendUse;
	using AcItemExamineLines::AppendProperties;

	// How many of a comparison's changes are shown before "and N more changes".
	static constexpr int32 MaxComparisonRows = 6;
	// A column taller than this many rows at Text Scale 1.0 (the same height at any scale) starts another,
	// up to CompactColumns: the everyday tooltip stays compact. Past that, columns grow to the screen's
	// room, up to MaxColumns (#2238).
	static constexpr double CompactRowBudget = 34.0;
	static constexpr int32 CompactColumns = 3;
	static constexpr int32 MaxColumns = 4;
	// The narrowest a column's measure goes (before Text Scale) to fit one more beside it: about 45
	// characters, still a readable line (the kit's own is 360, about 56). Four columns fit a 1920x1080
	// screen at Text Scale 1.5.
	static constexpr float MinColumnMeasure = 290.0f;
	// Fallback floor when even MinColumnMeasure cannot fit a tall full-detail tooltip vertically on a small screen.
	static constexpr float FallbackMinColumnMeasure = 230.0f;
	/**
	 * Full detail that does not fit the screen shortens every spell's description to this many lines
	 * (-1: whole), the first step that fits; past the last, the descriptions keep one line from the top
	 * (the item's own spells, then the enchantments on it) as far down the list as fits, and the rest are
	 * left out (#2238).
	 */
	static constexpr int32 DescriptionLineSteps[] = {-1, 3, 2, 1};

	/** One group of lines (AcItemExamineLines::FLines); the builder joins them with rules and decides where a second column starts. */
	struct FBlock : AcItemExamineLines::FLines
	{
		/**
		 * The comparison, the last block, which takes the last column (the second when the tooltip fits
		 * the budget in one) alone, the item's own lines split evenly before it, wherever that fits; else
		 * it follows them in the last column (#3174).
		 */
		bool bComparison = false;
		/** Status notes follow the line before them without a rule. */
		bool bNoRule = false;
	};

	// ADR 0017 P9b2: the comparison's label for a stat. The model owns presence, value and format; the
	// tooltip owns the label, so the readout and the comparison can never describe different stats.
	// Empty: the stat is not compared (an id, a requirement kind, a count folded elsewhere).
	static FText StatLabel(EAcComparableStat StatId)
	{
		switch (StatId)
		{
		case EAcComparableStat::Value3: return LOCTEXT("StatMana", "Mana");
		case EAcComparableStat::Value5: return LOCTEXT("StatSpellcraft", "Spellcraft");
		case EAcComparableStat::Value6: return LOCTEXT("StatArcaneLore", "Arcane Lore");
		case EAcComparableStat::Value7: return LOCTEXT("StatActivationSkill", "Activation skill");
		case EAcComparableStat::Value9: return LOCTEXT("StatGems", "Gems");
		case EAcComparableStat::ArmorLevel: return LOCTEXT("StatArmorLevel", "Armor level");
		case EAcComparableStat::WeaponDamage: return LOCTEXT("StatDamage", "Damage");
		case EAcComparableStat::WeaponTime: return LOCTEXT("StatSpeed", "Speed");
		case EAcComparableStat::DamageVariance: return LOCTEXT("StatVariance", "Variance");
		case EAcComparableStat::DamageMod: return LOCTEXT("StatDamageMod", "Damage modifier");
		case EAcComparableStat::WeaponOffense: return LOCTEXT("StatAttack", "Attack bonus");
		case EAcComparableStat::WeaponDefense: return LOCTEXT("StatDefense", "Melee defense bonus");
		case EAcComparableStat::ItemValue: return LOCTEXT("StatValue", "Value");
		case EAcComparableStat::Encumbrance: return LOCTEXT("StatBurden", "Burden");
		case EAcComparableStat::Workmanship: return LOCTEXT("StatWorkmanship", "Workmanship");
		default:
			if (StatId >= EAcComparableStat::ArmorMod0 && StatId <= EAcComparableStat::ArmorMod7)
			{
				return ProtectionLabel(static_cast<int32>(StatId) - static_cast<int32>(EAcComparableStat::ArmorMod0));
			}
			return FText::GetEmpty();
		}
	}

	/** The order changes are listed in: what decides a fight first, bookkeeping last. */
	static int32 ComparisonPriority(EAcComparableStat StatId)
	{
		static const EAcComparableStat Order[] = {
			EAcComparableStat::ArmorLevel, EAcComparableStat::WeaponDamage, EAcComparableStat::DamageMod,
			EAcComparableStat::WeaponOffense, EAcComparableStat::WeaponDefense, EAcComparableStat::WeaponTime,
			EAcComparableStat::DamageVariance, EAcComparableStat::ArmorMod0, EAcComparableStat::ArmorMod1,
			EAcComparableStat::ArmorMod2, EAcComparableStat::ArmorMod4, EAcComparableStat::ArmorMod3,
			EAcComparableStat::ArmorMod5, EAcComparableStat::ArmorMod6, EAcComparableStat::ArmorMod7,
			EAcComparableStat::Value3, EAcComparableStat::Value5, EAcComparableStat::Value6,
			EAcComparableStat::Value7, EAcComparableStat::Value9, EAcComparableStat::Encumbrance,
			EAcComparableStat::Workmanship, EAcComparableStat::ItemValue,
		};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Order); ++Index)
		{
			if (Order[Index] == StatId)
			{
				return Index;
			}
		}
		return UE_ARRAY_COUNT(Order);
	}

	/** A change is better when it grows the stat; speed, variance and burden are better smaller; value is neither. */
	static EAcUiTone DeltaTone(EAcComparableStat StatId, double Delta)
	{
		if (FMath::IsNearlyZero(Delta) || StatId == EAcComparableStat::ItemValue)
		{
			return EAcUiTone::Normal;
		}
		const bool bSmallerIsBetter = StatId == EAcComparableStat::WeaponTime ||
			StatId == EAcComparableStat::DamageVariance || StatId == EAcComparableStat::Encumbrance;
		return (Delta > 0.0) != bSmallerIsBetter ? EAcUiTone::Positive : EAcUiTone::Negative;
	}

	/**
	 * One stat's change from the occupant to this item, in the unit its row reads in: percentage points
	 * for the multipliers, armor for a protection (armor level x modifier, when both have a level).
	 * Returns the change and writes its words.
	 */
	static double StatDelta(const FAcComparableStatDesc& Desc, const FAcUiInventoryDetail& Self,
		const FAcUiInventoryDetail& Other, FText& OutWords)
	{
		const double Mine = Desc.Value(Self);
		const double Theirs = Desc.Value(Other);
		double Delta = Mine - Theirs;
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = 0;
		Options.MaximumFractionalDigits = 0;
		FText Unit = FText::GetEmpty();
		switch (Desc.StatId)
		{
		case EAcComparableStat::DamageMod:
		case EAcComparableStat::WeaponOffense:
		case EAcComparableStat::DamageVariance:
			Delta = FMath::RoundToDouble(Delta * 100.0);
			Unit = LOCTEXT("DeltaPercentUnit", "%");
			break;
		case EAcComparableStat::WeaponDefense:
			Delta = FMath::RoundToDouble(Delta * 1000.0) / 10.0;
			Options.MinimumFractionalDigits = 1;
			Options.MaximumFractionalDigits = 1;
			Unit = LOCTEXT("DeltaPercentUnit", "%");
			break;
		default:
			if (Desc.Kind == FAcComparableStatDesc::EKind::ArmorMod)
			{
				if (Self.HasAppraisalField(AcAppraisalField::ArmorLevel) && Other.HasAppraisalField(AcAppraisalField::ArmorLevel))
				{
					Delta = FMath::RoundToDouble(Self.ArmorLevel * FMath::Min(Mine, 2.0) - Other.ArmorLevel * FMath::Min(Theirs, 2.0));
				}
				else
				{
					Options.MinimumFractionalDigits = 2;
					Options.MaximumFractionalDigits = 2;
				}
			}
			else if (Desc.bFloat)
			{
				Options.MinimumFractionalDigits = 2;
				Options.MaximumFractionalDigits = 2;
			}
			else
			{
				Delta = FMath::RoundToDouble(Delta);
			}
			break;
		}
		const FText Magnitude = FText::Format(LOCTEXT("DeltaMagnitude", "{0}{1}"),
			FText::AsNumber(FMath::Abs(Delta), &Options), Unit);
		OutWords = Delta >= 0.0 ? FText::Format(LOCTEXT("DeltaPlus", "+{0}"), Magnitude)
			: FText::Format(LOCTEXT("DeltaMinus", "-{0}"), Magnitude);
		const double Shown = Options.MaximumFractionalDigits > 0
			? FMath::RoundToDouble(Delta * FMath::Pow(10.0, Options.MaximumFractionalDigits)) : Delta;
		return FMath::IsNearlyZero(Shown) ? 0.0 : Delta;
	}

	static void AppendHeader(const FContext& Context, FAcUiRichTooltipContent& Out)
	{
		const FAcUiInventoryItem& Item = Context.Item;
		// #8221: Color Items by Cantrip names the item in its best cantrip's colour, as its slots glow.
		const FName TitleColor = Context.Domain ? AcCantripTier::TitleColorToken(Context.Domain->GetLootTier(Item)) : NAME_None;
		Out.AddTitle(Item.Name.IsEmpty() ? LOCTEXT("UnknownItem", "Unknown item") : FText::FromString(Item.Name), TitleColor);
		if (Item.bWielded)
		{
			const FText Where = AcInventoryHelpers::EquipmentSlotLabel(Item.CurrentWieldLocation);
			Out.AddSubtitle(Where.IsEmpty() ? LOCTEXT("Wielded", "Wielded")
				: FText::Format(LOCTEXT("WieldedOn", "Wielded: {0}"), Where));
		}
		if (Item.MaxStackSize > 1)
		{
			Out.AddSubtitle(FText::Format(LOCTEXT("StackOf", "Stack of {0} (holds {1})"),
				FText::AsNumber(FMath::Max(1, Item.StackSize)), FText::AsNumber(Item.MaxStackSize)));
		}
	}


	/**
	 * Where each column after the first starts, for pieces of Heights split into Columns columns
	 * as evenly as they go (the tallest column as short as it can be; the earliest such split).
	 * Never splits the title from the item's basics (no column starts at piece 1). Fewer columns
	 * when there are too few pieces. OutTallest: the tallest column's height.
	 */
	static TArray<int32> BalancedBreaks(const TArray<double>& Heights, int32 Columns, double& OutTallest)
	{
		const int32 Count = Heights.Num();
		TArray<double> Prefix;
		Prefix.Add(0.0);
		for (const double Height : Heights)
		{
			Prefix.Add(Prefix.Last() + Height);
		}
		OutTallest = Prefix.Last();
		if (Columns < 2)
		{
			return {};
		}
		// Tallest[C][N]: the shortest tallest column the first N pieces make in C columns; From: where its last starts.
		constexpr double Unreachable = TNumericLimits<double>::Max();
		TArray<TArray<double>> Tallest;
		TArray<TArray<int32>> From;
		Tallest.SetNum(Columns + 1);
		From.SetNum(Columns + 1);
		for (int32 Column = 0; Column <= Columns; ++Column)
		{
			Tallest[Column].Init(Unreachable, Count + 1);
			From[Column].Init(INDEX_NONE, Count + 1);
		}
		for (int32 End = 1; End <= Count; ++End)
		{
			Tallest[1][End] = Prefix[End];
		}
		for (int32 Column = 2; Column <= Columns; ++Column)
		{
			for (int32 End = Column; End <= Count; ++End)
			{
				for (int32 Start = FMath::Max(2, Column - 1); Start < End; ++Start)
				{
					if (Tallest[Column - 1][Start] == Unreachable)
					{
						continue;
					}
					const double Taller = FMath::Max(Tallest[Column - 1][Start], Prefix[End] - Prefix[Start]);
					if (Taller < Tallest[Column][End])
					{
						Tallest[Column][End] = Taller;
						From[Column][End] = Start;
					}
				}
			}
		}
		if (Tallest[Columns][Count] == Unreachable)
		{
			return BalancedBreaks(Heights, Columns - 1, OutTallest);
		}
		OutTallest = Tallest[Columns][Count];
		TArray<int32> Breaks;
		int32 End = Count;
		for (int32 Column = Columns; Column >= 2; --Column)
		{
			End = From[Column][End];
			Breaks.Insert(End, 0);
		}
		return Breaks;
	}

	/**
	 * BalancedBreaks, with the comparison (the pieces from Comparison on; INDEX_NONE when there is none) in a
	 * column of its own, the item's own pieces split as evenly as they go into the columns before it (#3174).
	 */
	static TArray<int32> ColumnBreaks(const TArray<double>& Heights, int32 Columns, int32 Comparison, double& OutTallest)
	{
		if (Comparison <= 0 || Columns < 2)
		{
			return BalancedBreaks(Heights, Columns, OutTallest);
		}
		double Compared = 0.0;
		for (int32 Index = Comparison; Index < Heights.Num(); ++Index)
		{
			Compared += Heights[Index];
		}
		TArray<int32> Breaks = BalancedBreaks(TArray<double>(Heights.GetData(), Comparison), Columns - 1, OutTallest);
		Breaks.Add(Comparison);
		OutTallest = FMath::Max(OutTallest, Compared);
		return Breaks;
	}

	/** A run of one block's lines no column starts inside. */
	struct FPiece
	{
		const FBlock* Block = nullptr;
		int32 Begin = 0;
		int32 End = 0;
	};

	/** How many columns the room's width holds, each at least MinMeasure wide (one at least). */
	static int32 ColumnsThatFit(double RoomWidth, float TextScale, float MinMeasure = MinColumnMeasure)
	{
		const double Spacing = UAcUiRichTooltip::GetColumnSpacing();
		const double Floor = MinMeasure * TextScale;
		int32 Columns = 1;
		while (Columns < MaxColumns && (Columns + 1) * Floor + Columns * Spacing <= RoomWidth)
		{
			++Columns;
		}
		return Columns;
	}

	/** Each column's measure (layout units) when Columns of them share the room's width: the kit's own when it fits. */
	static float MeasureFor(int32 Columns, double RoomWidth)
	{
		const double Spacing = UAcUiRichTooltip::GetColumnSpacing();
		return static_cast<float>(FMath::Max(1.0, FMath::Min<double>(UAcUiRichTooltip::GetDefaultColumnWidth(),
			(RoomWidth - (Columns - 1) * Spacing) / Columns)));
	}

	/** Each piece's height at Measure (layout units): its lines, and a block's rule once, at its start. */
	static TArray<double> PieceHeights(const TArray<FPiece>& Pieces, float Measure)
	{
		FAcUiRichTooltipLine Rule;
		Rule.Kind = EAcUiRichTooltipLineKind::Separator;
		const double RuleHeight = UAcUiRichTooltip::MeasureLineHeight(Rule, Measure);
		TArray<double> Heights;
		for (int32 Index = 0; Index < Pieces.Num(); ++Index)
		{
			const FPiece& Piece = Pieces[Index];
			const TArray<FAcUiRichTooltipLine>& Lines = Piece.Block->Content.Lines;
			double Height = Index > 0 && Piece.Begin == 0 && !Piece.Block->bNoRule &&
				Lines[0].Kind != EAcUiRichTooltipLineKind::Section ? RuleHeight : 0.0;
			for (int32 Line = Piece.Begin; Line < Piece.End; ++Line)
			{
				Height += UAcUiRichTooltip::MeasureLineHeight(Lines[Line], Measure);
			}
			Heights.Add(Height);
		}
		return Heights;
	}

	/**
	 * Join the blocks in order with a rule between groups (a section heading is its own divider), in as
	 * few columns as fit (#2238). The everyday height first: one column, or two from the comparison,
	 * while the whole is no taller than CompactRowBudget rows; else the most even split into two, then
	 * three, the comparison (last) in a column of its own wherever some way fits so (#3174). Past that, the screen's room: three columns as tall as Room.Y, then more, up to as many as
	 * its width holds (narrowed to MinColumnMeasure for one more). A block may split at its break
	 * points. bOutFits: the result fits Room; when nothing does, the most columns the width holds.
	 */
	static FAcUiRichTooltipContent Assemble(const TArray<FBlock>& Blocks, const FVector2D& Room, bool& bOutFits)
	{
		TArray<FPiece> Pieces;
		for (const FBlock& Block : Blocks)
		{
			int32 Begin = 0;
			for (const int32 BreakPoint : Block.BreakPoints)
			{
				if (BreakPoint > Begin && BreakPoint < Block.Content.Lines.Num())
				{
					Pieces.Add({&Block, Begin, BreakPoint});
					Begin = BreakPoint;
				}
			}
			if (Begin < Block.Content.Lines.Num())
			{
				Pieces.Add({&Block, Begin, Block.Content.Lines.Num()});
			}
		}
		const float TextScale = FMath::Max(0.1f, AcUiPresentation::GetTextScale());
		const int32 WidthColumns = ColumnsThatFit(Room.X, TextScale);
		const int32 FallbackWidthColumns = ColumnsThatFit(Room.X, TextScale, FallbackMinColumnMeasure);
		FAcUiRichTooltipLine Row;
		const double CompactHeight = FMath::Min(Room.Y,
			CompactRowBudget * UAcUiRichTooltip::MeasureLineHeight(Row, MeasureFor(1, Room.X)) / TextScale);

		// The comparison comes last (#3174). Every way below first gives it a column of its own; only a
		// tooltip that fits no way like that lets it follow the item's own lines in the last column.
		const int32 Comparison = Pieces.IndexOfByPredicate([](const FPiece& Piece) { return Piece.Block->bComparison; });
		TArray<int32> Breaks;
		float Measure = MeasureFor(1, Room.X);
		bOutFits = false;
		const auto BuildContent = [&Pieces, TextScale](const TArray<int32>& CandidateBreaks, float CandidateMeasure)
		{
			FAcUiRichTooltipContent Built;
			for (int32 Index = 0; Index < Pieces.Num(); ++Index)
			{
				const FPiece& Piece = Pieces[Index];
				const TArray<FAcUiRichTooltipLine>& Lines = Piece.Block->Content.Lines;
				if (Index > 0 && CandidateBreaks.Contains(Index))
				{
					Built.AddColumnBreak();
				}
				else if (Index > 0 && Piece.Begin == 0 && !Piece.Block->bNoRule &&
					Lines[0].Kind != EAcUiRichTooltipLineKind::Section)
				{
					Built.AddSeparator();
				}
				Built.Lines.Append(Lines.GetData() + Piece.Begin, Piece.End - Piece.Begin);
			}
			// A narrowed measure travels with the lines, before Text Scale; the kit's own stays implicit.
			Built.ColumnMeasure = CandidateMeasure < UAcUiRichTooltip::GetDefaultColumnWidth() - 0.5f
				? CandidateMeasure / TextScale : 0.0f;
			return Built;
		};
		// The everyday height in up to CompactColumns, then the room's from CompactColumns on (taller
		// columns before more of them, never fewer: two near the screen's height read worse than three).
		// Narrower fallback columns (down to FallbackMinColumnMeasure) are only tried after every normal-width
		// layout (including Comparison folded into the last column) fails to fit vertically.
		const int32 Compact = FMath::Min(CompactColumns, WidthColumns);
		FAcUiRichTooltipContent Accepted;
		const auto TryColumns = [&](int32 OwnColumn, double Budget, int32 MinColumns, int32 MaxPassColumns)
		{
			for (int32 Columns = MinColumns; Columns <= MaxPassColumns && !bOutFits; ++Columns)
			{
				const float Candidate = MeasureFor(Columns, Room.X);
				double Tallest = 0.0;
				TArray<int32> Split = ColumnBreaks(PieceHeights(Pieces, Candidate), Columns, OwnColumn, Tallest);
				if (Split.Num() != Columns - 1 || Tallest > Budget)
				{
					continue;
				}
				float ChosenMeasure = Candidate;
				TArray<int32> ChosenBreaks = MoveTemp(Split);
				if (Columns == 1 && Comparison > 0 && WidthColumns >= 2)
				{
					// Short enough for one: the comparison reads beside what it compares.
					ChosenMeasure = MeasureFor(2, Room.X);
					ChosenBreaks = {Comparison};
				}
				FAcUiRichTooltipContent Built = BuildContent(ChosenBreaks, ChosenMeasure);
				// Verify the actual laid-out Slate height and width against Room before accepting.
				if (Room.X > 0.0 && Room.Y > 0.0)
				{
					const FVector2D LaidOut = UAcUiRichTooltip::MeasureContentSize(Built);
					if (LaidOut.Y > 0.0 && (LaidOut.X > Room.X || LaidOut.Y > Room.Y))
					{
						continue;
					}
				}
				bOutFits = true;
				Measure = ChosenMeasure;
				Breaks = MoveTemp(ChosenBreaks);
				Accepted = MoveTemp(Built);
			}
		};
		for (const int32 OwnColumn : {Comparison, static_cast<int32>(INDEX_NONE)})
		{
			for (const double Budget : {CompactHeight, Room.Y})
			{
				const bool bCompactPass = Budget == CompactHeight;
				TryColumns(OwnColumn, Budget, bCompactPass ? 1 : Compact, bCompactPass ? Compact : WidthColumns);
				if (bOutFits)
				{
					break;
				}
			}
			if (bOutFits || Comparison == INDEX_NONE)
			{
				break;
			}
		}
		if (!bOutFits && FallbackWidthColumns > WidthColumns)
		{
			for (const int32 OwnColumn : {Comparison, static_cast<int32>(INDEX_NONE)})
			{
				TryColumns(OwnColumn, Room.Y, WidthColumns + 1, FallbackWidthColumns);
				if (bOutFits || Comparison == INDEX_NONE)
				{
					break;
				}
			}
		}
		if (bOutFits)
		{
			return Accepted;
		}
		double Tallest = 0.0;
		Measure = MeasureFor(FallbackWidthColumns, Room.X);
		Breaks = BalancedBreaks(PieceHeights(Pieces, Measure), FallbackWidthColumns, Tallest);
		return BuildContent(Breaks, Measure);
	}
}

FAcUiRichTooltipContent UAcInventoryWidget::BuildItemTooltip(int64 Iid, bool bFullDetail, const FText& PlaceWarning) const
{
	FAcUiInventoryItem Item;
	if (BoundModel == nullptr || !BoundModel->FindItem(Iid, Item))
	{
		return FAcUiRichTooltipContent();
	}
	// #2403: while a vendor is open, what it pays for the item (or why it won't buy it) under the title:
	// the Inventory is where the player sells from.
	FAcUiRichTooltipContent TradeLines;
	FAcUiVendorItem Offer;
	if (BoundModel->FindVendorItem(Iid, true, Offer))
	{
		const int64 PyrealDid = AcVendorWidgetParts::FindCurrencyIconDid(*BoundModel, AcInventoryHelpers::PyrealWcid);
		TradeLines = AcVendorWidgetParts::TradeLines(Offer, true, BoundModel->GetVendor(),
			PyrealDid > 0 ? ResolveItemIcon(PyrealDid, false) : nullptr);
	}
	return BuildTooltipFor(Item, bFullDetail, PlaceWarning, TradeLines, false, FText::GetEmpty());
}

FAcUiRichTooltipContent UAcInventoryWidget::BuildVendorItemTooltip(const FAcUiVendorItem& VendorItem,
	const FAcUiRichTooltipContent& TradeLines, bool bFullDetail) const
{
	if (BoundModel == nullptr)
	{
		return FAcUiRichTooltipContent();
	}
	FAcUiInventoryItem Item;
	FAcUiVendorItem Goods;
	if (!BoundModel->FindVendorGoods(VendorItem.Iid, Goods))
	{
		return FAcUiRichTooltipContent();
	}
	// What the vendor's list says of it; the rest comes with its appraisal.
	Item = AcVendorWidgetParts::ArtItem(Goods);
	Item.Name = Goods.Name;
	return BuildTooltipFor(Item, bFullDetail, FText::GetEmpty(), TradeLines, true, FText::GetEmpty());
}

FAcUiRichTooltipContent UAcInventoryWidget::BuildExternalItemTooltip(int64 Iid, const FText& ActionHint, bool bFullDetail) const
{
	FAcUiInventoryItem Item;
	if (BoundModel == nullptr || !BoundModel->IsOpenExternalItem(Iid) || !BoundModel->FindExternalItem(Iid, Item))
	{
		return FAcUiRichTooltipContent();
	}
	return BuildTooltipFor(Item, bFullDetail, FText::GetEmpty(), FAcUiRichTooltipContent(), true, ActionHint);
}

FAcUiRichTooltipContent UAcInventoryWidget::BuildTradeItemTooltip(int64 Iid, bool bFullDetail) const
{
	FAcUiInventoryItem Item;
	if (BoundModel == nullptr || !BoundModel->FindTradeItem(Iid, Item))
	{
		return FAcUiRichTooltipContent();
	}
	return BuildTooltipFor(Item, bFullDetail, FText::GetEmpty(), FAcUiRichTooltipContent(), true, FText::GetEmpty());
}

FAcUiRichTooltipContent UAcInventoryWidget::BuildTooltipFor(const FAcUiInventoryItem& Item, bool bFullDetail,
	const FText& PlaceWarning, const FAcUiRichTooltipContent& TradeLines, bool bHoverAppraised, const FText& ActionHint) const
{
	using namespace AcInventoryItemTooltip;
	const int64 Iid = Item.Iid;
	FAcUiInventoryDetail Detail;
	const bool bHaveDetail = BoundModel->GetItemDetail(Iid, Detail);
	// The Value row carries the Pyreal's icon, as every price does (ADR 0046 section 9).
	const int64 PyrealDid = AcVendorWidgetParts::FindCurrencyIconDid(*BoundModel, AcInventoryHelpers::PyrealWcid);
	UTexture2D* PyrealIcon = PyrealDid > 0 ? ResolveItemIcon(PyrealDid, false) : nullptr;
	FContext Context{Item, bHaveDetail ? &Detail : nullptr, PyrealIcon,
		Domain != nullptr ? Domain->GetMagicModel() : nullptr,
		Domain != nullptr ? Domain->GetCharacterModel() : nullptr, Domain, bFullDetail};
	if (AcUiTheme::UsesHoverCardLayout())
	{
		const FAcUiItemArt HeadIcon = AcInventoryHelpers::ItemArt(Item,
			[this](int64 Did, bool bRequired) { return ResolveItemIcon(Did, bRequired); }, GetIconLoader());
		AcHoverCardBuilder::FItemStatus Status;
		Status.bHoverAppraised = bHoverAppraised;
		Status.bRequestPending = Domain != nullptr && Domain->IsDetailRequestPending(Iid);
		Status.bRequestAbandoned = Domain != nullptr && Domain->IsDetailRequestAbandoned(Iid);
		Status.bRequestWaiting = Domain != nullptr && Domain->IsDetailRequestWaiting(Iid);
		Status.PlaceWarning = PlaceWarning;
		Status.ActionHint = ActionHint;
		Status.AvailableRoom = UAcTooltipWidget::GetRichTooltipRoom(*this);
		return AcHoverCardBuilder::BuildItemCard(Context, HeadIcon, TradeLines, Status,
			[this](int64 Did, bool bRequired) { return ResolveItemIcon(Did, bRequired); });
	}
	// #2238: the tooltip fits the screen it shows on; a description is shortened at the narrowest
	// measure the columns may take there.
	const FVector2D Room = UAcTooltipWidget::GetRichTooltipRoom(*this);
	Context.DescriptionMeasure = MeasureFor(ColumnsThatFit(Room.X, FMath::Max(0.1f, AcUiPresentation::GetTextScale())), Room.X);

	// The listed spells, the item's own first (AppendMagic's caps): the ranks a step keeps descriptions by.
	int32 EnchantmentsListed = 0;
	if (bHaveDetail)
	{
		for (const int64 Listed : Detail.Spells)
		{
			const bool bEnchantment = (static_cast<uint32>(Listed) & 0x80000000u) != 0u;
			Context.OwnListed += bEnchantment ? 0 : 1;
			EnchantmentsListed += bEnchantment ? 1 : 0;
		}
		Context.OwnListed = FMath::Min(Context.OwnListed, MaxSpellRows);
		EnchantmentsListed = FMath::Min(EnchantmentsListed, MaxEnchantmentRows);
	}
	/** The tooltip with descriptions of Lines lines (-1 whole) for the first Kept listed spells (-1 all). */
	const auto Build = [&](int32 Lines, int32 Kept, bool& bOutFits, bool& bOutHasSpellDescription)
	{
		Context.DescriptionLines = Lines;
		Context.DescriptionsKept = Kept;
		bool bHasSpellDescription = false;
		bool bHasMore = false;
		bool bLeftOut = false;
		// The retail panel's order; each block only when it has something to say. The comparison is about
		// another item, so it comes after everything about this one, its status and the Ctrl hint too (#3174).
		enum EBlock : int32 { Header, Trade, Basics, Weapon, Armor, Spells, Enchantments, Usage, Requirements, Use, Properties, Inscription, Description, Status, Comparison, BlockCount };
		TArray<FBlock> Blocks;
		Blocks.SetNum(BlockCount);
		Blocks[Comparison].bComparison = true;
		Blocks[Status].bNoRule = true;
		AppendHeader(Context, Blocks[Header].Content);
		Blocks[Trade].Content = TradeLines;
		AppendBasics(Context, Blocks[Basics].Content);
		if (bHaveDetail)
		{
			AppendWeapon(Context, Blocks[Weapon].Content);
			AppendArmor(Context, Blocks[Armor].Content);
			AppendMagic(Context, Blocks[Spells], Blocks[Enchantments], bHasSpellDescription, bLeftOut);
			AppendUsage(Context, Blocks[Usage].Content);
			AppendRequirements(Context, Blocks[Requirements].Content);
			AppendUse(Context, Blocks[Use].Content);
			AppendProperties(Context, Blocks[Properties].Content, bHasMore);
			// Comparison runs whenever the item has cached comparable data, including while a
			// re-appraisal is in flight: the cached deltas stay shown during the re-fetch (invariant 11).
			// Only with Settings > Interface's Item Comparisons on (off by default: too much for a new player).
			const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
			if (Settings && Settings->GetItemTooltipComparison() && BoundModel->HasAnyDeltaStat(Detail))
			{
				AppendComparison(Item, Detail, Blocks[Comparison].Content);
			}
			if (!Detail.Text.IsEmpty())
			{
				Blocks[Inscription].Content.AddNote(FText::FromString(Detail.Text), EAcUiTone::Muted);
				// #4010: its scribe under it, as retail's examine panel signs it.
				if (!Detail.Extras.Inscription.ScribeName.IsEmpty())
				{
					Blocks[Inscription].Content.AddNote(FText::Format(LOCTEXT("InscriptionScribe", "--{0}"),
						FText::FromString(Detail.Extras.Inscription.ScribeName)), EAcUiTone::Muted);
				}
			}
			if (Detail.Extras.Examine.Has(AC_ITEM_EXAMINE_DESCRIPTION))
			{
				Blocks[Description].Content.AddNote(FText::FromString(Detail.Extras.Examine.Description), EAcUiTone::Muted);
				if ((Detail.Extras.Examine.Truncated & AC_ITEM_EXAMINE_DESCRIPTION) != 0)
				{
					Blocks[Description].Content.AddNote(LOCTEXT("DescriptionTruncated", "Description shortened."), EAcUiTone::Muted);
				}
			}
		}

		// Whether more is coming, or how to get it. A failure banner is rendered here, never stored in
		// the detail (that would corrupt the cached inscription).
		FAcUiRichTooltipContent& StatusLines = Blocks[Status].Content;
		if (Domain != nullptr && Domain->IsDetailRequestPending(Iid))
		{
			StatusLines.AddNote(LOCTEXT("Appraising", "Appraising..."), EAcUiTone::Muted);
		}
		else if (bHoverAppraised)
		{
			// A Vendor row (#2321) or a loot slot (#2325) has no Inspect to point at: its hover asks for
			// the appraisal.
			if (bHaveDetail && Detail.AppraisalState == EAcUiInventoryDetailState::Failed)
			{
				StatusLines.AddNote(LOCTEXT("VendorAppraiseFailed", "The appraisal failed."), EAcUiTone::Warning);
			}
			else if (!bHaveDetail || Detail.AppraisalState != EAcUiInventoryDetailState::Known)
			{
				// #7488: "Appraising..." only while a request is on its way or about to go, never while the queue
				// waits on something else (an operation, a command just issued).
				StatusLines.AddNote(Domain != nullptr && Domain->IsDetailRequestAbandoned(Iid)
					? AcShellGamepad::ForDevice(
						LOCTEXT("VendorAppraiseUnanswered", "The appraisal didn't come back. Point at it again to retry."),
						LOCTEXT("VendorAppraiseUnansweredPad", "The appraisal didn't come back. Move to it again to retry."))
					: Domain != nullptr && Domain->IsDetailRequestWaiting(Iid)
					? LOCTEXT("AppraiseWaiting", "Waiting to appraise...")
					: LOCTEXT("Appraising", "Appraising..."), EAcUiTone::Muted);
			}
		}
		else if (bHaveDetail && Detail.AppraisalState == EAcUiInventoryDetailState::Failed)
		{
			StatusLines.AddNote(Detail.AppraisalErrorCode == AC_UI_DETAIL_ERR_APPRAISAL_TIMEOUT
				? FText::Format(AcShellGamepad::ForDevice(
					LOCTEXT("AppraiseTimedOutRetry", "The appraisal took too long. Right-click and choose {0} to try again."),
					LOCTEXT("AppraiseTimedOutRetryPad", "The appraisal took too long. Press X and choose {0} to try again.")),
					AcInventoryHelpers::InspectLabel())
				: FText::Format(AcShellGamepad::ForDevice(
					LOCTEXT("AppraiseFailedRetry", "The appraisal failed. Right-click and choose {0} to try again."),
					LOCTEXT("AppraiseFailedRetryPad", "The appraisal failed. Press X and choose {0} to try again.")),
					AcInventoryHelpers::InspectLabel()), EAcUiTone::Warning);
		}
		else if (!bHaveDetail || Detail.AppraisalState != EAcUiInventoryDetailState::Known)
		{
			StatusLines.AddNote(FText::Format(AcShellGamepad::ForDevice(
				LOCTEXT("InspectHintNamed", "Right-click and choose {0} for its full details."),
				LOCTEXT("InspectHintNamedPad", "Press X and choose {0} for full details.")),
				AcInventoryHelpers::InspectLabel()), EAcUiTone::Muted);
		}
		if (!PlaceWarning.IsEmpty())
		{
			StatusLines.AddNote(PlaceWarning, EAcUiTone::Warning);
		}
		if (!ActionHint.IsEmpty())
		{
			StatusLines.AddNote(ActionHint, EAcUiTone::Muted);
		}
		if (bLeftOut)
		{
			StatusLines.AddNote(LOCTEXT("DescriptionsLeftOut", "Not every spell description fits on screen."), EAcUiTone::Muted);
		}
		// Last, and only when holding Ctrl would show something more (a description, the Properties).
		if ((bHasSpellDescription || bHasMore) && !bFullDetail)
		{
			StatusLines.AddNote(AcShellGamepad::ForDevice(LOCTEXT("HoldCtrlForDetail", "Hold Ctrl for more detail."),
					LOCTEXT("PressStickForDetail", "Press the right stick for more detail.")), EAcUiTone::Muted,
				AcShellGamepad::ForDevice(LOCTEXT("HoldCtrlKey", "Ctrl"), LOCTEXT("PressStickKey", "right stick")));
		}
		bOutHasSpellDescription = bHasSpellDescription;
		return Assemble(Blocks, Room, bOutFits);
	};

	bool bFits = false;
	bool bHasSpellDescription = false;
	FAcUiRichTooltipContent Out;
	for (const int32 Lines : DescriptionLineSteps)
	{
		Out = Build(Lines, -1, bFits, bHasSpellDescription);
		// Only full detail with a description to shorten takes another step.
		if (bFits || !bFullDetail || !bHasSpellDescription)
		{
			return Out;
		}
	}
	// One line each still too tall: keep as many from the top as fit (fewer is never taller).
	Out = Build(1, 0, bFits, bHasSpellDescription);
	int32 Low = 0;
	int32 High = Context.OwnListed + EnchantmentsListed - 1;
	while (bFits && Low < High)
	{
		const int32 Mid = (Low + High + 1) / 2;
		bool bMidFits = false;
		FAcUiRichTooltipContent Candidate = Build(1, Mid, bMidFits, bHasSpellDescription);
		if (bMidFits)
		{
			Low = Mid;
			Out = MoveTemp(Candidate);
		}
		else
		{
			High = Mid - 1;
		}
	}
	return Out;
}

void UAcInventoryWidget::AppendComparison(const FAcUiInventoryItem& Item, const FAcUiInventoryDetail& SelfDetail,
	FAcUiRichTooltipContent& Out) const
{
	using namespace AcInventoryItemTooltip;
	if (BoundModel == nullptr)
	{
		return;
	}
	const TArray<FAcUiInventoryItem> Occupants = BoundModel->GetEquippedOccupants(Item.Iid);
	const TArray<FAcComparableStatDesc>& Descs = UAcUiInventoryModel::GetComparableStatDescriptors();
	// Does the item offer any appraisal-channel delta stat? Chooses "appraisal failed" over "nothing
	// to compare" for an occupant that shares nothing (per channel, never per stat).
	bool bSelfHasAppraisalDelta = false;
	for (const FAcComparableStatDesc& Desc : Descs)
	{
		if (Desc.bIsDelta && Desc.Kind != FAcComparableStatDesc::EKind::ValueSlot && Desc.Present(SelfDetail))
		{
			bSelfHasAppraisalDelta = true;
			break;
		}
	}
	struct FChange
	{
		EAcComparableStat StatId;
		double Delta;
		FText Words;
	};
	for (const FAcUiInventoryItem& Occupant : Occupants)
	{
		const FText Name = Occupant.Name.IsEmpty() ? LOCTEXT("UnknownItemLower", "an unnamed item")
			: FText::FromString(Occupant.Name);
		Out.AddSection(FText::Format(LOCTEXT("ComparedWith", "Compared with {0}"), Name));
		FAcUiInventoryDetail OccupantDetail;
		if (!BoundModel->GetItemDetail(Occupant.Iid, OccupantDetail))
		{
			Out.AddNote(LOCTEXT("OccupantNotAppraised", "Not appraised yet."), EAcUiTone::Muted);
			continue;
		}
		int32 Shared = 0;
		TArray<FChange> Changes;
		for (const FAcComparableStatDesc& Desc : Descs)
		{
			// Only stats present on both (the channel folded in). One the occupant genuinely lacks
			// is left out: a shield has no weapon damage, and showing it as 0 is invariant 6.
			if (!Desc.bIsDelta || !Desc.Present(SelfDetail) || !Desc.Present(OccupantDetail) ||
				StatLabel(Desc.StatId).IsEmpty())
			{
				continue;
			}
			++Shared;
			FChange Change{Desc.StatId, 0.0, FText::GetEmpty()};
			Change.Delta = StatDelta(Desc, SelfDetail, OccupantDetail, Change.Words);
			if (Change.Delta != 0.0)
			{
				Changes.Add(MoveTemp(Change));
			}
		}
		Changes.StableSort([](const FChange& A, const FChange& B)
		{
			return ComparisonPriority(A.StatId) < ComparisonPriority(B.StatId);
		});
		for (int32 Index = 0; Index < Changes.Num() && Index < MaxComparisonRows; ++Index)
		{
			Out.AddRow(StatLabel(Changes[Index].StatId), Changes[Index].Words, DeltaTone(Changes[Index].StatId, Changes[Index].Delta));
		}
		if (Changes.Num() > MaxComparisonRows)
		{
			Out.AddNote(FText::Format(LOCTEXT("MoreChanges", "and {0} more {0}|plural(one=change,other=changes)"),
				Changes.Num() - MaxComparisonRows), EAcUiTone::Muted);
		}
		if (Shared > 0)
		{
			if (Changes.IsEmpty())
			{
				Out.AddNote(LOCTEXT("OccupantSame", "No differences."), EAcUiTone::Muted);
			}
			continue;
		}
		// No shared stats: one line, chosen per channel in priority order.
		if (Domain != nullptr && Domain->IsDetailRequestPending(Occupant.Iid))
		{
			Out.AddNote(LOCTEXT("OccupantAppraising", "Appraising..."), EAcUiTone::Muted);
		}
		else if (OccupantDetail.AppraisalState == EAcUiInventoryDetailState::Failed && bSelfHasAppraisalDelta)
		{
			Out.AddNote(LOCTEXT("OccupantFailed", "Its appraisal failed."), EAcUiTone::Warning);
		}
		else if (OccupantDetail.AppraisalState == EAcUiInventoryDetailState::Unknown)
		{
			Out.AddNote(LOCTEXT("OccupantUnknown", "Not appraised yet."), EAcUiTone::Muted);
		}
		else
		{
			Out.AddNote(LOCTEXT("OccupantNothing", "Nothing to compare."), EAcUiTone::Muted);
		}
	}
}

#undef LOCTEXT_NAMESPACE
