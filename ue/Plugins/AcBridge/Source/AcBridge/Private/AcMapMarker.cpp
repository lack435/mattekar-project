#include "AcMapMarker.h"

#include "AcLocalSettingsScope.h"
#include "AcMapCoordinates.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Util/AcAtomicFile.h"

namespace
{
	constexpr int32 MarkerMaximumNameBytes = 128;
	constexpr int32 MarkerMaximumNoteBytes = 2048;
	constexpr int32 MarkerMaximumJsonDepth = 32;

	const TSet<FString>& MarkerAllowedIcons()
	{
		static const TSet<FString> Values{
			TEXT("pin"), TEXT("star"), TEXT("waypoint")};
		return Values;
	}

	const TSet<FString>& MarkerAllowedColors()
	{
		static const TSet<FString> Values{
			TEXT("gold"), TEXT("blue"), TEXT("green"), TEXT("violet"),
			TEXT("red"), TEXT("white")};
		return Values;
	}

	bool MarkerIsBoundedUtf8(const FString& Value, int32 MaximumBytes, bool bAllowEmpty,
		bool bAllowLineBreaks)
	{
		// A UTF-16 code unit contributes at least one UTF-8 byte. Reject a giant
		// request before allocating the conversion buffer; the exact byte check below
		// handles non-ASCII text within this cheap cap.
		if (Value.Len() > MaximumBytes) return false;
		FTCHARToUTF8 Converted(*Value);
		if ((!bAllowEmpty && Value.IsEmpty()) || Converted.Length() > MaximumBytes)
		{
			return false;
		}
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			const TCHAR Character = Value[Index];
			if (Character == TEXT('\0') || (!bAllowLineBreaks &&
				(Character == TEXT('\r') || Character == TEXT('\n'))))
			{
				return false;
			}
		}
		return true;
	}

	bool MarkerIsCanonicalUuid(const FString& Value)
	{
		FGuid Guid;
		return FGuid::Parse(Value, Guid) && Guid.IsValid() &&
			Guid.ToString(EGuidFormats::DigitsWithHyphensLower) == Value;
	}

	bool MarkerContainsNul(const FString& Value)
	{
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			if (Value[Index] == TEXT('\0')) return true;
		}
		return false;
	}

	bool MarkerPreflightJson(const FString& Text, FString& OutError)
	{
		struct FScope
		{
			bool bObject = false;
			TSet<FString> Keys;
		};
		TArray<FScope> Scopes;
		TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
		EJsonNotation Notation;
		while (Reader->ReadNext(Notation))
		{
			if (Notation == EJsonNotation::Error)
			{
				OutError = FString::Printf(TEXT("marker JSON is malformed: %s"),
					*Reader->GetErrorMessage());
				return false;
			}
			if (!Scopes.IsEmpty() && Scopes.Last().bObject &&
				Notation != EJsonNotation::ObjectEnd)
			{
				const FString Identifier = Reader->GetIdentifier();
				if (MarkerContainsNul(Identifier))
				{
					OutError = TEXT("marker JSON contains an escaped NUL");
					return false;
				}
				if (Scopes.Last().Keys.Contains(Identifier))
				{
					OutError = FString::Printf(TEXT("marker JSON contains duplicate field '%s'"),
						*Identifier);
					return false;
				}
				Scopes.Last().Keys.Add(Identifier);
			}
			if (Notation == EJsonNotation::String &&
				MarkerContainsNul(Reader->GetValueAsString()))
			{
				OutError = TEXT("marker JSON contains an escaped NUL");
				return false;
			}
			if (Notation == EJsonNotation::ObjectStart)
			{
				FScope& Scope = Scopes.AddDefaulted_GetRef();
				Scope.bObject = true;
			}
			else if (Notation == EJsonNotation::ArrayStart)
			{
				Scopes.AddDefaulted();
			}
			else if (Notation == EJsonNotation::ObjectEnd ||
				Notation == EJsonNotation::ArrayEnd)
			{
				if (Scopes.IsEmpty())
				{
					OutError = TEXT("marker JSON scope is malformed");
					return false;
				}
				Scopes.Pop(EAllowShrinking::No);
			}
		}
		if (!Reader->GetErrorMessage().IsEmpty() || !Scopes.IsEmpty())
		{
			OutError = FString::Printf(TEXT("marker JSON is malformed: %s"),
				*Reader->GetErrorMessage());
			return false;
		}
		return true;
	}

	bool MarkerValidateUtf8(const TArray<uint8>& Bytes, FString& OutText)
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
				if (!bInString && (Lead == '{' || Lead == '[') && ++JsonDepth > MarkerMaximumJsonDepth)
					return false;
				if (!bInString && (Lead == '}' || Lead == ']') && --JsonDepth < 0) return false;
				if (Lead == '"' && !bEscape) bInString = !bInString;
				if (bInString && Lead == '\\' && !bEscape) bEscape = true;
				else bEscape = false;
				continue;
			}
			int32 Continuations = 0;
			uint32 CodePoint = 0;
			if ((Lead & 0xe0) == 0xc0) { Continuations = 1; CodePoint = Lead & 0x1f; }
			else if ((Lead & 0xf0) == 0xe0) { Continuations = 2; CodePoint = Lead & 0x0f; }
			else if ((Lead & 0xf8) == 0xf0) { Continuations = 3; CodePoint = Lead & 0x07; }
			else return false;
			if (Index + Continuations > Bytes.Num()) return false;
			for (int32 Part = 0; Part < Continuations; ++Part)
			{
				const uint8 Next = Bytes[Index++];
				if ((Next & 0xc0) != 0x80) return false;
				CodePoint = (CodePoint << 6) | (Next & 0x3f);
			}
			if ((Continuations == 1 && CodePoint < 0x80) ||
				(Continuations == 2 && CodePoint < 0x800) ||
				(Continuations == 3 && CodePoint < 0x10000) ||
				CodePoint > 0x10ffff || (CodePoint >= 0xd800 && CodePoint <= 0xdfff)) return false;
		}
		if (JsonDepth != 0 || bInString) return false;
		const int32 ConvertedLength = FUTF8ToTCHAR_Convert::ConvertedLength(
			reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
		TArray<TCHAR> Converted;
		Converted.SetNumUninitialized(ConvertedLength + 1);
		FUTF8ToTCHAR_Convert::Convert(Converted.GetData(), ConvertedLength + 1,
			reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
		Converted[ConvertedLength] = TEXT('\0');
		OutText = FString(ConvertedLength, Converted.GetData());
		return true;
	}

	/** "0x%04X", uppercase: a dungeon marker's landblock. */
	bool MarkerParseLandblock(const FString& Text, uint32& OutLandblock)
	{
		if (Text.Len() != 6 || !Text.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		uint32 Value = 0;
		for (int32 Index = 2; Index < 6; ++Index)
		{
			const TCHAR Digit = Text[Index];
			const int32 Nibble = Digit >= TEXT('0') && Digit <= TEXT('9') ? Digit - TEXT('0') :
				Digit >= TEXT('A') && Digit <= TEXT('F') ? Digit - TEXT('A') + 10 : -1;
			if (Nibble < 0)
			{
				return false;
			}
			Value = (Value << 4) | static_cast<uint32>(Nibble);
		}
		OutLandblock = Value;
		return true;
	}

	bool ValidateMarkerRecord(const FAcMapMarkerRecord& Record, int32 Index, FString& OutError)
	{
		if (!MarkerIsCanonicalUuid(Record.Id))
		{
			OutError = FString::Printf(TEXT("marker[%d] has an invalid lowercase UUID"), Index);
			return false;
		}
		if (!MarkerIsBoundedUtf8(Record.Name, MarkerMaximumNameBytes, false, false))
		{
			OutError = FString::Printf(TEXT("marker[%d] id=%s: name is invalid"), Index, *Record.Id);
			return false;
		}
		if (!MarkerIsBoundedUtf8(Record.Note, MarkerMaximumNoteBytes, true, true))
		{
			OutError = FString::Printf(TEXT("marker[%d] id=%s: note is too long"), Index, *Record.Id);
			return false;
		}
		if (!MarkerAllowedIcons().Contains(Record.IconKey) || !MarkerAllowedColors().Contains(Record.ColorKey))
		{
			OutError = FString::Printf(TEXT("marker[%d] id=%s: icon or color is unknown"), Index, *Record.Id);
			return false;
		}
		if (Record.IsInDungeon())
		{
			const FVector& At = Record.DungeonPosition;
			if (Record.DungeonLandblock > 0xFFFFu || Record.DungeonCell < 0x0100 || Record.DungeonCell > 0xFFFD ||
				!FMath::IsFinite(At.X) || !FMath::IsFinite(At.Y) || !FMath::IsFinite(At.Z) || FMath::Abs(At.X) > 4096.0 ||
				FMath::Abs(At.Y) > 4096.0 || FMath::Abs(At.Z) > 4096.0)
			{
				OutError = FString::Printf(TEXT("marker[%d] id=%s: dungeon position is invalid"), Index, *Record.Id);
				return false;
			}
		}
		else
		{
			FVector2D Normalized;
			if (!AcMapCoordinates::IsWithinContentExtent(Record.EastWest, Record.NorthSouth) ||
				!AcMapCoordinates::ToNormalized(Record.EastWest, Record.NorthSouth, Normalized) ||
				!Normalized.Equals(Record.Normalized, 1.e-9))
			{
				OutError = FString::Printf(TEXT("marker[%d] id=%s: coordinates are invalid"), Index, *Record.Id);
				return false;
			}
		}
		if (Record.CreatedUtc.GetTicks() <= 0 || Record.UpdatedUtc < Record.CreatedUtc)
		{
			OutError = FString::Printf(TEXT("marker[%d] id=%s: timestamps are invalid"), Index, *Record.Id);
			return false;
		}
		return true;
	}

	bool ReadBoundedMarkerDocument(const FString& Path, TArray<uint8>& OutBytes, FString& OutError,
		bool* bOutReadFailed = nullptr)
	{
		OutBytes.Reset();
		if (bOutReadFailed)
		{
			*bOutReadFailed = false;
		}
		const int64 Size = IFileManager::Get().FileSize(*Path);
		if (Size == 0)
		{
			OutError = TEXT("marker document size is outside the bounded envelope");
			return false;
		}
		if (Size > FAcMapMarkerStore::MaximumDocumentBytes)
		{
			if (bOutReadFailed)
			{
				*bOutReadFailed = true;
			}
			OutError = TEXT("marker document size is outside the bounded envelope");
			return false;
		}
		if (!AcUtil::AcReadFileWithRetry(Path, OutBytes, FAcMapMarkerStore::MaximumDocumentBytes))
		{
			OutBytes.Reset();
			if (bOutReadFailed)
			{
				*bOutReadFailed = true;
			}
			OutError = FString::Printf(TEXT("cannot read %s"), *Path);
			return false;
		}
		if (OutBytes.IsEmpty())
		{
			OutError = TEXT("marker document size is outside the bounded envelope");
			return false;
		}
		return true;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
bool FAcMapMarkerStore::bSkipNextRecoveryWriteForTesting = false;

void FAcMapMarkerStore::SkipNextRecoveryWriteForTesting()
{
	bSkipNextRecoveryWriteForTesting = true;
}

int32 FAcMapMarkerStore::PublishesForTesting = 0;
#endif

bool FAcMapMarkerStore::ParseDocumentBytes(const TArray<uint8>& Bytes,
	TArray<FAcMapMarkerRecord>& OutRecords, FString& OutError)
{
	OutRecords.Reset();
	OutError.Reset();
	if (Bytes.IsEmpty() || Bytes.Num() > MaximumDocumentBytes)
	{
		OutError = TEXT("marker document size is outside the bounded envelope");
		return false;
	}
	FString Text;
	if (!MarkerValidateUtf8(Bytes, Text))
	{
		OutError = TEXT("marker document is not strict UTF-8 or exceeds the JSON depth bound");
		return false;
	}
	if (!MarkerPreflightJson(Text, OutError)) return false;
	TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root)
	{
		OutError = FString::Printf(TEXT("marker JSON is malformed: %s"), *Reader->GetErrorMessage());
		return false;
	}
	double Schema = 0.0;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Root->HasTypedField<EJson::Number>(TEXT("schema")) ||
		!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1.0 ||
		!Root->HasTypedField<EJson::Array>(TEXT("markers")) ||
		!Root->TryGetArrayField(TEXT("markers"), Values) || Values == nullptr ||
		Values->Num() > MaximumRecords)
	{
		OutError = FString::Printf(TEXT("marker document requires schema 1 and at most %d markers"),
			MaximumRecords);
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* DungeonValues = nullptr;
	if (Root->HasField(TEXT("dungeon_markers")) && (!Root->HasTypedField<EJson::Array>(TEXT("dungeon_markers")) ||
		!Root->TryGetArrayField(TEXT("dungeon_markers"), DungeonValues) || DungeonValues == nullptr ||
		Values->Num() + DungeonValues->Num() > MaximumRecords))
	{
		OutError = FString::Printf(TEXT("dungeon_markers is not a list, or the markers exceed %d"), MaximumRecords);
		return false;
	}
	TArray<FAcMapMarkerRecord> Parsed;
	Parsed.Reserve(Values->Num() + (DungeonValues ? DungeonValues->Num() : 0));
	TSet<FString> Seen;
	for (int32 Index = 0; Index < Values->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject> Object = (*Values)[Index].IsValid()
			? (*Values)[Index]->AsObject() : nullptr;
		FAcMapMarkerRecord Record;
		FString Created;
		FString Updated;
		const bool bHasNote = Object && Object->HasField(TEXT("note"));
		if (!Object || !Object->HasTypedField<EJson::String>(TEXT("id")) ||
			!Object->TryGetStringField(TEXT("id"), Record.Id) ||
			!Object->HasTypedField<EJson::String>(TEXT("name")) ||
			!Object->TryGetStringField(TEXT("name"), Record.Name) ||
			(bHasNote && (!Object->HasTypedField<EJson::String>(TEXT("note")) ||
				!Object->TryGetStringField(TEXT("note"), Record.Note))) ||
			!Object->HasTypedField<EJson::String>(TEXT("icon")) ||
			!Object->TryGetStringField(TEXT("icon"), Record.IconKey) ||
			!Object->HasTypedField<EJson::String>(TEXT("color")) ||
			!Object->TryGetStringField(TEXT("color"), Record.ColorKey) ||
			!Object->HasTypedField<EJson::Number>(TEXT("east_west")) ||
			!Object->TryGetNumberField(TEXT("east_west"), Record.EastWest) ||
			!Object->HasTypedField<EJson::Number>(TEXT("north_south")) ||
			!Object->TryGetNumberField(TEXT("north_south"), Record.NorthSouth) ||
			!Object->HasTypedField<EJson::String>(TEXT("created_utc")) ||
			!Object->TryGetStringField(TEXT("created_utc"), Created) ||
			!Object->HasTypedField<EJson::String>(TEXT("updated_utc")) ||
			!Object->TryGetStringField(TEXT("updated_utc"), Updated) ||
			!FDateTime::ParseIso8601(*Created, Record.CreatedUtc) ||
			!FDateTime::ParseIso8601(*Updated, Record.UpdatedUtc) ||
			!AcMapCoordinates::ToNormalized(Record.EastWest, Record.NorthSouth, Record.Normalized) ||
			Seen.Contains(Record.Id) || !ValidateMarkerRecord(Record, Index, OutError))
		{
			if (OutError.IsEmpty())
			{
				OutError = FString::Printf(TEXT("marker[%d] has missing or wrongly typed fields"), Index);
			}
			return false;
		}
		Seen.Add(Record.Id);
		Parsed.Add(MoveTemp(Record));
	}
	for (int32 Index = 0; DungeonValues && Index < DungeonValues->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject> Object = (*DungeonValues)[Index].IsValid() ? (*DungeonValues)[Index]->AsObject() : nullptr;
		FAcMapMarkerRecord Record;
		FString Created;
		FString Updated;
		FString Landblock;
		double Cell = 0.0;
		const bool bHasNote = Object && Object->HasField(TEXT("note"));
		const int32 RecordIndex = Values->Num() + Index;
		if (!Object || !Object->HasTypedField<EJson::String>(TEXT("id")) ||
			!Object->TryGetStringField(TEXT("id"), Record.Id) ||
			!Object->HasTypedField<EJson::String>(TEXT("name")) ||
			!Object->TryGetStringField(TEXT("name"), Record.Name) ||
			(bHasNote && (!Object->HasTypedField<EJson::String>(TEXT("note")) ||
				!Object->TryGetStringField(TEXT("note"), Record.Note))) ||
			!Object->HasTypedField<EJson::String>(TEXT("icon")) ||
			!Object->TryGetStringField(TEXT("icon"), Record.IconKey) ||
			!Object->HasTypedField<EJson::String>(TEXT("color")) ||
			!Object->TryGetStringField(TEXT("color"), Record.ColorKey) ||
			!Object->HasTypedField<EJson::String>(TEXT("landblock")) ||
			!Object->TryGetStringField(TEXT("landblock"), Landblock) || !MarkerParseLandblock(Landblock, Record.DungeonLandblock) ||
			!Object->HasTypedField<EJson::Number>(TEXT("cell")) || !Object->TryGetNumberField(TEXT("cell"), Cell) ||
			Cell != FMath::FloorToDouble(Cell) || Cell < 256.0 || Cell > 65533.0 ||
			!Object->HasTypedField<EJson::Number>(TEXT("x")) ||
			!Object->TryGetNumberField(TEXT("x"), Record.DungeonPosition.X) ||
			!Object->HasTypedField<EJson::Number>(TEXT("y")) ||
			!Object->TryGetNumberField(TEXT("y"), Record.DungeonPosition.Y) ||
			!Object->HasTypedField<EJson::Number>(TEXT("z")) ||
			!Object->TryGetNumberField(TEXT("z"), Record.DungeonPosition.Z) ||
			!Object->HasTypedField<EJson::String>(TEXT("created_utc")) ||
			!Object->TryGetStringField(TEXT("created_utc"), Created) ||
			!Object->HasTypedField<EJson::String>(TEXT("updated_utc")) ||
			!Object->TryGetStringField(TEXT("updated_utc"), Updated) ||
			!FDateTime::ParseIso8601(*Created, Record.CreatedUtc) ||
			!FDateTime::ParseIso8601(*Updated, Record.UpdatedUtc))
		{
			OutError = FString::Printf(TEXT("dungeon marker[%d] has missing or wrongly typed fields"), Index);
			return false;
		}
		Record.DungeonCell = static_cast<uint16>(Cell);
		if (Seen.Contains(Record.Id) || !ValidateMarkerRecord(Record, RecordIndex, OutError))
		{
			if (OutError.IsEmpty())
			{
				OutError = FString::Printf(TEXT("dungeon marker[%d] repeats an id"), Index);
			}
			return false;
		}
		Seen.Add(Record.Id);
		Parsed.Add(MoveTemp(Record));
	}
	Parsed.Sort([](const FAcMapMarkerRecord& A, const FAcMapMarkerRecord& B)
	{
		return A.Id < B.Id;
	});
	OutRecords = MoveTemp(Parsed);
	return true;
}

bool FAcMapMarkerStore::SerializeDocumentBytes(const TArray<FAcMapMarkerRecord>& InRecords,
	TArray<uint8>& OutBytes, FString& OutError)
{
	OutBytes.Reset();
	OutError.Reset();
	if (InRecords.Num() > MaximumRecords)
	{
		OutError = FString::Printf(TEXT("markers exceed the %d-record bound"), MaximumRecords);
		return false;
	}
	TArray<FAcMapMarkerRecord> Sorted = InRecords;
	Sorted.Sort([](const FAcMapMarkerRecord& A, const FAcMapMarkerRecord& B)
	{
		return A.Id < B.Id;
	});
	TSet<FString> Seen;
	for (int32 Index = 0; Index < Sorted.Num(); ++Index)
	{
		if (Seen.Contains(Sorted[Index].Id) || !ValidateMarkerRecord(Sorted[Index], Index, OutError))
		{
			if (OutError.IsEmpty()) OutError = TEXT("marker ids are duplicated");
			return false;
		}
		Seen.Add(Sorted[Index].Id);
	}
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schema"), 1);
	TArray<TSharedPtr<FJsonValue>> Values;
	TArray<TSharedPtr<FJsonValue>> DungeonValues;
	Values.Reserve(Sorted.Num());
	for (const FAcMapMarkerRecord& Record : Sorted)
	{
		if (Record.IsInDungeon())
		{
			TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetStringField(TEXT("id"), Record.Id);
			Object->SetStringField(TEXT("name"), Record.Name);
			if (!Record.Note.IsEmpty()) Object->SetStringField(TEXT("note"), Record.Note);
			Object->SetStringField(TEXT("icon"), Record.IconKey);
			Object->SetStringField(TEXT("color"), Record.ColorKey);
			Object->SetStringField(TEXT("landblock"), FString::Printf(TEXT("0x%04X"), Record.DungeonLandblock));
			Object->SetNumberField(TEXT("cell"), Record.DungeonCell);
			Object->SetNumberField(TEXT("x"), Record.DungeonPosition.X);
			Object->SetNumberField(TEXT("y"), Record.DungeonPosition.Y);
			Object->SetNumberField(TEXT("z"), Record.DungeonPosition.Z);
			Object->SetStringField(TEXT("created_utc"), Record.CreatedUtc.ToIso8601());
			Object->SetStringField(TEXT("updated_utc"), Record.UpdatedUtc.ToIso8601());
			DungeonValues.Add(MakeShared<FJsonValueObject>(Object));
			continue;
		}
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Record.Id);
		Object->SetStringField(TEXT("name"), Record.Name);
		if (!Record.Note.IsEmpty()) Object->SetStringField(TEXT("note"), Record.Note);
		Object->SetStringField(TEXT("icon"), Record.IconKey);
		Object->SetStringField(TEXT("color"), Record.ColorKey);
		Object->SetNumberField(TEXT("east_west"), Record.EastWest);
		Object->SetNumberField(TEXT("north_south"), Record.NorthSouth);
		Object->SetStringField(TEXT("created_utc"), Record.CreatedUtc.ToIso8601());
		Object->SetStringField(TEXT("updated_utc"), Record.UpdatedUtc.ToIso8601());
		Values.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("markers"), MoveTemp(Values));
	if (!DungeonValues.IsEmpty())
	{
		Root->SetArrayField(TEXT("dungeon_markers"), MoveTemp(DungeonValues));
	}
	FString Text;
	TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
	if (!FJsonSerializer::Serialize(Root, Writer))
	{
		OutError = TEXT("failed to serialize markers");
		return false;
	}
	const FString Published = Text + TEXT("\n");
	FTCHARToUTF8 Utf8(*Published);
	if (Utf8.Length() <= 0 || Utf8.Length() > MaximumDocumentBytes)
	{
		OutError = FString::Printf(TEXT("normalized markers exceed the %lld-byte bound"),
			MaximumDocumentBytes);
		return false;
	}
	OutBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	return true;
}

bool FAcMapMarkerStore::LoadCandidate(const FString& Path,
	TArray<FAcMapMarkerRecord>& OutRecords, FString& OutError,
	TArray<uint8>* OutValidatedBytes, bool* bOutReadFailed) const
{
	TArray<uint8> Bytes;
	if (!ReadBoundedMarkerDocument(Path, Bytes, OutError, bOutReadFailed) ||
		!ParseDocumentBytes(Bytes, OutRecords, OutError)) return false;
	if (OutValidatedBytes != nullptr) *OutValidatedBytes = MoveTemp(Bytes);
	return true;
}

bool FAcMapMarkerStore::Load(FString& OutDiagnostic)
{
	Records.Reset();
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	bWritable = Scope.bWritable && !Scope.Token.IsEmpty();
	bUnreadable = false;
	MarkerPath = bWritable ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"),
		TEXT("Accounts"), Scope.Token, TEXT("markers.json")) : FString();
	if (!bWritable)
	{
		Diagnostic = FString::Printf(TEXT("Personal markers read-only: %s"), *Scope.Diagnostic);
		OutDiagnostic = Diagnostic;
		return true;
	}
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	if (!FPaths::FileExists(MarkerPath))
	{
		Files.DeleteFile(*(MarkerPath + TEXT(".lkg")));
		Diagnostic = FString::Printf(TEXT("No personal markers at %s"), *MarkerPath);
		OutDiagnostic = Diagnostic;
		return true;
	}
	FString Error;
	TArray<uint8> ValidatedBytes;
	bool bPrimaryReadFailed = false;
	if (LoadCandidate(MarkerPath, Records, Error, &ValidatedBytes, &bPrimaryReadFailed))
	{
		Diagnostic = FString::Printf(TEXT("Loaded %d personal markers"), Records.Num());
		FString BackupError;
		if (!WriteBytesToPath(ValidatedBytes, MarkerPath + TEXT(".lkg"), BackupError))
		{
			Diagnostic += FString::Printf(TEXT("; recovery copy unavailable: %s"), *BackupError);
		}
	}
	else
	{
		TArray<FAcMapMarkerRecord> Backup;
		FString BackupError;
		if (LoadCandidate(MarkerPath + TEXT(".lkg"), Backup, BackupError))
		{
			Records = MoveTemp(Backup);
			if (bPrimaryReadFailed)
			{
				// The primary file exists but could not be read: .lkg can be stale because it is updated
				// best-effort after the primary, so show it read-only rather than let an edit overwrite newer data.
				bWritable = false;
				bUnreadable = true;
				Diagnostic = FString::Printf(
					TEXT("Marker file unreadable; showing %d last-valid markers read-only and saving is off: %s"),
					Records.Num(), *Error);
			}
			else
			{
				Diagnostic = FString::Printf(TEXT("Marker file rejected; recovered %d last-valid markers: %s"),
					Records.Num(), *Error);
			}
		}
		else
		{
			// The file exists but neither it nor its recovery copy loaded: its markers are unknown, not
			// absent, so an edit must not publish over them (#9059).
			bWritable = false;
			bUnreadable = true;
			Diagnostic = FString::Printf(TEXT("Marker file rejected; no markers loaded and saving is off: %s; recovery unavailable: %s"),
				*Error, *BackupError);
		}
	}
	OutDiagnostic = Diagnostic;
	return true;
}

