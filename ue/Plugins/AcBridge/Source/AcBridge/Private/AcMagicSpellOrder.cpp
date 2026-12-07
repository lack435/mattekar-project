#include "AcMagicSpellOrder.h"

#include "AcMagicModel.h"
#include "Algo/StableSort.h"
#include "Containers/Map.h"
#include "Templates/Tuple.h"

/** The client's CSpellBase bitfield: a self-only spell (Strength Self) and a fellowship one (Greater Corrosive Ward). */
static constexpr int32 GAcSpellSelfTargeted = 0x0008;
static constexpr int32 GAcSpellFellowship = 0x2000;

/** Spells that may be one line: category, icon, and the self and fellowship flags. */
using FAcSpellGroupKey = TTuple<int64, int64, int32>;

/**
 * Spell's group. Category 0 is none given, so nothing says what the spell shares a line with but its name: one whose
 * name says a line joins that line's other category-0 spells (all in one group), one whose name says none is a group of
 * its own (its id, negated to stay clear of real categories).
 */
static FAcSpellGroupKey AcSpellGroupKeyOf(const FAcMagicSpellValue& Spell, bool bNamesLine)
{
	if (Spell.Category == 0)
	{
		return FAcSpellGroupKey(bNamesLine ? 0 : -Spell.SpellId - 1, 0, 0);
	}
	return FAcSpellGroupKey(Spell.Category, Spell.IconId, Spell.Bitfield & (GAcSpellSelfTargeted | GAcSpellFellowship));
}

/** A comes before B inside one line: by level, then power, then name. */
static bool AcSpellPrecedesInLine(const FAcMagicSpellValue& A, const FAcMagicSpellValue& B)
{
	if (A.Level != B.Level)
	{
		return A.Level < B.Level;
	}
	if (A.Power != B.Power)
	{
		return A.Power < B.Power;
	}
	const int32 Names = A.Name.Compare(B.Name, ESearchCase::IgnoreCase);
	if (Names != 0)
	{
		return Names < 0;
	}
	return A.SpellId < B.SpellId;
}

FString AcMagicSpellOrder::LineNameFromSpellName(const FString& SpellName)
{
	static const TCHAR* const Numerals[] = {TEXT(" I"), TEXT(" II"), TEXT(" III"), TEXT(" IV"), TEXT(" V"), TEXT(" VI"),
		TEXT(" VII"), TEXT(" VIII"), TEXT(" IX"), TEXT(" X")};
	static const FString IncantationOf(TEXT("Incantation of "));
	static const FString IncantationSuffix(TEXT(" Incantation"));
	FString Line;
	for (const TCHAR* Numeral : Numerals)
	{
		// A whole word after a space (" IV" is not " V"), and in capitals: a word ending in lower case is no numeral.
		if (SpellName.EndsWith(Numeral, ESearchCase::CaseSensitive))
		{
			Line = SpellName.LeftChop(FCString::Strlen(Numeral));
			break;
		}
	}
	if (Line.IsEmpty() && SpellName.StartsWith(IncantationOf, ESearchCase::IgnoreCase))
	{
		Line = SpellName.RightChop(IncantationOf.Len());
	}
	if (Line.IsEmpty() && SpellName.EndsWith(IncantationSuffix, ESearchCase::IgnoreCase))
	{
		Line = SpellName.LeftChop(IncantationSuffix.Len());
	}
	Line.TrimStartAndEndInline();
	return Line;
}

void AcMagicSpellOrder::Arrange(TArray<FAcMagicSpellValue>& Spells, TArray<int32>& OutBookOrder)
{
	OutBookOrder.Reset();
	TArray<FAcSpellGroupKey> Keys;
	Keys.SetNum(Spells.Num());
	// Each group's named lines and how many of its spells name each.
	TMap<FAcSpellGroupKey, TMap<FString, int32>> GroupLines;
	for (int32 Index = 0; Index < Spells.Num(); ++Index)
	{
		FAcMagicSpellValue& Spell = Spells[Index];
		Spell.LineName.Reset();
		if (!Spell.bLearned)
		{
			continue;
		}
		OutBookOrder.Add(Index);
		Spell.LineName = LineNameFromSpellName(Spell.Name);
		Keys[Index] = AcSpellGroupKeyOf(Spell, !Spell.LineName.IsEmpty());
		if (!Spell.LineName.IsEmpty())
		{
			++GroupLines.FindOrAdd(Keys[Index]).FindOrAdd(Spell.LineName);
		}
	}
	// A spell whose name says no line joins the line its group's names say most often (ties by name).
	TMap<FAcSpellGroupKey, FString> DominantLine;
	for (const TPair<FAcSpellGroupKey, TMap<FString, int32>>& Group : GroupLines)
	{
		const FString* Best = nullptr;
		int32 BestCount = 0;
		for (const TPair<FString, int32>& Line : Group.Value)
		{
			if (Best == nullptr || Line.Value > BestCount ||
				(Line.Value == BestCount && Line.Key.Compare(*Best, ESearchCase::IgnoreCase) < 0))
			{
				Best = &Line.Key;
				BestCount = Line.Value;
			}
		}
		DominantLine.Add(Group.Key, *Best);
	}
	// A group no name names (the Minor to Legendary cantrips) is one line, sorted by its lowest spell's name.
	TMap<FAcSpellGroupKey, int32> UnnamedLowest;
	for (const int32 Index : OutBookOrder)
	{
		FAcMagicSpellValue& Spell = Spells[Index];
		if (!Spell.LineName.IsEmpty())
		{
			continue;
		}
		if (const FString* Line = DominantLine.Find(Keys[Index]))
		{
			Spell.LineName = *Line;
			continue;
		}
		int32& Lowest = UnnamedLowest.FindOrAdd(Keys[Index], Index);
		if (AcSpellPrecedesInLine(Spell, Spells[Lowest]))
		{
			Lowest = Index;
		}
	}
	TArray<const FString*> SortNames;
	SortNames.SetNumZeroed(Spells.Num());
	for (const int32 Index : OutBookOrder)
	{
		const FAcMagicSpellValue& Spell = Spells[Index];
		SortNames[Index] = !Spell.LineName.IsEmpty() ? &Spell.LineName : &Spells[UnnamedLowest.FindChecked(Keys[Index])].Name;
	}
	Algo::StableSort(OutBookOrder, [&Spells, &Keys, &SortNames](int32 IndexA, int32 IndexB)
	{
		const int32 Lines = SortNames[IndexA]->Compare(*SortNames[IndexB], ESearchCase::IgnoreCase);
		if (Lines != 0)
		{
			return Lines < 0;
		}
		// Two lines of one name (in different groups) stay apart.
		if (Keys[IndexA] != Keys[IndexB])
		{
			return Keys[IndexA] < Keys[IndexB];
		}
		return AcSpellPrecedesInLine(Spells[IndexA], Spells[IndexB]);
	});
}
