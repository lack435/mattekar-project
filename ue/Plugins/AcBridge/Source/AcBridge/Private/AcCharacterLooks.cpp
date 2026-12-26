#include "AcCharacterLooks.h"

#include "AcBridgeLog.h"
#include "AcMapCoordinates.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Templates/Function.h"
#include "Util/AcAtomicFile.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

using FAcLookWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
using FAcLookValues = TArray<TSharedPtr<FJsonValue>>;

/** The server sends at most 255 of each; replacing palette ranges can leave a few more. */
static constexpr int32 GAcMaximumLookChanges = 1024;
static constexpr int32 GAcMaximumHeldItems = 8;
static constexpr int32 GAcMaximumLookText = 128;
static constexpr double GAcMaximumLookScale = 100.0;

static FString HexId(uint32 Id)
{
	return FString::Printf(TEXT("0x%08X"), Id);
}

static bool ReadHexId(const TSharedPtr<FJsonValue>& Value, uint32& OutId)
{
	FString Text;
	if (!Value.IsValid() || Value->Type != EJson::String || !Value->TryGetString(Text) || Text.Len() != 10 ||
		!Text.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	uint32 Id = 0;
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
		Id = (Id << 4) | static_cast<uint32>(FParse::HexDigit(Text[Index]));
	}
	OutId = Id;
	return true;
}

static bool ReadNumber(const TSharedPtr<FJsonValue>& Value, double Minimum, double Maximum, double& OutNumber)
{
	double Number = 0.0;
	// The type check matters: a JSON string's TryGetNumber parses "12" as a number.
	if (!Value.IsValid() || Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number) ||
		Number < Minimum || Number > Maximum)
	{
		return false;
	}
	OutNumber = Number;
	return true;
}

template <typename IntegerType>
static bool ReadInteger(const TSharedPtr<FJsonValue>& Value, double Maximum, IntegerType& OutInteger)
{
	double Number = 0.0;
	if (!ReadNumber(Value, 0.0, Maximum, Number) || Number != FMath::FloorToDouble(Number))
	{
		return false;
	}
	OutInteger = static_cast<IntegerType>(Number);
	return true;
}

/** Field's rows, each an array of values that ReadRow takes; false when it is missing, too long or misshapen. */
static bool ReadRows(const FJsonObject& Object, const TCHAR* Field, TFunctionRef<bool(const FAcLookValues&)> ReadRow)
{
	const FAcLookValues* Rows = nullptr;
	if (!Object.TryGetArrayField(Field, Rows) || Rows->Num() > GAcMaximumLookChanges)
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Rows)
	{
		const FAcLookValues* Row = nullptr;
		if (!Value.IsValid() || !Value->TryGetArray(Row) || Row->Num() < 2 || !ReadRow(*Row))
		{
			return false;
		}
	}
	return true;
}

static void WriteObjectLook(FAcLookWriter& Writer, const FAcNativeObjectLook& Look)
{
	Writer.WriteValue(TEXT("setup"), HexId(Look.SetupId));
	Writer.WriteValue(TEXT("weenie"), static_cast<int64>(Look.WeenieClassId));
	Writer.WriteValue(TEXT("scale"), Look.Scale);
	Writer.WriteValue(TEXT("palette"), HexId(Look.PaletteId));
	Writer.WriteArrayStart(TEXT("subpalettes"));
	for (const AcCore::FSubpalette& Range : Look.Subpalettes)
	{
		Writer.WriteArrayStart();
		Writer.WriteValue(HexId(Range.PaletteId));
		Writer.WriteValue(static_cast<int32>(Range.Offset));
		Writer.WriteValue(static_cast<int32>(Range.ColorCount));
		Writer.WriteArrayEnd();
	}
	Writer.WriteArrayEnd();
	Writer.WriteArrayStart(TEXT("textures"));
	for (const AcCore::FTextureMapChange& Change : Look.TextureChanges)
	{
		Writer.WriteArrayStart();
		Writer.WriteValue(static_cast<int32>(Change.PartIndex));
		Writer.WriteValue(HexId(Change.OldTextureId));
		Writer.WriteValue(HexId(Change.NewTextureId));
		Writer.WriteArrayEnd();
	}
	Writer.WriteArrayEnd();
	Writer.WriteArrayStart(TEXT("parts"));
	for (const AcCore::FAnimationPartChange& Change : Look.PartChanges)
	{
		Writer.WriteArrayStart();
		Writer.WriteValue(static_cast<int32>(Change.PartIndex));
		Writer.WriteValue(HexId(Change.PartId));
		Writer.WriteArrayEnd();
	}
	Writer.WriteArrayEnd();
}