bool FAcMapMarkerStore::WriteBytesToPath(const TArray<uint8>& Bytes,
	const FString& Path, FString& OutError) const
{
	if (Bytes.IsEmpty() || Bytes.Num() > MaximumDocumentBytes)
	{
		OutError = TEXT("validated marker bytes are outside the publication bound");
		return false;
	}
	switch (AcUtil::AcWriteFileAtomically(Path, Bytes))
	{
	case AcUtil::EAcAtomicWriteResult::Written:
		return true;
	case AcUtil::EAcAtomicWriteResult::DirectoryFailed:
		OutError = TEXT("failed to create the account-scoped marker directory");
		return false;
	case AcUtil::EAcAtomicWriteResult::WriteFailed:
		OutError = TEXT("failed to write validated markers");
		return false;
	default:
		OutError = TEXT("failed to publish validated markers");
		return false;
	}
}

bool FAcMapMarkerStore::Publish(const TArray<FAcMapMarkerRecord>& Candidate,
	FString& OutWarningOrError) const
{
	OutWarningOrError.Reset();
	if (!bWritable || MarkerPath.IsEmpty())
	{
		OutWarningOrError = bUnreadable
			? TEXT("marker file could not be read; saving is off so it is not overwritten")
			: TEXT("personal marker path is read-only");
		return false;
	}
	TArray<uint8> Bytes;
	if (!SerializeDocumentBytes(Candidate, Bytes, OutWarningOrError) ||
		!WriteBytesToPath(Bytes, MarkerPath, OutWarningOrError)) return false;
#if WITH_DEV_AUTOMATION_TESTS
	++PublishesForTesting;
	if (bSkipNextRecoveryWriteForTesting)
	{
		bSkipNextRecoveryWriteForTesting = false;
		OutWarningOrError = TEXT("test interruption after current publication");
		return true;
	}
#endif
	FString BackupError;
	if (!WriteBytesToPath(Bytes, MarkerPath + TEXT(".lkg"), BackupError))
	{
		OutWarningOrError = FString::Printf(TEXT("recovery copy unavailable: %s"), *BackupError);
	}
	return true;
}

