#include "AcLayoutProfileStore.h"

#include "AcBridgeLog.h"
#include "AcLocalSettingsScope.h"
#include "AcUiPanelRegistry.h"
#include "Util/AcAtomicFile.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// ADR 0046 section 5 / docs/ui/layout-profile-format.md: the per-character layout profiles.

namespace
{
	const TCHAR* const GAcLayoutKnownTopFields[] = {
		TEXT("schema"), TEXT("version"), TEXT("inherits"), TEXT("panels"), TEXT("character")};

	bool AcLayoutIsKnownTopField(const FString& Name)
	{
		for (const TCHAR* Known : GAcLayoutKnownTopFields)
		{
			if (Name == Known)
			{
				return true;
			}
		}
		return false;
	}

	TSharedRef<FJsonObject> AcLayoutCloneObject(const TSharedRef<FJsonObject>& Source)
	{
		// Values are immutable once parsed; a shallow copy of the field map is a deep enough copy.
		TSharedRef<FJsonObject> Copy = MakeShared<FJsonObject>();
		Copy->Values = Source->Values;
		return Copy;
	}

	/** Two finite numbers in [Min, Max]. */
	bool AcLayoutReadPair(const TSharedPtr<FJsonValue>& Value, double Min, double Max, bool bExclusiveMin,
		FVector2D& OutPair)
	{
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Value.IsValid() || !Value->TryGetArray(Items) || Items == nullptr || Items->Num() != 2)
		{
			return false;
		}
		double Parts[2] = {0.0, 0.0};
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const TSharedPtr<FJsonValue>& Item = (*Items)[Index];
			if (!Item.IsValid() || Item->Type != EJson::Number)
			{
				return false;
			}
			const double Number = Item->AsNumber();
			if (!FMath::IsFinite(Number) || Number > Max || Number < Min || (bExclusiveMin && Number <= Min))
			{
				return false;
			}
			Parts[Index] = Number;
		}
		OutPair = FVector2D(Parts[0], Parts[1]);
		return true;
	}

	/**
	 * One panel entry. `tabs` is a known field only on the `Chat` entry, and `pins` only on the `EffectPins`
	 * entry; elsewhere each is kept like any unknown field. A lenient (newer-version) read keeps a malformed
	 * `tabs` or `pins` unread in Extra.
	 */
	bool AcLayoutParseEntry(const FString& PanelKey, const FJsonObject& Object, bool bStrict, FAcLayoutEntry& OutEntry,
		FString& OutError)
	{
		OutEntry = FAcLayoutEntry();
		const bool bChatEntry = PanelKey.Equals(AcLayoutProfileFormat::ChatPanelKey, ESearchCase::IgnoreCase);
		const bool bEffectPinsEntry = PanelKey.Equals(AcLayoutProfileFormat::EffectPinsPanelKey, ESearchCase::IgnoreCase);
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Object.Values)
		{
			const FString& Name = Field.Key;
			const TSharedPtr<FJsonValue>& Value = Field.Value;
			if (Name == TEXT("anchor"))
			{
				if (!AcLayoutReadPair(Value, 0.0, 1.0, false, OutEntry.Anchor))
				{
					OutError = TEXT("anchor must be two finite numbers in [0, 1]");
					return false;
				}
				OutEntry.bHasAnchor = true;
				continue;
			}
			if (Name == TEXT("size"))
			{
				if (!AcLayoutReadPair(Value, 0.0, AcLayoutProfileFormat::MaxSize, true, OutEntry.Size))
				{
					OutError = TEXT("size must be two finite positive numbers");
					return false;
				}
				OutEntry.bHasSize = true;
				continue;
			}
			if (Name == TEXT("detached"))
			{
				if (!Value.IsValid() || Value->Type != EJson::Boolean)
				{
					OutError = TEXT("detached must be a boolean");
					return false;
				}
				OutEntry.bHasDetached = true;
				OutEntry.bDetached = Value->AsBool();
				continue;
			}
			if (bChatEntry && Name == TEXT("tabs"))
			{
				FString TabsError;
				if (AcLayoutProfileFormat::ParseChatTabs(Value, OutEntry.ChatTabs, TabsError))
				{
					OutEntry.bHasChatTabs = true;
					continue;
				}
				OutEntry.ChatTabs.Reset();
				if (bStrict)
				{
					OutError = FString::Printf(TEXT("tabs: %s"), *TabsError);
					return false;
				}
				// A newer version's tabs this build cannot read: kept as they are, read as the defaults.
				OutEntry.Extra->SetField(Name, Value);
				continue;
			}
			// #2190: the pinned effects, like Chat's tabs: a known field on the `EffectPins` entry only.
			if (bEffectPinsEntry && Name == TEXT("pins"))
			{
				FString PinsError;
				if (AcLayoutProfileFormat::ParseEffectPins(Value, OutEntry.EffectPins, PinsError))
				{
					OutEntry.bHasEffectPins = true;
					continue;
				}
				OutEntry.EffectPins.Reset();
				if (bStrict)
				{
					OutError = FString::Printf(TEXT("pins: %s"), *PinsError);
					return false;
				}
				// A newer version's pins this build cannot read: kept as they are, read as none pinned.
				OutEntry.Extra->SetField(Name, Value);
				continue;
			}
			// ADR 0046 P5-3: a HUD element's look. The reader's rule is v1's (any finite scale >= 0, opacity in
			// [0, 1]); the values are kept as read and the panel applies them clamped.
			if (Name == TEXT("visible"))
			{
				if (!Value.IsValid() || Value->Type != EJson::Boolean)
				{
					OutError = TEXT("visible must be a boolean");
					return false;
				}
				OutEntry.bHasVisible = true;
				OutEntry.bVisible = Value->AsBool();
				continue;
			}
			if (Name == TEXT("scale") || Name == TEXT("opacity"))
			{
				if (!Value.IsValid() || Value->Type != EJson::Number || !FMath::IsFinite(Value->AsNumber()) ||
					Value->AsNumber() < 0.0 || (Name == TEXT("opacity") && Value->AsNumber() > 1.0))
				{
					OutError = FString::Printf(TEXT("%s must be a finite number%s"), *Name,
						Name == TEXT("opacity") ? TEXT(" in [0, 1]") : TEXT(" >= 0"));
					return false;
				}
				if (Name == TEXT("scale"))
				{
					OutEntry.bHasScale = true;
					OutEntry.Scale = Value->AsNumber();
				}
				else
				{
					OutEntry.bHasOpacity = true;
					OutEntry.Opacity = Value->AsNumber();
				}
				continue;
			}
			// #2402: the element's options. Lenient on purpose: every element option adds members, so a member
			// this build does not know, or a value it cannot read, is kept as read and means the option's default;
			// `options` that is not an object is kept like an unknown field. A later build's option never costs an
			// older one the file.
			if (Name == TEXT("options") && Value.IsValid() && Value->Type == EJson::Object && Value->AsObject().IsValid())
			{
				OutEntry.Options = AcLayoutCloneObject(Value->AsObject().ToSharedRef());
				continue;
			}
			if (Value.IsValid() && Value->Type == EJson::Number && !FMath::IsFinite(Value->AsNumber()))
			{
				OutError = FString::Printf(TEXT("%s is not finite"), *Name);
				return false;
			}
			OutEntry.Extra->SetField(Name, Value);
		}
		return true;
	}

	/** A number as JSON text with at most Decimals places and no trailing zeros. */
	TSharedRef<FJsonValue> AcLayoutNumber(double Value, int32 Decimals)
	{
		FString Text = Decimals >= 4 ? FString::Printf(TEXT("%.4f"), Value)
			: Decimals >= 2 ? FString::Printf(TEXT("%.2f"), Value) : FString::Printf(TEXT("%.0f"), Value);
		if (Text.Contains(TEXT(".")))
		{
			while (Text.EndsWith(TEXT("0")))
			{
				Text.LeftChopInline(1, EAllowShrinking::No);
			}
			if (Text.EndsWith(TEXT(".")))
			{
				Text.LeftChopInline(1, EAllowShrinking::No);
			}
		}
		if (Text == TEXT("-0"))
		{
			Text = TEXT("0");
		}
		return MakeShared<FJsonValueNumberString>(Text);
	}

	/** A number as the shortest JSON text that reads back as exactly Value (a value kept as read). */
	TSharedRef<FJsonValue> AcLayoutExactNumber(double Value)
	{
		FString Text;
		for (int32 Precision = 1; Precision <= 17; ++Precision)
		{
			Text = FString::Printf(TEXT("%.*g"), Precision, Value);
			if (FCString::Atod(*Text) == Value)
			{
				break;
			}
		}
		return MakeShared<FJsonValueNumberString>(Text);
	}

	TSharedRef<FJsonValue> AcLayoutPair(const FVector2D& Pair, int32 Decimals)
	{
		TArray<TSharedPtr<FJsonValue>> Items;
		Items.Add(AcLayoutNumber(Pair.X, Decimals));
		Items.Add(AcLayoutNumber(Pair.Y, Decimals));
		return MakeShared<FJsonValueArray>(Items);
	}

	TSharedRef<FJsonObject> AcLayoutEntryToJson(const FAcLayoutEntry& Entry)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		if (Entry.bHasAnchor)
		{
			Object->SetField(TEXT("anchor"), AcLayoutPair(Entry.Anchor, 4));
		}
		if (Entry.bHasSize)
		{
			// Two decimals: a size under 0.005 would round to 0, which the reader rejects.
			constexpr double MinWrittenSize = 0.01;
			Object->SetField(TEXT("size"), AcLayoutPair(FVector2D(FMath::Max(Entry.Size.X, MinWrittenSize),
				FMath::Max(Entry.Size.Y, MinWrittenSize)), 2));
		}
		if (Entry.bHasDetached)
		{
			Object->SetBoolField(TEXT("detached"), Entry.bDetached);
		}
		if (Entry.bHasChatTabs)
		{
			Object->SetField(TEXT("tabs"), AcLayoutProfileFormat::ChatTabsToJson(Entry.ChatTabs));
		}
		if (Entry.bHasEffectPins)
		{
			Object->SetField(TEXT("pins"), AcLayoutProfileFormat::EffectPinsToJson(Entry.EffectPins));
		}
		if (Entry.bHasVisible)
		{
			Object->SetBoolField(TEXT("visible"), Entry.bVisible);
		}
		// Exactly as held (the setters write steps of 0.05): a value read from the file goes back unchanged, so
		// a rewrite never loses what v1 accepted.
		if (Entry.bHasScale)
		{
			Object->SetField(TEXT("scale"), AcLayoutExactNumber(Entry.Scale));
		}
		if (Entry.bHasOpacity)
		{
			Object->SetField(TEXT("opacity"), AcLayoutExactNumber(Entry.Opacity));
		}
		// #2402: as held (members this build does not know included); empty is absent.
		if (Entry.Options->Values.Num() > 0)
		{
			Object->SetObjectField(TEXT("options"), AcLayoutCloneObject(Entry.Options));
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Entry.Extra->Values)
		{
			if (!Object->HasField(Field.Key))
			{
				Object->SetField(Field.Key, Field.Value);
			}
		}
		return Object;
	}

	bool AcLayoutWriteJson(const FAcLayoutDocument& Document, TArray<uint8>& OutBytes)
	{
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("schema"), AcLayoutProfileFormat::Schema);
		Root->SetField(TEXT("version"), AcLayoutNumber(AcLayoutProfileFormat::Version, 0));
		Root->SetBoolField(TEXT("inherits"), Document.bInherits);
		TArray<FString> Keys;
		Document.Panels.GetKeys(Keys);
		Keys.Sort();
		TSharedRef<FJsonObject> Panels = MakeShared<FJsonObject>();
		for (const FString& Key : Keys)
		{
			Panels->SetObjectField(Key, AcLayoutEntryToJson(Document.Panels.FindChecked(Key)));
		}
		Root->SetObjectField(TEXT("panels"), Panels);
		if (!Document.Character.IsEmpty())
		{
			Root->SetStringField(TEXT("character"), Document.Character);
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Document.Extra->Values)
		{
			if (!AcLayoutIsKnownTopField(Field.Key))
			{
				Root->SetField(Field.Key, Field.Value);
			}
		}
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
		if (!FJsonSerializer::Serialize(Root, Writer))
		{
			return false;
		}
		Text += TEXT("\n");
		const FTCHARToUTF8 Utf8(*Text);
		OutBytes.Reset(Utf8.Length());
		OutBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		return true;
	}

	enum class EAcLayoutLoad : uint8
	{
		Missing,
		Loaded,
		Recovered,
		Rejected,
	};

	bool AcLayoutReadFile(const FString& Path, FAcLayoutDocument& OutDocument, FString& OutError)
	{
		const int64 Size = IFileManager::Get().FileSize(*Path);
		if (Size < 0)
		{
			OutError = TEXT("missing");
			return false;
		}
		if (Size > AcLayoutProfileFormat::MaxBytes)
		{
			OutError = FString::Printf(TEXT("%lld bytes is over the %d byte cap"), Size,
				AcLayoutProfileFormat::MaxBytes);
			return false;
		}
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path))
		{
			OutError = TEXT("could not be read");
			return false;
		}
		return AcLayoutProfileFormat::Parse(Bytes, OutDocument, OutError);
	}

	/** Path, else its .lkg when Path exists but is rejected. A missing Path is Missing. */
	EAcLayoutLoad AcLayoutLoad(const FString& Path, FAcLayoutDocument& OutDocument, FString& OutDiagnostic)
	{
		OutDocument = FAcLayoutDocument();
		if (!FPaths::FileExists(Path))
		{
			return EAcLayoutLoad::Missing;
		}
		FString Error;
		if (AcLayoutReadFile(Path, OutDocument, Error))
		{
			return EAcLayoutLoad::Loaded;
		}
		FString RecoveryError;
		if (AcLayoutReadFile(Path + TEXT(".lkg"), OutDocument, RecoveryError))
		{
			OutDiagnostic = FString::Printf(TEXT("%s rejected (%s); recovered its .lkg"),
				*FPaths::GetCleanFilename(Path), *Error);
			UE_LOG(LogAcUi, Warning, TEXT("Layout profile %s"), *OutDiagnostic);
			return EAcLayoutLoad::Recovered;
		}
		OutDocument = FAcLayoutDocument();
		OutDiagnostic = FString::Printf(TEXT("%s rejected (%s); recovery unavailable (%s)"),
			*FPaths::GetCleanFilename(Path), *Error, *RecoveryError);
		UE_LOG(LogAcUi, Warning, TEXT("Layout profile %s"), *OutDiagnostic);
		return EAcLayoutLoad::Rejected;
	}

	bool AcLayoutIsSafeToken(const FString& Token)
	{
		if (Token.IsEmpty() || Token.Len() > 64)
		{
			return false;
		}
		for (const TCHAR Char : Token)
		{
			if (!FChar::IsAlnum(Char) && Char != TEXT('-') && Char != TEXT('_'))
			{
				return false;
			}
		}
		return true;
	}
}

