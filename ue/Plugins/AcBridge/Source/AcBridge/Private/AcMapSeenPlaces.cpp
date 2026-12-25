#include "AcMapSeenPlaces.h"

#include "AcLocalSettingsScope.h"
#include "Algo/AnyOf.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Util/AcAtomicFile.h"

static constexpr int32 SeenPlacesSchema = 1;
static constexpr double LandblockMetres = 192.0;

// A landblock the world map draws (x and y bytes 0..254) and a point inside it.
static bool IsPlaceInWorld(uint32 Landblock, const FVector2D& Local)
{
	return Landblock <= 0xFFFFu && (Landblock >> 8) <= 254u && (Landblock & 0xFFu) <= 254u &&
		FMath::IsFinite(Local.X) && FMath::IsFinite(Local.Y) && Local.X >= 0.0 && Local.X < LandblockMetres &&
		Local.Y >= 0.0 && Local.Y < LandblockMetres;
}

static FVector2D WorldMetres(uint32 Landblock, const FVector2D& Local)
{
	return FVector2D(static_cast<double>(Landblock >> 8) * LandblockMetres + Local.X,
		static_cast<double>(Landblock & 0xFFu) * LandblockMetres + Local.Y);
}

// Tenths of a metre, the map draws nothing finer, kept inside the landblock (191.96 would round to 192.0, the next
// landblock's edge).
static FVector2D StoredLocal(const FVector2D& Local)
{
	return FVector2D(FMath::Min(FMath::RoundToDouble(Local.X * 10.0) / 10.0, LandblockMetres - 0.1),
		FMath::Min(FMath::RoundToDouble(Local.Y * 10.0) / 10.0, LandblockMetres - 0.1));
}

static FString CleanText(const FString& Text)
{
	return Text.TrimStartAndEnd().Left(FAcSeenPlaceStore::MaximumTextChars);
}

// Whether one of Sightings surely is Place (its kind and name) and stands where it was recorded; with bSameDestination,
// one that also leads where Place does.
static bool IsPlaceStillSeen(const FAcSeenPlace& Place, TConstArrayView<FAcSeenPlace> Sightings, bool bSameDestination)
{
	const FVector2D At = WorldMetres(Place.Landblock, Place.Local);
	return Algo::AnyOf(Sightings, [&Place, &At, bSameDestination](const FAcSeenPlace& Sighting)
	{
		return Sighting.Kind == Place.Kind && CleanText(Sighting.Name) == Place.Name &&
			(!bSameDestination || CleanText(Sighting.Destination) == Place.Destination) &&
			FVector2D::Distance(At, WorldMetres(Sighting.Landblock, Sighting.Local)) <= FAcSeenPlaceStore::MoveMetres;
	});
}

static bool ParseKind(const FString& Key, EAcSeenPlaceKind& OutKind)
{
	for (const EAcSeenPlaceKind Kind : {EAcSeenPlaceKind::Portal, EAcSeenPlaceKind::Lifestone, EAcSeenPlaceKind::Vendor})
	{
		if (Key == FAcSeenPlaceStore::KindKey(Kind))
		{
			OutKind = Kind;
			return true;
		}
	}
	return false;
}

// "0x" and up to eight hex digits, as the file writes an iid or a landblock.
static bool ParseHex(const FString& Text, uint32& OutValue)
{
	if (Text.Len() < 3 || Text.Len() > 10 || !Text.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	uint32 Value = 0;
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		const TCHAR Character = Text[Index];
		if (!FChar::IsHexDigit(Character))
		{
			return false;
		}
		Value = (Value << 4) | static_cast<uint32>(FParse::HexDigit(Character));
	}
	OutValue = Value;
	return true;
}

static bool ReadMetres(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, double& OutValue)
{
	const TSharedPtr<FJsonValue> Value = Object->TryGetField(Field);
	double Number = 0.0;
	// The type check matters: a JSON string's TryGetNumber parses "12" as a number.
	if (!Value.IsValid() || Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number))
	{
		return false;
	}
	OutValue = Number;
	return true;
}

const TCHAR* FAcSeenPlaceStore::KindKey(EAcSeenPlaceKind Kind)
{
	switch (Kind)
	{
	case EAcSeenPlaceKind::Lifestone:
		return TEXT("lifestone");
	case EAcSeenPlaceKind::Vendor:
		return TEXT("vendor");
	default:
		return TEXT("portal");
	}
}

FString FAcSeenPlaceStore::Encode(uint32 InPlayerIid, const TArray<FAcSeenPlace>& InPlaces)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("schema"), SeenPlacesSchema);
	Writer->WriteValue(TEXT("player_iid"), FString::Printf(TEXT("0x%08X"), InPlayerIid));
	Writer->WriteArrayStart(TEXT("places"));
	for (const FAcSeenPlace& Place : InPlaces)
	{
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("kind"), KindKey(Place.Kind));
		Writer->WriteValue(TEXT("landblock"), FString::Printf(TEXT("0x%04X"), Place.Landblock));
		Writer->WriteValue(TEXT("x"), Place.Local.X);
		Writer->WriteValue(TEXT("y"), Place.Local.Y);
		if (!Place.Name.IsEmpty())
		{
			Writer->WriteValue(TEXT("name"), Place.Name);
		}
		if (!Place.Destination.IsEmpty())
		{
			Writer->WriteValue(TEXT("destination"), Place.Destination);
		}
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	return Text;
}

