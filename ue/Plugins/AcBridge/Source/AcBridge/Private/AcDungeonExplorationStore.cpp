#include "AcDungeonExplorationStore.h"

#include "AcLocalSettingsScope.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Util/AcAtomicFile.h"

static bool ReadWholeInteger(const TSharedPtr<FJsonValue>& Value, int64 Minimum, int64 Maximum, int64& OutValue)
{
	double Number = 0.0;
	// The type check matters: a JSON string's TryGetNumber parses "512" as a number.
	if (!Value.IsValid() || Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number) ||
		FMath::FloorToDouble(Number) != Number || Number < static_cast<double>(Minimum) ||
		Number > static_cast<double>(Maximum))
	{
		return false;
	}
	OutValue = static_cast<int64>(Number);
	return true;
}

// A finite JSON number within bounds; a string that reads as a number is refused (the format is exact).
static bool ReadNumber(const TSharedPtr<FJsonValue>& Value, double Minimum, double Maximum, double& OutValue)
{
	double Number = 0.0;
	if (!Value.IsValid() || Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number) ||
		Number < Minimum || Number > Maximum)
	{
		return false;
	}
	OutValue = Number;
	return true;
}

static const TCHAR* LandmarkKey(EAcDungeonLandmarkKind Kind)
{
	switch (Kind)
	{
	case EAcDungeonLandmarkKind::Lifestone:
		return TEXT("lifestone");
	case EAcDungeonLandmarkKind::Switch:
		return TEXT("switch");
	default:
		return TEXT("portal");
	}
}

static bool ParseLandmarkKind(const TSharedPtr<FJsonValue>& Value, EAcDungeonLandmarkKind& OutKind)
{
	FString Key;
	if (!Value.IsValid() || Value->Type != EJson::String || !Value->TryGetString(Key))
	{
		return false;
	}
	for (const EAcDungeonLandmarkKind Kind : { EAcDungeonLandmarkKind::Portal, EAcDungeonLandmarkKind::Lifestone,
		EAcDungeonLandmarkKind::Switch })
	{
		if (Key.Equals(LandmarkKey(Kind), ESearchCase::CaseSensitive))
		{
			OutKind = Kind;
			return true;
		}
	}
	return false;
}

/** A landmark's name or destination fits the file: within its byte bound, one line. */
static bool IsLandmarkText(const FString& Text)
{
	return FTCHARToUTF8(*Text).Length() <= FAcDungeonExplorationStore::MaximumLandmarkTextBytes && !Text.Contains(TEXT("\n")) &&
		!Text.Contains(TEXT("\r"));
}

/** An optional landmark text field: absent leaves OutText empty; present, it must be a string that fits. */
static bool ReadLandmarkText(const FJsonObject& Object, const TCHAR* Field, FString& OutText)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value.IsValid())
	{
		return true;
	}
	return Value->Type == EJson::String && Value->TryGetString(OutText) && IsLandmarkText(OutText);
}

static bool ParseHexWord(const FString& Text, int32 Digits, uint32& OutValue)
{
	if (Text.Len() != Digits + 2 || !Text.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	uint32 Value = 0;
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		const TCHAR Digit = Text[Index];
		uint32 Nibble = 0;
		if (Digit >= TEXT('0') && Digit <= TEXT('9'))
		{
			Nibble = Digit - TEXT('0');
		}
		else if (Digit >= TEXT('A') && Digit <= TEXT('F'))
		{
			Nibble = Digit - TEXT('A') + 10; // uppercase only: the format is exact
		}
		else
		{
			return false;
		}
		Value = (Value << 4) | Nibble;
	}
	OutValue = Value;
	return true;
}