const FAcMapMarkerRecord* FAcMapMarkerStore::Find(const FString& Id) const
{
	return Records.FindByPredicate([&Id](const FAcMapMarkerRecord& Record)
	{
		return Record.Id == Id;
	});
}

bool FAcMapMarkerStore::Create(double EastWest, double NorthSouth,
	const FString& Name, const FString& Note, const FString& IconKey,
	const FString& ColorKey, FString& OutId, FString& OutDiagnostic)
{
	if (Records.Num() >= MaximumRecords)
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker limit reached (%d)"), MaximumRecords);
		return false;
	}
	FAcMapMarkerRecord Record;
	Record.Id = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Record.Name = Name;
	Record.Note = Note;
	Record.IconKey = IconKey;
	Record.ColorKey = ColorKey;
	Record.EastWest = EastWest;
	Record.NorthSouth = NorthSouth;
	Record.CreatedUtc = FDateTime::UtcNow();
	Record.UpdatedUtc = Record.CreatedUtc;
	FString Error;
	if (!AcMapCoordinates::ToNormalized(EastWest, NorthSouth, Record.Normalized) ||
		!ValidateMarkerRecord(Record, Records.Num(), Error))
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker rejected: %s"), *Error);
		return false;
	}
	TArray<FAcMapMarkerRecord> Candidate = Records;
	Candidate.Add(Record);
	if (!Publish(Candidate, Error))
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker could not be saved: %s"), *Error);
		return false;
	}
	Records = MoveTemp(Candidate);
	OutId = Record.Id;
	Diagnostic = FString::Printf(TEXT("Personal marker created: %s"), *Record.Name);
	if (!Error.IsEmpty()) Diagnostic += FString::Printf(TEXT("; %s"), *Error);
	OutDiagnostic = Diagnostic;
	return true;
}

