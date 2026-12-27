#include "AcMapPoi.h"

#include "AcBridgeLog.h"
#include "AcLocalSettingsScope.h"
#include "AcMapCoordinates.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "MattekarMapRuntimeShared.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Util/AcAtomicFile.h"

namespace
{
	constexpr int32 MaximumIdBytes = 256;
	constexpr int32 MaximumNameBytes = 256;
	constexpr int32 MaximumDescriptionBytes = 4096;
	constexpr int32 MaximumJsonDepth = 32;

	const TSet<FString>& AllowedCategories()
	{
		static const TSet<FString> Values{
			TEXT("city"), TEXT("outpost"), TEXT("portal_hub"), TEXT("landmark"),
			TEXT("region"), TEXT("dungeon"), TEXT("settlement")};
		return Values;
	}

	const TSet<FString>& AllowedIconKeys()
	{
		static const TSet<FString> Values{
			TEXT("city"), TEXT("outpost"), TEXT("portal"), TEXT("landmark"),
			TEXT("region"), TEXT("star"), TEXT("waypoint"), TEXT("dungeon"), TEXT("settlement")};
		return Values;
	}

	bool IsBoundedUtf8(const FString& Value, int32 MaximumBytes, bool bAllowEmpty)
	{
		FTCHARToUTF8 Converted(*Value);
		if ((!bAllowEmpty && Value.IsEmpty()) || Converted.Length() > MaximumBytes ||
			Value.Contains(TEXT("\r")) || Value.Contains(TEXT("\n"))) return false;
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			if (Value[Index] == TEXT('\0')) return false;
		}
		return true;
	}

	bool IsValidId(const FString& Value)
	{
		if (!IsBoundedUtf8(Value, MaximumIdBytes, false)) return false;
		if (Value.StartsWith(TEXT("cluster:"), ESearchCase::IgnoreCase)) return false;
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			const TCHAR Character = Value[Index];
			if (!(FChar::IsAlnum(Character) || Character == TEXT('.') ||
				Character == TEXT('_') || Character == TEXT('-') || Character == TEXT(':')))
			{
				return false;
			}
		}
		return Value.Contains(TEXT(":"));
	}

	bool ValidateUtf8(const TArray<uint8>& Bytes, FString& OutText)
	{
		if (Bytes.Contains(0)) return false;
		int32 Index = 0;
		int32 JsonDepth = 0;
		bool bInString = false;
		bool bEscape = false;
		while (Index < Bytes.Num())
		{
			const uint8 Lead = Bytes[Index++];
			if (Lead < 0x80)
			{
				if (bInString)
				{
					if (Lead < 0x20) return false;
					if (bEscape) bEscape = false;
					else if (Lead == '\\') bEscape = true;
					else if (Lead == '"') bInString = false;
				}
				else if (Lead == '"') bInString = true;
				else if (Lead == '{' || Lead == '[')
				{
					if (++JsonDepth > MaximumJsonDepth) return false;
				}
				else if ((Lead == '}' || Lead == ']') && --JsonDepth < 0) return false;
				continue;
			}
			if (!bInString) return false;
			int32 Continuations = 0;
			uint32 Codepoint = 0;
			if ((Lead & 0xe0) == 0xc0) { Continuations = 1; Codepoint = Lead & 0x1f; }
			else if ((Lead & 0xf0) == 0xe0) { Continuations = 2; Codepoint = Lead & 0x0f; }
			else if ((Lead & 0xf8) == 0xf0) { Continuations = 3; Codepoint = Lead & 0x07; }
			else return false;
			if (Index + Continuations > Bytes.Num()) return false;
			for (int32 Count = 0; Count < Continuations; ++Count)
			{
				const uint8 Next = Bytes[Index++];
				if ((Next & 0xc0) != 0x80) return false;
				Codepoint = (Codepoint << 6) | (Next & 0x3f);
			}
			const uint32 Minimum = Continuations == 1 ? 0x80u :
				(Continuations == 2 ? 0x800u : 0x10000u);
			if (Codepoint < Minimum || Codepoint > 0x10ffffu ||
				(Codepoint >= 0xd800u && Codepoint <= 0xdfffu)) return false;
		}
		if (JsonDepth != 0 || bInString || bEscape) return false;
		const int32 ConvertedLength = FUTF8ToTCHAR_Convert::ConvertedLength(
			reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
		if (ConvertedLength < 0) return false;
		TArray<TCHAR> Converted;
		Converted.SetNumUninitialized(ConvertedLength + 1);
		FUTF8ToTCHAR_Convert::Convert(Converted.GetData(), ConvertedLength + 1,
			reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
		Converted[ConvertedLength] = TEXT('\0');
		OutText = FString(ConvertedLength, Converted.GetData());
		return true;
	}

	bool ParseRecord(const TSharedPtr<FJsonObject>& Object, bool bUserDocument,
		int32 Index, FAcMapPoiOverlayEntry& Out, FString& OutError)
	{
		FString Id;
		if (!Object || !Object->HasTypedField<EJson::String>(TEXT("id")) ||
			!Object->TryGetStringField(TEXT("id"), Id) || !IsValidId(Id))
		{
			OutError = FString::Printf(TEXT("record[%d] has an invalid namespaced id"), Index);
			return false;
		}
		Out.Id = Id;
		bool bDeleted = false;
		const bool bHasDeleted = Object->HasField(TEXT("deleted"));
		if (bHasDeleted &&
			(!Object->HasTypedField<EJson::Boolean>(TEXT("deleted")) ||
				!Object->TryGetBoolField(TEXT("deleted"), bDeleted)))
		{
			OutError = FString::Printf(TEXT("record[%d] id=%s: deleted must be a boolean"),
				Index, *Id);
			return false;
		}
		if (bDeleted)
		{
			if (!bUserDocument)
			{
				OutError = FString::Printf(TEXT("record[%d] id=%s: canonical records cannot be tombstones"),
					Index, *Id);
				return false;
			}
			Out.bDeleted = true;
			return true;
		}

		FAcMapPoiRecord Record;
		Record.Id = Id;
		if (!Object->HasTypedField<EJson::String>(TEXT("category")) ||
			!Object->TryGetStringField(TEXT("category"), Record.Category) ||
			!AllowedCategories().Contains(Record.Category) ||
			!Object->HasTypedField<EJson::String>(TEXT("name")) ||
			!Object->TryGetStringField(TEXT("name"), Record.Name) ||
			!IsBoundedUtf8(Record.Name, MaximumNameBytes, false))
		{
			OutError = FString::Printf(TEXT("record[%d] id=%s: category or name is invalid"),
				Index, *Id);
			return false;
		}
		const bool bHasDescription = Object->HasField(TEXT("description"));
		if (bHasDescription &&
			(!Object->HasTypedField<EJson::String>(TEXT("description")) ||
				!Object->TryGetStringField(TEXT("description"), Record.Description)))
		{
			OutError = FString::Printf(TEXT("record[%d] id=%s: description must be a string"),
				Index, *Id);
			return false;
		}
		const bool bHasIcon = Object->HasTypedField<EJson::String>(TEXT("icon")) &&
			Object->TryGetStringField(TEXT("icon"), Record.IconKey);
		if (!IsBoundedUtf8(Record.Description, MaximumDescriptionBytes, true))
		{
			OutError = FString::Printf(TEXT("record[%d] id=%s: description is too long"),
				Index, *Id);
			return false;
		}
		if (!bHasIcon || !IsBoundedUtf8(Record.IconKey, MaximumNameBytes, false) ||
			!AllowedIconKeys().Contains(Record.IconKey))
		{
			OutError = FString::Printf(TEXT("record[%d] id=%s: icon is missing, unknown, or too long"),
				Index, *Id);
			return false;
		}
		if (!Object->HasTypedField<EJson::Number>(TEXT("east_west")) ||
			!Object->TryGetNumberField(TEXT("east_west"), Record.EastWest) ||
			!Object->HasTypedField<EJson::Number>(TEXT("north_south")) ||
			!Object->TryGetNumberField(TEXT("north_south"), Record.NorthSouth) ||
			!AcMapCoordinates::IsWithinContentExtent(Record.EastWest, Record.NorthSouth) ||
			!AcMapCoordinates::ToNormalized(Record.EastWest, Record.NorthSouth,
				Record.Normalized))
		{
			OutError = FString::Printf(TEXT("record[%d] id=%s: coordinates are invalid"),
				Index, *Id);
			return false;
		}
		double MaximumVisibleLevel = 8.0;
		const bool bHasMaximumVisibleLevel = Object->HasField(TEXT("maximum_visible_level"));
		if (bHasMaximumVisibleLevel &&
			(!Object->HasTypedField<EJson::Number>(TEXT("maximum_visible_level")) ||
				!Object->TryGetNumberField(TEXT("maximum_visible_level"), MaximumVisibleLevel)))
		{
			OutError = FString::Printf(TEXT("record[%d] id=%s: maximum_visible_level must be a number"),
				Index, *Id);
			return false;
		}
		if (bHasMaximumVisibleLevel)
		{
			if (!FMath::IsFinite(MaximumVisibleLevel) || MaximumVisibleLevel < 0.0 ||
				MaximumVisibleLevel > 8.0 || FMath::FloorToDouble(MaximumVisibleLevel) != MaximumVisibleLevel)
			{
				OutError = FString::Printf(TEXT("record[%d] id=%s: zoom policy is invalid"),
					Index, *Id);
				return false;
			}
			Record.MaximumVisibleLevel = static_cast<int32>(MaximumVisibleLevel);
		}
		double MinimumVisibleLevel = 0.0;
		if (Object->HasField(TEXT("minimum_visible_level")))
		{
			if (!Object->HasTypedField<EJson::Number>(TEXT("minimum_visible_level")) ||
				!Object->TryGetNumberField(TEXT("minimum_visible_level"), MinimumVisibleLevel) ||
				!FMath::IsFinite(MinimumVisibleLevel) || MinimumVisibleLevel < 0.0 ||
				MinimumVisibleLevel > static_cast<double>(Record.MaximumVisibleLevel) ||
				FMath::FloorToDouble(MinimumVisibleLevel) != MinimumVisibleLevel)
			{
				OutError = FString::Printf(TEXT("record[%d] id=%s: minimum_visible_level must be an integer from 0 to maximum_visible_level"),
					Index, *Id);
				return false;
			}
			Record.MinimumVisibleLevel = static_cast<int32>(MinimumVisibleLevel);
		}
		if (!bUserDocument)
		{
			Object->TryGetBoolField(TEXT("retail_label"), Record.bRetailLabel);
		}
		Record.Origin = bUserDocument ? EAcMapPoiOrigin::User : EAcMapPoiOrigin::Canonical;
		Out.Record = MoveTemp(Record);
		return true;
	}
}

bool FAcMapPoiStore::ReadBoundedDocument(const FString& Path, TArray<uint8>& OutBytes,
	FString& OutError, bool* bOutReadFailed)
{
	OutBytes.Reset();
	if (bOutReadFailed)
	{
		*bOutReadFailed = false;
	}
	if (!FPaths::FileExists(Path))
	{
		OutError = FString::Printf(TEXT("POI file unavailable: %s"), *Path);
		return false;
	}
	const int64 Size = IFileManager::Get().FileSize(*Path);
	if (Size == 0)
	{
		OutError = FString::Printf(TEXT("POI file size %lld is outside 1..%lld bytes: %s"),
			Size, MaximumDocumentBytes, *Path);
		return false;
	}
	if (Size > MaximumDocumentBytes)
	{
		if (bOutReadFailed)
		{
			*bOutReadFailed = true;
		}
		OutError = FString::Printf(TEXT("POI file size %lld is outside 1..%lld bytes: %s"),
			Size, MaximumDocumentBytes, *Path);
		return false;
	}
	if (!AcUtil::AcReadFileWithRetry(Path, OutBytes, MaximumDocumentBytes))
	{
		OutBytes.Reset();
		if (bOutReadFailed)
		{
			*bOutReadFailed = true;
		}
		OutError = FString::Printf(TEXT("POI file read failed: %s"), *Path);
		return false;
	}
	if (OutBytes.IsEmpty())
	{
		OutError = FString::Printf(TEXT("POI file size 0 is outside 1..%lld bytes: %s"),
			MaximumDocumentBytes, *Path);
		return false;
	}
	return true;
}

bool FAcMapPoiStore::ParseDocumentBytes(const TArray<uint8>& Bytes, bool bUserDocument,
	TArray<FAcMapPoiOverlayEntry>& OutEntries, TSet<FString>& OutRetiredIds,
	FString& OutError)
{
	OutEntries.Reset();
	OutRetiredIds.Reset();
	TArray<FAcMapPoiOverlayEntry> ParsedEntries;
	TSet<FString> ParsedRetiredIds;
	if (Bytes.IsEmpty() || Bytes.Num() > MaximumDocumentBytes)
	{
		OutError = TEXT("POI document size is outside the bounded envelope");
		return false;
	}
	FString Text;
	if (!ValidateUtf8(Bytes, Text))
	{
		OutError = TEXT("POI document is not strict UTF-8 or contains NUL");
		return false;
	}
	TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root)
	{
		OutError = FString::Printf(TEXT("POI JSON is malformed: %s"), *Reader->GetErrorMessage());
		return false;
	}
	double Schema = 0.0;
	if (!Root->HasTypedField<EJson::Number>(TEXT("schema")) ||
		!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1.0)
	{
		OutError = TEXT("POI document requires schema 1");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
	if (!Root->HasTypedField<EJson::Array>(TEXT("records")) ||
		!Root->TryGetArrayField(TEXT("records"), Records) || Records == nullptr ||
		Records->Num() > MaximumRecords)
	{
		OutError = FString::Printf(TEXT("POI records must be an array with at most %d entries"),
			MaximumRecords);
		return false;
	}
	TSet<FString> Seen;
	ParsedEntries.Reserve(Records->Num());
	for (int32 Index = 0; Index < Records->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject> Object = (*Records)[Index].IsValid()
			? (*Records)[Index]->AsObject() : nullptr;
		FAcMapPoiOverlayEntry Entry;
		if (!ParseRecord(Object, bUserDocument, Index, Entry, OutError)) return false;
		if (Seen.Contains(Entry.Id))
		{
			OutError = FString::Printf(TEXT("record[%d] id=%s is duplicated"), Index, *Entry.Id);
			return false;
		}
		Seen.Add(Entry.Id);
		ParsedEntries.Add(MoveTemp(Entry));
	}
	if (!bUserDocument)
	{
		const TArray<TSharedPtr<FJsonValue>>* Retired = nullptr;
		const bool bHasRetiredIds = Root->HasField(TEXT("retired_ids"));
		if (bHasRetiredIds &&
			(!Root->HasTypedField<EJson::Array>(TEXT("retired_ids")) ||
				!Root->TryGetArrayField(TEXT("retired_ids"), Retired) || Retired == nullptr))
		{
			OutError = TEXT("retired_ids must be an array");
			return false;
		}
		if (bHasRetiredIds)
		{
			if (Retired->Num() > MaximumRecords)
			{
				OutError = TEXT("retired_ids exceeds the record bound");
				return false;
			}
			for (int32 Index = 0; Index < Retired->Num(); ++Index)
			{
				FString Id;
				if (!(*Retired)[Index].IsValid() ||
					(*Retired)[Index]->Type != EJson::String ||
					!(*Retired)[Index]->TryGetString(Id) ||
					!IsValidId(Id) || Seen.Contains(Id) || ParsedRetiredIds.Contains(Id))
				{
					OutError = FString::Printf(TEXT("retired_ids[%d] is invalid or active"), Index);
					return false;
				}
				ParsedRetiredIds.Add(Id);
			}
		}
	}
	OutEntries = MoveTemp(ParsedEntries);
	OutRetiredIds = MoveTemp(ParsedRetiredIds);
	return true;
}

FString FAcMapPoiStore::ResolveCanonicalPath(const TCHAR* FileName)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Map"), FileName) : FString();
}

