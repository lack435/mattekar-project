#include "AcWorldSet.h"

#include "AcBiomeArtifactBinary.h"
#include "AcBiomeCompactCoverageArtifact.h"
#include "AcBiomeFamilyDressingArtifact.h"
#include "AcBiomeGroundFields.h"
#include "AcBridgeLog.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcNativeDatDirectory.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Math/UnrealMathUtility.h"
#include "MattekarContentBootstrap.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#endif

namespace
{

struct FAcWorldSetSelection
{
	FString Source;
	FString TierRoot;
	bool bRetail = false;
};

}

static constexpr int32 WorldSetRuntimeAbi = 1;
static constexpr int64 WorldSetManifestMaximumBytes = 64 * 1024 * 1024;

static uint32 ReadInstalledDatIteration(const FString& Path)
{
	std::vector<uint8_t> Bytes;
	std::vector<AcCore::FDddIterationSpan> Iterations;
	if (!AcCore::FDatContainer::ReadInstalledRecord(std::filesystem::path(*Path), AcCore::DatIterationRecordId, Bytes) ||
		!AcCore::DecodeDddIterationSet(Bytes.data(), Bytes.size(), Iterations))
	{
		return 0;
	}
	uint32 Highest = 0;
	for (const AcCore::FDddIterationSpan& Iteration : Iterations)
	{
		if (Iteration.FirstIteration > TNumericLimits<uint32>::Max() - (Iteration.Count - 1))
		{
			return 0;
		}
		Highest = FMath::Max(Highest, Iteration.FirstIteration + (Iteration.Count - 1));
	}
	return Highest;
}

static FString ReadWorldSourceIdentity(const FString& SessionDatDirectory = {})
{
	if (AcCore::IsDatOverlayActive())
	{
		using AcCore::EDatOverlayFile;
		const uint32 Portal = AcCore::GetEffectiveDatIteration(EDatOverlayFile::Portal);
		const uint32 Cell = AcCore::GetEffectiveDatIteration(EDatOverlayFile::Cell);
		const uint32 Language = AcCore::GetEffectiveDatIteration(EDatOverlayFile::Language);
		return Portal && Cell ? FString::Printf(TEXT("%u-%u-%u"), Portal, Cell, Language) : FString();
	}
	FString Directory = SessionDatDirectory;
	if (Directory.IsEmpty())
	{
		Directory = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_RETAIL_DAT_DIRECTORY"));
		if (Directory.IsEmpty())
		{
			Directory = AcResolveNativeDatDirectory();
		}
	}
	const uint32 Portal = ReadInstalledDatIteration(Directory / TEXT("client_portal.dat"));
	const uint32 Cell = ReadInstalledDatIteration(Directory / TEXT("client_cell_1.dat"));
	const FString LanguagePath = Directory / TEXT("client_local_English.dat");
	const bool bHasLanguage = IFileManager::Get().FileExists(*LanguagePath);
	const uint32 Language = bHasLanguage ? ReadInstalledDatIteration(LanguagePath) : 0;
	if (!Portal || !Cell || (bHasLanguage && !Language))
	{
		return FString();
	}
	return FString::Printf(TEXT("%u-%u-%u"), Portal, Cell, Language);
}

static bool IsWorldSetHash(const FString& Value)
{
	if (Value.Len() != 64)
	{
		return false;
	}
	for (const TCHAR Character : Value)
	{
		if ((Character < TEXT('0') || Character > TEXT('9')) &&
			(Character < TEXT('a') || Character > TEXT('f')))
		{
			return false;
		}
	}
	return true;
}