static bool ReadObjectLook(const FJsonObject& Object, FAcNativeObjectLook& Out)
{
	double Scale = 0.0;
	if (!ReadHexId(Object.TryGetField(TEXT("setup")), Out.SetupId) || Out.SetupId == 0u ||
		!ReadInteger(Object.TryGetField(TEXT("weenie")), MAX_uint32, Out.WeenieClassId) ||
		!ReadNumber(Object.TryGetField(TEXT("scale")), UE_SMALL_NUMBER, GAcMaximumLookScale, Scale) ||
		!ReadHexId(Object.TryGetField(TEXT("palette")), Out.PaletteId))
	{
		return false;
	}
	Out.Scale = static_cast<float>(Scale);
	return ReadRows(Object, TEXT("subpalettes"), [&Out](const FAcLookValues& Row)
		{
			AcCore::FSubpalette& Range = Out.Subpalettes.AddDefaulted_GetRef();
			return Row.Num() == 3 && ReadHexId(Row[0], Range.PaletteId) &&
				ReadInteger(Row[1], AC_PALETTE_MAX_COLORS, Range.Offset) &&
				ReadInteger(Row[2], AC_PALETTE_MAX_COLORS - Range.Offset, Range.ColorCount);
		}) &&
		ReadRows(Object, TEXT("textures"), [&Out](const FAcLookValues& Row)
		{
			AcCore::FTextureMapChange& Change = Out.TextureChanges.AddDefaulted_GetRef();
			return Row.Num() == 3 && ReadInteger(Row[0], MAX_uint8, Change.PartIndex) &&
				ReadHexId(Row[1], Change.OldTextureId) && ReadHexId(Row[2], Change.NewTextureId);
		}) &&
		ReadRows(Object, TEXT("parts"), [&Out](const FAcLookValues& Row)
		{
			AcCore::FAnimationPartChange& Change = Out.PartChanges.AddDefaulted_GetRef();
			return Row.Num() == 2 && ReadInteger(Row[0], MAX_uint8, Change.PartIndex) && ReadHexId(Row[1], Change.PartId);
		});
}

FString AcCharacterLooks::Encode(const FAcCharacterLook& Look)
{
	FString Text;
	const TSharedRef<FAcLookWriter> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("version"), Version);
	Writer->WriteValue(TEXT("character"), HexId(Look.Look.CharacterId));
	Writer->WriteValue(TEXT("name"), Look.Name);
	Writer->WriteValue(TEXT("level"), Look.Look.Level);
	Writer->WriteValue(TEXT("heritage"), Look.Look.Heritage);
	Writer->WriteValue(TEXT("gender"), Look.Look.Gender);
	Writer->WriteValue(TEXT("last_played"), Look.LastPlayedUtc.ToUnixTimestamp());
	if (Look.Place.CellId != 0u)
	{
		Writer->WriteObjectStart(TEXT("place"));
		Writer->WriteValue(TEXT("cell"), HexId(Look.Place.CellId));
		Writer->WriteValue(TEXT("x"), Look.Place.Local.X);
		Writer->WriteValue(TEXT("y"), Look.Place.Local.Y);
		Writer->WriteValue(TEXT("z"), Look.Place.Local.Z);
		Writer->WriteValue(TEXT("dungeon"), Look.Place.bDungeon);
		Writer->WriteValue(TEXT("name"), Look.Place.Name.Left(GAcMaximumLookText));
		Writer->WriteObjectEnd();
	}
	Writer->WriteObjectStart(TEXT("body"));
	WriteObjectLook(*Writer, Look.Look.Body);
	Writer->WriteObjectEnd();
	Writer->WriteArrayStart(TEXT("held"));
	for (int32 Index = 0; Index < FMath::Min(Look.Look.Held.Num(), GAcMaximumHeldItems); ++Index)
	{
		const FAcNativeHeldLook& Item = Look.Look.Held[Index];
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("location"), static_cast<int64>(Item.LocationId));
		Writer->WriteValue(TEXT("placement"), static_cast<int64>(Item.PlacementId));
		WriteObjectLook(*Writer, Item.Object);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	return Text;
}