TArray<FAcMapPoiRecord> FAcMapPoiStore::ReadRetailLabels()
{
	TArray<FAcMapPoiRecord> Labels;
	TArray<uint8> Bytes;
	TArray<FAcMapPoiOverlayEntry> Entries;
	TSet<FString> RetiredIds;
	FString Error;
	if (!ReadBoundedDocument(ResolveCanonicalPath(TEXT("canonical_pois_v1.json")), Bytes, Error) ||
		!ParseDocumentBytes(Bytes, false, Entries, RetiredIds, Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_MAP_POIS town names not loaded: %s"), *Error);
		return Labels;
	}
	for (FAcMapPoiOverlayEntry& Entry : Entries)
	{
		if (Entry.Record.bRetailLabel)
		{
			Labels.Add(MoveTemp(Entry.Record));
		}
	}
	return Labels;
}

bool FAcMapPoiStore::LoadCanonical(FString& OutError, const FAcMapPoiSource& Source)
{
	if (!Source.bUseRetailCatalog)
	{
		if (Source.Path.IsEmpty())
		{
			CanonicalRecords = Source.Towns;
			return true;
		}
		TArray<uint8> ServerBytes;
		if (!ReadBoundedDocument(Source.Path, ServerBytes, OutError))
		{
			return false;
		}
		MattekarMapRuntimePrivate::FMapSha256 Hasher;
		Hasher.Update(ServerBytes.GetData(), ServerBytes.Num());
		if (MattekarMapRuntimePrivate::FinishHex(Hasher) != Source.Digest)
		{
			OutError = TEXT("Server POI failed its SHA-256 check");
			return false;
		}
		TArray<FAcMapPoiOverlayEntry> ServerEntries;
		if (!ParseDocumentBytes(ServerBytes, false, ServerEntries, RetiredCanonicalIds, OutError))
		{
			return false;
		}
		CanonicalRecords.Reserve(ServerEntries.Num());
		for (FAcMapPoiOverlayEntry& Entry : ServerEntries)
		{
			CanonicalRecords.Add(MoveTemp(Entry.Record));
		}
		return true;
	}

	TArray<uint8> Bytes;
	if (!ReadBoundedDocument(ResolveCanonicalPath(TEXT("canonical_pois_v1.json")), Bytes, OutError)) return false;
	TArray<FAcMapPoiOverlayEntry> Entries;
	if (!ParseDocumentBytes(Bytes, false, Entries, RetiredCanonicalIds, OutError)) return false;
	CanonicalRecords.Reset(Entries.Num());
	for (FAcMapPoiOverlayEntry& Entry : Entries) CanonicalRecords.Add(MoveTemp(Entry.Record));
	// The wiki's dungeon entrances and settlements (tools/map/wiki_places.py, CC BY-SA): the game's locations too, in
	// their own file under their own licence. One that does not load leaves the catalog as it is.
	TArray<uint8> WikiBytes;
	TArray<FAcMapPoiOverlayEntry> WikiEntries;
	TSet<FString> WikiRetiredIds;
	FString WikiError;
	if (!ReadBoundedDocument(ResolveCanonicalPath(TEXT("wiki_places_v1.json")), WikiBytes, WikiError) ||
		!ParseDocumentBytes(WikiBytes, false, WikiEntries, WikiRetiredIds, WikiError))
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_MAP_POIS wiki places not loaded: %s"), *WikiError);
		return true;
	}
	TSet<FString> Ids;
	for (const FAcMapPoiRecord& Record : CanonicalRecords) Ids.Add(Record.Id);
	for (FAcMapPoiOverlayEntry& Entry : WikiEntries)
	{
		if (!Ids.Contains(Entry.Record.Id) && !RetiredCanonicalIds.Contains(Entry.Record.Id))
		{
			Ids.Add(Entry.Record.Id);
			CanonicalRecords.Add(MoveTemp(Entry.Record));
		}
	}
	// The places a regeneration dropped stay reserved, as the catalog's retired ids do (ADR 0026 section 6).
	RetiredCanonicalIds.Append(WikiRetiredIds);
	return true;
}