FString FAcDungeonExplorationStore::Encode(uint32 InPlayerIid, const FVisited& InVisited, const FDoors* InDoors,
	const FLandmarks* InLandmarks)
{
	TArray<uint32> Landblocks;
	InVisited.GetKeys(Landblocks);
	Landblocks.Sort();
	FString Text = FString::Printf(TEXT("{\n  \"schema\": 1,\n  \"player_iid\": \"0x%08X\",\n  \"landblocks\": ["), InPlayerIid);
	bool bFirstLandblock = true;
	for (const uint32 Landblock : Landblocks)
	{
		TArray<uint16> Cells = InVisited.FindChecked(Landblock).Array();
		if (Cells.IsEmpty())
		{
			continue;
		}
		Cells.Sort();
		TArray<FString> Ranges;
		int32 Start = 0;
		for (int32 Index = 1; Index <= Cells.Num(); ++Index)
		{
			if (Index == Cells.Num() || Cells[Index] != Cells[Index - 1] + 1)
			{
				Ranges.Add(FString::Printf(TEXT("[%u,%u]"), Cells[Start], Cells[Index - 1]));
				Start = Index;
			}
		}
		FString DoorText;
		if (const TArray<FAcDungeonDoor>* LandblockDoors = InDoors ? InDoors->Find(Landblock) : nullptr)
		{
			TArray<FString> Entries;
			for (const FAcDungeonDoor& Door : *LandblockDoors)
			{
				Entries.Add(FString::Printf(TEXT("{\"cell\": %u, \"x\": %.2f, \"y\": %.2f, \"z\": %.2f, \"angle\": %.1f}"),
					Door.Cell, Door.Position.X, Door.Position.Y, Door.Position.Z, Door.AngleDegrees));
			}
			if (!Entries.IsEmpty())
			{
				DoorText = FString::Printf(TEXT(", \"doors\": [%s]"), *FString::Join(Entries, TEXT(", ")));
			}
		}
		if (const TArray<FAcDungeonLandmark>* LandblockLandmarks = InLandmarks ? InLandmarks->Find(Landblock) : nullptr)
		{
			TArray<FString> Entries;
			for (const FAcDungeonLandmark& Landmark : *LandblockLandmarks)
			{
				// The optional texts go through the JSON writer, so a quote or backslash in a name stays valid JSON.
				FString Texts;
				for (const TPair<const TCHAR*, const FString*> Field : { TPair<const TCHAR*, const FString*>(TEXT("name"), &Landmark.Name),
					TPair<const TCHAR*, const FString*>(TEXT("destination"), &Landmark.Destination) })
				{
					if (!Field.Value->IsEmpty())
					{
						FString Quoted;
						const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
							TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Quoted);
						Writer->WriteValue(*Field.Value);
						Writer->Close();
						Texts += FString::Printf(TEXT(", \"%s\": %s"), Field.Key, *Quoted);
					}
				}
				Entries.Add(FString::Printf(TEXT("{\"kind\": \"%s\", \"cell\": %u, \"x\": %.2f, \"y\": %.2f, \"z\": %.2f%s}"),
					LandmarkKey(Landmark.Kind), Landmark.Cell, Landmark.Position.X, Landmark.Position.Y, Landmark.Position.Z, *Texts));
			}
			if (!Entries.IsEmpty())
			{
				DoorText += FString::Printf(TEXT(", \"landmarks\": [%s]"), *FString::Join(Entries, TEXT(", ")));
			}
		}
		Text += FString::Printf(TEXT("%s\n    {\"landblock\": \"0x%04X\", \"visited\": [%s]%s}"),
			bFirstLandblock ? TEXT("") : TEXT(","), Landblock, *FString::Join(Ranges, TEXT(",")), *DoorText);
		bFirstLandblock = false;
	}
	Text += TEXT("\n  ]\n}\n");
	return Text;
}