//~ Entries and documents

FAcLayoutEntry FAcLayoutEntry::Clone() const
{
	FAcLayoutEntry Copy = *this;
	Copy.Options = AcLayoutCloneObject(Options);
	Copy.Extra = AcLayoutCloneObject(Extra);
	for (FAcLayoutChatTab& Tab : Copy.ChatTabs)
	{
		Tab = Tab.Clone();
	}
	for (FAcLayoutEffectPin& Pin : Copy.EffectPins)
	{
		Pin = Pin.Clone();
	}
	return Copy;
}

bool FAcLayoutDocument::IsReadOnly() const
{
	return Version > AcLayoutProfileFormat::Version;
}

FAcLayoutDocument FAcLayoutDocument::Clone() const
{
	FAcLayoutDocument Copy;
	Copy.Version = Version;
	Copy.bInherits = bInherits;
	Copy.Character = Character;
	for (const TPair<FString, FAcLayoutEntry>& Pair : Panels)
	{
		Copy.Panels.Add(Pair.Key, Pair.Value.Clone());
	}
	Copy.Extra = AcLayoutCloneObject(Extra);
	return Copy;
}

//~ Format

bool AcLayoutProfileFormat::IsValidPanelKey(const FString& Id)
{
	if (Id.IsEmpty() || Id.Len() > 64 || !FChar::IsAlpha(Id[0]))
	{
		return false;
	}
	for (const TCHAR Char : Id)
	{
		if (!FChar::IsAlnum(Char) && Char != TEXT('_') && Char != TEXT('.') && Char != TEXT('-'))
		{
			return false;
		}
	}
	return true;
}

