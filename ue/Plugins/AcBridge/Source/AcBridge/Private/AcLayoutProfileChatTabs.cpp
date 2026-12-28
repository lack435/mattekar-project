#include "AcLayoutProfileStore.h"

#include "AcBridgeLog.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// ADR 0046 P3 / docs/ui/layout-profile-format.md "Chat tabs": the `Chat` entry's tab list, and the
// store's tab edits. The filter keys themselves are AcChatTabs' (a key is data here).

static bool AcLayoutIsChatTabIdCharacter(TCHAR Char)
{
	return (Char >= TEXT('A') && Char <= TEXT('Z')) || (Char >= TEXT('a') && Char <= TEXT('z')) ||
		(Char >= TEXT('0') && Char <= TEXT('9')) || Char == TEXT('_') || Char == TEXT('-');
}

/** `floatingWindow` as read: a whole number from 1 to MaxFloatingChatWindows. */
static bool AcLayoutReadFloatingWindow(const TSharedPtr<FJsonValue>& Value, int32& OutNumber)
{
	double Number = 0.0;
	if (!Value.IsValid() || Value->Type != EJson::Number || !Value->TryGetNumber(Number) || Number < 1.0 ||
		Number > AcLayoutProfileFormat::MaxFloatingChatWindows || Number != FMath::FloorToDouble(Number))
	{
		return false;
	}
	OutNumber = static_cast<int32>(Number);
	return true;
}

FAcLayoutChatTab FAcLayoutChatTab::Clone() const
{
	FAcLayoutChatTab Copy = *this;
	// Values are immutable once parsed; a copy of the field map is a deep enough copy.
	Copy.Extra = MakeShared<FJsonObject>();
	Copy.Extra->Values = Extra->Values;
	return Copy;
}

bool AcLayoutProfileFormat::IsValidChatTabId(const FString& Id)
{
	if (Id.IsEmpty() || Id.Len() > MaxChatTabIdLength ||
		!((Id[0] >= TEXT('A') && Id[0] <= TEXT('Z')) || (Id[0] >= TEXT('a') && Id[0] <= TEXT('z'))))
	{
		return false;
	}
	for (const TCHAR Char : Id)
	{
		if (!AcLayoutIsChatTabIdCharacter(Char))
		{
			return false;
		}
	}
	return true;
}

bool AcLayoutProfileFormat::AreChatTabsValid(TConstArrayView<FAcLayoutChatTab> Tabs, FString& OutError)
{
	if (Tabs.IsEmpty() || Tabs.Num() > MaxChatTabs)
	{
		OutError = FString::Printf(TEXT("must hold 1-%d tabs, not %d"), MaxChatTabs, Tabs.Num());
		return false;
	}
	// FString compares and hashes ignoring case: ids are unique ignoring case.
	TSet<FString> Ids;
	for (int32 Index = 0; Index < Tabs.Num(); ++Index)
	{
		const FAcLayoutChatTab& Tab = Tabs[Index];
		if (!IsValidChatTabId(Tab.Id))
		{
			OutError = FString::Printf(TEXT("tab %d: id must be 1-%d of [A-Za-z0-9_-] starting with a letter"),
				Index, MaxChatTabIdLength);
			return false;
		}
		bool bRepeated = false;
		Ids.Add(Tab.Id, &bRepeated);
		if (bRepeated)
		{
			OutError = FString::Printf(TEXT("tab %d: id \"%s\" is repeated"), Index, *Tab.Id);
			return false;
		}
		if (Tab.Name.IsEmpty() || Tab.Name.Len() > MaxChatTabNameLength)
		{
			OutError = FString::Printf(TEXT("tab %d: name must be 1-%d characters"), Index, MaxChatTabNameLength);
			return false;
		}
	}
	return true;
}