bool FAcMapPoiStore::LoadUserCandidate(const FString& Path,
	TArray<FAcMapPoiOverlayEntry>& OutEntries, FString& OutError,
	TArray<uint8>* OutValidatedBytes, bool* bOutReadFailed) const
{
	TArray<uint8> Bytes;
	if (!ReadBoundedDocument(Path, Bytes, OutError, bOutReadFailed)) return false;
	TSet<FString> Ignored;
	if (!ParseDocumentBytes(Bytes, true, OutEntries, Ignored, OutError)) return false;
	if (OutValidatedBytes != nullptr) *OutValidatedBytes = MoveTemp(Bytes);
	return true;
}

bool FAcMapPoiStore::Load(FString& OutDiagnostic, const FAcMapPoiSource& Source)
{
	CanonicalRecords.Reset();
	RetiredCanonicalIds.Reset();
	UserEntries.Reset();
	EffectiveRecords.Reset();
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	bUserWritable = Scope.bWritable && !Scope.Token.IsEmpty();
	bUserUnreadable = false;
	UserPath = bUserWritable ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"),
		TEXT("Accounts"), Scope.Token, TEXT("user_pois.json")) : FString();
	FString Error;
	if (!LoadCanonical(Error, Source))
	{
		Diagnostic = FString::Printf(TEXT("Canonical POIs unavailable: %s"), *Error);
		OutDiagnostic = Diagnostic;
		if (Source.bUseRetailCatalog)
		{
			return false;
		}
		UE_LOG(LogAcUi, Warning, TEXT("AC_MAP_POIS %s"), *Diagnostic);
		RetiredCanonicalIds.Reset();
		Error.Reset();
	}
	if (!bUserWritable)
	{
		Diagnostic = FString::Printf(TEXT("%d canonical POIs; user overlay read-only: %s"),
			CanonicalRecords.Num(), *Scope.Diagnostic);
	}
	else if (FPaths::FileExists(UserPath))
	{
		TArray<FAcMapPoiOverlayEntry> Candidate;
		TArray<uint8> ValidatedBytes;
		bool bPrimaryReadFailed = false;
		if (LoadUserCandidate(UserPath, Candidate, Error, &ValidatedBytes, &bPrimaryReadFailed))
		{
			UserEntries = MoveTemp(Candidate);
			Diagnostic = FString::Printf(TEXT("%d canonical POIs plus %d user entries"),
				CanonicalRecords.Num(), UserEntries.Num());
			FString BackupError;
			if (!WriteBytesToPath(ValidatedBytes, UserPath + TEXT(".lkg"), BackupError))
			{
				Diagnostic += FString::Printf(TEXT("; recovery copy unavailable: %s"),
					*BackupError);
			}
		}
		else
		{
			TArray<FAcMapPoiOverlayEntry> Backup;
			FString BackupError;
			if (LoadUserCandidate(UserPath + TEXT(".lkg"), Backup, BackupError))
			{
				UserEntries = MoveTemp(Backup);
				if (bPrimaryReadFailed)
				{
					// The primary overlay exists but could not be read: .lkg can be stale, so show it
					// read-only until a reload reads the primary file (#9059).
					bUserUnreadable = true;
					Diagnostic = FString::Printf(
						TEXT("User POIs unreadable; showing %d last-valid entries read-only and saving is off: %s"),
						UserEntries.Num(), *Error);
				}
				else
				{
					Diagnostic = FString::Printf(
						TEXT("User POIs rejected; recovered %d last-valid entries: %s"),
						UserEntries.Num(), *Error);
				}
			}
			else
			{
				// The overlay exists but neither it nor its recovery copy loaded: the player's entries are
				// unknown, not absent, so an edit must not publish over them until a reload reads them (#9059).
				bUserUnreadable = true;
				Diagnostic = FString::Printf(
					TEXT("User POIs rejected; canonical catalog retained and saving is off: %s; recovery unavailable: %s"),
					*Error, *BackupError);
			}
		}
	}
	else
	{
		FPlatformFileManager::Get().GetPlatformFile().DeleteFile(
			*(UserPath + TEXT(".lkg")));
		Diagnostic = FString::Printf(TEXT("%d canonical POIs; no user overlay at %s"),
			CanonicalRecords.Num(), *UserPath);
	}
	RebuildEffective();
	OutDiagnostic = Diagnostic;
	return true;
}