bool FAcDungeonExplorationStore::Decode(const FString& Text, uint32 InPlayerIid, FVisited& OutVisited, FString& OutError,
	FDoors* OutDoors, FLandmarks* OutLandmarks)
{
	OutVisited.Reset();
	if (OutDoors)
	{
		OutDoors->Reset();
	}
	if (OutLandmarks)
	{
		OutLandmarks->Reset();
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("not a JSON object");
		return false;
	}
	int64 Schema = 0;
	if (!ReadWholeInteger(Root->TryGetField(TEXT("schema")), 1, 1, Schema))
	{
		OutError = TEXT("unsupported schema");
		return false;
	}
	FString Iid;
	uint32 ParsedIid = 0;
	if (!Root->TryGetStringField(TEXT("player_iid"), Iid) || !ParseHexWord(Iid, 8, ParsedIid) || ParsedIid != InPlayerIid)
	{
		OutError = TEXT("player_iid does not name this character");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Landblocks = nullptr;
	if (!Root->TryGetArrayField(TEXT("landblocks"), Landblocks) || Landblocks->Num() > MaximumLandblocks)
	{
		OutError = TEXT("landblocks is missing or too long");
		return false;
	}
	FVisited Parsed;
	FDoors ParsedDoors;
	FLandmarks ParsedLandmarks;
	for (const TSharedPtr<FJsonValue>& Entry : *Landblocks)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString Word;
		uint32 Landblock = 0;
		const TArray<TSharedPtr<FJsonValue>>* Ranges = nullptr;
		if (!Entry.IsValid() || !Entry->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("landblock"), Word) ||
			!ParseHexWord(Word, 4, Landblock) || Parsed.Contains(Landblock) ||
			!(*Object)->TryGetArrayField(TEXT("visited"), Ranges) || Ranges->Num() > MaximumRanges)
		{
			OutError = TEXT("a landblock entry is malformed or repeated");
			return false;
		}
		TSet<uint16>& Cells = Parsed.Add(Landblock);
		int64 PreviousLast = -2;
		for (const TSharedPtr<FJsonValue>& RangeValue : *Ranges)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			int64 First = 0;
			int64 Last = 0;
			if (!RangeValue.IsValid() || !RangeValue->TryGetArray(Pair) || Pair->Num() != 2 ||
				!ReadWholeInteger((*Pair)[0], FirstCell, LastCell, First) ||
				!ReadWholeInteger((*Pair)[1], FirstCell, LastCell, Last) || First > Last || First <= PreviousLast + 1)
			{
				OutError = FString::Printf(TEXT("landblock %s has a range out of bounds, order or apart"), *Word);
				return false;
			}
			for (int64 Cell = First; Cell <= Last; ++Cell)
			{
				Cells.Add(static_cast<uint16>(Cell));
			}
			PreviousLast = Last;
		}
		// ADR 0058 section 6 (amended 2026-11-26): the landmarks seen there, optional, under visited cells as doors are.
		if (const TSharedPtr<FJsonValue> LandmarksValue = (*Object)->TryGetField(TEXT("landmarks")); LandmarksValue.IsValid())
		{
			const TArray<TSharedPtr<FJsonValue>>* LandmarkEntries = nullptr;
			if (!LandmarksValue->TryGetArray(LandmarkEntries) || LandmarkEntries->Num() > MaximumLandmarks ||
				(Cells.IsEmpty() && !LandmarkEntries->IsEmpty()))
			{
				OutError = FString::Printf(TEXT("landblock %s has landmarks that are not a list, or too many"), *Word);
				return false;
			}
			TArray<FAcDungeonLandmark>& LandblockLandmarks = ParsedLandmarks.Add(Landblock);
			for (const TSharedPtr<FJsonValue>& LandmarkValue : *LandmarkEntries)
			{
				const TSharedPtr<FJsonObject>* LandmarkObject = nullptr;
				FAcDungeonLandmark Landmark;
				int64 Cell = 0;
				double X = 0.0;
				double Y = 0.0;
				double Z = 0.0;
				if (!LandmarkValue.IsValid() || !LandmarkValue->TryGetObject(LandmarkObject) ||
					!ParseLandmarkKind((*LandmarkObject)->TryGetField(TEXT("kind")), Landmark.Kind) ||
					!ReadWholeInteger((*LandmarkObject)->TryGetField(TEXT("cell")), FirstCell, LastCell, Cell) ||
					!ReadNumber((*LandmarkObject)->TryGetField(TEXT("x")), -MaximumDoorCoordinate, MaximumDoorCoordinate, X) ||
					!ReadNumber((*LandmarkObject)->TryGetField(TEXT("y")), -MaximumDoorCoordinate, MaximumDoorCoordinate, Y) ||
					!ReadNumber((*LandmarkObject)->TryGetField(TEXT("z")), -MaximumDoorCoordinate, MaximumDoorCoordinate, Z) ||
					!ReadLandmarkText(**LandmarkObject, TEXT("name"), Landmark.Name) ||
					!ReadLandmarkText(**LandmarkObject, TEXT("destination"), Landmark.Destination))
				{
					OutError = FString::Printf(TEXT("landblock %s has a malformed landmark"), *Word);
					return false;
				}
				Landmark.Cell = static_cast<uint16>(Cell);
				Landmark.Position = FVector(X, Y, Z);
				LandblockLandmarks.Add(Landmark);
			}
		}
		// ADR 0058 section 6 (amended 2026-11-26): the doors seen there, optional.
		const TSharedPtr<FJsonValue> DoorsValue = (*Object)->TryGetField(TEXT("doors"));
		if (!DoorsValue.IsValid())
		{
			continue;
		}
		const TArray<TSharedPtr<FJsonValue>>* DoorEntries = nullptr;
		// Doors are written only under visited cells (Encode skips an empty landblock), so doors under none are refused.
		if (!DoorsValue->TryGetArray(DoorEntries) || DoorEntries->Num() > MaximumDoors || (Cells.IsEmpty() && !DoorEntries->IsEmpty()))
		{
			OutError = FString::Printf(TEXT("landblock %s has doors that are not a list, or too many"), *Word);
			return false;
		}
		TArray<FAcDungeonDoor>& LandblockDoors = ParsedDoors.Add(Landblock);
		for (const TSharedPtr<FJsonValue>& DoorValue : *DoorEntries)
		{
			const TSharedPtr<FJsonObject>* DoorObject = nullptr;
			int64 Cell = 0;
			double X = 0.0;
			double Y = 0.0;
			double Z = 0.0;
			double Angle = 0.0;
			if (!DoorValue.IsValid() || !DoorValue->TryGetObject(DoorObject) ||
				!ReadWholeInteger((*DoorObject)->TryGetField(TEXT("cell")), FirstCell, LastCell, Cell) ||
				!ReadNumber((*DoorObject)->TryGetField(TEXT("x")), -MaximumDoorCoordinate, MaximumDoorCoordinate, X) ||
				!ReadNumber((*DoorObject)->TryGetField(TEXT("y")), -MaximumDoorCoordinate, MaximumDoorCoordinate, Y) ||
				!ReadNumber((*DoorObject)->TryGetField(TEXT("z")), -MaximumDoorCoordinate, MaximumDoorCoordinate, Z) ||
				!ReadNumber((*DoorObject)->TryGetField(TEXT("angle")), 0.0, 360.0, Angle))
			{
				OutError = FString::Printf(TEXT("landblock %s has a malformed door"), *Word);
				return false;
			}
			FAcDungeonDoor& Door = LandblockDoors.AddDefaulted_GetRef();
			Door.Cell = static_cast<uint16>(Cell);
			Door.Position = FVector(X, Y, Z);
			Door.AngleDegrees = static_cast<float>(Angle);
		}
	}
	OutVisited = MoveTemp(Parsed);
	if (OutDoors)
	{
		*OutDoors = MoveTemp(ParsedDoors);
	}
	if (OutLandmarks)
	{
		*OutLandmarks = MoveTemp(ParsedLandmarks);
	}
	return true;
}