bool FAcMapMarkerStore::Update(const FString& Id, const FString& Name,
	const FString& Note, const FString& IconKey, const FString& ColorKey,
	FString& OutDiagnostic)
{
	TArray<FAcMapMarkerRecord> Candidate = Records;
	FAcMapMarkerRecord* Record = Candidate.FindByPredicate([&Id](const FAcMapMarkerRecord& Value)
	{
		return Value.Id == Id;
	});
	if (Record == nullptr)
	{
		OutDiagnostic = TEXT("Personal marker update rejected: marker is not selected");
		return false;
	}
	Record->Name = Name;
	Record->Note = Note;
	Record->IconKey = IconKey;
	Record->ColorKey = ColorKey;
	Record->UpdatedUtc = FDateTime::UtcNow();
	if (Record->UpdatedUtc < Record->CreatedUtc) Record->UpdatedUtc = Record->CreatedUtc;
	FString Error;
	if (!Publish(Candidate, Error))
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker update could not be saved: %s"), *Error);
		return false;
	}
	Records = MoveTemp(Candidate);
	Diagnostic = FString::Printf(TEXT("Personal marker updated: %s"), *Name);
	if (!Error.IsEmpty()) Diagnostic += FString::Printf(TEXT("; %s"), *Error);
	OutDiagnostic = Diagnostic;
	return true;
}

