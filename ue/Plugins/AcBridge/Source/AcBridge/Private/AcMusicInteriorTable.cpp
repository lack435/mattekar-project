#include "AcMusicInteriorTable.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool ParseAcMusicInteriorName(const FString& Name, EAcMusicInterior& OutInterior)
{
	static const TCHAR* const Names[] =
	{
		TEXT("dungeon"), TEXT("hive"), TEXT("cavern"), TEXT("delve"), TEXT("citadel"), TEXT("ancient"), TEXT("sewer"),
		TEXT("forge"), TEXT("housing"), TEXT("friendly"), TEXT("tavern"), TEXT("casino"),
		TEXT("academy"), TEXT("meeting_hall"), TEXT("marketplace"), TEXT("wedding_hall"), TEXT("arena"), TEXT("library")
	};
	static_assert(UE_ARRAY_COUNT(Names) == AcMusicInteriorCount);
	for (int32 Index = 0; Index < AcMusicInteriorCount; ++Index)
	{
		if (Name == Names[Index])
		{
			OutInterior = static_cast<EAcMusicInterior>(Index);
			return true;
		}
	}
	return false;
}

// Each named list holds hexadecimal ids of the given width: landblocks (4) or cells (8).
static bool ReadAcMusicInteriorLists(const FJsonObject& Lists, int32 Digits, TMap<uint32, EAcMusicInterior>& OutIds)
{
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : Lists.Values)
	{
		EAcMusicInterior Interior = EAcMusicInterior::Dungeon;
		const TArray<TSharedPtr<FJsonValue>>* Ids = nullptr;
		if (!ParseAcMusicInteriorName(Entry.Key, Interior) || !Entry.Value.IsValid() || !Entry.Value->TryGetArray(Ids))
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& IdValue : *Ids)
		{
			FString Text;
			if (!IdValue.IsValid() || !IdValue->TryGetString(Text) || Text.Len() != Digits)
			{
				return false;
			}
			uint32 Id = 0;
			for (const TCHAR Character : Text)
			{
				if (!FChar::IsHexDigit(Character))
				{
					return false;
				}
				Id = Id * 16 + FParse::HexDigit(Character);
			}
			if (OutIds.Contains(Id))
			{
				return false;
			}
			OutIds.Add(Id, Interior);
		}
	}
	return true;
}

bool FAcMusicInteriorTable::LoadShipped(FString& OutError)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	const FString Path = Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Music"),
		TEXT("interior_classes_v1.json")) : FString{};
	FString Json;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing interior class table");
		return false;
	}
	return LoadFromString(Json, OutError);
}

// The optional "towns" object: a meeting hall's landblock (4 hex digits) -> its town's catalog
// id without the "ac:city:" prefix.
static bool ReadAcMusicInteriorTowns(const FJsonObject& Towns, TMap<uint32, FString>& OutTowns)
{
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : Towns.Values)
	{
		FString Town;
		if (Entry.Key.Len() != 4 || !Entry.Value.IsValid() || !Entry.Value->TryGetString(Town) || Town.IsEmpty())
		{
			return false;
		}
		uint32 Landblock = 0;
		for (const TCHAR Character : Entry.Key)
		{
			if (!FChar::IsHexDigit(Character))
			{
				return false;
			}
			Landblock = Landblock * 16 + FParse::HexDigit(Character);
		}
		OutTowns.Add(Landblock, Town);
	}
	return true;
}

bool FAcMusicInteriorTable::LoadFromString(const FString& Json, FString& OutError)
{
	Landblocks.Reset();
	Cells.Reset();
	Towns.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedPtr<FJsonObject>* Classes = nullptr;
	const TSharedPtr<FJsonObject>* CellLists = nullptr;
	const TSharedPtr<FJsonObject>* TownList = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root
		|| Root->GetStringField(TEXT("schema")) != TEXT("mattekar.music.interior-classes.v1")
		|| !Root->TryGetObjectField(TEXT("classes"), Classes) || !Root->TryGetObjectField(TEXT("cells"), CellLists)
		|| !ReadAcMusicInteriorLists(**Classes, 4, Landblocks) || !ReadAcMusicInteriorLists(**CellLists, 8, Cells)
		|| (Root->TryGetObjectField(TEXT("towns"), TownList) && !ReadAcMusicInteriorTowns(**TownList, Towns)))
	{
		Landblocks.Reset();
		Cells.Reset();
		Towns.Reset();
		OutError = TEXT("invalid interior class table");
		return false;
	}
	return true;
}

const FString* FAcMusicInteriorTable::FindTown(uint32 FullCellId) const
{
	return Towns.Find(FullCellId >> 16);
}

bool FAcMusicInteriorTable::Find(uint32 FullCellId, EAcMusicInterior& OutInterior) const
{
	if (const EAcMusicInterior* Cell = Cells.Find(FullCellId))
	{
		OutInterior = *Cell;
		return true;
	}
	if (const EAcMusicInterior* Landblock = Landblocks.Find(FullCellId >> 16))
	{
		OutInterior = *Landblock;
		return true;
	}
	return false;
}

bool ResolveAcMusicInterior(const FAcMusicInteriorTable& Table, bool bInEnvCell, bool bEnclosedInterior, uint32 FullCellId,
	EAcMusicInterior& OutInterior)
{
	if (!bInEnvCell)
	{
		return false;
	}
	EAcMusicInterior Listed = EAcMusicInterior::Dungeon;
	const bool bListed = Table.Find(FullCellId, Listed);
	// A building's rooms (seen from outside) are listed by cell: the taverns, casinos and libraries.
	const bool bPlace = bListed && (Listed == EAcMusicInterior::Tavern || Listed == EAcMusicInterior::Casino
		|| Listed == EAcMusicInterior::Library);
	if (!bEnclosedInterior && !bPlace)
	{
		return false;
	}
	OutInterior = bListed ? Listed : EAcMusicInterior::Dungeon;
	return true;
}