bool FAcMapPoiStore::ReloadUser(FString& OutDiagnostic)
{
	if (!bUserWritable)
	{
		OutDiagnostic = TEXT("User POI overlay is read-only because account scope is invalid");
		return false;
	}
	if (!FPaths::FileExists(UserPath))
	{
		UserEntries.Reset();
		bUserUnreadable = false;
		FPlatformFileManager::Get().GetPlatformFile().DeleteFile(
			*(UserPath + TEXT(".lkg")));
		RebuildEffective();
		Diagnostic = TEXT("User POI overlay removed; canonical catalog restored");
		OutDiagnostic = Diagnostic;
		return true;
	}
	TArray<FAcMapPoiOverlayEntry> Candidate;
	TArray<uint8> ValidatedBytes;
	FString Error;
	if (!LoadUserCandidate(UserPath, Candidate, Error, &ValidatedBytes))
	{
		OutDiagnostic = FString::Printf(TEXT("User POI reload rejected; last valid overlay retained: %s"),
			*Error);
		Diagnostic = OutDiagnostic;
		return false;
	}
	UserEntries = MoveTemp(Candidate);
	bUserUnreadable = false;
	RebuildEffective();
	Diagnostic = FString::Printf(TEXT("User POI overlay reloaded: %d entries, %d visible records"),
		UserEntries.Num(), EffectiveRecords.Num());
	FString BackupError;
	if (!WriteBytesToPath(ValidatedBytes, UserPath + TEXT(".lkg"), BackupError))
	{
		Diagnostic += FString::Printf(TEXT("; recovery copy unavailable: %s"), *BackupError);
	}
	OutDiagnostic = Diagnostic;
	return true;
}

