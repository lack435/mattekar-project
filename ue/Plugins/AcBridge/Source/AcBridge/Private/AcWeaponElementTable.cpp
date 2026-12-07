#include "AcWeaponElementTable.h"

#include "AcBridgeLog.h"
#include "AcWeaponElementRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcWeaponElementTableSchema = TEXT("mattekar.weapon-elements.v1");

static bool AcReadElementHex(const FString& Text, uint32& OutId)
{
	if (!Text.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase) || Text.Len() < 3 || Text.Len() > 10)
	{
		return false;
	}
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
	}
	OutId = static_cast<uint32>(FCString::Strtoui64(*Text + 2, nullptr, 16));
	return true;
}

static EAcWeaponElement AcReadElementName(const FString& Text)
{
	return FAcWeaponElementRegistry::Shipped().Find(Text);
}

/** "#RRGGBB" (sRGB) as a linear colour with alpha 1; false for anything else. */
static bool AcReadElementTint(const FString& Text, FLinearColor& OutTint)
{
	if (Text.Len() != 7 || Text[0] != TEXT('#'))
	{
		return false;
	}
	for (int32 Index = 1; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
	}
	OutTint = FLinearColor(FColor::FromHex(Text));
	return true;
}

bool FAcWeaponElementTable::LoadFromString(const FString& Json, FString& OutError)
{
	Emitters.Reset();
	ExcludedSetups.Reset();
	ClaimedSetups.Reset();
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcWeaponElementTableSchema ||
		!Root->TryGetArrayField(TEXT("emitters"), Rows))
	{
		OutError = TEXT("not a weapon element table");
		return false;
	}
	for (int32 Index = 0; Index < Rows->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString EmitterText;
		FString ElementText;
		FString RoleText;
		uint32 Emitter = 0;
		FRow Row;
		bool bValid = (*Rows)[Index]->TryGetObject(Object) && (*Object)->TryGetStringField(TEXT("emitter"), EmitterText) &&
			(*Object)->TryGetStringField(TEXT("element"), ElementText) &&
			(*Object)->TryGetStringField(TEXT("role"), RoleText) && AcReadElementHex(EmitterText, Emitter) &&
			!Emitters.Contains(Emitter);
		Row.Element = AcReadElementName(ElementText);
		Row.Role = RoleText == TEXT("glow") ? ERole::Glow : RoleText == TEXT("companion") ? ERole::Companion : ERole::Core;
		bValid = bValid && Row.Element != EAcWeaponElement::None &&
			(RoleText == TEXT("core") || RoleText == TEXT("companion") || RoleText == TEXT("glow"));
		if (bValid && Row.Role == ERole::Glow)
		{
			double Strength = 0.0;
			bValid = (*Object)->TryGetNumberField(TEXT("strength"), Strength) && Strength > 0.0 && Strength <= 1.0;
			Row.Strength = static_cast<float>(Strength);
		}
		// Optional, but refused when present and not a colour, so a typo cannot silently draw the system's own.
		FString TintText;
		if (bValid && (*Object)->HasField(TEXT("tint")))
		{
			bValid = (*Object)->TryGetStringField(TEXT("tint"), TintText) && AcReadElementTint(TintText, Row.Tint);
		}
		if (!bValid)
		{
			OutError = FString::Printf(TEXT("emitter row %d needs a new 0x emitter, an element (%s), a role (core, "
				"companion, glow), for a glow a strength in (0, 1], and any tint as \"#RRGGBB\""), Index,
				*FString::Join(FAcWeaponElementRegistry::Shipped().GetNames(), TEXT(", ")));
			Emitters.Reset();
			return false;
		}
		Emitters.Add(Emitter, Row);
	}
	// Required, even when empty: without it every non-weapon sharing an element's emitters would be claimed.
	const TArray<TSharedPtr<FJsonValue>>* Excluded = nullptr;
	if (!Root->TryGetArrayField(TEXT("excluded_setups"), Excluded))
	{
		OutError = TEXT("the table needs an excluded_setups array");
		Emitters.Reset();
		return false;
	}
	for (int32 Index = 0; Index < Excluded->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString SetupText;
		uint32 Setup = 0;
		if (!(*Excluded)[Index]->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("setup"), SetupText) ||
			!AcReadElementHex(SetupText, Setup))
		{
			OutError = FString::Printf(TEXT("excluded Setup %d needs a 0x setup"), Index);
			Emitters.Reset();
			ExcludedSetups.Reset();
			return false;
		}
		ExcludedSetups.Add(Setup);
	}
	// Optional: Setups that draw as one element whatever their emitters' rows say (#3297).
	const TArray<TSharedPtr<FJsonValue>>* Claimed = nullptr;
	if (Root->HasField(TEXT("claimed_setups")) && !Root->TryGetArrayField(TEXT("claimed_setups"), Claimed))
	{
		// Present but not an array: refused, so a typo cannot silently drop every claim.
		OutError = TEXT("claimed_setups must be an array");
		Emitters.Reset();
		ExcludedSetups.Reset();
		return false;
	}
	if (Claimed)
	{
		for (int32 Index = 0; Index < Claimed->Num(); ++Index)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString SetupText;
			FString ElementText;
			uint32 Setup = 0;
			FClaimedSetup Claim;
			bool bValid = (*Claimed)[Index]->TryGetObject(Object) &&
				(*Object)->TryGetStringField(TEXT("setup"), SetupText) &&
				(*Object)->TryGetStringField(TEXT("element"), ElementText) && AcReadElementHex(SetupText, Setup) &&
				AcReadElementName(ElementText) != EAcWeaponElement::None && !ClaimedSetups.Contains(Setup) &&
				!ExcludedSetups.Contains(Setup);
			// Optional, as an emitter row's: the colour the Setup's element draws in.
			FString TintText;
			if (bValid && (*Object)->HasField(TEXT("tint")))
			{
				bValid = (*Object)->TryGetStringField(TEXT("tint"), TintText) && AcReadElementTint(TintText, Claim.Tint);
			}
			if (!bValid)
			{
				OutError = FString::Printf(TEXT("claimed Setup %d needs a new 0x setup that is not excluded, an "
					"element and, when it names one, a #RRGGBB tint"), Index);
				Emitters.Reset();
				ExcludedSetups.Reset();
				ClaimedSetups.Reset();
				return false;
			}
			Claim.Element = AcReadElementName(ElementText);
			ClaimedSetups.Add(Setup, Claim);
		}
	}
	return true;
}

