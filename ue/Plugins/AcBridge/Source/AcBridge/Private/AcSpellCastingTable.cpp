#include "AcSpellCastingTable.h"

#include "AcBridgeLog.h"
#include "AcSpellTableParsing.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcSpellCastingSchema = TEXT("mattekar.spell-casting.v1");
// MagicPowerUp01..10: a stage's place among them is its Stage, 0..1.
static constexpr int32 AcSpellCastingStages = 10;

bool FAcSpellCastingTable::LoadFromString(const FString& Json, FString& OutError)
{
	*this = FAcSpellCastingTable();
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	const TSharedPtr<FJsonObject>* Tints = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Hands = nullptr;
	const TSharedPtr<FJsonObject>* StageValues = nullptr;
	const TSharedPtr<FJsonObject>* AnimationValues = nullptr;
	FString White;
	FString Purple;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcSpellCastingSchema)
	{
		OutError = TEXT("not a spell casting table");
		return false;
	}
	auto Fail = [this, &OutError](const FString& Error)
	{
		*this = FAcSpellCastingTable();
		OutError = Error;
		return false;
	};
	if (!Root->TryGetStringField(TEXT("system"), SystemPath) || !SystemPath.StartsWith(TEXT("/Game/")) ||
		!Root->TryGetObjectField(TEXT("edge_tints"), Tints) || !(*Tints)->TryGetStringField(TEXT("white"), White) ||
		!(*Tints)->TryGetStringField(TEXT("purple"), Purple) || !AcSpellTableParsing::ReadTint(White, WhiteTint) ||
		!AcSpellTableParsing::ReadTint(Purple, PurpleTint) || !Root->TryGetArrayField(TEXT("hands"), Hands) ||
		!Root->TryGetObjectField(TEXT("stages"), StageValues) || (*StageValues)->Values.IsEmpty() ||
		!Root->TryGetObjectField(TEXT("animations"), AnimationValues))
	{
		return Fail(TEXT("needs a /Game system, \"#RRGGBB\" white and purple edge tints, animations, hands and stages"));
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Animation : (*AnimationValues)->Values)
	{
		uint32 AnimId = 0;
		double Frames = 0.0;
		if (!AcSpellTableParsing::ReadHex(Animation.Key, AnimId) || (AnimId >> 24) != 0x03 ||
			!Animation.Value->TryGetNumber(Frames) || Frames < 1.0)
		{
			return Fail(FString::Printf(TEXT("animation %s needs a 0x03 id and its last frame (1 or more)"),
				*Animation.Key));
		}
		Animations.Add(AnimId, static_cast<float>(Frames));
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Stage : (*StageValues)->Values)
	{
		uint32 InfoId = 0;
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		int32 Number = 0;
		FString Set;
		if (!AcSpellTableParsing::ReadHex(Stage.Key, InfoId) || (InfoId >> 24) != 0x32 ||
			!Stage.Value->TryGetObject(Entry) || !(*Entry)->TryGetNumberField(TEXT("stage"), Number) ||
			Number < 1 || Number > AcSpellCastingStages || !(*Entry)->TryGetStringField(TEXT("set"), Set) ||
			(Set != TEXT("white") && Set != TEXT("purple")))
		{
			return Fail(FString::Printf(TEXT("stage emitter %s needs a 0x32 id, a stage 1-%d and a set, white or purple"),
				*Stage.Key, AcSpellCastingStages));
		}
		FAcSpellCastingClaim Claim;
		Claim.Kind = FAcSpellCastingClaim::EKind::Stage;
		Claim.Stage = static_cast<float>(Number - 1) / static_cast<float>(AcSpellCastingStages - 1);
		Claim.bPurple = Set == TEXT("purple");
		Emitters.Add(InfoId, Claim);
	}
	for (const TSharedPtr<FJsonValue>& Hand : *Hands)
	{
		uint32 InfoId = 0;
		FString Text;
		if (!Hand->TryGetString(Text) || !AcSpellTableParsing::ReadHex(Text, InfoId) || (InfoId >> 24) != 0x32 ||
			Emitters.Contains(InfoId))
		{
			return Fail(FString::Printf(TEXT("hand emitter %s needs a 0x32 id no stage claims"), *Text));
		}
		FAcSpellCastingClaim Claim;
		Claim.Kind = FAcSpellCastingClaim::EKind::Hand;
		Emitters.Add(InfoId, Claim);
	}
	return true;
}

FAcSpellCastingClaim FAcSpellCastingTable::Classify(uint32 InfoId) const
{
	const FAcSpellCastingClaim* Claim = InfoId ? Emitters.Find(InfoId) : nullptr;
	return Claim ? *Claim : FAcSpellCastingClaim{};
}

FString FAcSpellCastingTable::ShippedPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Effects"),
		TEXT("spell_casting_v1.json")) : FString{};
}

static bool AcLoadShippedCastingTable(FAcSpellCastingTable& OutTable, FString& OutError)
{
	FString Json;
	const FString Path = FAcSpellCastingTable::ShippedPath();
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing spell_casting_v1.json");
		return false;
	}
	return OutTable.LoadFromString(Json, OutError);
}

static FAcSpellCastingTable& AcShippedCastingTable()
{
	static FAcSpellCastingTable Table = []
	{
		FAcSpellCastingTable Loaded;
		FString Error;
		if (!AcLoadShippedCastingTable(Loaded, Error))
		{
			// Every windup then keeps its retail emitters.
			UE_LOG(LogAcBridge, Error, TEXT("Spell casting table unavailable: %s"), *Error);
			Loaded = FAcSpellCastingTable();
		}
		return Loaded;
	}();
	return Table;
}

const FAcSpellCastingTable& FAcSpellCastingTable::Shipped()
{
	return AcShippedCastingTable();
}

bool FAcSpellCastingTable::ReloadShipped(FString& OutError)
{
	FAcSpellCastingTable Loaded;
	if (!AcLoadShippedCastingTable(Loaded, OutError))
	{
		return false;
	}
	AcShippedCastingTable() = MoveTemp(Loaded);
	return true;
}
