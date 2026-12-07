#include "AcSpellWakeTable.h"

#include "AcBridgeLog.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcSpellWakeSchema = TEXT("mattekar.spell-wakes.v1");

bool FAcSpellWakeTable::LoadFromString(const FString& Json, FString& OutError)
{
	Projectiles.Reset();
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	const TSharedPtr<FJsonObject>* Elements = nullptr;
	const TSharedPtr<FJsonObject>* Weenies = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcSpellWakeSchema ||
		!Root->TryGetObjectField(TEXT("elements"), Elements) || !Root->TryGetObjectField(TEXT("projectiles"), Weenies))
	{
		OutError = TEXT("not a spell wake table");
		return false;
	}
	TMap<FString, FAcSpellWake> Wakes;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Element : (*Elements)->Values)
	{
		const TSharedPtr<FJsonObject>* Fields = nullptr;
		double Strength = 0.0;
		double Reach = 0.0;
		double Spread = 0.0;
		if (!Element.Value->TryGetObject(Fields) || !(*Fields)->TryGetNumberField(TEXT("strength"), Strength) ||
			!(*Fields)->TryGetNumberField(TEXT("reach_cm"), Reach) || !(*Fields)->TryGetNumberField(TEXT("spread"), Spread) ||
			!(Strength > 0.0 && Strength <= 4.0) || !(Reach >= 10.0 && Reach <= 2000.0) || !(Spread >= 0.0 && Spread <= 1.0))
		{
			OutError = FString::Printf(TEXT("element %s needs a strength in (0, 4], a reach_cm in [10, 2000] and a "
				"spread in [0, 1]"), *Element.Key);
			return false;
		}
		Wakes.Add(Element.Key, FAcSpellWake{static_cast<float>(Strength), static_cast<float>(Reach),
			static_cast<float>(Spread)});
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Weenie : (*Weenies)->Values)
	{
		FString Element;
		const FAcSpellWake* Wake = Weenie.Value->TryGetString(Element) ? Wakes.Find(Element) : nullptr;
		const int64 WeenieClassId = Weenie.Key.IsNumeric() ? FCString::Atoi64(*Weenie.Key) : 0;
		if (!Wake || WeenieClassId <= 0 || WeenieClassId > MAX_uint32)
		{
			Projectiles.Reset();
			OutError = FString::Printf(TEXT("projectile %s needs a wcid and an element the table tunes"), *Weenie.Key);
			return false;
		}
		Projectiles.Add(static_cast<uint32>(WeenieClassId), *Wake);
	}
	return true;
}

static bool AcLoadShippedWakeTable(FAcSpellWakeTable& OutTable, FString& OutError)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	FString Json;
	if (!Plugin || !FFileHelper::LoadFileToString(Json, *FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"),
		TEXT("Effects"), TEXT("spell_wakes_v1.json"))))
	{
		OutError = TEXT("missing spell_wakes_v1.json");
		return false;
	}
	return OutTable.LoadFromString(Json, OutError);
}

static FAcSpellWakeTable& AcShippedWakeTable()
{
	static FAcSpellWakeTable Table = []
	{
		FAcSpellWakeTable Loaded;
		FString Error;
		if (!AcLoadShippedWakeTable(Loaded, Error))
		{
			UE_LOG(LogAcBridge, Error, TEXT("Spell wake table unavailable: %s"), *Error);
			Loaded = FAcSpellWakeTable();
		}
		return Loaded;
	}();
	return Table;
}

const FAcSpellWakeTable& FAcSpellWakeTable::Shipped()
{
	return AcShippedWakeTable();
}

bool FAcSpellWakeTable::ReloadShipped(FString& OutError)
{
	FAcSpellWakeTable Loaded;
	if (!AcLoadShippedWakeTable(Loaded, OutError))
	{
		return false;
	}
	AcShippedWakeTable() = MoveTemp(Loaded);
	return true;
}
