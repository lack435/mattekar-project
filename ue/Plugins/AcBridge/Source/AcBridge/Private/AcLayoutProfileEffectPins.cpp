#include "AcLayoutProfileStore.h"

#include "AcBridgeLog.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// #2190 / docs/ui/layout-profile-format.md "Effect pins": the `EffectPins` entry's pin list, and the
// store's pin edit. Additive in v1, like Chat's `tabs`: a malformed list rejects the file (to its .lkg).

/** A uint32's range: a spell category and an icon id are the client's 32-bit values. */
static constexpr int64 GAcEffectPinMaxId = 0xFFFFFFFFll;

/** Value is a JSON integer in [Min, Max]. */
static bool AcEffectPinReadInteger(const TSharedPtr<FJsonValue>& Value, int64 Min, int64 Max, int64& OutInteger)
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
	OutInteger = static_cast<int64>(Number);
	return true;
}

FAcLayoutEffectPin FAcLayoutEffectPin::Clone() const
{
	FAcLayoutEffectPin Copy = *this;
	// Values are immutable once parsed; a copy of the field map is a deep enough copy.
	Copy.Extra = MakeShared<FJsonObject>();
	Copy.Extra->Values = Extra->Values;
	return Copy;
}

bool FAcLayoutEffectPin::HasSameKey(const FAcLayoutEffectPin& Other) const
{
	// A category pin and a spell pin never share a key, whatever their numbers.
	if ((Category != 0) != (Other.Category != 0))
	{
		return false;
	}
	return Category != 0 ? Category == Other.Category : SpellId == Other.SpellId;
}

bool AcLayoutProfileFormat::AreEffectPinsValid(TConstArrayView<FAcLayoutEffectPin> Pins, FString& OutError)
{
	if (Pins.Num() > MaxEffectPins)
	{
		OutError = FString::Printf(TEXT("must hold 0-%d pins, not %d"), MaxEffectPins, Pins.Num());
		return false;
	}
	for (int32 Index = 0; Index < Pins.Num(); ++Index)
	{
		const FAcLayoutEffectPin& Pin = Pins[Index];
		if (Pin.SpellId < 1 || Pin.SpellId > MaxEffectPinSpellId)
		{
			OutError = FString::Printf(TEXT("pin %d: spell must be 1-%lld"), Index, MaxEffectPinSpellId);
			return false;
		}
		if (Pin.Category < 0 || Pin.Category > GAcEffectPinMaxId)
		{
			OutError = FString::Printf(TEXT("pin %d: category must be 0-%lld"), Index, GAcEffectPinMaxId);
			return false;
		}
		if (Pin.IconId < 0 || Pin.IconId > GAcEffectPinMaxId)
		{
			OutError = FString::Printf(TEXT("pin %d: icon must be 0-%lld"), Index, GAcEffectPinMaxId);
			return false;
		}
		if (Pin.Name.Len() > MaxEffectPinNameLength)
		{
			OutError = FString::Printf(TEXT("pin %d: name must be 0-%d characters"), Index, MaxEffectPinNameLength);
			return false;
		}
		for (int32 Earlier = 0; Earlier < Index; ++Earlier)
		{
			if (Pins[Earlier].HasSameKey(Pin))
			{
				OutError = FString::Printf(TEXT("pin %d repeats pin %d's %s"), Index, Earlier,
					Pin.Category != 0 ? TEXT("category") : TEXT("spell"));
				return false;
			}
		}
	}
	return true;
}

