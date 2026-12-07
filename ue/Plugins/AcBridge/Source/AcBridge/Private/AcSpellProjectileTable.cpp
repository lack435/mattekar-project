#include "AcSpellProjectileTable.h"

#include "AcBridgeLog.h"
#include "AcSpellTableParsing.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcSpellProjectileSchema = TEXT("mattekar.spell-projectiles.v1");

static uint64 AcSpellRowKey(uint32 SetupId, uint32 EmitterInfoId)
{
	return (static_cast<uint64>(SetupId) << 32) | EmitterInfoId;
}

bool FAcSpellProjectileTable::LoadFromString(const FString& Json, FString& OutError)
{
	Looks.Reset();
	Rows.Reset();
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* LookValues = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcSpellProjectileSchema ||
		!Root->TryGetArrayField(TEXT("looks"), LookValues))
	{
		OutError = TEXT("not a spell projectile table");
		return false;
	}
	auto Fail = [this, &OutError](const FString& Error)
	{
		Looks.Reset();
		Rows.Reset();
		OutError = Error;
		return false;
	};
	for (int32 LookIndex = 0; LookIndex < LookValues->Num(); ++LookIndex)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FAcSpellProjectileLook Look;
		const TArray<TSharedPtr<FJsonValue>>* SetupValues = nullptr;
		if (!(*LookValues)[LookIndex]->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Look.Name) ||
			!AcSpellTableParsing::IsLookName(Look.Name) || !(*Object)->TryGetStringField(TEXT("system"), Look.SystemPath) ||
			!Look.SystemPath.StartsWith(TEXT("/Game/")) ||
			((*Object)->HasField(TEXT("impact_system")) &&
				(!(*Object)->TryGetStringField(TEXT("impact_system"), Look.ImpactSystemPath) ||
					!Look.ImpactSystemPath.StartsWith(TEXT("/Game/")))) ||
			!(*Object)->TryGetArrayField(TEXT("setups"), SetupValues) || SetupValues->IsEmpty())
		{
			return Fail(FString::Printf(TEXT("look %d needs a lower-case name (letters and digits), a /Game system, "
				"any impact_system as a /Game path, and one or more setups"), LookIndex));
		}
		FString Colour;
		if ((*Object)->TryGetStringField(TEXT("colour"), Colour))
		{
			if (!AcSpellTableParsing::ReadTint(Colour, Look.Colour))
			{
				return Fail(FString::Printf(TEXT("look %s: colour must be \"#RRGGBB\""), *Look.Name));
			}
			Look.bHasColour = true;
		}
		for (const FAcSpellProjectileLook& Earlier : Looks)
		{
			if (Earlier.Name == Look.Name)
			{
				return Fail(FString::Printf(TEXT("look %d repeats the name %s"), LookIndex, *Look.Name));
			}
		}
		TArray<uint32> Setups;
		for (const TSharedPtr<FJsonValue>& SetupValue : *SetupValues)
		{
			FString Text;
			uint32 SetupId = 0;
			if (!SetupValue->TryGetString(Text) || !AcSpellTableParsing::ReadHex(Text, SetupId))
			{
				return Fail(FString::Printf(TEXT("look %s: a setup is not a 0x id"), *Look.Name));
			}
			Setups.AddUnique(SetupId);
		}
		const TPair<const TCHAR*, EAcSpellProjectilePhase> Phases[] = {
			{TEXT("flight"), EAcSpellProjectilePhase::Flight}, {TEXT("impact"), EAcSpellProjectilePhase::Impact}};
		for (const TPair<const TCHAR*, EAcSpellProjectilePhase>& Phase : Phases)
		{
			const TSharedPtr<FJsonObject>* Emitters = nullptr;
			if (!(*Object)->HasField(Phase.Key))
			{
				continue;
			}
			if (!(*Object)->TryGetObjectField(Phase.Key, Emitters))
			{
				return Fail(FString::Printf(TEXT("look %s: %s must map 0x emitters to levels"), *Look.Name, Phase.Key));
			}
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Emitter : (*Emitters)->Values)
			{
				uint32 EmitterInfoId = 0;
				double Level = 0.0;
				if (!AcSpellTableParsing::ReadHex(Emitter.Key, EmitterInfoId) || Emitter.Value->Type != EJson::Number ||
					!Emitter.Value->TryGetNumber(Level) || Level < 0.0 || Level > 1.0)
				{
					return Fail(FString::Printf(TEXT("look %s: %s %s needs a level in [0, 1]"), *Look.Name, Phase.Key,
						*Emitter.Key));
				}
				for (const uint32 SetupId : Setups)
				{
					const uint64 Key = AcSpellRowKey(SetupId, EmitterInfoId);
					if (Rows.Contains(Key))
					{
						return Fail(FString::Printf(TEXT("look %s: setup 0x%08X and emitter %s are already claimed"),
							*Look.Name, SetupId, *Emitter.Key));
					}
					Rows.Add(Key, FRow{Looks.Num(), Phase.Value, static_cast<float>(Level)});
				}
			}
		}
		Looks.Add(MoveTemp(Look));
	}
	return true;
}

FAcSpellProjectileClaim FAcSpellProjectileTable::Classify(uint32 SetupId, uint32 EmitterInfoId) const
{
	const FRow* Row = Rows.Find(AcSpellRowKey(SetupId, EmitterInfoId));
	return Row ? FAcSpellProjectileClaim{Row->Look, Row->Phase, Row->Level} : FAcSpellProjectileClaim{};
}

const FAcSpellProjectileLook* FAcSpellProjectileTable::GetLook(int32 Look) const
{
	return Looks.IsValidIndex(Look) ? &Looks[Look] : nullptr;
}

int32 FAcSpellProjectileTable::FindLook(const FString& Name) const
{
	return Looks.IndexOfByPredicate([&Name](const FAcSpellProjectileLook& Look) { return Look.Name == Name; });
}

FString FAcSpellProjectileTable::ShippedPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Effects"),
		TEXT("spell_projectiles_v1.json")) : FString{};
}

static bool AcLoadShippedSpellTable(FAcSpellProjectileTable& OutTable, FString& OutError)
{
	FString Json;
	const FString Path = FAcSpellProjectileTable::ShippedPath();
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing spell_projectiles_v1.json");
		return false;
	}
	return OutTable.LoadFromString(Json, OutError);
}

static FAcSpellProjectileTable& AcShippedSpellTable()
{
	static FAcSpellProjectileTable Table = []
	{
		FAcSpellProjectileTable Loaded;
		FString Error;
		if (!AcLoadShippedSpellTable(Loaded, Error))
		{
			// Every projectile then keeps its retail emitters.
			UE_LOG(LogAcBridge, Error, TEXT("Spell projectile table unavailable: %s"), *Error);
			Loaded = FAcSpellProjectileTable();
		}
		return Loaded;
	}();
	return Table;
}

const FAcSpellProjectileTable& FAcSpellProjectileTable::Shipped()
{
	return AcShippedSpellTable();
}

bool FAcSpellProjectileTable::ReloadShipped(FString& OutError)
{
	FAcSpellProjectileTable Loaded;
	if (!AcLoadShippedSpellTable(Loaded, OutError))
	{
		return false;
	}
	AcShippedSpellTable() = MoveTemp(Loaded);
	return true;
}