bool AcLayoutProfileFormat::Parse(TArrayView<const uint8> Bytes, FAcLayoutDocument& OutDocument, FString& OutError)
{
	OutDocument = FAcLayoutDocument();
	OutError.Reset();
	if (Bytes.Num() > MaxBytes)
	{
		OutError = FString::Printf(TEXT("%d bytes is over the %d byte cap"), Bytes.Num(), MaxBytes);
		return false;
	}
	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FString Text(Converted.Length(), Converted.Get());
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("not a JSON object");
		return false;
	}
	FString SchemaName;
	if (!Root->TryGetStringField(TEXT("schema"), SchemaName) || SchemaName != Schema)
	{
		OutError = FString::Printf(TEXT("schema is not \"%s\""), Schema);
		return false;
	}
	const TSharedPtr<FJsonValue> VersionValue = Root->TryGetField(TEXT("version"));
	const double VersionNumber = VersionValue.IsValid() && VersionValue->Type == EJson::Number
		? VersionValue->AsNumber() : 0.0;
	if (!FMath::IsFinite(VersionNumber) || VersionNumber < 1.0 || VersionNumber > MAX_int32 ||
		VersionNumber != FMath::FloorToDouble(VersionNumber))
	{
		OutError = TEXT("version must be an integer >= 1");
		return false;
	}
	OutDocument.Version = static_cast<int32>(VersionNumber);
	// A later version may have changed a field's meaning: read what parses, write nothing.
	const bool bStrict = !OutDocument.IsReadOnly();
	if (const TSharedPtr<FJsonValue> Inherits = Root->TryGetField(TEXT("inherits")))
	{
		if (Inherits->Type == EJson::Boolean)
		{
			OutDocument.bInherits = Inherits->AsBool();
		}
		else if (bStrict)
		{
			OutError = TEXT("inherits must be a boolean");
			return false;
		}
	}
	// ADR 0046 P5-4: the character's name. Kept as read; a newer version's that does not read is left out.
	if (const TSharedPtr<FJsonValue> CharacterValue = Root->TryGetField(TEXT("character")))
	{
		FString Name;
		if (CharacterValue->TryGetString(Name) && CharacterValue->Type == EJson::String && !Name.IsEmpty() &&
			Name.Len() <= MaxCharacterNameLength)
		{
			OutDocument.Character = Name;
		}
		else if (bStrict)
		{
			OutError = FString::Printf(TEXT("character must be a name of 1-%d characters"), MaxCharacterNameLength);
			return false;
		}
	}
	if (const TSharedPtr<FJsonValue> PanelsValue = Root->TryGetField(TEXT("panels")))
	{
		const TSharedPtr<FJsonObject>* Panels = nullptr;
		if (!PanelsValue->TryGetObject(Panels) || Panels == nullptr || !Panels->IsValid())
		{
			OutError = TEXT("panels must be an object");
			return false;
		}
		if ((*Panels)->Values.Num() > MaxPanels)
		{
			OutError = FString::Printf(TEXT("%d panels is over the %d panel cap"),
				(*Panels)->Values.Num(), MaxPanels);
			return false;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Panels)->Values)
		{
			const TSharedPtr<FJsonObject>* EntryObject = nullptr;
			FAcLayoutEntry Entry;
			FString EntryError;
			if (!IsValidPanelKey(Pair.Key))
			{
				EntryError = TEXT("is not a valid panel id");
			}
			else if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(EntryObject) ||
				EntryObject == nullptr || !EntryObject->IsValid())
			{
				EntryError = TEXT("must be an object");
			}
			else if (AcLayoutParseEntry(Pair.Key, **EntryObject, bStrict, Entry, EntryError))
			{
				OutDocument.Panels.Add(Pair.Key, MoveTemp(Entry));
				continue;
			}
			if (bStrict)
			{
				OutError = FString::Printf(TEXT("panel \"%s\": %s"), *Pair.Key, *EntryError);
				OutDocument = FAcLayoutDocument();
				return false;
			}
		}
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Root->Values)
	{
		if (!AcLayoutIsKnownTopField(Field.Key))
		{
			OutDocument.Extra->SetField(Field.Key, Field.Value);
		}
	}
	return true;
}