static bool ReadPlace(const FJsonObject& Root, FAcCharacterPlace& Out)
{
	if (!Root.HasField(TEXT("place")))
	{
		return true;
	}
	constexpr double Reach = 1.0e6;
	const TSharedPtr<FJsonObject>* Place = nullptr;
	return Root.TryGetObjectField(TEXT("place"), Place) &&
		ReadHexId((*Place)->TryGetField(TEXT("cell")), Out.CellId) &&
		ReadNumber((*Place)->TryGetField(TEXT("x")), -Reach, Reach, Out.Local.X) &&
		ReadNumber((*Place)->TryGetField(TEXT("y")), -Reach, Reach, Out.Local.Y) &&
		ReadNumber((*Place)->TryGetField(TEXT("z")), -Reach, Reach, Out.Local.Z) &&
		(*Place)->TryGetBoolField(TEXT("dungeon"), Out.bDungeon) &&
		(*Place)->TryGetStringField(TEXT("name"), Out.Name) && Out.Name.Len() <= GAcMaximumLookText;
}

static bool ReadHeld(const FAcLookValues& Items, TArray<FAcNativeHeldLook>& Out)
{
	for (const TSharedPtr<FJsonValue>& Value : Items)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FAcNativeHeldLook& Item = Out.AddDefaulted_GetRef();
		if (!Value.IsValid() || !Value->TryGetObject(Object) ||
			!ReadInteger((*Object)->TryGetField(TEXT("location")), MAX_uint32, Item.LocationId) ||
			!ReadInteger((*Object)->TryGetField(TEXT("placement")), MAX_uint32, Item.PlacementId) ||
			!ReadObjectLook(**Object, Item.Object))
		{
			return false;
		}
	}
	return true;
}

static bool ReadLook(const FJsonObject& Root, uint32 CharacterId, FAcCharacterLook& Out)
{
	int32 FileVersion = 0;
	int64 LastPlayed = 0;
	const TSharedPtr<FJsonObject>* Body = nullptr;
	const FAcLookValues* Held = nullptr;
	if (!ReadInteger(Root.TryGetField(TEXT("version")), MAX_int32, FileVersion) ||
		FileVersion != AcCharacterLooks::Version ||
		!ReadHexId(Root.TryGetField(TEXT("character")), Out.Look.CharacterId) || Out.Look.CharacterId != CharacterId ||
		!Root.TryGetStringField(TEXT("name"), Out.Name) || Out.Name.IsEmpty() ||
		!ReadInteger(Root.TryGetField(TEXT("level")), MAX_int32, Out.Look.Level) ||
		!ReadInteger(Root.TryGetField(TEXT("heritage")), MAX_int32, Out.Look.Heritage) ||
		!ReadInteger(Root.TryGetField(TEXT("gender")), MAX_int32, Out.Look.Gender) ||
		!ReadInteger(Root.TryGetField(TEXT("last_played")), MAX_uint32, LastPlayed) || !ReadPlace(Root, Out.Place) ||
		!Root.TryGetObjectField(TEXT("body"), Body) || !ReadObjectLook(**Body, Out.Look.Body) ||
		!Root.TryGetArrayField(TEXT("held"), Held) || Held->Num() > GAcMaximumHeldItems)
	{
		return false;
	}
	Out.LastPlayedUtc = FDateTime::FromUnixTimestamp(LastPlayed);
	return ReadHeld(*Held, Out.Look.Held);
}

bool AcCharacterLooks::Decode(const FString& Text, uint32 CharacterId, FAcCharacterLook& Out)
{
	Out = FAcCharacterLook();
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root.IsValid() ||
		!ReadLook(*Root, CharacterId, Out))
	{
		Out = FAcCharacterLook();
		return false;
	}
	return true;
}

bool AcCharacterLooks::DecodeHeld(const FString& Text, TArray<FAcNativeHeldLook>& Out)
{
	Out.Reset();
	FAcLookValues Items;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Items) || !ReadHeld(Items, Out))
	{
		Out.Reset();
		return false;
	}
	return true;
}

FString AcCharacterLooks::Directory(const FString& AccountScope)
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("Accounts"), AccountScope,
		TEXT("CharacterLooks"));
}