static FString ReadSelectedTierRoot(const FString& WorldSets, const FString& ObservedSource)
{
	if (ObservedSource.IsEmpty())
	{
		return FString();
	}
	const FString ActivePath = WorldSets / FString::Printf(TEXT("active-%s.json"), *ObservedSource);
	FString Text;
	TSharedPtr<FJsonObject> Pointer;
	FString SetId;
	FString ManifestDigest;
	const int64 PointerBytes = IFileManager::Get().FileSize(*ActivePath);
	if (PointerBytes <= 0 || PointerBytes > 1024 ||
		!FFileHelper::LoadFileToString(Text, *ActivePath) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Pointer) || !Pointer ||
		!Pointer->TryGetStringField(TEXT("set_id"), SetId) || !IsWorldSetHash(SetId) ||
		!Pointer->TryGetStringField(TEXT("manifest_sha256"), ManifestDigest) || !IsWorldSetHash(ManifestDigest))
	{
		return FString();
	}

	const FString Directory = WorldSets / SetId;
	const FString ManifestPath = Directory / TEXT("world-set.json");
	TArray<uint8> Bytes;
	const int64 ManifestBytes = IFileManager::Get().FileSize(*ManifestPath);
	if (ManifestBytes <= 0 || ManifestBytes > WorldSetManifestMaximumBytes ||
		!FFileHelper::LoadFileToArray(Bytes, *ManifestPath))
	{
		return FString();
	}
	const FAcBiomeDigest Hash = AcBiomeDressingArtifactPrivate::HashBytes(Bytes.GetData(), Bytes.Num());
	if (BytesToHex(Hash.Bytes.GetData(), 32).ToLower() != ManifestDigest)
	{
		return FString();
	}
	FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	TSharedPtr<FJsonObject> Manifest;
	FString Schema;
	FString ManifestId;
	FString Source;
	int32 Minimum = 0;
	int32 Maximum = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Manifest) || !Manifest ||
		!Manifest->TryGetStringField(TEXT("schema"), Schema) || Schema != TEXT("mattekar.world-set.v1") ||
		!Manifest->TryGetStringField(TEXT("set_id"), ManifestId) || ManifestId != SetId ||
		!Manifest->TryGetStringField(TEXT("source_identity"), Source) || Source != ObservedSource ||
		!Manifest->TryGetNumberField(TEXT("runtime_min"), Minimum) || Minimum < 1 || Minimum > WorldSetRuntimeAbi ||
		!Manifest->TryGetNumberField(TEXT("runtime_max"), Maximum) || Maximum < WorldSetRuntimeAbi)
	{
		return FString();
	}
	for (const TCHAR* Tier : {TEXT("BiomeCoverage"), TEXT("BiomeFamilyDressing"),
		TEXT("BiomeGroundFields"), TEXT("BiomeTownWear")})
	{
		if (!IFileManager::Get().DirectoryExists(*(Directory / Tier)))
		{
			return FString();
		}
	}
	return Directory;
}

static FAcWorldSetSelection SelectWorldSet(FString Source)
{
	const bool bRetail = Source == TEXT("2072-982-994");
	const FString Rendition = FMattekarContentBootstrap::GetInstalledContentRoot() /
		TEXT("Mattekar") / TEXT("Rendition");
	FString TierRoot = ReadSelectedTierRoot(Rendition / TEXT("WorldSets"), Source);
	if (TierRoot.IsEmpty())
	{
		// Retail authoring and previously staged retail builds still have sibling tier folders.
		if (bRetail)
		{
			TierRoot = Rendition;
		}
		UE_LOG(LogAcWorldStream, Display, TEXT("[world set] no matching component for DAT iterations %s"),
			Source.IsEmpty() ? TEXT("unknown") : *Source);
	}
	else
	{
		UE_LOG(LogAcWorldStream, Display, TEXT("[world set] %s uses %s"), *Source, *TierRoot);
	}
	return {MoveTemp(Source), MoveTemp(TierRoot), bRetail};
}

static FAcWorldSetSelection& WorldSetSelection()
{
	static FAcWorldSetSelection Selection = SelectWorldSet(ReadWorldSourceIdentity());
	return Selection;
}

const FString& AcWorldSet::GetTierRoot()
{
	return WorldSetSelection().TierRoot;
}

const FString& AcWorldSet::GetSourceIdentity()
{
	return WorldSetSelection().Source;
}

#if WITH_DEV_AUTOMATION_TESTS
static thread_local TOptional<bool> RetailWorldForTest;

AcWorldSet::FScopedRetailWorldForTest::FScopedRetailWorldForTest(bool bIsRetail)
	: RetailWorld(RetailWorldForTest, TOptional<bool>(bIsRetail))
{
}
#endif

bool AcWorldSet::IsRetailWorld()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (RetailWorldForTest.IsSet())
	{
		return RetailWorldForTest.GetValue();
	}