bool AcLayoutProfileFormat::ParseChatTabs(const TSharedPtr<FJsonValue>& Value, TArray<FAcLayoutChatTab>& OutTabs,
	FString& OutError)
{
	OutTabs.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Value.IsValid() || !Value->TryGetArray(Items) || Items == nullptr)
	{
		OutError = TEXT("must be an array");
		return false;
	}
	if (Items->IsEmpty() || Items->Num() > MaxChatTabs)
	{
		OutError = FString::Printf(TEXT("must hold 1-%d tabs, not %d"), MaxChatTabs, Items->Num());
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
		FAcLayoutChatTab Tab;
		bool bHasId = false;
		bool bHasName = false;
		bool bHasFilters = false;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Object)->Values)
		{
			const TSharedPtr<FJsonValue>& FieldValue = Field.Value;
			const bool bString = FieldValue.IsValid() && FieldValue->Type == EJson::String;
			if (Field.Key == TEXT("id"))
			{
				bHasId = bString;
				Tab.Id = bString ? FieldValue->AsString() : FString();
			}
			else if (Field.Key == TEXT("name"))
			{
				bHasName = bString;
				Tab.Name = bString ? FieldValue->AsString() : FString();
			}
			else if (Field.Key == TEXT("window"))
			{
				// The window's main tab id; one naming no main tab reads as Chat's window (the domain's rule).
				if (!bString)
				{
					OutError = FString::Printf(TEXT("tab %d: window must be a string"), Index);
					OutTabs.Reset();
					return false;
				}
				Tab.Window = FieldValue->AsString();
			}
			else if (Field.Key == TEXT("countUnread") && FieldValue.IsValid() && FieldValue->Type == EJson::Boolean)
			{
				// Not a bool: kept as an unknown field, and the tab takes the default.
				Tab.CountUnread = FieldValue->AsBool();
			}
			else if (Field.Key == TEXT("timestamps") && FieldValue.IsValid() && FieldValue->Type == EJson::Boolean)
			{
				// Not a bool: kept as an unknown field, and the tab shows none.
				Tab.bShowTimestamps = FieldValue->AsBool();
			}
			else if (int32 Number = 0; Field.Key == TEXT("floatingWindow") && AcLayoutReadFloatingWindow(FieldValue, Number))
			{
				// Not a whole number 1-4: kept as an unknown field, and the tab has none.
				Tab.FloatingWindow = Number;
			}
			else if (Field.Key == TEXT("filters"))
			{
				const TArray<TSharedPtr<FJsonValue>>* Keys = nullptr;
				if (!FieldValue.IsValid() || !FieldValue->TryGetArray(Keys) || Keys == nullptr)
				{
					break;
				}
				bHasFilters = true;
				for (const TSharedPtr<FJsonValue>& Key : *Keys)
				{
					if (!Key.IsValid() || Key->Type != EJson::String)
					{
						bHasFilters = false;
						break;
					}
					Tab.Filters.Add(Key->AsString());
				}
			}
			else
			{
				Tab.Extra->SetField(Field.Key, FieldValue);
			}
		}
		if (!bHasId || !bHasName)
		{
			OutError = FString::Printf(TEXT("tab %d: id and name must be strings"), Index);
			OutTabs.Reset();
			return false;
		}
		if (!bHasFilters)
		{
			OutError = FString::Printf(TEXT("tab %d: filters must be an array of strings"), Index);
			OutTabs.Reset();
			return false;
		}
		OutTabs.Add(MoveTemp(Tab));
	}
	if (!AreChatTabsValid(OutTabs, OutError))
	{
		OutTabs.Reset();
		return false;
	}
	return true;
}

TSharedRef<FJsonValue> AcLayoutProfileFormat::ChatTabsToJson(TConstArrayView<FAcLayoutChatTab> Tabs)
{
	TArray<TSharedPtr<FJsonValue>> Items;
	Items.Reserve(Tabs.Num());
	for (const FAcLayoutChatTab& Tab : Tabs)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Tab.Id);
		Object->SetStringField(TEXT("name"), Tab.Name);
		TArray<TSharedPtr<FJsonValue>> Keys;
		Keys.Reserve(Tab.Filters.Num());
		for (const FString& Key : Tab.Filters)
		{
			Keys.Add(MakeShared<FJsonValueString>(Key));
		}
		Object->SetArrayField(TEXT("filters"), Keys);
		if (!Tab.Window.IsEmpty())
		{
			Object->SetStringField(TEXT("window"), Tab.Window);
		}
		if (Tab.CountUnread.IsSet())
		{
			Object->SetBoolField(TEXT("countUnread"), Tab.CountUnread.GetValue());
		}
		if (Tab.bShowTimestamps)
		{
			Object->SetBoolField(TEXT("timestamps"), true);
		}
		if (Tab.FloatingWindow != 0)
		{
			Object->SetNumberField(TEXT("floatingWindow"), Tab.FloatingWindow);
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

bool FAcLayoutProfileStore::SetChatTabs(TConstArrayView<FAcLayoutChatTab> Tabs, double Now)
{
	if (!IsActive())
	{
		return false;
	}
	FString Error;
	if (!AcLayoutProfileFormat::AreChatTabsValid(Tabs, Error))
	{
		// The writer never emits a file the reader would reject.
		UE_LOG(LogAcUi, Warning, TEXT("Chat tabs not recorded: the list %s"), *Error);
		return false;
	}
	const FString Key = AcLayoutProfileFormat::ChatPanelKey;
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasChatTabs = true;
	Entry.ChatTabs.Reset(Tabs.Num());
	for (const FAcLayoutChatTab& Tab : Tabs)
	{
		Entry.ChatTabs.Add(Tab.Clone());
	}
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::RemovePanelEntry(FName Id, double Now)
{
	if (!IsActive() || !bHasCharacter || Character.Panels.Remove(Id.ToString()) == 0)
	{
		return false;
	}
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::IsChatTabIdTaken(const FString& Id) const
{
	if (!IsActive())
	{
		return false;
	}
	const FString PanelKey = FString(AcLayoutProfileFormat::ChatPanelKey) + TEXT(".") + Id;
	for (const FAcLayoutDocument* Document : {bHasCharacter ? &Character : nullptr,
		bHasAccountDefault ? &AccountDefault : nullptr})
	{
		if (Document == nullptr)
		{
			continue;
		}
		// Panel keys compare ignoring case (FString's TMap keys).
		if (Document->Panels.Contains(PanelKey))
		{
			return true;
		}
		if (const FAcLayoutEntry* Chat = Document->Panels.Find(AcLayoutProfileFormat::ChatPanelKey))
		{
			for (const FAcLayoutChatTab& Tab : Chat->ChatTabs)
			{
				if (Tab.Id.Equals(Id, ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
		}
	}
	return false;
}