bool AcLayoutProfileFormat::Serialize(const FAcLayoutDocument& Document, const TSet<FString>& KeptIds,
	TArray<uint8>& OutBytes, FString& OutError)
{
	OutBytes.Reset();
	OutError.Reset();
	// #2190: a pin list the reader would reject is never written (SetEffectPins validates too; a document built
	// by hand need not have).
	// The reader's rule: the key matches ignoring case.
	for (const TPair<FString, FAcLayoutEntry>& Pair : Document.Panels)
	{
		FString PinsError;
		if (Pair.Value.bHasEffectPins && Pair.Key.Equals(EffectPinsPanelKey, ESearchCase::IgnoreCase) &&
			!AreEffectPinsValid(Pair.Value.EffectPins, PinsError))
		{
			OutError = FString::Printf(TEXT("panel \"%s\": pins: %s"), *Pair.Key, *PinsError);
			return false;
		}
	}
	if (!AcLayoutWriteJson(Document, OutBytes))
	{
		OutError = TEXT("the document could not be serialized");
		return false;
	}
	if (Document.Panels.Num() <= MaxPanels && OutBytes.Num() <= MaxBytes)
	{
		return true;
	}
	// Over a cap: first give up the ids no registered or presented panel uses.
	FAcLayoutDocument Trimmed = Document.Clone();
	TArray<FString> DroppedIds;
	for (auto It = Trimmed.Panels.CreateIterator(); It; ++It)
	{
		if (!KeptIds.Contains(It.Key()) && AcUiPanels::FindDescriptor(FName(*It.Key())) == nullptr)
		{
			DroppedIds.Add(It.Key());
			It.RemoveCurrent();
		}
	}
	const int32 Dropped = DroppedIds.Num();
	DroppedIds.Sort();
	UE_LOG(LogAcUi, Log, TEXT("Layout profile over its cap: dropped the entries of %d unknown panels not presented "
		"this session (%s%s)"), Dropped, *FString::Join(TArrayView<const FString>(DroppedIds).Left(8), TEXT(", ")),
		Dropped > 8 ? TEXT(", ...") : TEXT(""));
	if (!AcLayoutWriteJson(Trimmed, OutBytes))
	{
		OutBytes.Reset();
		OutError = TEXT("the document could not be serialized");
		return false;
	}
	if (Trimmed.Panels.Num() > MaxPanels || OutBytes.Num() > MaxBytes)
	{
		OutError = FString::Printf(TEXT("%d panels in %d bytes is over the %d panel / %d byte cap after "
			"dropping %d unknown ids"), Trimmed.Panels.Num(), OutBytes.Num(), MaxPanels, MaxBytes, Dropped);
		OutBytes.Reset();
		return false;
	}
	return true;
}

//~ Store

FString FAcLayoutProfileStore::DefaultRoot()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"));
}

FString FAcLayoutProfileStore::SeedPath(const FString& InRoot)
{
	return FPaths::Combine(InRoot, TEXT("Layout"), TEXT("legacy_hud_layout.json"));
}

FAcLayoutProfileStore::FAcLayoutProfileStore()
	: Root(DefaultRoot())
{
}

void FAcLayoutProfileStore::SetRoot(const FString& InRoot)
{
	check(!IsActive());
	Root = InRoot;
}

FString FAcLayoutProfileStore::GetLayoutDirectory() const
{
	return FPaths::Combine(Root, TEXT("Accounts"), AccountToken, TEXT("Layout"));
}

FString FAcLayoutProfileStore::GetAccountDefaultPath() const
{
	return FPaths::Combine(GetLayoutDirectory(), TEXT("default.json"));
}

