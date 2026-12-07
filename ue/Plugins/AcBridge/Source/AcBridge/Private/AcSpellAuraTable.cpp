#include "AcSpellAuraTable.h"

#include "AcBridgeLog.h"
#include "AcSpellTableParsing.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcSpellAuraSchema = TEXT("mattekar.spell-auras.v1");

bool FAcSpellAuraTable::LoadFromString(const FString& Json, FString& OutError)
{
	Looks.Reset();
	Scripts.Reset();
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* LookValues = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcSpellAuraSchema ||
		!Root->TryGetArrayField(TEXT("looks"), LookValues))
	{
		OutError = TEXT("not a spell aura table");
		return false;
	}
	auto Fail = [this, &OutError](const FString& Error)
	{
		Looks.Reset();
		Scripts.Reset();
		OutError = Error;
		return false;
	};
	for (int32 LookIndex = 0; LookIndex < LookValues->Num(); ++LookIndex)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TSharedPtr<FJsonObject>* ScriptValues = nullptr;
		FAcSpellAuraLook Look;
		if (!(*LookValues)[LookIndex]->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Look.Name) ||
			!AcSpellTableParsing::IsLookName(Look.Name) ||
			!(*Object)->TryGetStringField(TEXT("system"), Look.SystemPath) || !Look.SystemPath.StartsWith(TEXT("/Game/")) ||
			!(*Object)->TryGetObjectField(TEXT("scripts"), ScriptValues) || (*ScriptValues)->Values.IsEmpty())
		{
			return Fail(FString::Printf(TEXT("look %d needs a lower-case name (letters and digits), a /Game system and "
				"one or more scripts"), LookIndex));
		}
		if (FindLook(Look.Name) != INDEX_NONE)
		{
			return Fail(FString::Printf(TEXT("look %d repeats the name %s"), LookIndex, *Look.Name));
		}
		if ((*Object)->HasField(TEXT("sheen")) &&
			(!(*Object)->TryGetStringField(TEXT("sheen"), Look.SheenPath) || !Look.SheenPath.StartsWith(TEXT("/Game/"))))
		{
			return Fail(FString::Printf(TEXT("look %s: a sheen is a /Game material"), *Look.Name));
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Script : (*ScriptValues)->Values)
		{
			uint32 ScriptId = 0;
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			double Level = 0.0;
			FString TintText;
			FAcSpellAuraClaim Claim;
			if (!AcSpellTableParsing::ReadHex(Script.Key, ScriptId) || (ScriptId >> 24) != 0x33 ||
				!Script.Value->TryGetObject(Entry) || !(*Entry)->TryGetNumberField(TEXT("level"), Level) ||
				Level < 0.0 || Level > 1.0 || !(*Entry)->TryGetStringField(TEXT("tint"), TintText) ||
				!AcSpellTableParsing::ReadTint(TintText, Claim.Tint))
			{
				return Fail(FString::Printf(TEXT("look %s: script %s needs a 0x33 id, a level in [0, 1] and a \"#RRGGBB\" "
					"tint"), *Look.Name, *Script.Key));
			}
			Claim.Tint2 = Claim.Tint;
			FString Tint2Text;
			if ((*Entry)->HasField(TEXT("tint2")) && (!(*Entry)->TryGetStringField(TEXT("tint2"), Tint2Text) ||
				!AcSpellTableParsing::ReadTint(Tint2Text, Claim.Tint2)))
			{
				return Fail(FString::Printf(TEXT("look %s: script %s: a tint2 is a \"#RRGGBB\" colour"), *Look.Name,
					*Script.Key));
			}
			if (Scripts.Contains(ScriptId))
			{
				return Fail(FString::Printf(TEXT("look %s: script %s is already claimed"), *Look.Name, *Script.Key));
			}
			FString AccentText;
			double DriftDegrees = 0.0;
			if (((*Entry)->HasField(TEXT("accent")) && (!(*Entry)->TryGetStringField(TEXT("accent"), AccentText) ||
					!AcSpellTableParsing::ReadTint(AccentText, Claim.Accent))) ||
				((*Entry)->HasField(TEXT("drift")) && (!(*Entry)->TryGetNumberField(TEXT("drift"), DriftDegrees) ||
					FMath::Abs(DriftDegrees) > 90.0)))
			{
				return Fail(FString::Printf(TEXT("look %s: script %s: an accent is a \"#RRGGBB\" colour and a drift "
					"is degrees of hue within 90"), *Look.Name, *Script.Key));
			}
			Claim.HueDrift = static_cast<float>(FMath::DegreesToRadians(DriftDegrees));
			FString Blend;
			if ((*Entry)->HasField(TEXT("blend")) && (!(*Entry)->TryGetStringField(TEXT("blend"), Blend) ||
				(Blend != TEXT("add") && Blend != TEXT("over"))))
			{
				return Fail(FString::Printf(TEXT("look %s: script %s: a blend is \"add\" or \"over\""), *Look.Name,
					*Script.Key));
			}
			Claim.bLaidOver = Blend == TEXT("over");
			Claim.Look = Looks.Num();
			Claim.Level = static_cast<float>(Level);
			Scripts.Add(ScriptId, Claim);
		}
		Looks.Add(MoveTemp(Look));
	}
	return true;
}

