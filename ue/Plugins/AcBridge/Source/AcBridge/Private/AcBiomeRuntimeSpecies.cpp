#include "AcBiomeRuntimeSpecies.h"

#include "AcRuntimeContentCacheDomain.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

bool AcParseBiomeRuntimeSpeciesBindings(
	const TArray<uint8>& Bytes, TMap<FString, FAcBiomeRuntimeSpeciesRow>& OutRows, FString& OutError)
{
	OutRows.Reset();
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
	if (!FJsonSerializer::Deserialize(
			TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), Root) ||
		!Root.IsValid() || !Root->TryGetStringField(TEXT("schema"), Schema) ||
		Schema != TEXT("mattekar.biome-species-bindings.v1") ||
		!Root->TryGetArrayField(TEXT("records"), Records))
	{
		OutError = TEXT("biome species bindings are not a v1 bindings document");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Records)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString SpeciesKey;
		FString SetupText;
		FAcBiomeRuntimeSpeciesRow Parsed;
		if (!Value.IsValid() || !Value->TryGetObject(Row) ||
			!(*Row)->TryGetStringField(TEXT("species_key"), SpeciesKey) ||
			!(*Row)->TryGetStringField(TEXT("setup_did"), SetupText) ||
			!(*Row)->TryGetStringField(TEXT("lod_policy"), Parsed.LodPolicy) ||
			!(*Row)->TryGetBoolField(TEXT("cast_shadow"), Parsed.bCastShadow) ||
			SpeciesKey.IsEmpty() || Parsed.LodPolicy.IsEmpty() || OutRows.Contains(SpeciesKey) ||
			SetupText.Len() != 10 || !SetupText.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
		{
			OutError = TEXT("biome species binding row is invalid or duplicated");
			return false;
		}
		for (int32 Index = 2; Index < SetupText.Len(); ++Index)
		{
			if (!FChar::IsHexDigit(SetupText[Index]))
			{
				OutError = TEXT("biome species binding Setup is not hexadecimal");
				return false;
			}
		}
		Parsed.SetupId = FParse::HexNumber(*SetupText.RightChop(2));
		OutRows.Add(SpeciesKey, MoveTemp(Parsed));
	}
	const TArray<TSharedPtr<FJsonValue>>* Omitted = nullptr;
	if (Root->HasField(TEXT("omitted_species")))
	{
		if (!Root->TryGetArrayField(TEXT("omitted_species"), Omitted))
		{
			OutError = TEXT("biome species omissions are not an array");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Omitted)
		{
			FString SpeciesKey;
			if (!Value.IsValid() || !Value->TryGetString(SpeciesKey) ||
				!SpeciesKey.StartsWith(TEXT("species/")) || SpeciesKey.Len() <= 8 ||
				OutRows.Contains(SpeciesKey))
			{
				OutError = TEXT("biome species omission is invalid, duplicated or also bound");
				return false;
			}
			FAcBiomeRuntimeSpeciesRow Parsed;
			Parsed.bOmitted = true;
			OutRows.Add(SpeciesKey, MoveTemp(Parsed));
		}
	}
	return true;
}

static bool IsCertifiedBiomeRuntimeMaster(const FString& Path)
{
	return Path == TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque") ||
		Path == TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurface.M_RuntimeContentSurface") ||
		Path == TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentTranslucent.M_RuntimeContentTranslucent");
}

bool AcIsCertifiedBiomeRuntimeMesh(const UStaticMesh& Mesh, FString& OutRejected)
{
	OutRejected.Reset();
	for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
	{
		UMaterialInterface* Material = Slot.MaterialInterface;
		const UMaterial* Base = Material ? Material->GetBaseMaterial() : nullptr;
		if (Base == nullptr || !IsCertifiedBiomeRuntimeMaster(Base->GetPathName()))
		{
			OutRejected = Base ? Base->GetPathName() : FString(TEXT("a section without a material"));
			return false;
		}
	}
	if (Mesh.GetStaticMaterials().IsEmpty())
	{
		OutRejected = TEXT("no sections");
		return false;
	}
	return true;
}