bool FAcDungeonExplorationStore::LoadDocument(const FString& Path, uint32 InPlayerIid, FVisited& OutVisited, FString& OutError,
	FDoors* OutDoors, FLandmarks* OutLandmarks)
{
	const int64 Size = IFileManager::Get().FileSize(*Path);
	if (Size < 0 || Size > MaximumDocumentBytes)
	{
		OutError = Size < 0 ? TEXT("file is missing") : TEXT("file exceeds its bounded size");
		return false;
	}
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		OutError = TEXT("file could not be read");
		return false;
	}
	return Decode(Text, InPlayerIid, OutVisited, OutError, OutDoors, OutLandmarks);
}

bool FAcDungeonExplorationStore::SaveDocument(const FString& Path, uint32 InPlayerIid, const FVisited& InVisited,
	FString& OutError, const FDoors* InDoors, const FLandmarks* InLandmarks)
{
	const FString Text = Encode(InPlayerIid, InVisited, InDoors, InLandmarks);
	const FTCHARToUTF8 Utf8(*Text);
	if (Utf8.Length() > MaximumDocumentBytes)
	{
		OutError = TEXT("exploration document exceeds its bounded size");
		return false;
	}
	switch (AcUtil::AcWriteFileAtomically(Path, TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()),
		Utf8.Length())))
	{
	case AcUtil::EAcAtomicWriteResult::Written:
		return true;
	case AcUtil::EAcAtomicWriteResult::DirectoryFailed:
		OutError = TEXT("exploration directory could not be created");
		return false;
	case AcUtil::EAcAtomicWriteResult::WriteFailed:
		OutError = TEXT("exploration temporary file could not be written");
		return false;
	default:
		OutError = TEXT("exploration file could not be published atomically");
		return false;
	}
}

