#include "AcInstalledWorldMap.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "MattekarContentBootstrap.h"
#include "MattekarMapRuntimeShared.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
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

static constexpr TCHAR RetailMapSource[] = TEXT("2072-982-994");

static bool IsSelectedSourceSlot(const FMattekarLocalBootstrapSnapshot& Local, const FString& SourceIdentity)
{
	const FString Key = FPaths::GetCleanFilename(Local.LocalRoot);
	const FString Prefix = SourceIdentity + TEXT("-");
	return Local.IsCookless() && !SourceIdentity.IsEmpty() && Key.StartsWith(Prefix, ESearchCase::CaseSensitive) &&
		MattekarMapRuntimePrivate::IsSha256(Key.Mid(Prefix.Len()));
}

static bool SignedMapMatchesLocalTerrain(const FString& Directory, const TSharedPtr<FJsonObject>& Manifest,
	const FMattekarLocalBootstrapSnapshot& Local)
{
	const TSharedPtr<FJsonObject>* IdentityFile = nullptr;
	FString Digest;
	if (!Manifest->TryGetObjectField(TEXT("identity"), IdentityFile) || !IdentityFile || !*IdentityFile ||
		!(*IdentityFile)->TryGetStringField(TEXT("sha256"), Digest) ||
		!MattekarMapRuntimePrivate::IsSha256(Digest))
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Identity = ReadMapDocument(Directory / TEXT("mattekar.identity.json"), Digest);
	const TSharedPtr<FJsonObject>* Source = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Exports = nullptr;
	if (!Identity || !Identity->TryGetObjectField(TEXT("source_identity"), Source) || !Source || !*Source ||
		!(*Source)->TryGetArrayField(TEXT("exports"), Exports) || !Exports)
	{
		return false;
	}
	// Two prepared folders can report the same iteration numbers with different terrain.
	for (const TCHAR* Name : {TEXT("terrain_world.bin"), TEXT("terrain_control.bin")})
	{
		const FMattekarLocalLooseArtifactSnapshot* Artifact = Local.FindLooseArtifact(
			(FString(TEXT("AcAssets")) / Name));
		if (!Artifact || !Exports->ContainsByPredicate([Name, Artifact](const TSharedPtr<FJsonValue>& Entry)
		{
			const TSharedPtr<FJsonObject>* Export = nullptr;
			FString Filename;
			FString Hash;
			return Entry && Entry->TryGetObject(Export) && Export && *Export &&
				(*Export)->TryGetStringField(TEXT("filename"), Filename) && Filename == Name &&
				(*Export)->TryGetStringField(TEXT("sha256"), Hash) && Hash == Artifact->Sha256;
		}))
		{
			return false;
		}
	}
	return true;
}

static FAcInstalledWorldMap AcFindInstalledWorldMap(const FString& GameDirectory, const FString& SourceIdentity,
	const FMattekarLocalBootstrapSnapshot* Local = nullptr)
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
		const FString PackPath = Directory / TEXT("mattekar.acmap");
		const TSharedPtr<FJsonObject> Document = ReadMapDocument(Directory / TEXT("world-map.json"), ManifestDigest);
		FString Schema;
		FString BoundSource;
		const TSharedPtr<FJsonObject>* Pack = nullptr;
		if (Document && Document->TryGetStringField(TEXT("schema"), Schema) &&
			Schema == TEXT("mattekar.world-map-component.v1") &&
			Document->TryGetStringField(TEXT("source_identity"), BoundSource) && BoundSource == SourceIdentity &&
			Document->TryGetObjectField(TEXT("pack"), Pack) && Pack && *Pack &&
			(*Pack)->TryGetStringField(TEXT("sha256"), Result.PackDigest) &&
			MattekarMapRuntimePrivate::IsSha256(Result.PackDigest) &&
			FPlatformFileManager::Get().GetPlatformPhysical().FileExists(*PackPath) &&
			(!Local || SourceIdentity == RetailMapSource || !IsSelectedSourceSlot(*Local, SourceIdentity) ||
				SignedMapMatchesLocalTerrain(Directory, Document, *Local)))
		{
			Result.PackPath = PackPath;
			const TSharedPtr<FJsonObject>* Poi = nullptr;
			if (Document->TryGetObjectField(TEXT("poi"), Poi) && Poi && *Poi &&
				(*Poi)->TryGetStringField(TEXT("sha256"), Result.PoiSource.Digest) &&
				MattekarMapRuntimePrivate::IsSha256(Result.PoiSource.Digest))
			{
				Result.PoiSource.Path = Directory / TEXT("server-pois.json");
			}
			// A server map published without its own catalog names retail's towns, as a generated map does.
			Result.PoiSource.bRetailTownsInWorld = !Document->HasField(TEXT("poi"));
			return Result;
		}
	}

	// Explicit imports use the legacy verified pair transaction within their own source directory.
	Result.PackDigest.Reset();
	Result.PoiSource.bUseRetailCatalog = SourceIdentity == RetailMapSource;
	const FString MapDirectory = Result.PoiSource.bUseRetailCatalog ? GameDirectory : Root;
	const FString Pack = MapDirectory / TEXT("map/active/mattekar.acmap");
	if (FPlatformFileManager::Get().GetPlatformPhysical().FileExists(*Pack))
	{
		Result.PackPath = Pack;
	}
	return Result;
}

