#include "AcMusicResidentTable.h"

#include "AcMusicInteriorTable.h"
#include "AcMusicWorldState.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool CanAcMusicInteriorHaveResident(EAcMusicInterior Interior)
{
	switch (Interior)
	{
	case EAcMusicInterior::Dungeon:
	case EAcMusicInterior::Cavern:
	case EAcMusicInterior::Delve:
	case EAcMusicInterior::Citadel:
	case EAcMusicInterior::Ancient:
	case EAcMusicInterior::Sewer:
	case EAcMusicInterior::Forge:
		return true;
	default:
		return false;
	}
}

static bool ParseAcMusicLandblock(const FString& Text, uint32& OutLandblock)
{
	if (Text.Len() != 4)
	{
		return false;
	}
	OutLandblock = 0;
	for (const TCHAR Character : Text)
	{
		if (!FChar::IsHexDigit(Character))
		{
			return false;
		}
		OutLandblock = OutLandblock * 16 + FParse::HexDigit(Character);
	}
	return true;
}

// The family that holds at least MinResidentShare of the landblock's scored slots, or None.
// Silent types (objects, critters) and humans are not scored: the extract cannot tell a dungeon's
// outlaws from its NPCs. Types without a family of their own and the extract's remainder
// (type 0) are, so a mixed dungeon has no resident.
static EAcMusicCreature FindAcMusicResident(const TArray<TSharedPtr<FJsonValue>>& Entries, bool& bOutValid)
{
	bOutValid = false;
	TMap<EAcMusicCreature, double> Families;
	double Total = 0.0;
	for (const TSharedPtr<FJsonValue>& Value : Entries)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		int32 CreatureType = 0;
		double Slots = 0.0;
		if (!Value.IsValid() || !Value->TryGetObject(Entry) || !Entry || !Entry->IsValid()
			|| !(*Entry)->TryGetNumberField(TEXT("creature_type"), CreatureType)
			|| !(*Entry)->TryGetNumberField(TEXT("slots"), Slots)
			|| CreatureType < 0 || CreatureType > 255 || !FMath::IsFinite(Slots) || Slots <= 0.0)
		{
			return EAcMusicCreature::None;
		}
		if (IsSilentCreatureType(CreatureType) || CreatureType == AcMusicHumanCreatureType)
		{
			continue;
		}
		Total += Slots;
		const EAcMusicCreature Family = CreatureType == 0 ? EAcMusicCreature::None : MusicFamilyForCreatureType(CreatureType);
		if (Family != EAcMusicCreature::None)
		{
			Families.FindOrAdd(Family) += Slots;
		}
	}
	bOutValid = true;
	EAcMusicCreature Resident = EAcMusicCreature::None;
	double Most = 0.0;
	for (const TPair<EAcMusicCreature, double>& Family : Families)
	{
		if (Family.Value > Most)
		{
			Most = Family.Value;
			Resident = Family.Key;
		}
	}
	const bool bDominant = Total >= FAcMusicResidentTable::MinResidentSlots
		&& Most >= FAcMusicResidentTable::MinResidentShare * Total;
	return bDominant && Resident != EAcMusicCreature::Other ? Resident : EAcMusicCreature::None;
}

bool FAcMusicResidentTable::LoadShipped(const FAcMusicInteriorTable& Interiors, FString& OutError)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	const FString Path = Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Music"),
		TEXT("dungeon_residents_v1.json")) : FString{};
	FString Json;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing dungeon resident table");
		return false;
	}
	return LoadFromString(Json, Interiors, OutError);
}

bool FAcMusicResidentTable::LoadFromString(const FString& Json, const FAcMusicInteriorTable& Interiors, FString& OutError)
{
	Residents.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedPtr<FJsonObject>* Landblocks = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root
		|| Root->GetStringField(TEXT("schema")) != TEXT("mattekar.music.dungeon-residents.v1")
		|| !Root->TryGetObjectField(TEXT("landblocks"), Landblocks))
	{
		OutError = TEXT("invalid dungeon resident table");
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*Landblocks)->Values)
	{
		uint32 Landblock = 0;
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		bool bValid = false;
		const EAcMusicCreature Resident = ParseAcMusicLandblock(Entry.Key, Landblock) && Entry.Value.IsValid()
			&& Entry.Value->TryGetArray(Entries) ? FindAcMusicResident(*Entries, bValid) : EAcMusicCreature::None;
		if (!bValid)
		{
			Residents.Reset();
			OutError = FString::Printf(TEXT("invalid dungeon resident entry %s"), *Entry.Key);
			return false;
		}
		EAcMusicInterior Interior = EAcMusicInterior::Dungeon;
		const bool bHive = Interiors.Find(Landblock << 16, Interior) && Interior == EAcMusicInterior::Hive;
		if (Resident != EAcMusicCreature::None && !bHive)
		{
			Residents.Add(Landblock, Resident);
		}
	}
	return true;
}

EAcMusicCreature FAcMusicResidentTable::Find(uint32 Landblock) const
{
	const EAcMusicCreature* Resident = Residents.Find(Landblock);
	return Resident ? *Resident : EAcMusicCreature::None;
}

int32 FAcMusicResidentTable::Num() const
{
	return Residents.Num();
}