FString FAcDungeonExplorationStore::ResolvePath(uint32 InPlayerIid)
{
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	if (!Scope.bWritable || Scope.Token.IsEmpty() || InPlayerIid == 0u)
	{
		return FString();
	}
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("Accounts"), Scope.Token,
		TEXT("DungeonMaps"), FString::Printf(TEXT("%08X.json"), InPlayerIid));
}

void FAcDungeonExplorationStore::Load(uint32 InPlayerIid, FString& OutDiagnostic)
{
	Reset();
	OutDiagnostic.Reset();
	PlayerIid = InPlayerIid;
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	if (!Scope.bWritable || Scope.Token.IsEmpty() || InPlayerIid == 0u)
	{
		OutDiagnostic = FString::Printf(TEXT("dungeon exploration is not saved: %s"), *Scope.Diagnostic);
		return;
	}
	StorePath = ResolvePath(InPlayerIid);
	const FString Recovery = StorePath + TEXT(".lkg");
	FString Error;
	if (!FPaths::FileExists(StorePath) && !FPaths::FileExists(Recovery))
	{
		bWritable = true;
		State = EAcDungeonExplorationState::Ready;
		return;
	}
	if (FPaths::FileExists(StorePath) && LoadDocument(StorePath, InPlayerIid, Visited, Error, &Doors, &Landmarks))
	{
		bWritable = true;
		State = EAcDungeonExplorationState::Ready;
		return;
	}
	FString RecoveryError;
	if (LoadDocument(Recovery, InPlayerIid, Visited, RecoveryError, &Doors, &Landmarks))
	{
		bWritable = true;
		State = EAcDungeonExplorationState::Recovered;
		OutDiagnostic = FString::Printf(TEXT("dungeon exploration recovered from its last-known-good copy (%s)"),
			Error.IsEmpty() ? TEXT("current file missing") : *Error);
		return;
	}
	Visited.Reset();
	Doors.Reset();
	Landmarks.Reset();
	State = EAcDungeonExplorationState::ReadOnlyDamaged;
	OutDiagnostic = FString::Printf(TEXT("dungeon exploration is read-only; its files are invalid: %s / %s"),
		*Error, *RecoveryError);
}

static FAcBackgroundSave::FResult WriteExploration(const FString& Path, uint32 PlayerIid,
	const FAcDungeonExplorationStore::FVisited& Visited, const FAcDungeonExplorationStore::FDoors& Doors,
	const FAcDungeonExplorationStore::FLandmarks& Landmarks)
{
	FString Error;
	if (!FAcDungeonExplorationStore::SaveDocument(Path, PlayerIid, Visited, Error, &Doors, &Landmarks))
	{
		return {false, Error};
	}
	if (!FAcDungeonExplorationStore::SaveDocument(Path + TEXT(".lkg"), PlayerIid, Visited, Error, &Doors, &Landmarks))
	{
		return {true, FString::Printf(TEXT("saved; recovery copy unavailable: %s"), *Error)};
	}
	return {true, FString()};
}

bool FAcDungeonExplorationStore::Save(FString& OutDiagnostic)
{
	OutDiagnostic.Reset();
	if (!bWritable || StorePath.IsEmpty() || PlayerIid == 0u)
	{
		OutDiagnostic = TEXT("dungeon exploration is not writable");
		return false;
	}
	BackgroundSave.Take(/*bWait*/ true); // this write has everything that one had
	FAcBackgroundSave::FResult Result = WriteExploration(StorePath, PlayerIid, Visited, Doors, Landmarks);
	OutDiagnostic = MoveTemp(Result.Diagnostic);
	return Result.bSaved;
}

void FAcDungeonExplorationStore::SaveInBackground()
{
	if (BackgroundSave.IsPending() || !bWritable || StorePath.IsEmpty() || PlayerIid == 0u)
	{
		return;
	}
	BackgroundSave.Start([Path = StorePath, Iid = PlayerIid, VisitedCopy = Visited, DoorsCopy = Doors, LandmarksCopy = Landmarks]()
	{
		return WriteExploration(Path, Iid, VisitedCopy, DoorsCopy, LandmarksCopy);
	});
}