int32 FAcMapPoiStore::GetUserLocationCount() const
{
	int32 Count = 0;
	for (const FAcMapPoiOverlayEntry& Entry : UserEntries)
	{
		if (!Entry.bDeleted)
		{
			++Count;
		}
	}
	return Count;
}

void FAcMapPoiStore::RebuildEffective()
{
	ApplyOverlay(CanonicalRecords, UserEntries, EffectiveRecords, &RetiredCanonicalIds);
}

void FAcMapPoiStore::ApplyOverlay(const TArray<FAcMapPoiRecord>& Canonical,
	const TArray<FAcMapPoiOverlayEntry>& Overlay,
	TArray<FAcMapPoiRecord>& OutEffective, const TSet<FString>* RetiredIds)
{
	TMap<FString, FAcMapPoiRecord> ById;
	for (const FAcMapPoiRecord& Record : Canonical) ById.Add(Record.Id, Record);
	for (const FAcMapPoiOverlayEntry& Entry : Overlay)
	{
		if (Entry.bDeleted) ById.Remove(Entry.Id);
		// A retired id stays reserved (ADR 0026 section 6): a user record does not bring it back.
		else if (!RetiredIds || !RetiredIds->Contains(Entry.Id)) ById.Add(Entry.Id, Entry.Record);
	}
	OutEffective.Reset(ById.Num());
	ById.GenerateValueArray(OutEffective);
	OutEffective.Sort([](const FAcMapPoiRecord& A, const FAcMapPoiRecord& B)
	{
		return A.Id < B.Id;
	});
}