FString AcCharacterLooks::FilePath(const FString& Directory, uint32 CharacterId)
{
	return FPaths::Combine(Directory, FString::Printf(TEXT("%08X.json"), CharacterId));
}

/** The characters Directory has a file for, readable or not. */
static TArray<uint32> FindRecordedCharacters(const FString& Directory)
{
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*.json")), true, false);
	TArray<uint32> Characters;
	for (const FString& File : Files)
	{
		const uint32 CharacterId = FParse::HexNumber(*FPaths::GetBaseFilename(File));
		if (CharacterId != 0u && File == FPaths::GetCleanFilename(AcCharacterLooks::FilePath(Directory, CharacterId)))
		{
			Characters.Add(CharacterId);
		}
	}
	return Characters;
}

TMap<uint32, FAcCharacterLook> AcCharacterLooks::LoadAll(const FString& Directory)
{
	TMap<uint32, FAcCharacterLook> Looks;
	for (const uint32 CharacterId : FindRecordedCharacters(Directory))
	{
		TArray<uint8> Bytes;
		FAcCharacterLook Look;
		if (AcUtil::AcReadFileWithRetry(FilePath(Directory, CharacterId), Bytes, MaximumFileBytes))
		{
			const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
			if (Decode(FString(Text.Length(), Text.Get()), CharacterId, Look))
			{
				Looks.Add(CharacterId, MoveTemp(Look));
				continue;
			}
		}
		// The next time they are played writes it again.
		UE_LOG(LogAcUi, Log, TEXT("AC_CHARACTER_LOOK a saved look did not read; it counts as none"));
	}
	return Looks;
}

const FAcCharacterLook* AcCharacterLooks::FindLastPlayed(const TMap<uint32, FAcCharacterLook>& Looks)
{
	const FAcCharacterLook* Last = nullptr;
	for (const TPair<uint32, FAcCharacterLook>& Entry : Looks)
	{
		if (Entry.Value.LastPlayedUtc > (Last ? Last->LastPlayedUtc : NeverPlayed))
		{
			Last = &Entry.Value;
		}
	}
	return Last;
}

void AcCharacterLooks::DeleteOthers(const FString& Directory, const TArray<uint32>& Roster)
{
	for (const uint32 CharacterId : FindRecordedCharacters(Directory))
	{
		if (!Roster.Contains(CharacterId))
		{
			IFileManager::Get().Delete(*FilePath(Directory, CharacterId), false, true, true);
		}
	}
}

FAcBackgroundSave::FResult AcCharacterLooks::Write(const FString& Directory, const FAcCharacterLook& Look)
{
	const FTCHARToUTF8 Utf8(*Encode(Look));
	if (Utf8.Length() > MaximumFileBytes)
	{
		return {false, TEXT("it would exceed its bounded size")};
	}
	if (AcUtil::AcWriteFileAtomically(FilePath(Directory, Look.Look.CharacterId),
		TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length())) !=
		AcUtil::EAcAtomicWriteResult::Written)
	{
		return {false, TEXT("its file could not be written")};
	}
	return {true, FString()};
}

bool AcCharacterLooks::IsSameName(const FString& Left, const FString& Right)
{
	const auto Bare = [](const FString& Name) { return FStringView(Name).RightChop(Name.StartsWith(TEXT("+")) ? 1 : 0); };
	return Bare(Left).Equals(Bare(Right), ESearchCase::CaseSensitive);
}

bool AcCharacterLooks::IsLeftHanded(const TArray<FAcNativeHeldLook>& Held)
{
	/** Where a bow is held; a shield has a place of its own. */
	static constexpr uint32 LeftHandLocation = 2u;
	return Held.ContainsByPredicate([](const FAcNativeHeldLook& Item) { return Item.LocationId == LeftHandLocation; });
}

FText AcCharacterLooks::DescribePlace(const FAcCharacterPlace& Place)
{
	if (Place.CellId == 0u)
	{
		return FText::GetEmpty();
	}
	if (!Place.Name.IsEmpty())
	{
		return FText::FromString(Place.Name);
	}
	if (Place.bDungeon)
	{
		// "Dungeon" alone would say nothing, and its cell has no place on the map.
		return FText::GetEmpty();
	}
	FVector2D Normalized = FVector2D::ZeroVector;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	return AcMapCoordinates::FromLandblockLocal(Place.CellId >> 16, Place.Local.X, Place.Local.Y, Normalized, EastWest,
		NorthSouth) ? FText::FromString(AcMapCoordinates::Format(NorthSouth, EastWest)) : FText::GetEmpty();
}