void FAcDungeonExplorationStore::Reset()
{
	BackgroundSave.Take(/*bWait*/ true); // the file may be read again right after this
	StorePath.Reset();
	PlayerIid = 0;
	bWritable = false;
	State = EAcDungeonExplorationState::ReadOnlyNoAccount;
	Visited.Reset();
	Doors.Reset();
	Landmarks.Reset();
}

bool FAcDungeonExplorationStore::RecordDoor(uint32 Landblock, const FAcDungeonDoor& Door)
{
	const TSet<uint16>* VisitedCells = Visited.Find(Landblock);
	if (Door.Cell < FirstCell || Door.Cell > LastCell || !VisitedCells || VisitedCells->IsEmpty() ||
		!FMath::IsFinite(Door.Position.X) || !FMath::IsFinite(Door.Position.Y) || !FMath::IsFinite(Door.Position.Z) ||
		FMath::Abs(Door.Position.X) > MaximumDoorCoordinate || FMath::Abs(Door.Position.Y) > MaximumDoorCoordinate ||
		FMath::Abs(Door.Position.Z) > MaximumDoorCoordinate || !(Door.AngleDegrees >= 0.0f && Door.AngleDegrees <= 360.0f))
	{
		return false; // only a visited landblock's doors are saved: the file writes them under its visited entry
	}
	TArray<FAcDungeonDoor>& LandblockDoors = Doors.FindOrAdd(Landblock);
	for (FAcDungeonDoor& Known : LandblockDoors)
	{
		if (FVector::Dist(Known.Position, Door.Position) <= SameDoorMetres)
		{
			// The same door: changed only when it moved or turned enough to draw differently.
			const bool bChanged = Known.Cell != Door.Cell || FVector::Dist(Known.Position, Door.Position) > 0.05 ||
				FMath::Abs(FMath::FindDeltaAngleDegrees(Known.AngleDegrees, Door.AngleDegrees)) > 1.0f;
			if (bChanged)
			{
				Known = Door;
			}
			return bChanged;
		}
	}
	if (LandblockDoors.Num() >= MaximumDoors)
	{
		return false;
	}
	LandblockDoors.Add(Door);
	return true;
}

bool FAcDungeonExplorationStore::RecordLandmark(uint32 Landblock, const FAcDungeonLandmark& Landmark)
{
	const TSet<uint16>* VisitedCells = Visited.Find(Landblock);
	if (Landmark.Cell < FirstCell || Landmark.Cell > LastCell || !VisitedCells || VisitedCells->IsEmpty() ||
		!FMath::IsFinite(Landmark.Position.X) || !FMath::IsFinite(Landmark.Position.Y) || !FMath::IsFinite(Landmark.Position.Z) ||
		FMath::Abs(Landmark.Position.X) > MaximumDoorCoordinate || FMath::Abs(Landmark.Position.Y) > MaximumDoorCoordinate ||
		FMath::Abs(Landmark.Position.Z) > MaximumDoorCoordinate)
	{
		return false; // as a door: only a visited landblock's are saved
	}
	TArray<FAcDungeonLandmark>& LandblockLandmarks = Landmarks.FindOrAdd(Landblock);
	for (FAcDungeonLandmark& Known : LandblockLandmarks)
	{
		if (Known.Kind == Landmark.Kind && FVector::Dist(Known.Position, Landmark.Position) <= SameDoorMetres)
		{
			FAcDungeonLandmark Updated = Landmark;
			// A text not seen this time (empty, or one that does not fit) keeps the one known.
			for (const TPair<FString*, const FString*> Text : { TPair<FString*, const FString*>(&Updated.Name, &Known.Name),
				TPair<FString*, const FString*>(&Updated.Destination, &Known.Destination) })
			{
				if (Text.Key->IsEmpty() || !IsLandmarkText(*Text.Key))
				{
					*Text.Key = *Text.Value;
				}
			}
			const bool bChanged = Known.Cell != Updated.Cell || FVector::Dist(Known.Position, Updated.Position) > 0.05 ||
				Known.Name != Updated.Name || Known.Destination != Updated.Destination;
			if (bChanged)
			{
				Known = MoveTemp(Updated);
			}
			return bChanged;
		}
	}
	if (LandblockLandmarks.Num() >= MaximumLandmarks)
	{
		return false;
	}
	FAcDungeonLandmark Added = Landmark;
	for (FString* Text : { &Added.Name, &Added.Destination })
	{
		if (!IsLandmarkText(*Text))
		{
			Text->Reset();
		}
	}
	LandblockLandmarks.Add(MoveTemp(Added));
	return true;
}