bool FAcMapPoiStore::WriteUserDocument(const TArray<FAcMapPoiOverlayEntry>& Entries,
	FString& OutError) const
{
	OutError.Reset();
	if (!IsUserWritable() || UserPath.IsEmpty())
	{
		OutError = bUserUnreadable ? TEXT("User POI file could not be read; saving is off so it is not overwritten")
			: TEXT("User POI path is not writable");
		return false;
	}
	// The externally visible current file is the commit point. Publishing it first
	// means a failed operation never advances only the recovery copy. A crash before
	// the companion update is safe: startup accepts current and refreshes the LKG.
	if (!WriteDocumentToPath(Entries, UserPath, OutError)) return false;
	FString BackupError;
	if (!WriteDocumentToPath(Entries, UserPath + TEXT(".lkg"), BackupError))
	{
		OutError = FString::Printf(TEXT("recovery copy unavailable: %s"), *BackupError);
	}
	return true;
}

bool FAcMapPoiStore::WriteDocumentToPath(
	const TArray<FAcMapPoiOverlayEntry>& Entries, const FString& Path,
	FString& OutError) const
{
	if (Entries.Num() > MaximumRecords)
	{
		OutError = FString::Printf(TEXT("Normalized user POIs exceed the %d-record bound"),
			MaximumRecords);
		return false;
	}
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schema"), 1);
	TArray<TSharedPtr<FJsonValue>> Records;
	for (const FAcMapPoiOverlayEntry& Entry : Entries)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Entry.Id);
		if (Entry.bDeleted) Object->SetBoolField(TEXT("deleted"), true);
		else
		{
			Object->SetStringField(TEXT("category"), Entry.Record.Category);
			Object->SetStringField(TEXT("name"), Entry.Record.Name);
			if (!Entry.Record.Description.IsEmpty())
				Object->SetStringField(TEXT("description"), Entry.Record.Description);
			if (!Entry.Record.IconKey.IsEmpty()) Object->SetStringField(TEXT("icon"), Entry.Record.IconKey);
			Object->SetNumberField(TEXT("east_west"), Entry.Record.EastWest);
			Object->SetNumberField(TEXT("north_south"), Entry.Record.NorthSouth);
			Object->SetNumberField(TEXT("maximum_visible_level"), Entry.Record.MaximumVisibleLevel);
			if (Entry.Record.MinimumVisibleLevel > 0)
			{
				Object->SetNumberField(TEXT("minimum_visible_level"), Entry.Record.MinimumVisibleLevel);
			}
		}
		Records.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("records"), MoveTemp(Records));
	FString Text;
	TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
	if (!FJsonSerializer::Serialize(Root, Writer))
	{
		OutError = TEXT("Failed to serialize user POIs");
		return false;
	}
	const FString PublishedText = Text + TEXT("\n");
	FTCHARToUTF8 PublishedUtf8(*PublishedText);
	if (PublishedUtf8.Length() > MaximumDocumentBytes)
	{
		OutError = FString::Printf(
			TEXT("Normalized user POIs exceed the %lld-byte publication bound"),
			MaximumDocumentBytes);
		return false;
	}
	TArray<uint8> PublishedBytes;
	PublishedBytes.Append(reinterpret_cast<const uint8*>(PublishedUtf8.Get()),
		PublishedUtf8.Length());
	return WriteBytesToPath(PublishedBytes, Path, OutError);
}