FText AcCharacterLooks::DescribeLastPlayed(const FDateTime& LastPlayedUtc, const FDateTime& NowUtc)
{
	if (LastPlayedUtc <= NeverPlayed)
	{
		return FText::GetEmpty();
	}
	// A clock set back since then reads as now, not as a time to come.
	const FTimespan Since = FMath::Max(NowUtc - LastPlayedUtc, FTimespan::Zero());
	const int32 Minutes = FMath::FloorToInt32(Since.GetTotalMinutes());
	const int32 Hours = FMath::FloorToInt32(Since.GetTotalHours());
	const int32 Days = FMath::FloorToInt32(Since.GetTotalDays());
	if (Minutes < 2)
	{
		return NSLOCTEXT("MattekarCharacterLooks", "JustNow", "Just now");
	}
	if (Hours < 1)
	{
		return FText::Format(NSLOCTEXT("MattekarCharacterLooks", "MinutesAgo", "{0} min"), Minutes);
	}
	if (Days < 1)
	{
		return FText::Format(NSLOCTEXT("MattekarCharacterLooks", "HoursAgo", "{0} hr"), Hours);
	}
	if (Days < 2)
	{
		return NSLOCTEXT("MattekarCharacterLooks", "Yesterday", "Yesterday");
	}
	if (Days < 30)
	{
		return FText::Format(NSLOCTEXT("MattekarCharacterLooks", "DaysAgo", "{0} days"), Days);
	}
	return FText::AsDate(LastPlayedUtc, EDateTimeStyle::Medium);
}

void FAcCharacterLookRecorder::Begin(const FString& InDirectory)
{
	Directory = InDirectory;
	Current = FAcCharacterLook();
	bObserved = false;
	bSettled = false;
	bEverSettled = false;
}

bool FAcCharacterLookRecorder::Observe(FAcCharacterLook&& Look, double Now)
{
	Pump();
	if (!IsRecording())
	{
		return false;
	}
	if (!bObserved || Look.Name != Current.Name || !(Look.Look == Current.Look))
	{
		bObserved = true;
		bSettled = false;
		ChangedSeconds = Now;
	}
	if (Look.Place.CellId == 0u)
	{
		// Between places (portal space): still where they were last.
		Look.Place = Current.Place;
	}
	Current = MoveTemp(Look);
	const bool bDue = bSettled ? Now - SavedSeconds >= RefreshSeconds : Now - ChangedSeconds >= SettleSeconds;
	if (!bDue)
	{
		return false;
	}
	bSettled = true;
	bEverSettled = true;
	SavedSeconds = Now;
	Queue();
	return true;
}

bool FAcCharacterLookRecorder::End()
{
	const bool bWrite = IsRecording() && bEverSettled;
	if (bWrite)
	{
		Queue();
	}
	Directory.Reset();
	return bWrite;
}

void FAcCharacterLookRecorder::Save(const FString& InDirectory, const FAcCharacterLook& Look)
{
	Queued = Look;
	QueuedDirectory = InDirectory;
	Pump();
}

void FAcCharacterLookRecorder::Queue()
{
	Save(Directory, Current);
}

void FAcCharacterLookRecorder::Pump()
{
	if (const TOptional<FAcBackgroundSave::FResult> Result = BackgroundSave.Take(/*bWait*/ false);
		Result && !Result->bSaved)
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_CHARACTER_LOOK not saved: %s"), *Result->Diagnostic);
	}
	if (!QueuedDirectory.IsEmpty() && !BackgroundSave.IsPending())
	{
		BackgroundSave.Start([Path = MoveTemp(QueuedDirectory), Look = MoveTemp(Queued)]()
		{
			return AcCharacterLooks::Write(Path, Look);
		});
		QueuedDirectory.Reset();
	}
}

void FAcCharacterLookRecorder::Finish()
{
	BackgroundSave.Take(/*bWait*/ true);
	Pump();
	BackgroundSave.Take(/*bWait*/ true);
}
