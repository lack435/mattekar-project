#include "AcLayoutProfileStore.h"

#include "AcBridgeLog.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// #2590 / docs/ui/layout-profile-format.md "Spell bar mode and tabs": the `ActionBar` entry's `spellBarMode` and
// `spellTabs`, and the store's edits of them. Additive in v1 and read leniently, as element options are (not Chat's
// reject rule): both stay in the entry's field map exactly as read, so a value this build cannot read is kept, written
// back unchanged, and means the default (Single; the default arrangement).

static const TCHAR* const GAcSpellBarModeSplit = TEXT("split");

/** Value is a JSON integer in [Min, Max]. */
static bool AcSpellTabReadInteger(const TSharedPtr<FJsonValue>& Value, int32 Min, int32 Max, int32& OutInteger)
{
	if (!Value.IsValid() || Value->Type != EJson::Number)
	{
		return false;
	}
	const double Number = Value->AsNumber();
	if (!FMath::IsFinite(Number) || Number != FMath::FloorToDouble(Number) || Number < static_cast<double>(Min) ||
		Number > static_cast<double>(Max))
	{
		return false;
	}
	OutInteger = static_cast<int32>(Number);
	return true;
}

static TSharedRef<FJsonValue> AcSpellTabInteger(int32 Value)
{
	// Integers as written text: a double would print 8 as 8.0 in some writers.
	return MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%d"), Value));
}

FAcLayoutSpellTab FAcLayoutSpellTab::Clone() const
{
	FAcLayoutSpellTab Copy = *this;
	// Values are immutable once parsed; a copy of the field map is a deep enough copy.
	Copy.Extra = MakeShared<FJsonObject>();
	Copy.Extra->Values = Extra->Values;
	return Copy;
}

EAcSpellBarMode FAcLayoutEntry::GetSpellBarMode() const
{
	const TSharedPtr<FJsonValue> Value = Extra->TryGetField(AcLayoutProfileFormat::SpellBarModeField);
	return Value.IsValid() && Value->Type == EJson::String &&
		Value->AsString().Equals(GAcSpellBarModeSplit, ESearchCase::IgnoreCase) ? EAcSpellBarMode::Split
		: EAcSpellBarMode::Single;
}

bool FAcLayoutEntry::FindSpellTabs(TArray<FAcLayoutSpellTab>& OutTabs) const
{
	OutTabs.Reset();
	const TSharedPtr<FJsonValue> Value = Extra->TryGetField(AcLayoutProfileFormat::SpellTabsField);
	FString Error;
	return Value.IsValid() && AcLayoutProfileFormat::ParseSpellTabs(Value, OutTabs, Error);
}

FString AcLayoutProfileFormat::SpellBarWindowKey(int32 MainTab)
{
	return MainTab >= 1 && MainTab <= MaxSpellTabs
		? FString::Printf(TEXT("%s.%d"), SpellBarPanelKey, MainTab) : FString();
}

bool AcLayoutProfileFormat::ParseSpellBarWindowKey(const FString& Key, int32& OutMainTab)
{
	const FString Prefix = FString(SpellBarPanelKey) + TEXT(".");
	// One digit, 1-8: "ActionBar.01" or "ActionBar.9" is not a split window.
	if (Key.Len() != Prefix.Len() + 1 || !Key.StartsWith(Prefix, ESearchCase::IgnoreCase))
	{
		return false;
	}
	const TCHAR Digit = Key[Prefix.Len()];
	if (Digit < TEXT('1') || Digit > static_cast<TCHAR>(TEXT('0') + MaxSpellTabs))
	{
		return false;
	}
	OutMainTab = Digit - TEXT('0');
	return true;
}

bool AcLayoutProfileFormat::AreSpellTabsValid(TConstArrayView<FAcLayoutSpellTab> Tabs, FString& OutError)
{
	if (Tabs.IsEmpty() || Tabs.Num() > MaxSpellTabs)
	{
		OutError = FString::Printf(TEXT("must hold 1-%d tabs, not %d"), MaxSpellTabs, Tabs.Num());
		return false;
	}
	uint32 Seen = 0u;
	for (int32 Index = 0; Index < Tabs.Num(); ++Index)
	{
		const FAcLayoutSpellTab& Tab = Tabs[Index];
		if (Tab.Tab < 1 || Tab.Tab > MaxSpellTabs)
		{
			OutError = FString::Printf(TEXT("tab %d: tab must be 1-%d"), Index, MaxSpellTabs);
			return false;
		}
		const uint32 Bit = 1u << Tab.Tab;
		if ((Seen & Bit) != 0u)
		{
			OutError = FString::Printf(TEXT("tab %d: tab %d is repeated"), Index, Tab.Tab);
			return false;
		}
		Seen |= Bit;
		if (Tab.Window < 0 || Tab.Window > MaxSpellTabs)
		{
			OutError = FString::Printf(TEXT("tab %d: window must be 1-%d"), Index, MaxSpellTabs);
			return false;
		}
		if (Tab.Cells.Num() > MaxSpellTabCells)
		{
			OutError = FString::Printf(TEXT("tab %d: cells must hold at most %d slots"), Index, MaxSpellTabCells);
			return false;
		}
		for (const int32 Cell : Tab.Cells)
		{
			if (Cell < 0 || Cell > MaxSpellTabSpellId)
			{
				OutError = FString::Printf(TEXT("tab %d: a cell must be a spell id 0-%d"), Index, MaxSpellTabSpellId);
				return false;
			}
		}
	}
	return true;
}