bool FAcMapPoiStore::WriteBytesToPath(const TArray<uint8>& Bytes,
	const FString& Path, FString& OutError) const
{
	if (Bytes.IsEmpty() || Bytes.Num() > MaximumDocumentBytes)
	{
		OutError = TEXT("Validated POI document bytes are outside the publication bound");
		return false;
	}
	switch (AcUtil::AcWriteFileAtomically(Path, Bytes))
	{
	case AcUtil::EAcAtomicWriteResult::Written:
		return true;
	case AcUtil::EAcAtomicWriteResult::DirectoryFailed:
		OutError = TEXT("Failed to create the account-scoped POI directory");
		return false;
	case AcUtil::EAcAtomicWriteResult::WriteFailed:
		OutError = TEXT("Failed to write the validated POI document");
		return false;
	default:
		OutError = TEXT("Failed to publish the validated POI document");
		return false;
	}
}

bool FAcMapPoiStore::ImportUser(const FString& SourcePath, bool bReplace,
	bool bConfirmed, FString& OutDiagnostic)
{
	if (!bConfirmed)
	{
		OutDiagnostic = TEXT("POI import requires explicit merge or replace confirmation");
		return false;
	}
	TArray<FAcMapPoiOverlayEntry> Imported;
	FString Error;
	if (!LoadUserCandidate(SourcePath, Imported, Error))
	{
		OutDiagnostic = FString::Printf(TEXT("POI import rejected: %s"), *Error);
		return false;
	}
	TArray<FAcMapPoiOverlayEntry> Candidate = bReplace ? TArray<FAcMapPoiOverlayEntry>() : UserEntries;
	TMap<FString, int32> IndexById;
	for (int32 Index = 0; Index < Candidate.Num(); ++Index) IndexById.Add(Candidate[Index].Id, Index);
	for (FAcMapPoiOverlayEntry& Entry : Imported)
	{
		if (const int32* Existing = IndexById.Find(Entry.Id)) Candidate[*Existing] = MoveTemp(Entry);
		else { IndexById.Add(Entry.Id, Candidate.Num()); Candidate.Add(MoveTemp(Entry)); }
	}
	if (Candidate.Num() > MaximumRecords)
	{
		OutDiagnostic = FString::Printf(
			TEXT("POI import rejected: merged overlay has %d records; maximum is %d"),
			Candidate.Num(), MaximumRecords);
		return false;
	}
	if (!WriteUserDocument(Candidate, Error))
	{
		OutDiagnostic = FString::Printf(TEXT("POI import could not be saved: %s"), *Error);
		return false;
	}
	UserEntries = MoveTemp(Candidate);
	RebuildEffective();
	Diagnostic = FString::Printf(TEXT("POI %s import applied: %d entries, %d visible records"),
		bReplace ? TEXT("replace") : TEXT("merge"), UserEntries.Num(), EffectiveRecords.Num());
	if (!Error.IsEmpty()) Diagnostic += FString::Printf(TEXT("; %s"), *Error);
	OutDiagnostic = Diagnostic;
	return true;
}