FString FAcLayoutProfileStore::GetCharacterPath(uint32 Gid) const
{
	return FPaths::Combine(GetLayoutDirectory(), FString::Printf(TEXT("%08X.json"), Gid));
}

FString FAcLayoutProfileStore::GetSeedMarkerPath() const
{
	return FPaths::Combine(GetLayoutDirectory(), TEXT("legacy_seed.done"));
}

bool FAcLayoutProfileStore::IsWritable() const
{
	return IsActive() && CanWriteCharacter();
}

bool FAcLayoutProfileStore::CanWriteCharacter() const
{
	return CanPublishFiles() && !Character.IsReadOnly();
}

void FAcLayoutProfileStore::Activate(const FAcLocalAccountScope& Scope, uint32 Gid)
{
	if (Gid == 0u)
	{
		Deactivate();
		return;
	}
	const bool bWritable = Scope.bWritable && AcLayoutIsSafeToken(Scope.Token);
	if (IsActive() && Gid == ActiveGid && Scope.Token == AccountToken && bWritable == bScopeWritable)
	{
		return;
	}
	Deactivate();
	AccountToken = bWritable ? Scope.Token : FString();
	bScopeWritable = bWritable;
	ScopeDiagnostic = Scope.Diagnostic;
	ActiveGid = Gid;
	LoadActiveProfile();
}

bool FAcLayoutProfileStore::SetSessionReadOnly(bool bReadOnly)
{
	if (bReadOnly == bSessionReadOnly)
	{
		return true;
	}
	if (bReadOnly)
	{
		// A change still waiting for its debounce is the player's own: it is written first. If the
		// write failed for now it stays queued for its retry, which read-only would then drop, so
		// the scope is refused until that change is written.
		Flush();
		if (bPendingWrite)
		{
			UE_LOG(LogAcUi, Warning, TEXT("Layout profile read-only refused: the player's waiting change "
				"could not be written yet and is queued for a retry"));
			return false;
		}
		bSessionReadOnly = true;
		UE_LOG(LogAcUi, Log, TEXT("Layout profile read-only for this session (tooling): nothing is written"));
		return true;
	}
	bSessionReadOnly = false;
	// The files are read again below: an Edit HUD session's snapshot no longer describes them.
	EndEditSession();
	if (!IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Layout profile session read-only scope ended"));
		return true;
	}
	// What the scope changed in memory is dropped rather than written by a later change: the
	// files are read again (nothing was pending, since nothing could be queued).
	bPendingWrite = false;
	WriteFailureStreak = 0;
	// Only a read: ending the scope writes nothing, so it never seeds the account default either
	// (a real activation, the next time the profile is entered, still does).
	LoadActiveProfile(false);
	UE_LOG(LogAcUi, Log, TEXT("Layout profile session read-only scope ended; the profile files were read again"));
	return true;
}

void FAcLayoutProfileStore::LoadActiveProfile(bool bSeed)
{
	const uint32 Gid = ActiveGid;
	Diagnostic.Reset();
	bHasCharacter = false;
	Character = FAcLayoutDocument();
	FString LoadDiagnostic;
	if (bScopeWritable)
	{
		if (bSeed && !bSessionReadOnly)
		{
			SeedAccountDefault();
		}
		const EAcLayoutLoad DefaultLoad = AcLayoutLoad(GetAccountDefaultPath(), AccountDefault, LoadDiagnostic);
		bHasAccountDefault = DefaultLoad == EAcLayoutLoad::Loaded || DefaultLoad == EAcLayoutLoad::Recovered;
		FString CharacterDiagnostic;
		const EAcLayoutLoad CharacterLoad = AcLayoutLoad(GetCharacterPath(Gid), Character, CharacterDiagnostic);
		bHasCharacter = CharacterLoad == EAcLayoutLoad::Loaded || CharacterLoad == EAcLayoutLoad::Recovered;
		// The account token never enters the log: crash reports carry the log (#7423).
		Diagnostic = FString::Printf(TEXT("account profile, character %08X"), Gid);
		for (const FString* Part : {&LoadDiagnostic, &CharacterDiagnostic})
		{
			if (!Part->IsEmpty())
			{
				Diagnostic += TEXT("; ") + *Part;
			}
		}
		if (Character.IsReadOnly() || AccountDefault.IsReadOnly())
		{
			Diagnostic += TEXT("; a newer-version profile file is read-only");
		}
		if (bSessionReadOnly)
		{
			Diagnostic += TEXT("; read-only for this session (tooling)");
		}
	}
	else
	{
		// A read-only scope has no account directory: the seed is its account default, and
		// nothing is written (ADR 0046 section 5).
		FString SeedError;
		bHasAccountDefault = FPaths::FileExists(SeedPath(Root)) &&
			AcLayoutReadFile(SeedPath(Root), AccountDefault, SeedError);
		if (!bHasAccountDefault)
		{
			AccountDefault = FAcLayoutDocument();
		}
		Diagnostic = FString::Printf(TEXT("read-only account scope (%s), character %08X; %s"),
			*ScopeDiagnostic, Gid, bHasAccountDefault ? TEXT("the legacy seed is the account default")
				: TEXT("no legacy seed"));
	}
	++Generation;
	UE_LOG(LogAcUi, Log, TEXT("Layout profile active: %s (generation %d)"), *Diagnostic, Generation);
}

void FAcLayoutProfileStore::Deactivate()
{
	if (!IsActive())
	{
		return;
	}
	if (!Flush() && bPendingWrite)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Layout profile change for %08X lost: its file could not be written before "
			"the profile was deactivated"), PendingGid);
	}
	EndEditSession();
	ActiveGid = 0u;
	CharacterName.Reset();
	AccountToken.Reset();
	bScopeWritable = false;
	bHasAccountDefault = false;
	AccountDefault = FAcLayoutDocument();
	bHasCharacter = false;
	Character = FAcLayoutDocument();
	bPendingWrite = false;
	PendingGid = 0u;
	WriteFailureStreak = 0;
}