bool FAcSeenPlaceStore::Decode(const FString& Text, uint32 InPlayerIid, TArray<FAcSeenPlace>& OutPlaces, FString& OutError)
{
	OutPlaces.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("seen places file is not JSON");
		return false;
	}
	double Schema = 0.0;
	if (!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != static_cast<double>(SeenPlacesSchema))
	{
		OutError = TEXT("seen places file has an unknown schema");
		return false;
	}
	FString IidText;
	uint32 Iid = 0;
	if (!Root->TryGetStringField(TEXT("player_iid"), IidText) || !ParseHex(IidText, Iid) || Iid != InPlayerIid)
	{
		OutError = TEXT("seen places file belongs to another character");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Root->TryGetArrayField(TEXT("places"), Values) || !Values || Values->Num() > MaximumPlaces)
	{
		OutError = TEXT("seen places file has no bounded place list");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FAcSeenPlace Place;
		FString KindText;
		FString LandblockText;
		if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object || !(*Object)->TryGetStringField(TEXT("kind"), KindText) ||
			!ParseKind(KindText, Place.Kind) || !(*Object)->TryGetStringField(TEXT("landblock"), LandblockText) ||
			!ParseHex(LandblockText, Place.Landblock) || !ReadMetres(*Object, TEXT("x"), Place.Local.X) ||
			!ReadMetres(*Object, TEXT("y"), Place.Local.Y) || !IsPlaceInWorld(Place.Landblock, Place.Local))
		{
			OutError = TEXT("seen places file has an invalid place");
			OutPlaces.Reset();
			return false;
		}
		FString Name;
		FString Destination;
		(*Object)->TryGetStringField(TEXT("name"), Name);
		(*Object)->TryGetStringField(TEXT("destination"), Destination);
		Place.Name = CleanText(Name);
		Place.Destination = CleanText(Destination);
		OutPlaces.Add(MoveTemp(Place));
	}
	return true;
}

FString FAcSeenPlaceStore::ResolvePath(uint32 InPlayerIid)
{
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	if (!Scope.bWritable || Scope.Token.IsEmpty() || InPlayerIid == 0u)
	{
		return FString();
	}
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("Accounts"), Scope.Token, TEXT("SeenPlaces"),
		FString::Printf(TEXT("%08X.json"), InPlayerIid));
}

void FAcSeenPlaceStore::Reset()
{
	BackgroundSave.Take(/*bWait*/ true); // the file may be read again right after this
	Places.Reset();
	StorePath.Reset();
	PlayerIid = 0;
	bWritable = false;
	bDirty = false;
}

void FAcSeenPlaceStore::Load(uint32 InPlayerIid, FString& OutDiagnostic)
{
	const FString Path = ResolvePath(InPlayerIid);
	if (Path.IsEmpty())
	{
		// Remembered for the session only: the places still show, nothing is written.
		Reset();
		PlayerIid = InPlayerIid;
		OutDiagnostic = TEXT("seen places are not saved: no writable account scope");
		return;
	}
	LoadFromPath(InPlayerIid, Path, OutDiagnostic);
}

void FAcSeenPlaceStore::LoadFromPath(uint32 InPlayerIid, const FString& Path, FString& OutDiagnostic)
{
	Reset();
	OutDiagnostic.Reset();
	PlayerIid = InPlayerIid;
	StorePath = Path;
	if (InPlayerIid == 0u || Path.IsEmpty())
	{
		return;
	}
	if (!FPaths::FileExists(Path))
	{
		bWritable = true;
		return;
	}
	const int64 Size = IFileManager::Get().FileSize(*Path);
	FString Text;
	FString Error;
	if (Size < 0 || Size > MaximumDocumentBytes)
	{
		Error = TEXT("seen places file exceeds its bounded size");
	}
	else if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		Error = TEXT("seen places file could not be read");
	}
	else if (Decode(Text, InPlayerIid, Places, Error))
	{
		bWritable = true;
		return;
	}
	// Left as it is on disk, for the player to look at; this session adds to what it sees but writes nothing.
	Places.Reset();
	OutDiagnostic = FString::Printf(TEXT("seen places are read-only this session: %s"), *Error);
}

