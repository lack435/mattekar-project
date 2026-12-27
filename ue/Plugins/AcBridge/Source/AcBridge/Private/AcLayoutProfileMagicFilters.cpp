#include "AcLayoutProfileStore.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// docs/ui/layout-profile-format.md "Spellbook filters": the `Magic` entry's `spellFilters`, the school and level check
// boxes the player cleared. Additive in v1 and read leniently, as `spellBarMode` is: the value stays in the entry's
// field map exactly as read, so one this build cannot read is kept, written back unchanged, and means every school and
// level shown.

static const TCHAR* const GAcHiddenSchoolsField = TEXT("hiddenSchools");
static const TCHAR* const GAcHiddenLevelsField = TEXT("hiddenLevels");
static const TCHAR* const GAcTargetFilterField = TEXT("target");

static EAcSpellTargetFilter AcReadSpellTargetFilter(const FJsonObject& Object)
{
	FString Token;
	if (!Object.TryGetStringField(GAcTargetFilterField, Token))
	{
		return EAcSpellTargetFilter::All;
	}
	if (Token.Equals(TEXT("self"), ESearchCase::IgnoreCase))
	{
		return EAcSpellTargetFilter::Self;
	}
	if (Token.Equals(TEXT("other"), ESearchCase::IgnoreCase))
	{
		return EAcSpellTargetFilter::Other;
	}
	if (Token.Equals(TEXT("combat_utility"), ESearchCase::IgnoreCase))
	{
		return EAcSpellTargetFilter::CombatAndUtility;
	}
	return EAcSpellTargetFilter::All;
}

static const TCHAR* AcSpellTargetFilterToken(EAcSpellTargetFilter Filter)
{
	switch (Filter)
	{
	case EAcSpellTargetFilter::Self: return TEXT("self");
	case EAcSpellTargetFilter::Other: return TEXT("other");
	case EAcSpellTargetFilter::CombatAndUtility: return TEXT("combat_utility");
	default: return nullptr;
	}
}

/** Field's integers 1-MaxSpellFilterValue into OutValues; false when it is not such an array. */
static bool AcReadSpellFilterList(const FJsonObject& Object, const TCHAR* Field, TArray<int32>& OutValues)
{
	OutValues.Reset();
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value.IsValid())
	{
		// Absent: none hidden.
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Value->TryGetArray(Items) || Items == nullptr)
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Item : *Items)
	{
		const double Number = Item.IsValid() && Item->Type == EJson::Number ? Item->AsNumber() : -1.0;
		if (!FMath::IsFinite(Number) || Number != FMath::FloorToDouble(Number) || Number < 1.0 ||
			Number > static_cast<double>(AcLayoutProfileFormat::MaxSpellFilterValue))
		{
			OutValues.Reset();
			return false;
		}
		OutValues.AddUnique(static_cast<int32>(Number));
	}
	return true;
}

