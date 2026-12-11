#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"

/** The Inventory window's sizes and the keys its kit controls carry (ADR 0046 P3-14). */
namespace AcInventoryWidgetParts
{
	/** The window's outer size when the registry has none (AcUiPanelRegistry.cpp holds the real one). */
	inline const FVector2D FallbackSize(484.0, 680.0);

	// The pack column (retail's backpack column): burden on top, then a slot per pack.
	inline constexpr float PackColumnGap = 8.0f;
	inline constexpr float PackColumnPaddingLeft = 6.0f;
	/** A pack's cell, as retail's (36): its 32 px art centred, a 2 px margin round it for the open ring. */
	inline constexpr int32 PackSlotSize = 36;
	inline constexpr int32 PackArtInset = 2;
	inline constexpr float PackSlotGap = 4.0f;
	/** The burden meter: three segments (to 100%, 200% and 300%) stacked bottom up. */
	inline constexpr float BurdenMeterWidth = 12.0f;
	inline constexpr float BurdenSegmentHeight = 26.0f;
	inline constexpr float BurdenSegmentGap = 1.0f;
	/** The load the meter shows full (retail's burden bar is full at 300%). */
	inline constexpr double BurdenMeterFullLoad = 3.0;

	/**
	 * The icon sizes the settings offer, Small, Medium and Large (retail's item art is 32 px:
	 * Small is its own size, Large twice it). Medium is the default, and the loot window's.
	 */
	inline constexpr int32 IconSteps[3] = {32, 48, 64};
	inline constexpr int32 DefaultIconSize = 48;
	/** The nearest step to Size (a saved size between steps, or from before the steps changed). */
	inline constexpr int32 SnapIconSize(int32 Size)
	{
		return Size <= 40 ? IconSteps[0] : Size <= 56 ? IconSteps[1] : IconSteps[2];
	}
	/** Which of the settings' three sizes Size is (0 Small, 1 Medium, 2 Large). */
	inline constexpr int32 IconStepIndex(int32 Size)
	{
		return SnapIconSize(Size) == IconSteps[0] ? 0 : SnapIconSize(Size) == IconSteps[1] ? 1 : 2;
	}
	/** #7752: layout-profile option key under `panels.Inventory.options`. */
	inline constexpr const TCHAR* IconSizeOptionKey = TEXT("icon_size");
	/** Layout-profile option value for Size (empty for Medium so the default is omitted). */
	inline FString IconSizeOptionValue(int32 Size)
	{
		const int32 Snapped = SnapIconSize(Size);
		return Snapped == IconSteps[0] ? TEXT("small") : Snapped == IconSteps[2] ? TEXT("large") : FString();
	}
	/** Parse a layout-profile `icon_size` value (ignoring case); false when absent or unknown. */
	inline bool TryParseIconSizeOption(const FString& Value, int32& OutSize)
	{
		if (Value.Equals(TEXT("small"), ESearchCase::IgnoreCase))
		{
			OutSize = IconSteps[0];
			return true;
		}
		if (Value.Equals(TEXT("medium"), ESearchCase::IgnoreCase))
		{
			OutSize = IconSteps[1];
			return true;
		}
		if (Value.Equals(TEXT("large"), ESearchCase::IgnoreCase))
		{
			OutSize = IconSteps[2];
			return true;
		}
		return false;
	}

	/** Where one item dropped on another lands in a pack's order (Pack order, and My order's list). */
	struct FPackDrop
	{
		/** It moves, to Index; false when it would stay where it is, or its new pack is full. */
		bool bMove = false;
		bool bFull = false;
		int32 Index = 0;
	};

	/**
	 * Pure: SourceIid dropped at Place (0 before the first item, Order.Num() after the last) in a
	 * pack whose items in order are Order. The server takes an item out of its pack and then puts
	 * it in at the index it was given, so in the same pack an item moving later lands one before
	 * the place it was dropped at, and a drop that leaves it where it is does nothing. From another
	 * pack it lands at the place itself, unless the pack already holds Capacity items (a Capacity
	 * of 0 or less is unknown: never full).
	 */
	inline FPackDrop PlanPackDropAt(const TArray<int64>& Order, int64 SourceIid, int32 Place, int32 Capacity)
	{
		FPackDrop Drop;
		Place = FMath::Clamp(Place, 0, Order.Num());
		const int32 Source = Order.IndexOfByKey(SourceIid);
		if (Source == INDEX_NONE)
		{
			Drop.bFull = Capacity > 0 && Order.Num() >= Capacity;
			Drop.bMove = !Drop.bFull;
			Drop.Index = Place;
			return Drop;
		}
		Drop.Index = Source < Place ? Place - 1 : Place;
		Drop.bMove = Drop.Index != Source;
		return Drop;
	}

