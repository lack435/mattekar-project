#include "AcWorldSet.h"

#include "AcBiomeArtifactBinary.h"
#include "AcBiomeCompactCoverageArtifact.h"
#include "AcBiomeFamilyDressingArtifact.h"
#include "AcBiomeGroundFields.h"
#include "AcBridgeLog.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcNativeDatDirectory.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Math/UnrealMathUtility.h"
#include "MattekarContentBootstrap.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#endif

namespace
{

struct FAcWorldSetSelection
{
	FString Source;
	FString TierRoot;
	bool bRetail = false;
	bool bDarkDestiny = false;
};

}

static constexpr int32 WorldSetRuntimeAbi = 1;
static constexpr int64 WorldSetManifestMaximumBytes = 64 * 1024 * 1024;

static uint32 ReadInstalledDatIteration(const FString& Path)
{
	return AcCore::ReadInstalledDatIteration(std::filesystem::path(*Path));
}

static FString ResolveWorldDatDirectory(const FString& SessionDatDirectory)
{
	if (!SessionDatDirectory.IsEmpty())
	{
		return SessionDatDirectory;
	}
	const FString Directory = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_RETAIL_DAT_DIRECTORY"));
	return Directory.IsEmpty() ? AcResolveNativeDatDirectory() : Directory;
}

static FString ReadWorldSourceIdentity(const FString& Directory)
{
	if (AcCore::IsDatOverlayActive())
	{
		using AcCore::EDatOverlayFile;
		const uint32 Portal = AcCore::GetEffectiveDatIteration(EDatOverlayFile::Portal);
		const uint32 Cell = AcCore::GetEffectiveDatIteration(EDatOverlayFile::Cell);
		const uint32 Language = AcCore::GetEffectiveDatIteration(EDatOverlayFile::Language);
		return Portal && Cell ? FString::Printf(TEXT("%u-%u-%u"), Portal, Cell, Language) : FString();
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

static FAcWorldSetSelection SelectWorldSet(FString Source, bool bDarkDestiny)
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
	return {MoveTemp(Source), MoveTemp(TierRoot), bRetail, bDarkDestiny};
}

static bool IsDarkDestinyDirectory(const FString& Directory)
{
	return AcCore::IsDarkDestinyPortalDat(
		std::filesystem::path(*(Directory / TEXT("client_portal.dat"))), /*bWithOverlay=*/true);
}

static FAcWorldSetSelection& WorldSetSelection()
{
	static FAcWorldSetSelection Selection = []
	{
		const FString Directory = ResolveWorldDatDirectory({});
		return SelectWorldSet(ReadWorldSourceIdentity(Directory), IsDarkDestinyDirectory(Directory));
	}();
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

static FString& WorldDatDirectory()
{
	static FString Directory = ResolveWorldDatDirectory({});
	return Directory;
}

const FString& AcWorldSet::GetDatDirectory()
{
	return WorldDatDirectory();
}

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

bool AcWorldSet::IsDarkDestinyWorld()
{
	return WorldSetSelection().bDarkDestiny;
}

FSimpleMulticastDelegate& AcWorldSet::OnSourceChanged()
{
	static FSimpleMulticastDelegate Changed;
	return Changed;
}

void AcWorldSet::RefreshSource(const FString& SessionDatDirectory)
{
	FAcWorldSetSelection& Selection = WorldSetSelection();
	const FString Directory = ResolveWorldDatDirectory(SessionDatDirectory);
	// Two folders can carry the same iterations with other land, so a new folder is a new source too. A server's patches
	// raise the iterations.
	const bool bNewDirectory = !FPaths::IsSamePath(WorldDatDirectory(), Directory);
	WorldDatDirectory() = Directory;
	FString Source = ReadWorldSourceIdentity(Directory);
	const bool bDarkDestiny = IsDarkDestinyDirectory(Directory);
	if (Source != Selection.Source || bDarkDestiny != Selection.bDarkDestiny)
	{
		Selection = SelectWorldSet(MoveTemp(Source), bDarkDestiny);
		OnSourceChanged().Broadcast();
	}
	else if (bNewDirectory)
	{
		OnSourceChanged().Broadcast();
	}
}

#if WITH_EDITOR
// What to warn when a custom world runs on the editor's own Local set, whose scenery is retail; empty when
// the session's scenery matches its world. Slots sit below that set's root (Local/<slot key>).
static FString DescribeRetailSceneryInCustomWorld(bool bRetailWorld, const FString& Source,
	const FString& LocalRoot, const FString& DatDirectory)
{
	if (bRetailWorld || FPaths::GetCleanFilename(LocalRoot) != TEXT("Local"))
	{
		return FString();
	}
	return FString::Printf(TEXT("[world set] this session runs DAT iterations %s (%s), but the editor has no prepared ")
		TEXT("content slot for that folder: it draws RETAIL scenery. Close the editor, run ")
		TEXT("tools\\dev_custom_world.py prepare for that folder and launch again."),
		Source.IsEmpty() ? TEXT("unknown") : *Source, *DatDirectory);
}

void AcWorldSet::WarnIfCustomWorldDrawsRetailScenery(const FString& SessionDatDirectory)
{
	const FString Warning = DescribeRetailSceneryInCustomWorld(IsRetailWorld(), GetSourceIdentity(),
		FMattekarContentBootstrap::GetSnapshot().LocalRoot, ResolveWorldDatDirectory(SessionDatDirectory));
	if (!Warning.IsEmpty())
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s"), *Warning);
	}
}
#endif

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
#if WITH_EDITOR
	const FString LocalRoot = TEXT("C:/Content/Mattekar/Rendition/Local");
	const FString SlotRoot = LocalRoot / TEXT("3000-1000-994-") + SetId;
	TestTrue(TEXT("a custom world on the retail Local set is reported"), DescribeRetailSceneryInCustomWorld(
		false, TEXT("3000-1000-994"), LocalRoot, TEXT("D:/Custom")).Contains(TEXT("D:/Custom")));
	TestTrue(TEXT("a custom world on its own slot is not"), DescribeRetailSceneryInCustomWorld(
		false, TEXT("3000-1000-994"), SlotRoot, TEXT("D:/Custom")).IsEmpty());
	TestTrue(TEXT("a retail world on the retail Local set is not"), DescribeRetailSceneryInCustomWorld(
		true, TEXT("2072-982-994"), LocalRoot, TEXT("D:/Retail")).IsEmpty());
#endif
	return true;
}
#endif