static TSharedRef<FJsonValue> AcSpellFilterListToJson(TArray<int32> Values)
{
	Values.Sort();
	TArray<TSharedPtr<FJsonValue>> Items;
	for (const int32 Value : Values)
	{
		// Integers as written text: a double would print 3 as 3.0 in some writers.
		Items.Add(MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%d"), Value)));
	}
	return MakeShared<FJsonValueArray>(Items);
}

bool FAcLayoutEntry::FindSpellFilters(TArray<int32>& OutHiddenSchools, TArray<int32>& OutHiddenLevels) const
{
	OutHiddenSchools.Reset();
	OutHiddenLevels.Reset();
	const TSharedPtr<FJsonObject>* Filters = nullptr;
	if (!Extra->TryGetObjectField(AcLayoutProfileFormat::SpellFiltersField, Filters) || Filters == nullptr ||
		!Filters->IsValid())
	{
		return false;
	}
	// Each list on its own: a malformed one hides nothing, and the other still counts (and is kept on the next edit).
	AcReadSpellFilterList(**Filters, GAcHiddenSchoolsField, OutHiddenSchools);
	AcReadSpellFilterList(**Filters, GAcHiddenLevelsField, OutHiddenLevels);
	return true;
}

EAcSpellTargetFilter FAcLayoutEntry::GetSpellTargetFilter() const
{
	const TSharedPtr<FJsonObject>* Filters = nullptr;
	if (!Extra->TryGetObjectField(AcLayoutProfileFormat::SpellFiltersField, Filters) || Filters == nullptr ||
		!Filters->IsValid())
	{
		return EAcSpellTargetFilter::All;
	}
	return AcReadSpellTargetFilter(**Filters);
}

//~ Store edits

bool FAcLayoutProfileStore::SetSpellFilters(TConstArrayView<int32> HiddenSchools, TConstArrayView<int32> HiddenLevels,
	double Now)
{
	if (!IsActive())
	{
		return false;
	}
	for (const TConstArrayView<int32> Values : {HiddenSchools, HiddenLevels})
	{
		for (const int32 Value : Values)
		{
			if (Value < 1 || Value > AcLayoutProfileFormat::MaxSpellFilterValue)
			{
				// The writer never emits a value the reader would not read.
				return false;
			}
		}
	}
	const FString Key = AcLayoutProfileFormat::MagicPanelKey;
	TArray<int32> HeldSchools;
	TArray<int32> HeldLevels;
	const FAcLayoutEntry* Resolved = Find(*Key);
	if (Resolved)
	{
		// Absent, not an object or a malformed list: that much hides nothing.
		Resolved->FindSpellFilters(HeldSchools, HeldLevels);
	}
	const auto SameSet = [](TArray<int32> Held, TConstArrayView<int32> Wanted)
	{
		TArray<int32> Sorted(Wanted.GetData(), Wanted.Num());
		Held.Sort();
		Sorted.Sort();
		return Held == Sorted;
	};
	// Unchanged: what is held (an absent or empty field is nothing hidden) already says these. Writing anyway would
	// copy an inherited entry into the character's file for nothing.
	if (SameSet(HeldSchools, HiddenSchools) && SameSet(HeldLevels, HiddenLevels))
	{
		return true;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	// The held object's other fields (a later build's) stay, whatever its lists hold; only the two lists are the game's to
	// set, and a malformed one is replaced.
	const TSharedPtr<FJsonObject>* HeldObject = nullptr;
	TSharedRef<FJsonObject> Filters = MakeShared<FJsonObject>();
	if (Entry.Extra->TryGetObjectField(AcLayoutProfileFormat::SpellFiltersField, HeldObject) && HeldObject &&
		HeldObject->IsValid())
	{
		Filters->Values = (*HeldObject)->Values;
	}
	const auto SetList = [&Filters](const TCHAR* Field, TConstArrayView<int32> Values)
	{
		if (Values.IsEmpty())
		{
			Filters->RemoveField(Field);
		}
		else
		{
			Filters->SetField(Field, AcSpellFilterListToJson(TArray<int32>(Values.GetData(), Values.Num())));
		}
	};
	SetList(GAcHiddenSchoolsField, HiddenSchools);
	SetList(GAcHiddenLevelsField, HiddenLevels);
	if (Filters->Values.IsEmpty())
	{
		// Nothing hidden and nothing else held: the field goes rather than saying so.
		Entry.Extra->RemoveField(AcLayoutProfileFormat::SpellFiltersField);
	}
	else
	{
		Entry.Extra->SetObjectField(AcLayoutProfileFormat::SpellFiltersField, Filters);
	}
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::SetSpellTargetFilter(EAcSpellTargetFilter Filter, double Now)
{
	if (!IsActive())
	{
		return false;
	}
	const FString Key = AcLayoutProfileFormat::MagicPanelKey;
	const FAcLayoutEntry* Resolved = Find(*Key);
	const EAcSpellTargetFilter Held = Resolved ? Resolved->GetSpellTargetFilter() : EAcSpellTargetFilter::All;
	// Unchanged: what is held already says this filter (or an unknown/malformed token reading as All stays untouched).
	if (Held == Filter)
	{
		return true;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	const TSharedPtr<FJsonObject>* HeldObject = nullptr;
	TSharedRef<FJsonObject> Filters = MakeShared<FJsonObject>();
	if (Entry.Extra->TryGetObjectField(AcLayoutProfileFormat::SpellFiltersField, HeldObject) && HeldObject &&
		HeldObject->IsValid())
	{
		Filters->Values = (*HeldObject)->Values;
	}
	if (const TCHAR* Token = AcSpellTargetFilterToken(Filter))
	{
		Filters->SetStringField(GAcTargetFilterField, Token);
	}
	else
	{
		Filters->RemoveField(GAcTargetFilterField);
	}
	if (Filters->Values.IsEmpty())
	{
		Entry.Extra->RemoveField(AcLayoutProfileFormat::SpellFiltersField);
	}
	else
	{
		Entry.Extra->SetObjectField(AcLayoutProfileFormat::SpellFiltersField, Filters);
	}
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}