	/** Pure: SourceIid dropped on TargetIid's leading half (before it) or its trailing half (bAfter). */
	inline FPackDrop PlanPackDrop(const TArray<int64>& Order, int64 SourceIid, int64 TargetIid, bool bAfter,
		int32 Capacity)
	{
		const int32 Target = Order.IndexOfByKey(TargetIid);
		return Target == INDEX_NONE || SourceIid == TargetIid ? FPackDrop()
			: PlanPackDropAt(Order, SourceIid, Target + (bAfter ? 1 : 0), Capacity);
	}

	/** Where a point on the item grid falls between its items (GridDropPlace). */
	struct FGridPlace
	{
		/** How many of the items come before the point: 0 before the first, their count after the last. */
		int32 Place = 0;
		/** The grid row the point is on (a list: its row). */
		int32 Row = 0;
	};

	/**
	 * Pure: the place a point at Local (the grid's own space) falls at among items laid out at
	 * Slots (their display slots, ascending: row * Columns + column), in cells of Pitch. On the
	 * grid it is the cell edge nearest the point along its row, so a point in the gap between two
	 * neighbours falls between them, one past a row's last item (the room at its end) falls after
	 * that item, and one below the last row falls after everything; right to left, the columns run
	 * from the right. A list (bList) reads down, and a point falls at the row edge nearest it.
	 */
	inline FGridPlace GridDropPlace(const FVector2D& Local, const FVector2D& Pitch, int32 Columns,
		const TArray<int32>& Slots, bool bRightToLeft, bool bList)
	{
		FGridPlace Out;
		if (Pitch.X <= 0.0 || Pitch.Y <= 0.0)
		{
			Out.Place = Slots.Num();
			return Out;
		}
		const int32 Cols = bList ? 1 : FMath::Max(1, Columns);
		Out.Row = FMath::Max(0, FMath::FloorToInt32(Local.Y / Pitch.Y));
		int32 Boundary = 0;
		if (bList)
		{
			Boundary = FMath::Max(0, FMath::RoundToInt32(Local.Y / Pitch.Y));
		}
		else
		{
			const double X = bRightToLeft ? static_cast<double>(Cols) * Pitch.X - Local.X : Local.X;
			Boundary = Out.Row * Cols + FMath::Clamp(FMath::RoundToInt32(X / Pitch.X), 0, Cols);
		}
		while (Out.Place < Slots.Num() && Slots[Out.Place] < Boundary)
		{
			++Out.Place;
		}
		return Out;
	}

	/** Pure: a point LocalX across a slot Width wide is on its trailing half (the right; the left right to left). */
	inline bool IsTrailingHalf(float LocalX, float Width, bool bRightToLeft)
	{
		const bool bRightHalf = LocalX >= Width * 0.5f;
		return bRightToLeft ? !bRightHalf : bRightHalf;
	}

	/** The grid's slots abut (retail's item art was drawn to): no padding round a slot. */
	inline constexpr float GridSlotPadding = 0.0f;

	/**
	 * Pure: how many empty cells follow Shown items on a grid of Columns with VisibleRows rows in view:
	 * enough to fill the view, else (the items fill it) one past the last item, which a scroll bar
	 * reaches; never more than FreeRoom, the room left for items (0 or less: none at all). A list
	 * (bList) shows one trailing empty row.
	 */
	inline int32 EmptyCellCount(int32 Shown, int32 Columns, int32 VisibleRows, int32 FreeRoom, bool bList)
	{
		if (FreeRoom <= 0)
		{
			return 0;
		}
		const int32 Visible = bList ? 1 : FMath::Max(1, Columns) * FMath::Max(0, VisibleRows);
		const int32 Wanted = Shown < Visible ? Visible - Shown : 1;
		return FMath::Min(Wanted, FreeRoom);
	}
	/** The list style's row width. */
	inline constexpr float ListRowWidth = 330.0f;