static FAcInstalledWorldMap AcFindLocalWorldMap(const FMattekarLocalBootstrapSnapshot& Local, const FString& SourceIdentity)
{
	FAcInstalledWorldMap Result;
	Result.PoiSource.bUseRetailCatalog = false;
	if (!IsSelectedSourceSlot(Local, SourceIdentity))
	{
		return Result;
	}
	const FString Root = Local.LocalRoot / TEXT("world-map");
	const TSharedPtr<FJsonObject> Pointer = ReadMapDocument(Root / TEXT("active.json"));
	FString Schema;
	FString ContentId;
	FString Generation;
	FString Digest;
	FGuid GenerationId;
	if (Pointer && Pointer->TryGetStringField(TEXT("schema"), Schema) && Schema == TEXT("mattekar.local-world-map.v1") &&
		Pointer->TryGetStringField(TEXT("local_content_id"), ContentId) && ContentId == Local.ContentId &&
		Pointer->TryGetStringField(TEXT("generation"), Generation) &&
		FGuid::ParseExact(Generation, EGuidFormats::Digits, GenerationId) &&
		Pointer->TryGetStringField(TEXT("pack_sha256"), Digest) && MattekarMapRuntimePrivate::IsSha256(Digest))
	{
		const FString Pack = Root / Generation / TEXT("mattekar.acmap");
		if (FPlatformFileManager::Get().GetPlatformPhysical().FileExists(*Pack))
		{
			Result.PackPath = Pack;
			Result.PackDigest = MoveTemp(Digest);
			Result.PoiSource.bRetailTownsInWorld = true;
		}
	}
	return Result;
}

