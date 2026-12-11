#include "AcMusicNamedRegionTable.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool ParseAcMusicNamedRegionName(const FString& Name, EAcMusicNamedRegion& OutRegion)
{
	static const TCHAR* const Names[] =
	{
		TEXT("none"), TEXT("aerlinthe"), TEXT("darkisle"), TEXT("vissidal"), TEXT("asheronsisle"), TEXT("aphuslassel"),
		TEXT("maraelassel"), TEXT("singularitycaul"), TEXT("vesayenisles"), TEXT("halaetanisles"), TEXT("obsidianplains"),
		TEXT("northerndirelands")
	};
	static_assert(UE_ARRAY_COUNT(Names) == AcMusicNamedRegionCount);
	for (int32 Index = 0; Index < AcMusicNamedRegionCount; ++Index)
	{
		if (Name == Names[Index])
		{
			OutRegion = static_cast<EAcMusicNamedRegion>(Index);
			return true;
		}
	}
	return false;
}

bool FAcMusicNamedRegionTable::LoadShipped(FString& OutError)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	const FString Path = Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Music"),
		TEXT("named_regions_v1.json")) : FString{};
	FString Json;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing named region table");
		return false;
	}
	return LoadFromString(Json, OutError);
}

// Each region lists four-digit hexadecimal landblocks; a landblock belongs to one region.
static bool ReadAcMusicNamedRegions(const FJsonObject& Regions, TMap<uint32, EAcMusicNamedRegion>& OutLandblocks)
{
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : Regions.Values)
	{
		EAcMusicNamedRegion Region = EAcMusicNamedRegion::None;
		const TArray<TSharedPtr<FJsonValue>>* Blocks = nullptr;
		if (!ParseAcMusicNamedRegionName(Entry.Key, Region) || Region == EAcMusicNamedRegion::None
			|| !Entry.Value.IsValid() || !Entry.Value->TryGetArray(Blocks))
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& BlockValue : *Blocks)
		{
			FString Text;
			if (!BlockValue.IsValid() || !BlockValue->TryGetString(Text) || Text.Len() != 4)
			{
				return false;
			}
			uint32 Landblock = 0;
			for (const TCHAR Character : Text)
			{
				if (!FChar::IsHexDigit(Character))
				{
					return false;
				}
				Landblock = Landblock * 16 + FParse::HexDigit(Character);
			}
			if (OutLandblocks.Contains(Landblock))
			{
				return false;
			}
			OutLandblocks.Add(Landblock, Region);
		}
	}
	return true;
}

bool FAcMusicNamedRegionTable::LoadFromString(const FString& Json, FString& OutError)
{
	Landblocks.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedPtr<FJsonObject>* Regions = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root
		|| Root->GetStringField(TEXT("schema")) != TEXT("mattekar.music.named-regions.v1")
		|| !Root->TryGetObjectField(TEXT("regions"), Regions) || !ReadAcMusicNamedRegions(**Regions, Landblocks))
	{
		Landblocks.Reset();
		OutError = TEXT("invalid named region table");
		return false;
	}
	return true;
}

EAcMusicNamedRegion FAcMusicNamedRegionTable::Find(uint32 Landblock) const
{
	const EAcMusicNamedRegion* Region = Landblocks.Find(Landblock);
	return Region ? *Region : EAcMusicNamedRegion::None;
}

EAcMusicNamedRegion ResolveAcMusicNamedRegion(const FAcMusicNamedRegionTable& Table, bool bOutdoors, bool bHaveLandblock,
	uint32 Landblock)
{
	return bOutdoors && bHaveLandblock ? Table.Find(Landblock) : EAcMusicNamedRegion::None;
}
