#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"

/**
 * ADR 0046 P3-27c kit (#2590): windows as tab groups, the pure part. A tab list (Chat's tabs; the split
 * spell bar's later) is one list in strip order, each tab carrying the key of the window it sits in: empty
 * for the primary window, else the id of that window's main tab (its first). These functions arrange such
 * a list; the owner records, opens and closes the windows (Chat: UAcChatDomain::CommitArrangement).
 *
 * TabType is any struct with FString members `Id` and `Window` (FAcLayoutChatTab). C++ only.
 */
namespace AcUiTabGroups
{
	/** What ResolveArrangement read from a list: each window's main tab after the edit, by its key before it. */
	struct FArrangement
	{
		/** Every window's main tab but the primary window's (that window is keyed by it from now on). */
		TSet<FString> Mains;
		/** Each window that existed before the edit (by its old key) and the tab that is its main tab now. */
		TMap<FString, FString> Successors;
		/** The main tab of the one new window the edit makes (keyed NewWindowKey), or empty. */
		FString NewWindowMain;
	};

	/**
	 * Take MovedIds out of Next (in their order), mark them for the window Key, and put them back in the gap
	 * StripGap of Strip (that window's tabs as shown before the edit, which the gap counts; a moved tab on it
	 * does not count): before the first unmoved tab from the gap on, else after the window's last tab.
	 */
	template <typename TabType>
	void PlaceInGap(TArray<TabType>& Next, const TArray<FString>& MovedIds, const FString& Key,
		const TArray<FString>& Strip, int32 StripGap)
	{
		TArray<TabType> Moved;
		for (const FString& Id : MovedIds)
		{
			const int32 Index = Next.IndexOfByPredicate([&Id](const TabType& Tab) { return Tab.Id == Id; });
			if (Index != INDEX_NONE)
			{
				TabType& Taken = Moved.Add_GetRef(Next[Index]);
				Taken.Window = Key;
				Next.RemoveAt(Index);
			}
		}
		FString Before;
		for (int32 Index = FMath::Clamp(StripGap, 0, Strip.Num()); Index < Strip.Num(); ++Index)
		{
			if (!MovedIds.Contains(Strip[Index]))
			{
				Before = Strip[Index];
				break;
			}
		}
		int32 To = INDEX_NONE;
		if (!Before.IsEmpty())
		{
			To = Next.IndexOfByPredicate([&Before](const TabType& Tab) { return Tab.Id == Before; });
		}
		if (To == INDEX_NONE)
		{
			// After the window's last tab (another window's tab after it keeps its place in the list).
			To = Next.Num();
			for (int32 Index = Next.Num() - 1; Index >= 0; --Index)
			{
				if (Next[Index].Window.Equals(Key, ESearchCase::IgnoreCase))
				{
					To = Index + 1;
					break;
				}
			}
		}
		Next.Insert(Moved, To);
	}

	/**
	 * Next is the tab list in its new order, each tab's `Window` the key of the window it goes to AS IT WAS
	 * before the edit (empty: the primary window; a main tab's id: that window, even if that tab left it), or
	 * NewWindowKey for the one new window. Each window's first tab in the list becomes its main tab: Next's
	 * `Window` members are rewritten to the stored form (a main tab's and the primary window's tabs empty, a
	 * docked tab its main tab's id) and OutArrangement says who is main where. False, with Next and
	 * OutArrangement untouched, when the primary window would have no tab.
	 */
	template <typename TabType>
	bool ResolveArrangement(TArray<TabType>& Next, const FString& NewWindowKey, FArrangement& OutArrangement)
	{
		// Each window's tabs, in list order, by the key the window had.
		TMap<FString, TArray<int32>> ByKey;
		for (int32 Index = 0; Index < Next.Num(); ++Index)
		{
			ByKey.FindOrAdd(Next[Index].Window).Add(Index);
		}
		if (!ByKey.Contains(FString()))
		{
			// The primary window keeps a tab.
			return false;
		}
		// Each window's first tab is its main tab; the others are docked to it.
		FArrangement Arrangement;
		for (const TPair<FString, TArray<int32>>& Window : ByKey)
		{
			if (Window.Key.IsEmpty())
			{
				for (const int32 Index : Window.Value)
				{
					Next[Index].Window.Reset();
				}
				continue;
			}
			const FString Main = Next[Window.Value[0]].Id;
			Arrangement.Mains.Add(Main);
			for (const int32 Index : Window.Value)
			{
				Next[Index].Window = Index == Window.Value[0] ? FString() : Main;
			}
			if (Window.Key == NewWindowKey)
			{
				Arrangement.NewWindowMain = Main;
			}
			else
			{
				Arrangement.Successors.Add(Window.Key, Main);
			}
		}
		OutArrangement = MoveTemp(Arrangement);
		return true;
	}

	/** Next (as ResolveArrangement left it) differs from Current: a tab's place or window changed. */
	template <typename TabType>
	bool HasListChanged(const TArray<TabType>& Next, const TArray<TabType>& Current)
	{
		bool bListChanged = Next.Num() != Current.Num();
		for (int32 Index = 0; !bListChanged && Index < Next.Num(); ++Index)
		{
			bListChanged = !Next[Index].Id.Equals(Current[Index].Id, ESearchCase::CaseSensitive) ||
				!Next[Index].Window.Equals(Current[Index].Window, ESearchCase::CaseSensitive);
		}
		return bListChanged;
	}

	/** The windows' main tabs changed: one came or went. */
	inline bool HaveMainsChanged(const TSet<FString>& NextMains, const TSet<FString>& CurrentMains)
	{
		bool bMainsChanged = NextMains.Num() != CurrentMains.Num();
		for (const FString& Main : NextMains)
		{
			bMainsChanged |= !CurrentMains.Contains(Main);
		}
		return bMainsChanged;
	}
}