void FAcLayoutProfileStore::SeedAccountDefault()
{
	const FString Marker = GetSeedMarkerPath();
	if (FPaths::FileExists(Marker))
	{
		return;
	}
	const FString Seed = SeedPath(Root);
	if (!FPaths::FileExists(GetAccountDefaultPath()))
	{
		if (!FPaths::FileExists(Seed))
		{
			// No seed (yet): nothing was considered, so no marker. A migration that could not
			// write the seed this launch retries next launch, and this account is seeded then.
			return;
		}
		FAcLayoutDocument SeedDocument;
		FString Error;
		if (!AcLayoutReadFile(Seed, SeedDocument, Error))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Legacy HUD layout seed %s rejected (%s); the account is not seeded"),
				*Seed, *Error);
		}
		else if (!PublishDocument(SeedDocument, GetAccountDefaultPath(), Error))
		{
			// No marker: the next activation tries again.
			UE_LOG(LogAcUi, Warning, TEXT("The account default layout could not be seeded: %s"), *Error);
			return;
		}
		else
		{
			UE_LOG(LogAcUi, Log, TEXT("The account default layout was seeded from the legacy HUD layout (%d panels)"),
				SeedDocument.Panels.Num());
		}
	}
	const FTCHARToUTF8 Text(TEXT("The legacy HUD layout seed was considered for this account; it is never applied again.\n"));
	if (AcUtil::AcWriteFileAtomically(Marker, TArrayView<const uint8>(
		reinterpret_cast<const uint8*>(Text.Get()), Text.Length())) != AcUtil::EAcAtomicWriteResult::Written)
	{
		UE_LOG(LogAcUi, Warning, TEXT("The account seed marker could not be written"));
	}
}

bool FAcLayoutProfileStore::PublishDocument(const FAcLayoutDocument& Document, const FString& Path,
	FString& OutError, bool bLogFailure) const
{
	TArray<uint8> Bytes;
	if (!AcLayoutProfileFormat::Serialize(Document, PresentedIds, Bytes, OutError))
	{
		UE_CLOG(bLogFailure, LogAcUi, Warning, TEXT("Layout profile %s not written: %s"),
			*FPaths::GetCleanFilename(Path), *OutError);
		return false;
	}
	if (AcUtil::AcWriteFileAtomically(Path, Bytes) != AcUtil::EAcAtomicWriteResult::Written)
	{
		OutError = FString::Printf(TEXT("%s could not be written"), *FPaths::GetCleanFilename(Path));
		UE_CLOG(bLogFailure, LogAcUi, Warning, TEXT("Layout profile %s"), *OutError);
		return false;
	}
	if (AcUtil::AcWriteFileAtomically(Path + TEXT(".lkg"), Bytes) != AcUtil::EAcAtomicWriteResult::Written)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Layout profile %s written; its .lkg could not be"),
			*FPaths::GetCleanFilename(Path));
	}
	return true;
}

const FAcLayoutEntry* FAcLayoutProfileStore::Find(FName Id) const
{
	if (!IsActive())
	{
		return nullptr;
	}
	const FString Key = Id.ToString();
	if (bHasCharacter)
	{
		if (const FAcLayoutEntry* Own = Character.Panels.Find(Key))
		{
			return Own;
		}
		if (!Character.bInherits)
		{
			return nullptr;
		}
	}
	return bHasAccountDefault ? AccountDefault.Panels.Find(Key) : nullptr;
}

EAcLayoutSource FAcLayoutProfileStore::FindSource(FName Id) const
{
	const FAcLayoutEntry* Entry = Find(Id);
	if (Entry == nullptr)
	{
		return EAcLayoutSource::Game;
	}
	return bHasCharacter && Character.Panels.Find(Id.ToString()) == Entry
		? EAcLayoutSource::Character : EAcLayoutSource::Account;
}

EAcLayoutSource FAcLayoutProfileStore::GetProfileSource() const
{
	if (!IsActive())
	{
		return EAcLayoutSource::Game;
	}
	return bHasCharacter ? EAcLayoutSource::Character
		: bHasAccountDefault ? EAcLayoutSource::Account : EAcLayoutSource::Game;
}

FAcLayoutEntry FAcLayoutProfileStore::ResolveForEdit(const FString& Key) const
{
	// Copy-on-write: a panel's first own entry starts as what it followed (reserved and
	// unknown fields included), so moving it changes only what moved.
	const FAcLayoutEntry* Resolved = Find(FName(*Key));
	return Resolved != nullptr ? Resolved->Clone() : FAcLayoutEntry();
}

void FAcLayoutProfileStore::MarkCharacterChanged(double Now)
{
	// #2316: what an Edit HUD Cancel would undo (its question is skipped while nothing changed).
	if (bEditSession)
	{
		bSessionChanged = true;
	}
	if (!bHasCharacter)
	{
		bHasCharacter = true;
	}
	// ADR 0046 P5-4: every change carries the character's name, so a file the first move creates is named too.
	if (!CharacterName.IsEmpty() && !Character.IsReadOnly())
	{
		Character.Character = CharacterName;
	}
	if (!CanWriteCharacter() || bPendingWrite)
	{
		return;
	}
	bPendingWrite = true;
	PendingGid = ActiveGid;
	PendingDeadline = Now + WriteDebounceSeconds;
}