bool FAcMapMarkerStore::Move(const FString& Id, FVector2D Normalized,
	FString& OutDiagnostic)
{
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	if (!AcMapCoordinates::FromNormalized(Normalized, EastWest, NorthSouth) ||
		!AcMapCoordinates::IsWithinContentExtent(EastWest, NorthSouth))
	{
		OutDiagnostic = TEXT("Personal marker move rejected: position is outside the world");
		return false;
	}
	TArray<FAcMapMarkerRecord> Candidate = Records;
	FAcMapMarkerRecord* Record = Candidate.FindByPredicate([&Id](const FAcMapMarkerRecord& Value)
	{
		return Value.Id == Id;
	});
	if (Record == nullptr)
	{
		OutDiagnostic = TEXT("Personal marker move rejected: marker is not selected");
		return false;
	}
	Record->Normalized = Normalized;
	Record->EastWest = EastWest;
	Record->NorthSouth = NorthSouth;
	Record->UpdatedUtc = FDateTime::UtcNow();
	if (Record->UpdatedUtc < Record->CreatedUtc) Record->UpdatedUtc = Record->CreatedUtc;
	const FString MarkerName = Record->Name;
	FString Error;
	if (!Publish(Candidate, Error))
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker move could not be saved: %s"), *Error);
		return false;
	}
	Records = MoveTemp(Candidate);
	Diagnostic = FString::Printf(TEXT("Personal marker moved: %s"), *MarkerName);
	if (!Error.IsEmpty()) Diagnostic += FString::Printf(TEXT("; %s"), *Error);
	OutDiagnostic = Diagnostic;
	return true;
}

