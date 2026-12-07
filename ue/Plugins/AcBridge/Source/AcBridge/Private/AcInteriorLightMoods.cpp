#include "AcInteriorLightMoods.h"

#include "AcBridgeLog.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcInteriorLightMoodsSchema = TEXT("mattekar.interior-light-moods.v1");

static bool ReadAcMoodHex(const FString& Text, int32 MaxDigits, uint32& OutId)
{
	FString Digits = Text;
	if (!Digits.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase)) { return false; }
	Digits.RightChopInline(2);
	if (Digits.IsEmpty() || Digits.Len() > MaxDigits) { return false; }
	for (const TCHAR Character : Digits)
	{
		if (!FChar::IsHexDigit(Character)) { return false; }
	}
	OutId = static_cast<uint32>(FCString::Strtoui64(*Digits, nullptr, 16));
	return true;
}

bool FAcInteriorLightMoods::LoadFromString(const FString& Json, FString& OutError)
{
	Entries.Reset();
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcInteriorLightMoodsSchema ||
		!Root->TryGetArrayField(TEXT("entries"), Values))
	{
		OutError = TEXT("not an interior light mood table");
		return false;
	}
	for (int32 Index = 0; Index < Values->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString CellText, LandblockText, MoodText, Source;
		if (!(*Values)[Index]->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("mood"), MoodText))
		{
			OutError = FString::Printf(TEXT("entry %d needs a mood"), Index);
			Entries.Reset();
			return false;
		}
		const bool bCell = (*Object)->TryGetStringField(TEXT("cell"), CellText);
		const bool bLandblock = (*Object)->TryGetStringField(TEXT("landblock"), LandblockText);
		FEntry Entry;
		uint32 Landblock = 0;
		bool bValid = bCell != bLandblock && (MoodText == TEXT("lived") || MoodText == TEXT("gloomy"));
		if (bValid && bCell)
		{
			// A building's cells are EnvCells (index 0x0100 and up).
			bValid = ReadAcMoodHex(CellText, 8, Entry.Cell) && (Entry.Cell & 0xFFFFu) >= 0x0100u;
			Landblock = Entry.Cell >> 16;
		}
		else if (bValid)
		{
			bValid = ReadAcMoodHex(LandblockText, 4, Landblock);
		}
		if (!bValid)
		{
			OutError = FString::Printf(TEXT("entry %d needs one cell (0xXXYYNNNN) or landblock (0xXXYY) and a lived or gloomy mood"), Index);
			Entries.Reset();
			return false;
		}
		Entry.Mood = MoodText == TEXT("gloomy") ? EAcInteriorLightMood::Gloomy : EAcInteriorLightMood::Lived;
		(*Object)->TryGetStringField(TEXT("source"), Source);
		Entry.bHand = Source != TEXT("generated");
		// One entry per target and source: two would tie in Resolve.
		for (auto It = Entries.CreateConstKeyIterator(Landblock); It; ++It)
		{
			if (It.Value().Cell == Entry.Cell && It.Value().bHand == Entry.bHand)
			{
				OutError = FString::Printf(TEXT("entry %d repeats an earlier target and source"), Index);
				Entries.Reset();
				return false;
			}
		}
		Entries.Add(Landblock, Entry);
	}
	return true;
}

EAcInteriorLightMood FAcInteriorLightMoods::Resolve(uint32 Landblock,
	TFunctionRef<bool(uint32 FullCellId)> IsCopyCell) const
{
	// A hand entry beats a generated one; then a cell entry beats a landblock entry. Two cell entries
	// naming different cells of one copy at one rank: the lowest cell wins, so the order of the file
	// (and of this map) never decides.
	const FEntry* Best = nullptr;
	auto Rank = [](const FEntry& Entry) { return (Entry.bHand ? 2 : 0) + (Entry.Cell ? 1 : 0); };
	for (auto It = Entries.CreateConstKeyIterator(Landblock & 0xFFFFu); It; ++It)
	{
		const FEntry& Entry = It.Value();
		if (Entry.Cell && !IsCopyCell(Entry.Cell)) { continue; }
		if (!Best || Rank(Entry) > Rank(*Best) || (Rank(Entry) == Rank(*Best) && Entry.Cell < Best->Cell))
		{
			Best = &Entry;
		}
	}
	return Best ? Best->Mood : EAcInteriorLightMood::Lived;
}

FString FAcInteriorLightMoods::ShippedPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Lighting"),
		TEXT("interior_light_moods_v1.json")) : FString{};
}

const FAcInteriorLightMoods& FAcInteriorLightMoods::Shipped()
{
	static const FAcInteriorLightMoods Moods = []
	{
		FAcInteriorLightMoods Loaded;
		FString Json;
		FString Error;
		const FString Path = ShippedPath();
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path) || !Loaded.LoadFromString(Json, Error))
		{
			// Every copy is then lived in: the slots light as they did before moods existed.
			UE_LOG(LogAcBridge, Error, TEXT("Interior light moods unavailable: %s"),
				Error.IsEmpty() ? TEXT("missing interior_light_moods_v1.json") : *Error);
			Loaded = FAcInteriorLightMoods();
		}
		return Loaded;
	}();
	return Moods;
}