bool AcLayoutProfileFormat::ParseEffectPins(const TSharedPtr<FJsonValue>& Value, TArray<FAcLayoutEffectPin>& OutPins,
	FString& OutError)
{
	OutPins.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Value.IsValid() || !Value->TryGetArray(Items) || !Items)
	{
		OutError = TEXT("must be an array");
		return false;
	}
	if (Items->Num() > MaxEffectPins)
	{
		OutError = FString::Printf(TEXT("must hold 0-%d pins, not %d"), MaxEffectPins, Items->Num());
		return false;
	}
	for (int32 Index = 0; Index < Items->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!(*Items)[Index].IsValid() || !(*Items)[Index]->TryGetObject(Object) || !Object || !Object->IsValid())
		{
			OutError = FString::Printf(TEXT("pin %d must be an object"), Index);
			OutPins.Reset();
			return false;
		}
		FAcLayoutEffectPin Pin;
		bool bHasCategory = false;
		bool bHasSpell = false;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Object)->Values)
		{
			const TSharedPtr<FJsonValue>& FieldValue = Field.Value;
			bool bRead = true;
			if (Field.Key == TEXT("category"))
			{
				bRead = AcEffectPinReadInteger(FieldValue, 0, GAcEffectPinMaxId, Pin.Category);
				bHasCategory = bRead;
			}
			else if (Field.Key == TEXT("spell"))
			{
				bRead = AcEffectPinReadInteger(FieldValue, 1, MaxEffectPinSpellId, Pin.SpellId);
				bHasSpell = bRead;
			}
			else if (Field.Key == TEXT("icon"))
			{
				bRead = AcEffectPinReadInteger(FieldValue, 0, GAcEffectPinMaxId, Pin.IconId);
			}
			else if (Field.Key == TEXT("name"))
			{
				bRead = FieldValue.IsValid() && FieldValue->Type == EJson::String;
				Pin.Name = bRead ? FieldValue->AsString() : FString();
			}
			else
			{
				if (FieldValue.IsValid() && FieldValue->Type == EJson::Number && !FMath::IsFinite(FieldValue->AsNumber()))
				{
					OutError = FString::Printf(TEXT("pin %d: %s is not finite"), Index, *Field.Key);
					OutPins.Reset();
					return false;
				}
				Pin.Extra->SetField(Field.Key, FieldValue);
			}
			if (!bRead)
			{
				OutError = FString::Printf(TEXT("pin %d: %s is malformed"), Index, *Field.Key);
				OutPins.Reset();
				return false;
			}
		}
		if (!bHasCategory || !bHasSpell)
		{
			OutError = FString::Printf(TEXT("pin %d: category and spell are required"), Index);
			OutPins.Reset();
			return false;
		}
		OutPins.Add(MoveTemp(Pin));
	}
	if (!AreEffectPinsValid(OutPins, OutError))
	{
		OutPins.Reset();
		return false;
	}
	return true;
}

TSharedRef<FJsonValue> AcLayoutProfileFormat::EffectPinsToJson(TConstArrayView<FAcLayoutEffectPin> Pins)
{
	TArray<TSharedPtr<FJsonValue>> Items;
	Items.Reserve(Pins.Num());
	for (const FAcLayoutEffectPin& Pin : Pins)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		// Integers as written text: a double would print 65535 as 65535.0 in some writers.
		Object->SetField(TEXT("category"), MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%lld"), Pin.Category)));
		Object->SetField(TEXT("spell"), MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%lld"), Pin.SpellId)));
		Object->SetStringField(TEXT("name"), Pin.Name);
		Object->SetField(TEXT("icon"), MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%lld"), Pin.IconId)));
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Pin.Extra->Values)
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

bool FAcLayoutProfileStore::SetEffectPins(TConstArrayView<FAcLayoutEffectPin> Pins, double Now)
{
	if (!IsActive())
	{
		return false;
	}
	FString Error;
	if (!AcLayoutProfileFormat::AreEffectPinsValid(Pins, Error))
	{
		// The writer never emits a file the reader would reject.
		UE_LOG(LogAcUi, Warning, TEXT("Effect pins not recorded: the list %s"), *Error);
		return false;
	}
	const FString Key = AcLayoutProfileFormat::EffectPinsPanelKey;
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasEffectPins = true;
	Entry.EffectPins.Reset(Pins.Num());
	for (const FAcLayoutEffectPin& Pin : Pins)
	{
		Entry.EffectPins.Add(Pin.Clone());
	}
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}
