#include "AcWeaponElementRegistry.h"

#include "AcBridgeLog.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcWeaponElementRegistrySchema = TEXT("mattekar.weapon-element-systems.v1");

/** Lower-case letters and digits, starting with a letter: what a table row, a stem and a tool argument can carry. */
static bool AcIsElementName(const FString& Name)
{
	if (Name.IsEmpty() || !FChar::IsLower(Name[0]))
	{
		return false;
	}
	for (const TCHAR Character : Name)
	{
		if (!FChar::IsLower(Character) && !FChar::IsDigit(Character))
		{
			return false;
		}
	}
	return true;
}

static bool AcReadBladeExtent(const FString& Text, AcWeaponElement::EBladeExtent& OutExtent)
{
	using AcWeaponElement::EBladeExtent;
	static const TPair<const TCHAR*, EBladeExtent> Extents[] = {{TEXT("hooks"), EBladeExtent::Hooks},
		{TEXT("whole_weapon"), EBladeExtent::WholeWeapon}, {TEXT("whole_weapon_and_hooks"), EBladeExtent::WholeWeaponAndHooks},
		{TEXT("end_to_end"), EBladeExtent::EndToEnd}, {TEXT("orb"), EBladeExtent::Orb},
		{TEXT("head"), EBladeExtent::Head}, {TEXT("tip"), EBladeExtent::Tip}};
	for (const TPair<const TCHAR*, EBladeExtent>& Extent : Extents)
	{
		if (Text == Extent.Key)
		{
			OutExtent = Extent.Value;
			return true;
		}
	}
	return false;
}

/** Whether Object has Key holding something other than Type. The typed getters convert ("yes" reads as true, 3 as
 *  "3"), so a mistyped field would otherwise pass. */
static bool AcHasMistypedField(const FJsonObject& Object, const TCHAR* Key, EJson Type)
{
	const TSharedPtr<FJsonValue> Field = Object.TryGetField(Key);
	return Field.IsValid() && Field->Type != Type;
}

/** One element entry; false when it is not one. Optional fields are refused when present and malformed, so a typo
 *  cannot silently place an element differently. */
static bool AcReadElementEntry(const FJsonValue& Value, FAcWeaponElementEntry& OutEntry)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value.TryGetObject(Object))
	{
		return false;
	}
	static const TPair<const TCHAR*, EJson> FieldTypes[] = {{TEXT("name"), EJson::String},
		{TEXT("system"), EJson::String}, {TEXT("overlay"), EJson::String}, {TEXT("world_system"), EJson::String},
		{TEXT("extent"), EJson::String},
		{TEXT("crystal"), EJson::Boolean}, {TEXT("replaces_lights"), EJson::Boolean}, {TEXT("translucency"), EJson::Number}};
	for (const TPair<const TCHAR*, EJson>& Field : FieldTypes)
	{
		if (AcHasMistypedField(**Object, Field.Key, Field.Value))
		{
			return false;
		}
	}
	if (!(*Object)->TryGetStringField(TEXT("name"), OutEntry.Name) ||
		!AcIsElementName(OutEntry.Name) || OutEntry.Name == TEXT("none") ||
		!(*Object)->TryGetStringField(TEXT("system"), OutEntry.SystemPath) || !OutEntry.SystemPath.StartsWith(TEXT("/")))
	{
		return false;
	}
	if ((*Object)->HasField(TEXT("overlay")) &&
		(!(*Object)->TryGetStringField(TEXT("overlay"), OutEntry.OverlayPath) || !OutEntry.OverlayPath.StartsWith(TEXT("/"))))
	{
		return false;
	}
	if ((*Object)->HasField(TEXT("world_system")) &&
		(!(*Object)->TryGetStringField(TEXT("world_system"), OutEntry.WorldSystemPath) ||
			!OutEntry.WorldSystemPath.StartsWith(TEXT("/"))))
	{
		return false;
	}
	FString ExtentText;
	if ((*Object)->HasField(TEXT("extent")) &&
		(!(*Object)->TryGetStringField(TEXT("extent"), ExtentText) || !AcReadBladeExtent(ExtentText, OutEntry.Extent)))
	{
		return false;
	}
	if ((*Object)->HasField(TEXT("crystal")) && !(*Object)->TryGetBoolField(TEXT("crystal"), OutEntry.bDrawnOnCrystal))
	{
		return false;
	}
	if ((*Object)->HasField(TEXT("replaces_lights")) &&
		!(*Object)->TryGetBoolField(TEXT("replaces_lights"), OutEntry.bReplacesWeaponLights))
	{
		return false;
	}
	double Translucency = 0.0;
	if ((*Object)->HasField(TEXT("translucency")) &&
		(!(*Object)->TryGetNumberField(TEXT("translucency"), Translucency) || Translucency < 0.0 || Translucency >= 1.0))
	{
		return false;
	}
	OutEntry.WeaponTranslucency = static_cast<float>(Translucency);
	return true;
}