bool FAcMapMarkerStore::CreateInDungeon(uint32 Landblock, uint16 Cell, const FVector& Position, const FString& Name,
	const FString& Note, const FString& IconKey, const FString& ColorKey, FString& OutId, FString& OutDiagnostic)
{
	if (Records.Num() >= MaximumRecords)
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker limit reached (%d)"), MaximumRecords);
		return false;
	}
	FAcMapMarkerRecord Record;
	Record.Id = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Record.Name = Name;
	Record.Note = Note;
	Record.IconKey = IconKey;
	Record.ColorKey = ColorKey;
	Record.DungeonLandblock = Landblock;
	Record.DungeonCell = Cell;
	Record.DungeonPosition = Position;
	Record.CreatedUtc = FDateTime::UtcNow();
	Record.UpdatedUtc = Record.CreatedUtc;
	FString Error;
	if (Cell == 0 || !ValidateMarkerRecord(Record, Records.Num(), Error))
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker rejected: %s"), Error.IsEmpty() ? TEXT("no cell") : *Error);
		return false;
	}
	TArray<FAcMapMarkerRecord> Candidate = Records;
	Candidate.Add(Record);
	if (!Publish(Candidate, Error))
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker could not be saved: %s"), *Error);
		return false;
	}
	Records = MoveTemp(Candidate);
	OutId = Record.Id;
	Diagnostic = FString::Printf(TEXT("Personal marker created in a dungeon: %s"), *Record.Name);
	if (!Error.IsEmpty()) Diagnostic += FString::Printf(TEXT("; %s"), *Error);
	OutDiagnostic = Diagnostic;
	return true;
}