FAcSpellAuraClaim FAcSpellAuraTable::Classify(uint32 ScriptId) const
{
	const FAcSpellAuraClaim* Claim = ScriptId ? Scripts.Find(ScriptId) : nullptr;
	return Claim ? *Claim : FAcSpellAuraClaim{};
}

const FAcSpellAuraLook* FAcSpellAuraTable::GetLook(int32 Look) const
{
	return Looks.IsValidIndex(Look) ? &Looks[Look] : nullptr;
}

int32 FAcSpellAuraTable::FindLook(const FString& Name) const
{
	return Looks.IndexOfByPredicate([&Name](const FAcSpellAuraLook& Look) { return Look.Name == Name; });
}

TArray<TPair<uint32, FAcSpellAuraClaim>> FAcSpellAuraTable::GetScripts(int32 Look) const
{
	TArray<TPair<uint32, FAcSpellAuraClaim>> Found;
	for (const TPair<uint32, FAcSpellAuraClaim>& Script : Scripts)
	{
		if (Script.Value.Look == Look)
		{
			Found.Add(Script);
		}
	}
	Found.Sort([](const TPair<uint32, FAcSpellAuraClaim>& A, const TPair<uint32, FAcSpellAuraClaim>& B)
	{
		return A.Key < B.Key;
	});
	return Found;
}

FString FAcSpellAuraTable::ShippedPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Effects"),
		TEXT("spell_auras_v1.json")) : FString{};
}

static bool AcLoadShippedAuraTable(FAcSpellAuraTable& OutTable, FString& OutError)
{
	FString Json;
	const FString Path = FAcSpellAuraTable::ShippedPath();
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing spell_auras_v1.json");
		return false;
	}
	return OutTable.LoadFromString(Json, OutError);
}

static FAcSpellAuraTable& AcShippedAuraTable()
{
	static FAcSpellAuraTable Table = []
	{
		FAcSpellAuraTable Loaded;
		FString Error;
		if (!AcLoadShippedAuraTable(Loaded, Error))
		{
			// Every aura then keeps its retail emitters.
			UE_LOG(LogAcBridge, Error, TEXT("Spell aura table unavailable: %s"), *Error);
			Loaded = FAcSpellAuraTable();
		}
		return Loaded;
	}();
	return Table;
}

const FAcSpellAuraTable& FAcSpellAuraTable::Shipped()
{
	return AcShippedAuraTable();
}

bool FAcSpellAuraTable::ReloadShipped(FString& OutError)
{
	FAcSpellAuraTable Loaded;
	if (!AcLoadShippedAuraTable(Loaded, OutError))
	{
		return false;
	}
	AcShippedAuraTable() = MoveTemp(Loaded);
	return true;
}