#endif
	return WorldSetSelection().bRetail;
}

FSimpleMulticastDelegate& AcWorldSet::OnSourceChanged()
{
	static FSimpleMulticastDelegate Changed;
	return Changed;
}

void AcWorldSet::RefreshSource(const FString& SessionDatDirectory)
{
	FAcWorldSetSelection& Selection = WorldSetSelection();
	FString Source = ReadWorldSourceIdentity(SessionDatDirectory);
	if (Source != Selection.Source)
	{
		Selection = SelectWorldSet(MoveTemp(Source));
		OnSourceChanged().Broadcast();
	}
}

AcWorldSet::FBiomeTiers AcWorldSet::LoadBiomeTiers(const FString& TierRoot)
{
	if (TierRoot.IsEmpty())
	{
		return {};
	}
	FString Error;
	FBiomeTiers Tiers;
	Tiers.Coverage = FAcBiomeCompactCoverageArtifact::OpenTier(TierRoot / TEXT("BiomeCoverage"), Error);
	Tiers.Dressing = FAcBiomeFamilyDressingArtifact::OpenTier(TierRoot / TEXT("BiomeFamilyDressing"), Error);
	Tiers.Fields = FAcBiomeGroundFields::OpenFile(TierRoot / TEXT("BiomeGroundFields/acbg_0000_255.acbg"), Error);
	if (!Tiers.Coverage || !Tiers.Dressing || !Tiers.Fields)
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("World-set biome tiers incomplete at %s; using Local dressing"), *TierRoot);
		return {};
	}
	return Tiers;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldSetSelectionTest, "Mattekar.Rendering.WorldSet.Selection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldSetSelectionTest::RunTest(const FString& Parameters)
{
	const FString WorldSets = FPaths::ProjectIntermediateDir() / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString SetId = FString::ChrN(64, TEXT('a'));
	const FString Directory = WorldSets / SetId;
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT { Files.DeleteDirectory(*WorldSets, false, true); };
	for (const TCHAR* Tier : {TEXT("BiomeCoverage"), TEXT("BiomeFamilyDressing"),
		TEXT("BiomeGroundFields"), TEXT("BiomeTownWear")})
	{
		if (!TestTrue(TEXT("stage fixture tier folder"), Files.MakeDirectory(*(Directory / Tier), true)))
		{
			return false;
		}
	}
	const FString Manifest = FString::Printf(TEXT("{\"schema\":\"mattekar.world-set.v1\",\"set_id\":\"%s\","
		"\"source_identity\":\"3000-1000-994\",\"runtime_min\":1,\"runtime_max\":1}"), *SetId);
	const FString ManifestPath = Directory / TEXT("world-set.json");
	if (!TestTrue(TEXT("stage fixture manifest"), FFileHelper::SaveStringToFile(
		Manifest, *ManifestPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)))
	{
		return false;
	}
	const FTCHARToUTF8 ManifestUtf8(*Manifest);
	const FAcBiomeDigest Digest = AcBiomeDressingArtifactPrivate::HashBytes(
		reinterpret_cast<const uint8*>(ManifestUtf8.Get()), ManifestUtf8.Length());
	const FString Pointer = FString::Printf(TEXT("{\"set_id\":\"%s\",\"manifest_sha256\":\"%s\"}"),
		*SetId, *BytesToHex(Digest.Bytes.GetData(), 32).ToLower());
	TestTrue(TEXT("commit fixture pointer"), FFileHelper::SaveStringToFile(
		Pointer, *(WorldSets / TEXT("active-3000-1000-994.json"))));
	TestEqual(TEXT("the observed modified world selects its installed generation"),
		ReadSelectedTierRoot(WorldSets, TEXT("3000-1000-994")), Directory);
	TestTrue(TEXT("retail DATs fall back on an iteration mismatch"),
		ReadSelectedTierRoot(WorldSets, TEXT("2072-982-994")).IsEmpty());
	TestTrue(TEXT("damage the installed manifest"), FFileHelper::SaveStringToFile(Manifest + TEXT(" "), *ManifestPath));
	TestTrue(TEXT("a modified manifest is refused"), ReadSelectedTierRoot(WorldSets, TEXT("3000-1000-994")).IsEmpty());
	return true;
}
#endif