bool FAcMapMarkerStore::MoveInDungeon(const FString& Id, uint16 Cell, const FVector& Position, FString& OutDiagnostic)
{
	TArray<FAcMapMarkerRecord> Candidate = Records;
	FAcMapMarkerRecord* Record = Candidate.FindByPredicate([&Id](const FAcMapMarkerRecord& Value)
	{
		return Value.Id == Id;
	});
	if (Record == nullptr || !Record->IsInDungeon() || Cell == 0)
	{
		OutDiagnostic = TEXT("Personal marker move rejected: no such marker in a dungeon");
		return false;
	}
	Record->DungeonCell = Cell;
	Record->DungeonPosition = Position;
	Record->UpdatedUtc = FDateTime::UtcNow();
	if (Record->UpdatedUtc < Record->CreatedUtc) Record->UpdatedUtc = Record->CreatedUtc;
	const FString MarkerName = Record->Name;
	FString Error;
	if (!ValidateMarkerRecord(*Record, 0, Error) || !Publish(Candidate, Error))
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker move could not be saved: %s"), *Error);
		return false;
	}
	Records = MoveTemp(Candidate);
	Diagnostic = FString::Printf(TEXT("Personal marker moved: %s"), *MarkerName);
	if (!Error.IsEmpty()) Diagnostic += FString::Printf(TEXT("; %s"), *Error);
	OutDiagnostic = Diagnostic;
	return true;
}

bool FAcMapMarkerStore::Delete(const FString& Id, FString& OutDiagnostic)
{
	TArray<FAcMapMarkerRecord> Candidate = Records;
	const int32 Removed = Candidate.RemoveAll([&Id](const FAcMapMarkerRecord& Record)
	{
		return Record.Id == Id;
	});
	if (Removed != 1)
	{
		OutDiagnostic = TEXT("Personal marker delete rejected: marker is not selected");
		return false;
	}
	FString Error;
	if (!Publish(Candidate, Error))
	{
		OutDiagnostic = FString::Printf(TEXT("Personal marker delete could not be saved: %s"), *Error);
		return false;
	}
	Records = MoveTemp(Candidate);
	Diagnostic = TEXT("Personal marker deleted");
	if (!Error.IsEmpty()) Diagnostic += FString::Printf(TEXT("; %s"), *Error);
	OutDiagnostic = Diagnostic;
	return true;
}