	// What a settings-menu or selection-bar button does (its payload's Key).
	inline const FName ViewStyleKey(TEXT("ViewStyle"));
	inline const FName CompactKey(TEXT("Compact"));
	inline const FName SelectModeKey(TEXT("SelectMode"));
	/** The client option the menu's crafting-chance check shows (option 26, AcPlayerOptionCatalog). */
	inline const FName CraftChanceOptionId(TEXT("gameplay.use_craft_success_dialog"));
	inline const FName SelectAllKey(TEXT("SelectAll"));
	inline const FName MoveSelectedKey(TEXT("MoveSelected"));
	inline const FName StoreSelectedKey(TEXT("StoreSelected"));
	inline const FName StageSelectedKey(TEXT("StageSelected"));
	inline const FName SelectDoneKey(TEXT("SelectDone"));

	// What the confirmation under the body asks (its payload's Key).
	inline const FName TransferPromptKey(TEXT("Transfer"));
	inline const FName ForceProtectedPromptKey(TEXT("ForceProtected"));
	inline const FName CompactionPromptKey(TEXT("Compaction"));
	inline const FName BulkMovePromptKey(TEXT("BulkMove"));
	inline const FName InscribePromptKey(TEXT("Inscribe"));
	inline const FName GroundTakePromptKey(TEXT("GroundTake"));
	/** #2300: the same question about a stack in the open container. */
	inline const FName ContainerTakePromptKey(TEXT("ContainerTake"));
	inline const FName TargetUseForcePromptKey(TEXT("TargetUseForce"));
	inline const FName TargetUseQuestionPromptKey(TEXT("TargetUseQuestion"));

	// The sort and filter dropdowns' keys.
	inline const FName SortPhysicalKey(TEXT("Physical"));
	inline const FName SortManualKey(TEXT("Manual"));
	inline const FName SortNameKey(TEXT("Name"));
	inline const FName SortTypeKey(TEXT("Type"));
	inline const FName SortValueKey(TEXT("Value"));
	inline const FName SortBurdenKey(TEXT("Burden"));
	inline const FName FilterAllKey(TEXT("All"));
	inline const FName FilterFavoritesKey(TEXT("Favorites"));
	inline const FName FilterProtectedKey(TEXT("Protected"));
	inline const FName FilterUsableKey(TEXT("Usable"));

	/**
	 * The burden a load brings (retail's EncumbranceSystem, 0x4FD7E0 and 0x4FD810): Load is
	 * burden over capacity; Mod scales run, jump and melee and missile defense, 1 up to a full
	 * load, then falling straight to 0 at twice it.
	 */
	struct FBurden
	{
		double Load = 0.0;
		double Mod = 1.0;
		/** The whole percent of the load (what the column shows). */
		int32 Percent = 0;
		/** The whole percent jump height and melee and missile defense are reduced by (0 below a full
		 * load). Run speed scales only its skill-derived part by the same factor. */
		int32 PenaltyPercent = 0;
		/** Past a full load (penalised), and at twice it (no jumping, the slowest run, no defense). */
		bool bEncumbered = false;
		bool bHeavilyEncumbered = false;
	};

	/** Pure: the burden of carrying Burden against Capacity (a capacity of 0 reads as retail's 3.0 load). */
	inline FBurden DescribeBurden(int64 Burden, int64 Capacity)
	{
		FBurden Out;
		Out.Load = Capacity > 0 ? static_cast<double>(FMath::Max<int64>(0, Burden)) / static_cast<double>(Capacity) : 3.0;
		Out.Mod = Out.Load < 1.0 ? 1.0 : Out.Load < 2.0 ? 2.0 - Out.Load : 0.0;
		Out.Percent = FMath::FloorToInt32(Out.Load * 100.0 + 1e-9);
		// Rounded up, so any penalty reads as at least 1%; exactly a full load has none.
		Out.PenaltyPercent = FMath::Clamp(FMath::CeilToInt32((1.0 - Out.Mod) * 100.0 - 1e-6), 0, 100);
		Out.bEncumbered = Out.Mod < 1.0;
		Out.bHeavilyEncumbered = Out.Load >= 2.0;
		return Out;
	}
}