bool FAcLayoutProfileStore::SetPanelPlacement(FName Id, const FVector2D& Anchor, const FVector2D* Size, double Now,
	bool bDetach)
{
	const FString Key = Id.ToString();
	if (!IsActive() || !AcLayoutProfileFormat::IsValidPanelKey(Key) || !FMath::IsFinite(Anchor.X) ||
		!FMath::IsFinite(Anchor.Y))
	{
		return false;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasAnchor = true;
	Entry.Anchor = FVector2D(FMath::Clamp(Anchor.X, 0.0, 1.0), FMath::Clamp(Anchor.Y, 0.0, 1.0));
	if (Size != nullptr && FMath::IsFinite(Size->X) && FMath::IsFinite(Size->Y) && Size->X > 0.0 && Size->Y > 0.0)
	{
		Entry.bHasSize = true;
		Entry.Size = FVector2D(FMath::Min(Size->X, AcLayoutProfileFormat::MaxSize),
			FMath::Min(Size->Y, AcLayoutProfileFormat::MaxSize));
	}
	if (bDetach)
	{
		Entry.bHasDetached = true;
		Entry.bDetached = true;
	}
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::SetPanelSize(FName Id, const FVector2D& Size, double Now)
{
	const FString Key = Id.ToString();
	if (!IsActive() || !AcLayoutProfileFormat::IsValidPanelKey(Key) || !FMath::IsFinite(Size.X) ||
		!FMath::IsFinite(Size.Y) || Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return false;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasSize = true;
	Entry.Size = FVector2D(FMath::Min(Size.X, AcLayoutProfileFormat::MaxSize), FMath::Min(Size.Y, AcLayoutProfileFormat::MaxSize));
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::RedockPanel(FName Id, const FVector2D* Size, double Now)
{
	const FString Key = Id.ToString();
	if (!IsActive() || !AcLayoutProfileFormat::IsValidPanelKey(Key))
	{
		return false;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasAnchor = false;
	Entry.bHasDetached = false;
	Entry.bDetached = false;
	if (Size != nullptr && FMath::IsFinite(Size->X) && FMath::IsFinite(Size->Y) && Size->X > 0.0 && Size->Y > 0.0)
	{
		Entry.bHasSize = true;
		Entry.Size = FVector2D(FMath::Min(Size->X, AcLayoutProfileFormat::MaxSize),
			FMath::Min(Size->Y, AcLayoutProfileFormat::MaxSize));
	}
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::SetPanelDetached(FName Id, bool bDetached, double Now)
{
	const FString Key = Id.ToString();
	if (!IsActive() || !AcLayoutProfileFormat::IsValidPanelKey(Key))
	{
		return false;
	}
	const FAcLayoutEntry* Resolved = Find(Id);
	if ((Resolved != nullptr ? Resolved->bHasDetached && Resolved->bDetached : false) == bDetached)
	{
		return true;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasDetached = true;
	Entry.bDetached = bDetached;
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

void FAcLayoutProfileStore::NotePresented(FName Id)
{
	PresentedIds.Add(Id.ToString());
}

bool FAcLayoutProfileStore::BeginEditSession()
{
	if (!IsActive() || bEditSession)
	{
		return false;
	}
	// The player's waiting change is theirs, not the session's: written first, so Cancel never undoes it.
	Flush();
	bSessionHadCharacter = bHasCharacter;
	SessionCharacter = Character.Clone();
	bSessionPendingWrite = bPendingWrite;
	SessionPendingGid = PendingGid;
	SessionPendingDeadline = PendingDeadline;
	bEditSession = true;
	UE_LOG(LogAcUi, Log, TEXT("Layout profile Edit HUD session opened for %08X: changes are held until Done"), ActiveGid);
	return true;
}

void FAcLayoutProfileStore::EndEditSession()
{
	bEditSession = false;
	bSessionChanged = false;
	bSessionHadCharacter = false;
	SessionCharacter = FAcLayoutDocument();
	bSessionPendingWrite = false;
	SessionPendingGid = 0u;
	SessionPendingDeadline = 0.0;
}

bool FAcLayoutProfileStore::CommitEditSession()
{
	if (!bEditSession)
	{
		return false;
	}
	UE_LOG(LogAcUi, Log, TEXT("Layout profile Edit HUD session done for %08X%s"), ActiveGid,
		bPendingWrite ? TEXT(": writing its changes") : TEXT(": nothing changed"));
	// Flush ends the session, keeping its changes.
	Flush();
	return true;
}

bool FAcLayoutProfileStore::CancelEditSession()
{
	if (!bEditSession)
	{
		return false;
	}
	Character = MoveTemp(SessionCharacter);
	bHasCharacter = bSessionHadCharacter;
	bPendingWrite = bSessionPendingWrite;
	PendingGid = SessionPendingGid;
	PendingDeadline = SessionPendingDeadline;
	EndEditSession();
	UE_LOG(LogAcUi, Log, TEXT("Layout profile Edit HUD session cancelled for %08X: the profile is as it was"), ActiveGid);
	return true;
}

bool FAcLayoutProfileStore::ResetPlacements(TConstArrayView<FName> Ids, double Now)
{
	if (!IsActive())
	{
		return false;
	}
	bool bChanged = false;
	for (const FName Id : Ids)
	{
		const FString Key = Id.ToString();
		const FAcLayoutEntry* Resolved = Find(Id);
		if (!AcLayoutProfileFormat::IsValidPanelKey(Key) || !Resolved || !Resolved->HasPlaceOrLook())
		{
			continue;
		}
		// Its place, and its look (ADR 0046 P5-3: shown, scale 1, opacity 1; #2402: every option at its default).
		FAcLayoutEntry Entry = ResolveForEdit(Key);
		Entry.ClearPlaceAndLook();
		Character.Panels.Add(Key, MoveTemp(Entry));
		bChanged = true;
	}
	if (bChanged)
	{
		MarkCharacterChanged(Now);
	}
	return bChanged;
}

bool FAcLayoutProfileStore::ReturnPanelHome(FName Id, double Now)
{
	const FString Key = Id.ToString();
	const FAcLayoutEntry* Resolved = IsActive() ? Find(Id) : nullptr;
	if (!AcLayoutProfileFormat::IsValidPanelKey(Key) || Resolved == nullptr || !Resolved->bHasAnchor)
	{
		return false;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasAnchor = false;
	Entry.Anchor = FVector2D::ZeroVector;
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

void FAcLayoutProfileStore::Tick(double Now)
{
	// An Edit HUD session holds its changes until Done (CommitEditSession) or a Flush.
	if (bEditSession)
	{
		return;
	}
	if (bPendingWrite && Now >= PendingDeadline)
	{
		FlushPending(Now);
	}
}

bool FAcLayoutProfileStore::Flush()
{
	return FlushPending(-1.0);
}

bool FAcLayoutProfileStore::FlushPending(double Now)
{
	if (bEditSession)
	{
		// Leaving the world, a GID change, bridge loss or Done: the session ends with its changes kept.
		EndEditSession();
	}
	if (!bPendingWrite)
	{
		return true;
	}
	bPendingWrite = false;
	// Bound to the GID the change was made under: a switch flushes before it activates.
	if (PendingGid != ActiveGid || !CanWriteCharacter())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Layout profile change for %08X dropped: not the active, writable profile"),
			PendingGid);
		WriteFailureStreak = 0;
		return false;
	}
	FString Error;
	if (PublishDocument(Character, GetCharacterPath(PendingGid), Error, WriteFailureStreak == 0))
	{
		UE_CLOG(WriteFailureStreak > 0, LogAcUi, Log, TEXT("Layout profile %08X written after %d failed attempts"),
			PendingGid, WriteFailureStreak);
		WriteFailureStreak = 0;
		return true;
	}
	if (++WriteFailureStreak > MaxWriteRetries)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Layout profile change for %08X given up after %d failed writes: %s"),
			PendingGid, WriteFailureStreak, *Error);
		WriteFailureStreak = 0;
		return false;
	}
	// Something may hold the file for a moment (antivirus, an indexer): Tick retries, backing off.
	bPendingWrite = true;
	PendingDeadline = (Now >= 0.0 ? Now : PendingDeadline) +
		WriteDebounceSeconds * static_cast<double>(1 << (WriteFailureStreak - 1));
	return false;
}

bool FAcLayoutProfileStore::ResetToGameDefault(FString& OutError)
{
	OutError.Reset();
	// A profile action ends an open Edit HUD session first, keeping (and writing) its changes.
	if (bEditSession)
	{
		Flush();
	}
	if (!IsActive())
	{
		OutError = TEXT("no character is in the world");
		return false;
	}
	bPendingWrite = false;
	WriteFailureStreak = 0;
	Character = FAcLayoutDocument();
	Character.bInherits = false;
	// ADR 0046 P5-4: the reset file still names the character.
	Character.Character = CharacterName;
	bHasCharacter = true;
	++Generation;
	return !CanPublishFiles() || PublishDocument(Character, GetCharacterPath(ActiveGid), OutError);
}

bool FAcLayoutProfileStore::RevertToAccountDefault(FString& OutError)
{
	OutError.Reset();
	// A profile action ends an open Edit HUD session first, keeping (and writing) its changes.
	if (bEditSession)
	{
		Flush();
	}
	if (!IsActive())
	{
		OutError = TEXT("no character is in the world");
		return false;
	}
	if (CanPublishFiles())
	{
		// The main file first: if it stays, so does its recovery copy and the profile in use.
		IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
		const FString Path = GetCharacterPath(ActiveGid);
		if (Files.FileExists(*Path) && !Files.DeleteFile(*Path))
		{
			OutError = FString::Printf(TEXT("%s could not be deleted"), *FPaths::GetCleanFilename(Path));
			return false;
		}
		Files.DeleteFile(*(Path + TEXT(".lkg")));
	}
	bPendingWrite = false;
	WriteFailureStreak = 0;
	Character = FAcLayoutDocument();
	bHasCharacter = false;
	++Generation;
	return true;
}

bool FAcLayoutProfileStore::CopyFromCharacter(uint32 SourceGid, FString& OutError)
{
	OutError.Reset();
	// A profile action ends an open Edit HUD session first, keeping (and writing) its changes.
	if (bEditSession)
	{
		Flush();
	}
	if (!IsActive())
	{
		OutError = TEXT("no character is in the world");
		return false;
	}
	if (!bScopeWritable)
	{
		OutError = TEXT("the account scope is read-only: no other character profiles");
		return false;
	}
	if (SourceGid == 0u || SourceGid == ActiveGid)
	{
		OutError = TEXT("copy needs another character's GID");
		return false;
	}
	FAcLayoutDocument Source;
	FString SourceDiagnostic;
	const EAcLayoutLoad Load = AcLayoutLoad(GetCharacterPath(SourceGid), Source, SourceDiagnostic);
	if (Load == EAcLayoutLoad::Missing || Load == EAcLayoutLoad::Rejected)
	{
		OutError = Load == EAcLayoutLoad::Missing
			? FString::Printf(TEXT("character %08X has no layout profile"), SourceGid) : SourceDiagnostic;
		return false;
	}
	bPendingWrite = false;
	WriteFailureStreak = 0;
	Character = MoveTemp(Source);
	// ADR 0046 P5-4: the copy is this character's file, so it names this character, never the source.
	Character.Character = CharacterName;
	bHasCharacter = true;
	++Generation;
	if (Character.IsReadOnly())
	{
		OutError = TEXT("copied a newer-version profile: in use, but it is not written");
		return true;
	}
	return bSessionReadOnly || PublishDocument(Character, GetCharacterPath(ActiveGid), OutError);
}

bool FAcLayoutProfileStore::SaveAsAccountDefault(FString& OutError)
{
	OutError.Reset();
	// A profile action ends an open Edit HUD session first, keeping (and writing) its changes.
	if (bEditSession)
	{
		Flush();
	}
	if (!IsActive())
	{
		OutError = TEXT("no character is in the world");
		return false;
	}
	if (bHasAccountDefault && AccountDefault.IsReadOnly())
	{
		OutError = TEXT("the account default is from a newer version of Mattekar and is read-only");
		return false;
	}
	FAcLayoutDocument Promoted;
	if (bHasAccountDefault)
	{
		// Unknown top-level fields of the account default are kept, like any other rewrite.
		Promoted.Extra = AcLayoutCloneObject(AccountDefault.Extra);
	}
	if (bHasAccountDefault && (!bHasCharacter || Character.bInherits))
	{
		for (const TPair<FString, FAcLayoutEntry>& Pair : AccountDefault.Panels)
		{
			Promoted.Panels.Add(Pair.Key, Pair.Value.Clone());
		}
	}
	if (bHasCharacter)
	{
		for (const TPair<FString, FAcLayoutEntry>& Pair : Character.Panels)
		{
			Promoted.Panels.Add(Pair.Key, Pair.Value.Clone());
		}
	}
	// The character's own entries stay: its placements are never overwritten, and its
	// resolved layout is unchanged, so nothing is pushed.
	AccountDefault = MoveTemp(Promoted);
	bHasAccountDefault = true;
	return !CanPublishFiles() || PublishDocument(AccountDefault, GetAccountDefaultPath(), OutError);
}