bool FAcWeaponElementRegistry::LoadFromString(const FString& Json, FString& OutError)
{
	Entries.Reset();
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* Elements = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcWeaponElementRegistrySchema ||
		!Root->TryGetArrayField(TEXT("elements"), Elements))
	{
		OutError = TEXT("not a weapon element registry");
		return false;
	}
	// EAcWeaponElement is a byte, None the first.
	constexpr int32 MaxElements = 254;
	if (Elements->Num() > MaxElements)
	{
		OutError = FString::Printf(TEXT("the registry holds at most %d elements"), MaxElements);
		return false;
	}
	for (int32 Index = 0; Index < Elements->Num(); ++Index)
	{
		FAcWeaponElementEntry Entry;
		if (!AcReadElementEntry(*(*Elements)[Index], Entry) || Find(Entry.Name) != EAcWeaponElement::None)
		{
			OutError = FString::Printf(TEXT("element %d needs a new lower-case name (letters and digits, not none), a "
				"/Game system path, and when present a /Game overlay path, an extent (hooks, whole_weapon, "
				"whole_weapon_and_hooks, end_to_end, orb, head, tip), true or false crystal and replaces_lights, and a translucency in "
				"[0, 1)"), Index);
			Entries.Reset();
			return false;
		}
		Entries.Add(MoveTemp(Entry));
	}
	return true;
}

EAcWeaponElement FAcWeaponElementRegistry::Find(const FString& Name) const
{
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		if (Entries[Index].Name.Equals(Name, ESearchCase::IgnoreCase))
		{
			return static_cast<EAcWeaponElement>(Index + 1);
		}
	}
	return EAcWeaponElement::None;
}

const FAcWeaponElementEntry* FAcWeaponElementRegistry::Get(EAcWeaponElement Element) const
{
	const int32 Index = static_cast<int32>(Element) - 1;
	return Entries.IsValidIndex(Index) ? &Entries[Index] : nullptr;
}

TArray<FString> FAcWeaponElementRegistry::GetNames() const
{
	TArray<FString> Names;
	for (const FAcWeaponElementEntry& Entry : Entries)
	{
		Names.Add(Entry.Name);
	}
	return Names;
}

FString FAcWeaponElementRegistry::ShippedPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Effects"),
		TEXT("weapon_element_systems_v1.json")) : FString{};
}

bool FAcWeaponElementRegistry::LoadShipped(FAcWeaponElementRegistry& OutRegistry, FString& OutError)
{
	FString Json;
	const FString Path = ShippedPath();
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing weapon_element_systems_v1.json");
		return false;
	}
	return OutRegistry.LoadFromString(Json, OutError);
}

static FAcWeaponElementRegistry& AcShippedRegistry()
{
	static FAcWeaponElementRegistry Registry = []
	{
		FAcWeaponElementRegistry Loaded;
		FString Error;
		if (!FAcWeaponElementRegistry::LoadShipped(Loaded, Error))
		{
			// The table then names no element, so every weapon keeps its retail emitters.
			UE_LOG(LogAcBridge, Error, TEXT("Weapon element registry unavailable: %s"), *Error);
			Loaded = FAcWeaponElementRegistry();
		}
		return Loaded;
	}();
	return Registry;
}

const FAcWeaponElementRegistry& FAcWeaponElementRegistry::Shipped()
{
	return AcShippedRegistry();
}

FAcWeaponElementRegistry FAcWeaponElementRegistry::ReplaceShipped(FAcWeaponElementRegistry&& Registry)
{
	FAcWeaponElementRegistry Previous = MoveTemp(AcShippedRegistry());
	AcShippedRegistry() = MoveTemp(Registry);
	return Previous;
}

const TCHAR* AcWeaponElement::GetName(EAcWeaponElement Element)
{
	const FAcWeaponElementEntry* Entry = FAcWeaponElementRegistry::Shipped().Get(Element);
	return Entry ? *Entry->Name : TEXT("none");
}
