#include "AcInstalledWorldMap.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "MattekarMapRuntimeShared.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#endif

static TSharedPtr<FJsonObject> ReadMapDocument(const FString& Path, const FString& ExpectedDigest = FString())
{
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformPhysical();
	TUniquePtr<IFileHandle> File(Files.OpenRead(*Path));
	const int64 Size = File ? File->Size() : 0;
	TArray<uint8> Bytes;
	if (Size <= 0 || Size > 4096)
	{
		return nullptr;
	}
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	if (!File->Read(Bytes.GetData(), Size))
	{
		return nullptr;
	}
	if (!ExpectedDigest.IsEmpty())
	{
		MattekarMapRuntimePrivate::FMapSha256 Hasher;
		Hasher.Update(Bytes.GetData(), Bytes.Num());
		if (MattekarMapRuntimePrivate::FinishHex(Hasher) != ExpectedDigest)
		{
			return nullptr;
		}
	}
	FString Text;
	FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	TSharedPtr<FJsonObject> Document;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Document);
	return Document;
}

FAcInstalledWorldMap AcFindInstalledWorldMap(const FString& GameDirectory, const FString& SourceIdentity)
{
	FAcInstalledWorldMap Result;
	Result.PoiSource.bUseRetailCatalog = false;
	if (SourceIdentity.IsEmpty())
	{
		return Result;
	}

	const FString Root = GameDirectory / TEXT("world-maps") / SourceIdentity;
	const TSharedPtr<FJsonObject> Pointer = ReadMapDocument(Root / TEXT("active.json"));
	FString ManifestDigest;
	if (Pointer && Pointer->TryGetStringField(TEXT("manifest_sha256"), ManifestDigest) &&
		MattekarMapRuntimePrivate::IsSha256(ManifestDigest))
	{
		const FString Directory = Root / ManifestDigest;
		const TSharedPtr<FJsonObject> Document = ReadMapDocument(Directory / TEXT("world-map.json"), ManifestDigest);
		FString Schema;
		FString BoundSource;
		const TSharedPtr<FJsonObject>* Pack = nullptr;
		if (Document && Document->TryGetStringField(TEXT("schema"), Schema) &&
			Schema == TEXT("mattekar.world-map-component.v1") &&
			Document->TryGetStringField(TEXT("source_identity"), BoundSource) && BoundSource == SourceIdentity &&
			Document->TryGetObjectField(TEXT("pack"), Pack) && Pack && *Pack &&
			(*Pack)->TryGetStringField(TEXT("sha256"), Result.PackDigest) &&
			MattekarMapRuntimePrivate::IsSha256(Result.PackDigest))
		{
			Result.PackPath = Directory / TEXT("mattekar.acmap");
			const TSharedPtr<FJsonObject>* Poi = nullptr;
			if (Document->TryGetObjectField(TEXT("poi"), Poi) && Poi && *Poi &&
				(*Poi)->TryGetStringField(TEXT("sha256"), Result.PoiSource.Digest) &&
				MattekarMapRuntimePrivate::IsSha256(Result.PoiSource.Digest))
			{
				Result.PoiSource.Path = Directory / TEXT("server-pois.json");
			}
			return Result;
		}
	}

	// Explicit imports use the legacy verified pair transaction within their own source directory.
	Result.PackDigest.Reset();
	Result.PoiSource.bUseRetailCatalog = SourceIdentity == TEXT("2072-982-994");
	const FString MapDirectory = Result.PoiSource.bUseRetailCatalog ? GameDirectory : Root;
	const FString Pack = MapDirectory / TEXT("map/active/mattekar.acmap");
	if (FPlatformFileManager::Get().GetPlatformPhysical().FileExists(*Pack))
	{
		Result.PackPath = Pack;
	}
	return Result;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInstalledWorldMapSelectionTest, "Mattekar.Map.ServerPack.Selection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInstalledWorldMapSelectionTest::RunTest(const FString& Parameters)
{
	const FString Game = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() /
		TEXT("Automation") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT { Files.DeleteDirectory(*Game, false, true); };
	const FString Source = TEXT("2072-1500-994");
	const FString PackDigest = FString::ChrN(64, TEXT('a'));
	const FString PoiDigest = FString::ChrN(64, TEXT('b'));
	const FString Manifest = FString::Printf(TEXT("{\"schema\":\"mattekar.world-map-component.v1\",")
		TEXT("\"source_identity\":\"%s\",\"pack\":{\"sha256\":\"%s\"},\"poi\":{\"sha256\":\"%s\"}}"),
		*Source, *PackDigest, *PoiDigest);
	const FTCHARToUTF8 Utf8(*Manifest);
	MattekarMapRuntimePrivate::FMapSha256 Hasher;
	Hasher.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	const FString Digest = MattekarMapRuntimePrivate::FinishHex(Hasher);
	const FString Root = Game / TEXT("world-maps") / Source;
	const FString Generation = Root / Digest;
	if (!TestTrue(TEXT("create the server map generation"), Files.MakeDirectory(*Generation, true)))
	{
		return false;
	}
	const FString ManifestPath = Generation / TEXT("world-map.json");
	TestTrue(TEXT("store the server map manifest"), FFileHelper::SaveStringToFile(
		Manifest, *ManifestPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	TestTrue(TEXT("activate the server map generation"), FFileHelper::SaveStringToFile(
		FString::Printf(TEXT("{\"manifest_sha256\":\"%s\"}"), *Digest), *(Root / TEXT("active.json"))));
	const FAcInstalledWorldMap Matching = AcFindInstalledWorldMap(Game, Source);
	TestEqual(TEXT("matching source finds its pack"), Matching.PackPath, Generation / TEXT("mattekar.acmap"));
	TestEqual(TEXT("matching source binds the exact pack digest"), Matching.PackDigest, PackDigest);
	TestEqual(TEXT("server POI is bound to that generation"), Matching.PoiSource.Path, Generation / TEXT("server-pois.json"));
	TestEqual(TEXT("server POI digest is read from the manifest"), Matching.PoiSource.Digest, PoiDigest);
	TestFalse(TEXT("server pack uses its own POI catalog"), Matching.PoiSource.bUseRetailCatalog);
	TestTrue(TEXT("another server cannot select this pack"), AcFindInstalledWorldMap(Game, TEXT("2072-1501-994")).PackPath.IsEmpty());
	TestTrue(TEXT("change the manifest bytes"), FFileHelper::SaveStringToFile(Manifest + TEXT(" "), *ManifestPath));
	TestTrue(TEXT("a changed manifest cannot select the pack"), AcFindInstalledWorldMap(Game, Source).PackPath.IsEmpty());
	return true;
}
#endif