FAcInstalledWorldMap AcFindWorldMapForSession(const FString& GameDirectory, const FString& ExecutableDirectory,
	const FString& SourceIdentity, const FMattekarLocalBootstrapSnapshot& Local)
{
	FAcInstalledWorldMap Selection = AcFindInstalledWorldMap(GameDirectory, SourceIdentity, &Local);
	if (!Selection.PackPath.IsEmpty())
	{
		return Selection;
	}
	Selection = AcFindInstalledWorldMap(ExecutableDirectory, SourceIdentity, &Local);
	if (!Selection.PackPath.IsEmpty() || SourceIdentity == RetailMapSource)
	{
		return Selection;
	}
	return AcFindLocalWorldMap(Local, SourceIdentity);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInstalledWorldMapSelectionTest, "Mattekar.Map.ServerPack.Selection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInstalledWorldMapSelectionTest::RunTest(const FString& Parameters)
{
	const FString Game = FString(FPlatformProcess::UserTempDir()) /
		(TEXT("map-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT { Files.DeleteDirectory(*Game, false, true); };
	const FString Source = TEXT("2072-1500-994");
	const FString PackDigest = FString::ChrN(64, TEXT('a'));
	const FString PoiDigest = FString::ChrN(64, TEXT('b'));
	const FString TerrainDigest = FString::ChrN(64, TEXT('c'));
	const FString ControlDigest = FString::ChrN(64, TEXT('d'));
	const FString Identity = FString::Printf(TEXT("{\"source_identity\":{\"exports\":[")
		TEXT("{\"filename\":\"terrain_world.bin\",\"sha256\":\"%s\"},")
		TEXT("{\"filename\":\"terrain_control.bin\",\"sha256\":\"%s\"}]}}"), *TerrainDigest, *ControlDigest);
	auto HashText = [](const FString& Document)
	{
		const FTCHARToUTF8 Utf8(*Document);
		MattekarMapRuntimePrivate::FMapSha256 Hasher;
		Hasher.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		return MattekarMapRuntimePrivate::FinishHex(Hasher);
	};
	const FString IdentityDigest = HashText(Identity);
	const FString Manifest = FString::Printf(TEXT("{\"schema\":\"mattekar.world-map-component.v1\",")
		TEXT("\"source_identity\":\"%s\",\"pack\":{\"sha256\":\"%s\"},")
		TEXT("\"poi\":{\"sha256\":\"%s\"},\"identity\":{\"sha256\":\"%s\"}}"),
		*Source, *PackDigest, *PoiDigest, *IdentityDigest);
	const FString Digest = HashText(Manifest);
	const FString Root = Game / TEXT("world-maps") / Source;
	const FString Generation = Root / Digest;
	if (!TestTrue(TEXT("create the server map generation"), Files.MakeDirectory(*Generation, true)))
	{
		return false;
	}
	const FString ManifestPath = Generation / TEXT("world-map.json");
	TestTrue(TEXT("store the server map manifest"), FFileHelper::SaveStringToFile(
		Manifest, *ManifestPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	TestTrue(TEXT("store the server map identity"), FFileHelper::SaveStringToFile(
		Identity, *(Generation / TEXT("mattekar.identity.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	TestTrue(TEXT("stage the server map path"), FFileHelper::SaveStringToFile(
		TEXT("pack"), *(Generation / TEXT("mattekar.acmap"))));
	TestTrue(TEXT("activate the server map generation"), FFileHelper::SaveStringToFile(
		FString::Printf(TEXT("{\"manifest_sha256\":\"%s\"}"), *Digest), *(Root / TEXT("active.json"))));
	const FAcInstalledWorldMap Matching = AcFindInstalledWorldMap(Game, Source);
	TestEqual(TEXT("matching source finds its pack"), Matching.PackPath, Generation / TEXT("mattekar.acmap"));
	TestEqual(TEXT("matching source binds the exact pack digest"), Matching.PackDigest, PackDigest);
	TestEqual(TEXT("server POI is bound to that generation"), Matching.PoiSource.Path, Generation / TEXT("server-pois.json"));
	TestEqual(TEXT("server POI digest is read from the manifest"), Matching.PoiSource.Digest, PoiDigest);
	TestFalse(TEXT("server pack uses its own POI catalog"), Matching.PoiSource.bUseRetailCatalog);
	TestFalse(TEXT("a server pack with its own catalog adds no town names"), Matching.PoiSource.bRetailTownsInWorld);
	TestTrue(TEXT("another server cannot select this pack"), AcFindInstalledWorldMap(Game, TEXT("2072-1501-994")).PackPath.IsEmpty());

	FMattekarLocalBootstrapSnapshot Local;
	Local.State = EMattekarLocalBootstrapState::AcceptedCookless;
	Local.LocalRoot = Game / TEXT("Local") / (Source + TEXT("-") + FString::ChrN(64, TEXT('e')));
	Local.ContentId = FString::ChrN(64, TEXT('f'));
	Local.LooseArtifacts = {
		{TEXT("AcAssets/terrain_world.bin"), 1, TerrainDigest},
		{TEXT("AcAssets/terrain_control.bin"), 1, ControlDigest},
	};
	const FString LocalMap = Local.LocalRoot / TEXT("world-map");
	const FString LocalGeneration = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString LocalPack = LocalMap / LocalGeneration / TEXT("mattekar.acmap");
	TestTrue(TEXT("create a local map generation"), Files.MakeDirectory(*FPaths::GetPath(LocalPack), true));
	TestTrue(TEXT("stage the optional local map path"), FFileHelper::SaveStringToFile(TEXT("pack"), *LocalPack));
	TestTrue(TEXT("bind the local map to the accepted set"), FFileHelper::SaveStringToFile(
		FString::Printf(TEXT("{\"schema\":\"mattekar.local-world-map.v1\",\"local_content_id\":\"%s\",")
			TEXT("\"generation\":\"%s\",\"pack_sha256\":\"%s\"}"),
			*Local.ContentId, *LocalGeneration, *PackDigest), *(LocalMap / TEXT("active.json"))));
	TestEqual(TEXT("matching signed map takes precedence over the local map"),
		AcFindWorldMapForSession(Game, Game, Source, Local).PackPath, Matching.PackPath);
	Local.LooseArtifacts[0].Sha256 = ControlDigest;
	const FAcInstalledWorldMap Fallback = AcFindWorldMapForSession(Game, Game, Source, Local);
	TestEqual(TEXT("same-iteration signed map for other terrain falls back to the local map"), Fallback.PackPath, LocalPack);
	TestEqual(TEXT("local map is bound to its pack digest"), Fallback.PackDigest, PackDigest);
	TestTrue(TEXT("local map does not attach the signed map's POIs"), Fallback.PoiSource.Path.IsEmpty());
	TestFalse(TEXT("local map does not attach retail POIs"), Fallback.PoiSource.bUseRetailCatalog);
	TestTrue(TEXT("local map asks for the towns of its world"), Fallback.PoiSource.bRetailTownsInWorld);
	TestTrue(TEXT("another source does not reuse the local map"),
		AcFindWorldMapForSession(Game, Game, TEXT("2072-1501-994"), Local).PackPath.IsEmpty());
	Local.ContentId = TerrainDigest;
	TestTrue(TEXT("a different accepted Local set does not reuse the stale map"),
		AcFindWorldMapForSession(Game, Game, Source, Local).PackPath.IsEmpty());

	const FString Bare = Manifest.Replace(*FString::Printf(TEXT("\"poi\":{\"sha256\":\"%s\"},"), *PoiDigest), TEXT(""));
	const FString BareDigest = HashText(Bare);
	const FString BareGeneration = Root / BareDigest;
	TestTrue(TEXT("store a server map without a catalog"), Files.MakeDirectory(*BareGeneration, true) &&
		FFileHelper::SaveStringToFile(Bare, *(BareGeneration / TEXT("world-map.json")),
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
		FFileHelper::SaveStringToFile(TEXT("pack"), *(BareGeneration / TEXT("mattekar.acmap"))) &&
		FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"manifest_sha256\":\"%s\"}"), *BareDigest),
			*(Root / TEXT("active.json"))));
	const FAcInstalledWorldMap WithoutCatalog = AcFindInstalledWorldMap(Game, Source);
	TestEqual(TEXT("a server pack without a catalog is selected"), WithoutCatalog.PackPath,
		BareGeneration / TEXT("mattekar.acmap"));
	TestTrue(TEXT("and asks for the towns of its world"), WithoutCatalog.PoiSource.bRetailTownsInWorld);
	TestTrue(TEXT("activate the first generation again"), FFileHelper::SaveStringToFile(
		FString::Printf(TEXT("{\"manifest_sha256\":\"%s\"}"), *Digest), *(Root / TEXT("active.json"))));

	TestTrue(TEXT("change the manifest bytes"), FFileHelper::SaveStringToFile(Manifest + TEXT(" "), *ManifestPath));
	TestTrue(TEXT("a changed manifest cannot select the pack"), AcFindInstalledWorldMap(Game, Source).PackPath.IsEmpty());
	return true;
}
#endif