bool FAcDungeonExplorationStore::ForgetDoor(uint32 Landblock, const FVector& Position)
{
	TArray<FAcDungeonDoor>* LandblockDoors = Doors.Find(Landblock);
	return LandblockDoors && LandblockDoors->RemoveAll([&Position](const FAcDungeonDoor& Door)
	{
		return FVector::Dist(Door.Position, Position) <= 0.01;
	}) > 0;
}

bool FAcDungeonExplorationStore::ForgetLandmark(uint32 Landblock, EAcDungeonLandmarkKind Kind, const FVector& Position)
{
	TArray<FAcDungeonLandmark>* LandblockLandmarks = Landmarks.Find(Landblock);
	return LandblockLandmarks && LandblockLandmarks->RemoveAll([Kind, &Position](const FAcDungeonLandmark& Landmark)
	{
		return Landmark.Kind == Kind && FVector::Dist(Landmark.Position, Position) <= 0.01;
	}) > 0;
}

int32 FAcDungeonExplorationStore::ForgetCells(uint32 Landblock, const TSet<uint16>& Cells)
{
	int32 Forgotten = 0;
	if (TSet<uint16>* VisitedCells = Visited.Find(Landblock))
	{
		for (const uint16 Cell : Cells)
		{
			Forgotten += VisitedCells->Remove(Cell);
		}
		if (VisitedCells->IsEmpty())
		{
			Visited.Remove(Landblock);
		}
	}
	if (TArray<FAcDungeonDoor>* LandblockDoors = Doors.Find(Landblock))
	{
		LandblockDoors->RemoveAll([&Cells](const FAcDungeonDoor& Door) { return Cells.Contains(Door.Cell); });
	}
	if (TArray<FAcDungeonLandmark>* LandblockLandmarks = Landmarks.Find(Landblock))
	{
		LandblockLandmarks->RemoveAll([&Cells](const FAcDungeonLandmark& Landmark) { return Cells.Contains(Landmark.Cell); });
	}
	return Forgotten;
}

int32 FAcDungeonExplorationStore::ForgetAll()
{
	int32 Forgotten = 0;
	for (const TPair<uint32, TSet<uint16>>& Entry : Visited)
	{
		Forgotten += Entry.Value.Num();
	}
	Visited.Reset();
	Doors.Reset();
	Landmarks.Reset();
	return Forgotten;
}

bool FAcDungeonExplorationStore::MarkVisited(uint32 Landblock, uint16 Cell)
{
	if (Cell < FirstCell || Cell > LastCell)
	{
		return false;
	}
	if (!Visited.Contains(Landblock) && Visited.Num() >= MaximumLandblocks)
	{
		return false; // the file's bound: a character this travelled keeps what it has
	}
	TSet<uint16>& Cells = Visited.FindOrAdd(Landblock);
	if (Cells.Contains(Cell))
	{
		return false;
	}
	// A cell touching no visited neighbour starts a new range; the file holds at most MaximumRanges a
	// landblock, so one past it is not recorded (what is saved must always read back).
	const bool bJoinsBelow = Cell > FirstCell && Cells.Contains(static_cast<uint16>(Cell - 1));
	const bool bJoinsAbove = Cell < LastCell && Cells.Contains(static_cast<uint16>(Cell + 1));
	if (!bJoinsBelow && !bJoinsAbove && CountRanges(Cells) >= MaximumRanges)
	{
		return false;
	}
	Cells.Add(Cell);
	return true;
}

int32 FAcDungeonExplorationStore::CountRanges(const TSet<uint16>& Cells)
{
	int32 Ranges = 0;
	for (const uint16 Cell : Cells)
	{
		if (Cell == FirstCell || !Cells.Contains(static_cast<uint16>(Cell - 1)))
		{
			++Ranges;
		}
	}
	return Ranges;
}