bool FAcSeenPlaceStore::Observe(const FAcSeenPlace& Sighting, TConstArrayView<FAcSeenPlace> SeenTogether)
{
	if (!IsLoaded() || !IsPlaceInWorld(Sighting.Landblock, Sighting.Local))
	{
		return false;
	}
	const FString Name = CleanText(Sighting.Name);
	const FString Destination = CleanText(Sighting.Destination);
	const FVector2D At = WorldMetres(Sighting.Landblock, Sighting.Local);
	int32 Match = INDEX_NONE;
	double MatchDistance = SameRadiusMetres;
	for (int32 Index = 0; Index < Places.Num(); ++Index)
	{
		const FAcSeenPlace& Place = Places[Index];
		// An unnamed sighting (the client has not named it yet) or an unnamed place matches any name.
		if (Place.Kind != Sighting.Kind || (!Name.IsEmpty() && !Place.Name.IsEmpty() && Place.Name != Name))
		{
			continue;
		}
		const double Distance = FVector2D::Distance(At, WorldMetres(Place.Landblock, Place.Local));
		if (Distance <= MatchDistance)
		{
			Match = Index;
			MatchDistance = Distance;
		}
	}
	if (Match != INDEX_NONE)
	{
		FAcSeenPlace& Place = Places[Match];
		// An unnamed sighting near a named place may be someone else beside it (two vendors in one shop): it neither moves
		// the place nor gives it a destination, and adds nothing; its own name, once the client has it, adds it.
		const bool bSurelyThisPlace = !Name.IsEmpty() || Place.Name.IsEmpty();
		bool bChanged = false;
		if (Place.Name == Name && MatchDistance > MoveMetres && IsPlaceStillSeen(Place, SeenTogether, false))
		{
			return false;  // a neighbour of its kind and name, not the one the place was recorded for
		}
		if (bSurelyThisPlace && MatchDistance > MoveMetres)
		{
			Place.Landblock = Sighting.Landblock;
			Place.Local = StoredLocal(Sighting.Local);
			bChanged = true;
		}
		if (!Name.IsEmpty() && Place.Name != Name)
		{
			Place.Name = Name;
			bChanged = true;
		}
		if (bSurelyThisPlace && !Destination.IsEmpty() && Place.Destination != Destination &&
			!IsPlaceStillSeen(Place, SeenTogether, true))
		{
			Place.Destination = Destination;
			bChanged = true;
		}
		bDirty |= bChanged;
		return bChanged;
	}
	if (Places.Num() >= MaximumPlaces)
	{
		return false;
	}
	FAcSeenPlace& Added = Places.AddDefaulted_GetRef();
	Added.Kind = Sighting.Kind;
	Added.Landblock = Sighting.Landblock;
	Added.Local = StoredLocal(Sighting.Local);
	Added.Name = Name;
	Added.Destination = Destination;
	bDirty = true;
	return true;
}

bool FAcSeenPlaceStore::ForgetAll()
{
	if (Places.IsEmpty())
	{
		return false;
	}
	Places.Reset();
	bDirty = true;
	return true;
}

static FAcBackgroundSave::FResult WriteSeenPlaces(const FString& Path, uint32 PlayerIid, const TArray<FAcSeenPlace>& Places)
{
	const FString Text = FAcSeenPlaceStore::Encode(PlayerIid, Places);
	const FTCHARToUTF8 Utf8(*Text);
	if (Utf8.Length() > FAcSeenPlaceStore::MaximumDocumentBytes)
	{
		return {false, TEXT("seen places file would exceed its bounded size")};
	}
	if (AcUtil::AcWriteFileAtomically(Path,
		TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length())) !=
		AcUtil::EAcAtomicWriteResult::Written)
	{
		return {false, TEXT("seen places file could not be written")};
	}
	return {true, FString()};
}

void FAcSeenPlaceStore::FinishBackgroundSave(bool bWait, FString& OutDiagnostic)
{
	if (TOptional<FAcBackgroundSave::FResult> Result = BackgroundSave.Take(bWait))
	{
		bDirty |= !Result->bSaved;
		OutDiagnostic = MoveTemp(Result->Diagnostic);
	}
}

bool FAcSeenPlaceStore::SaveIfDirty(FString& OutDiagnostic)
{
	FinishBackgroundSave(/*bWait*/ true, OutDiagnostic);
	OutDiagnostic.Reset(); // a write that failed is tried again here
	if (!bDirty)
	{
		return true;
	}
	if (!bWritable || StorePath.IsEmpty() || PlayerIid == 0u)
	{
		return false;
	}
	FAcBackgroundSave::FResult Result = WriteSeenPlaces(StorePath, PlayerIid, Places);
	OutDiagnostic = MoveTemp(Result.Diagnostic);
	bDirty = !Result.bSaved;
	return Result.bSaved;
}

void FAcSeenPlaceStore::SaveInBackground(FString& OutDiagnostic)
{
	OutDiagnostic.Reset();
	FinishBackgroundSave(/*bWait*/ false, OutDiagnostic);
	if (!bDirty || BackgroundSave.IsPending() || !bWritable || StorePath.IsEmpty() || PlayerIid == 0u)
	{
		return;
	}
	BackgroundSave.Start([Path = StorePath, Iid = PlayerIid, Copy = Places]() { return WriteSeenPlaces(Path, Iid, Copy); });
	bDirty = false;
}