FAcBiomeRuntimeMeshPins::FAcBiomeRuntimeMeshPins(
	UAcRuntimeContentCacheDomain& InCache, TArray<uint32> InSourceIds)
	: Cache(&InCache), SourceIds(MoveTemp(InSourceIds))
{
}

FAcBiomeRuntimeMeshPins::~FAcBiomeRuntimeMeshPins()
{
	check(IsInGameThread());
	if (UAcRuntimeContentCacheDomain* Owner = Cache.Get())
	{
		for (uint32 SourceId : SourceIds)
		{
			Owner->ReleaseBoundStaticMesh(SourceId);
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeRuntimeSpeciesBindingsTest,
	"Mattekar.Biome.Provider.RuntimeSpeciesBindings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeRuntimeSpeciesBindingsTest::RunTest(const FString&)
{
	auto Parse = [](const TCHAR* Json, TMap<FString, FAcBiomeRuntimeSpeciesRow>& OutRows)
	{
		const FTCHARToUTF8 Utf8(Json);
		const TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		FString Error;
		return AcParseBiomeRuntimeSpeciesBindings(Bytes, OutRows, Error);
	};
	const FString Row = TEXT("{\"cast_shadow\": false, \"lod_policy\": \"source-static\", "
		"\"setup_did\": \"0x020005BA\", \"species_key\": \"species/desert-pebble\"}");
	auto Document = [](const FString& Rows)
	{
		return FString::Printf(TEXT("{\"records\": [%s], \"revision\": 1, "
			"\"schema\": \"mattekar.biome-species-bindings.v1\", \"source\": \"test\"}"), *Rows);
	};
	TMap<FString, FAcBiomeRuntimeSpeciesRow> Rows;
	TestTrue(TEXT("a v1 bindings document parses"), Parse(*Document(Row), Rows));
	const FAcBiomeRuntimeSpeciesRow* Pebble = Rows.Find(TEXT("species/desert-pebble"));
	TestTrue(TEXT("the row keeps its Setup, shadow and LOD policy"), Pebble != nullptr &&
		Pebble->SetupId == 0x020005BAu && !Pebble->bCastShadow &&
		Pebble->LodPolicy == TEXT("source-static"));
	TestFalse(TEXT("a duplicated species fails closed"),
		Parse(*Document(Row + TEXT(", ") + Row), Rows));
	TestFalse(TEXT("a non-hexadecimal Setup fails closed"),
		Parse(*Document(Row.Replace(TEXT("0x020005BA"), TEXT("0x0200Z5BA"))), Rows));
	TestFalse(TEXT("a missing shadow policy fails closed"),
		Parse(*Document(Row.Replace(TEXT("\"cast_shadow\": false, "), TEXT(""))), Rows));
	TestFalse(TEXT("another schema fails closed"),
		Parse(*Document(Row).Replace(TEXT("bindings.v1"), TEXT("bindings.v2")), Rows));
	TestFalse(TEXT("malformed JSON fails closed"), Parse(TEXT("{\"records\": ["), Rows));
	const FString WithOmission = Document(Row).Replace(TEXT("\"records\":"),
		TEXT("\"omitted_species\": [\"species/wet-litter\"], \"records\":"));
	TestTrue(TEXT("a predeclared omission parses"), Parse(*WithOmission, Rows));
	const FAcBiomeRuntimeSpeciesRow* Omitted = Rows.Find(TEXT("species/wet-litter"));
	TestTrue(TEXT("an omission has no Setup to build"), Omitted && Omitted->bOmitted && Omitted->SetupId == 0);
	TestFalse(TEXT("a bound species cannot also be omitted"),
		Parse(*WithOmission.Replace(TEXT("species/wet-litter"), TEXT("species/desert-pebble")), Rows));
	TestFalse(TEXT("a duplicate omission fails closed"), Parse(*WithOmission.Replace(
		TEXT("[\"species/wet-litter\"]"), TEXT("[\"species/wet-litter\",\"species/wet-litter\"]")), Rows));
	TestFalse(TEXT("omissions must be an array"), Parse(*WithOmission.Replace(
		TEXT("[\"species/wet-litter\"]"), TEXT("true")), Rows));
	return true;
}
#endif