bool AcLayoutProfileFormat::ParseSpellTabs(const TSharedPtr<FJsonValue>& Value, TArray<FAcLayoutSpellTab>& OutTabs,
	FString& OutError)
{
	OutTabs.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Value.IsValid() || !Value->TryGetArray(Items) || Items == nullptr)
	{
		OutError = TEXT("must be an array");
		return false;
	}
	for (int32 Index = 0; Index < Items->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!(*Items)[Index].IsValid() || !(*Items)[Index]->TryGetObject(Object) || Object == nullptr ||
			!Object->IsValid())
		{
			OutError = FString::Printf(TEXT("tab %d must be an object"), Index);
			OutTabs.Reset();
			return false;
		}
		FAcLayoutSpellTab Tab;
		bool bHasTab = false;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Object)->Values)
		{
			if (Field.Key == TEXT("tab"))
			{
				bHasTab = AcSpellTabReadInteger(Field.Value, 1, MaxSpellTabs, Tab.Tab);
			}
			else if (Field.Key == TEXT("window"))
			{
				// The window's main tab; one naming no main tab reads as the spell bar's own window (the owner's rule).
				if (!AcSpellTabReadInteger(Field.Value, 1, MaxSpellTabs, Tab.Window))
				{
					OutError = FString::Printf(TEXT("tab %d: window must be an integer 1-%d"), Index, MaxSpellTabs);
					OutTabs.Reset();
					return false;
				}
			}
			else if (Field.Key == TEXT("cells"))
			{
				const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
				if (!Field.Value.IsValid() || !Field.Value->TryGetArray(Cells) || Cells == nullptr)
				{
					OutError = FString::Printf(TEXT("tab %d: cells must be an array"), Index);
					OutTabs.Reset();
					return false;
				}
				Tab.bHasCells = true;
				for (const TSharedPtr<FJsonValue>& Cell : *Cells)
				{
					int32 SpellId = 0;
					if (!AcSpellTabReadInteger(Cell, 0, MaxSpellTabSpellId, SpellId))
					{
						OutError = FString::Printf(TEXT("tab %d: a cell must be a spell id 0-%d"), Index,
							MaxSpellTabSpellId);
						OutTabs.Reset();
						return false;
					}
					Tab.Cells.Add(SpellId);
				}
			}
			else
			{
				Tab.Extra->SetField(Field.Key, Field.Value);
			}
		}
		if (!bHasTab)
		{
			OutError = FString::Printf(TEXT("tab %d: tab must be an integer 1-%d"), Index, MaxSpellTabs);
			OutTabs.Reset();
			return false;
		}
		OutTabs.Add(MoveTemp(Tab));
	}
	if (!AreSpellTabsValid(OutTabs, OutError))
	{
		OutTabs.Reset();
		return false;
	}
	return true;
}

TSharedRef<FJsonValue> AcLayoutProfileFormat::SpellTabsToJson(TConstArrayView<FAcLayoutSpellTab> Tabs)
{
	TArray<TSharedPtr<FJsonValue>> Items;
	Items.Reserve(Tabs.Num());
	for (const FAcLayoutSpellTab& Tab : Tabs)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetField(TEXT("tab"), AcSpellTabInteger(Tab.Tab));
		if (Tab.Window != 0)
		{
			Object->SetField(TEXT("window"), AcSpellTabInteger(Tab.Window));
		}
		if (Tab.bHasCells)
		{
			TArray<TSharedPtr<FJsonValue>> Cells;
			Cells.Reserve(Tab.Cells.Num());
			for (const int32 Cell : Tab.Cells)
			{
				Cells.Add(AcSpellTabInteger(Cell));
			}
			Object->SetArrayField(TEXT("cells"), Cells);
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Tab.Extra->Values)
		{
			if (!Object->HasField(Field.Key))
			{
				Object->SetField(Field.Key, Field.Value);
			}
		}
		Items.Add(MakeShared<FJsonValueObject>(Object));
	}
	return MakeShared<FJsonValueArray>(Items);
}

//~ Store edits

bool FAcLayoutProfileStore::SetSpellBarMode(EAcSpellBarMode Mode, double Now)
{
	if (!IsActive())
	{
		return false;
	}
	const FString Key = AcLayoutProfileFormat::SpellBarPanelKey;
	const FAcLayoutEntry* Resolved = Find(*Key);
	const bool bHasField = Resolved && Resolved->Extra->HasField(AcLayoutProfileFormat::SpellBarModeField);
	// Unchanged: Single with no field, or Split already written as the game writes it.
	const bool bUnchanged = Mode == EAcSpellBarMode::Single ? !bHasField
		: Resolved && Resolved->Extra->HasTypedField<EJson::String>(AcLayoutProfileFormat::SpellBarModeField) &&
			Resolved->Extra->GetStringField(AcLayoutProfileFormat::SpellBarModeField) == GAcSpellBarModeSplit;
	if (bUnchanged)
	{
		return true;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	if (Mode == EAcSpellBarMode::Single)
	{
		// The default: the field goes rather than saying so; `spellTabs` and the windows' entries stay, unused.
		Entry.Extra->RemoveField(AcLayoutProfileFormat::SpellBarModeField);
	}
	else
	{
		Entry.Extra->SetStringField(AcLayoutProfileFormat::SpellBarModeField, GAcSpellBarModeSplit);
	}
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::SetSpellTabs(TConstArrayView<FAcLayoutSpellTab> Tabs, double Now)
{
	if (!IsActive())
	{
		return false;
	}
	FString Error;
	if (!AcLayoutProfileFormat::AreSpellTabsValid(Tabs, Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Spell tabs not recorded: the list %s"), *Error);
		return false;
	}
	const FString Key = AcLayoutProfileFormat::SpellBarPanelKey;
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.Extra->SetField(AcLayoutProfileFormat::SpellTabsField, AcLayoutProfileFormat::SpellTabsToJson(Tabs));
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}