FString FAcWeaponElementTable::ShippedPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Effects"),
		TEXT("weapon_elements_v1.json")) : FString{};
}

static bool AcLoadShippedTable(FAcWeaponElementTable& OutTable, FString& OutError)
{
	FString Json;
	const FString Path = FAcWeaponElementTable::ShippedPath();
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing weapon_elements_v1.json");
		return false;
	}
	return OutTable.LoadFromString(Json, OutError);
}

static FAcWeaponElementTable& AcShippedTable()
{
	static FAcWeaponElementTable Table = []
	{
		FAcWeaponElementTable Loaded;
		FString Error;
		if (!AcLoadShippedTable(Loaded, Error))
		{
			// Every elemental weapon then keeps its retail emitters.
			UE_LOG(LogAcBridge, Error, TEXT("Weapon element table unavailable: %s"), *Error);
			Loaded = FAcWeaponElementTable();
		}
		return Loaded;
	}();
	return Table;
}

const FAcWeaponElementTable& FAcWeaponElementTable::Shipped()
{
	return AcShippedTable();
}

bool FAcWeaponElementTable::ReloadShipped(FString& OutError)
{
	// The table names its elements against the registry, so the new registry goes in first; when either is refused
	// both are kept as they were.
	FAcWeaponElementRegistry Registry;
	if (!FAcWeaponElementRegistry::LoadShipped(Registry, OutError))
	{
		return false;
	}
	FAcWeaponElementRegistry Previous = FAcWeaponElementRegistry::ReplaceShipped(MoveTemp(Registry));
	FAcWeaponElementTable Loaded;
	if (!AcLoadShippedTable(Loaded, OutError))
	{
		FAcWeaponElementRegistry::ReplaceShipped(MoveTemp(Previous));
		return false;
	}
	AcShippedTable() = MoveTemp(Loaded);
	return true;
}

FAcWeaponElementClaim FAcWeaponElementTable::Classify(uint32 EmitterInfoId, uint32 SetupId,
	TConstArrayView<uint32> SetupEmitters) const
{
	if (const FClaimedSetup* Claim = ClaimedSetups.Find(SetupId))
	{
		// Only the Setup's own emitters: a spell's or a hit's effect on the weapon stays retail.
		return SetupEmitters.Contains(EmitterInfoId) ? FAcWeaponElementClaim{Claim->Element, 1.0f, Claim->Tint}
			: FAcWeaponElementClaim{};
	}
	const FRow* Row = Emitters.Find(EmitterInfoId);
	if (!Row || ExcludedSetups.Contains(SetupId))
	{
		return {};
	}
	if (Row->Role == ERole::Core)
	{
		return {Row->Element, 1.0f, Row->Tint};
	}
	bool bBesideCore = false;
	bool bAlone = SetupEmitters.Contains(EmitterInfoId);
	float GlowStrength = 0.0f;
	for (const uint32 Other : SetupEmitters)
	{
		const FRow* OtherRow = Emitters.Find(Other);
		const bool bSameElement = OtherRow && OtherRow->Element == Row->Element;
		bBesideCore |= bSameElement && OtherRow->Role == ERole::Core;
		bAlone &= bSameElement;
		if (bSameElement && OtherRow->Role == ERole::Glow)
		{
			GlowStrength = FMath::Max(GlowStrength, OtherRow->Strength);
		}
	}
	if (bBesideCore)
	{
		return {Row->Element, 1.0f, Row->Tint};
	}
	// Everything the Setup runs is this element and a glow card carries it (itself, or beside this companion).
	if (bAlone && GlowStrength > 0.0f)
	{
		return {Row->Element, GlowStrength, Row->Tint};
	}
	return {};
}
