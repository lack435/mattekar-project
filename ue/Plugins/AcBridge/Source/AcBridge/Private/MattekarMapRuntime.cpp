#include "MattekarMapRuntime.h"
#include "MattekarMapRuntimeProof.h"
#include "MattekarMapRuntimeShared.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#include "zlib.h"
THIRD_PARTY_INCLUDES_END

TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> FMattekarMapPack::Load(
	const FString& PackPath, const FString& IdentityPath, FString& OutError,
	bool& bOutUnsupported, const TAtomic<bool>* CancelRequested, const FString& ExpectedPackDigest)
{
	bOutUnsupported = false;
	OutError.Reset();
	if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
	{
		OutError = TEXT("map load cancelled");
		return nullptr;
	}
	// ADR 0026 installs the map beside the packaged game tree, outside UFS/paks.
	// Bypass the packaged sandbox wrapper for this already hash-bound loose artifact.
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformPhysical();
	FFileOpenResult OpenResult = PlatformFile.OpenRead(*PackPath,
		IPlatformFile::EOpenReadFlags::AllowDelete);
	TUniquePtr<IFileHandle> File;
	if (!OpenResult.HasError())
	{
		File = OpenResult.StealValue();
	}
	if (!File)
	{
		OutError = FString::Printf(TEXT("map pack is unavailable: %s"), *PackPath);
		return nullptr;
	}
	const int64 SignedSize = File->Size();
	if (SignedSize < MattekarMapRuntimePrivate::MapHeaderBytes || static_cast<uint64>(SignedSize) > MattekarMapRuntimePrivate::MaxPackBytes)
	{
		OutError = TEXT("map pack length is outside safety bounds");
		return nullptr;
	}
	const uint64 Size = static_cast<uint64>(SignedSize);
	uint8 Header[MattekarMapRuntimePrivate::MapHeaderBytes];
	if (!MattekarMapRuntimePrivate::ReadAt(*File, 0, Header, MattekarMapRuntimePrivate::MapHeaderBytes))
	{
		OutError = TEXT("map pack header read failed");
		return nullptr;
	}
	if (FMemory::Memcmp(Header, "ACMP", 4) != 0)
	{
		OutError = TEXT("map pack magic is invalid");
		return nullptr;
	}
	const uint32 Version = MattekarMapRuntimePrivate::ReadValue<uint32>(Header + 4);
	const uint32 DeclaredHeader = MattekarMapRuntimePrivate::ReadValue<uint32>(Header + 8);
	const uint32 ManifestBytes = MattekarMapRuntimePrivate::ReadValue<uint32>(Header + 12);
	const uint32 ComponentCount = MattekarMapRuntimePrivate::ReadValue<uint32>(Header + 16);
	const uint32 Flags = MattekarMapRuntimePrivate::ReadValue<uint32>(Header + 20);
	const uint64 DeclaredSize = MattekarMapRuntimePrivate::ReadValue<uint64>(Header + 24);
	if (Version != 2)
	{
		bOutUnsupported = true;
		OutError = FString::Printf(TEXT("map format %u is unsupported; runtime accepts format 2"), Version);
		return nullptr;
	}
	if (DeclaredHeader != MattekarMapRuntimePrivate::MapHeaderBytes || ManifestBytes < 2 || ManifestBytes > MattekarMapRuntimePrivate::MaxManifestBytes ||
		ComponentCount != 4 || Flags != 0 || DeclaredSize != Size ||
		MattekarMapRuntimePrivate::MapHeaderBytes + static_cast<uint64>(ManifestBytes) > Size)
	{
		OutError = TEXT("map pack header contract is invalid");
		return nullptr;
	}

	TArray<uint8> ManifestData;
	ManifestData.SetNumUninitialized(ManifestBytes);
	if (!MattekarMapRuntimePrivate::ReadAt(*File, MattekarMapRuntimePrivate::MapHeaderBytes, ManifestData.GetData(), ManifestData.Num()))
	{
		OutError = TEXT("map manifest read failed");
		return nullptr;
	}
	uint8 ManifestDigest[32];
	MattekarMapRuntimePrivate::FMapSha256 ManifestHasher;
	ManifestHasher.Update(ManifestData.GetData(), ManifestData.Num());
	ManifestHasher.Final(ManifestDigest);
	if (FMemory::Memcmp(ManifestDigest, Header + 32, 32) != 0)
	{
		OutError = TEXT("map manifest SHA-256 mismatch");
		return nullptr;
	}
	if (!MattekarMapRuntimePrivate::ValidateJsonEnvelope(ManifestData.GetData(), ManifestData.Num(), OutError))
	{
		OutError = FString::Printf(TEXT("map manifest envelope is invalid: %s"), *OutError);
		return nullptr;
	}
	ManifestData.Add(0);
	const FString ManifestText = UTF8_TO_TCHAR(reinterpret_cast<const char*>(ManifestData.GetData()));
	if (ManifestText.Len() != static_cast<int32>(ManifestBytes))
	{
		OutError = TEXT("map manifest contains truncated text");
		return nullptr;
	}
	TSharedPtr<FJsonObject> Manifest;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest) || !Manifest.IsValid())
	{
		OutError = TEXT("map manifest JSON is invalid");
		return nullptr;
	}
	if (!MattekarMapRuntimePrivate::ExactString(Manifest, TEXT("schema"), TEXT("mattekar.map-pack-manifest.v1")) ||
		!MattekarMapRuntimePrivate::ExactNumber(Manifest, TEXT("pack_format"), 2))
	{
		OutError = TEXT("map manifest schema or format is unsupported");
		return nullptr;
	}
	const TSharedPtr<FJsonObject>* Style = nullptr;
	const TSharedPtr<FJsonObject>* Generator = nullptr;
	const TSharedPtr<FJsonObject>* Runtime = nullptr;
	const TSharedPtr<FJsonObject>* Safety = nullptr;
	const TSharedPtr<FJsonObject>* World = nullptr;
	const TSharedPtr<FJsonObject>* Source = nullptr;
	bool bNorthUp = false;
	bool bRetailPixels = true;
	if (!Manifest->TryGetObjectField(TEXT("generator"), Generator) ||
		!MattekarMapRuntimePrivate::ExactString(*Generator, TEXT("name"), TEXT("tools/map/map_pack.py")) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Generator, TEXT("version"), 1) ||
		!Manifest->TryGetObjectField(TEXT("style"), Style) ||
		!MattekarMapRuntimePrivate::ExactString(*Style, TEXT("id"), TEXT("mattekar-cartographic-v1")) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Style, TEXT("pixels_per_landblock"), 128) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Style, TEXT("meters_per_pixel"), 1.5) ||
		!(*Style)->TryGetBoolField(TEXT("north_up"), bNorthUp) || !bNorthUp ||
		!(*Style)->TryGetBoolField(TEXT("retail_texture_pixels_consumed"), bRetailPixels) || bRetailPixels ||
		!Manifest->TryGetObjectField(TEXT("runtime"), Runtime) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Runtime, TEXT("minimum_map_format"), 2) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Runtime, TEXT("maximum_map_format"), 2) ||
		!Manifest->TryGetObjectField(TEXT("safety"), Safety) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Safety, TEXT("maximum_pack_bytes"), static_cast<double>(MattekarMapRuntimePrivate::MaxPackBytes)) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Safety, TEXT("target_pack_bytes"), 750 * 1024 * 1024) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Safety, TEXT("maximum_manifest_bytes"), MattekarMapRuntimePrivate::MaxManifestBytes) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Safety, TEXT("maximum_components"), 16) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Safety, TEXT("cache_target_blocks"), 256) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Safety, TEXT("decoded_control_bytes_per_block"), MattekarMapRuntimePrivate::ControlBytes) ||
		!MattekarMapRuntimePrivate::ExactNumber(*Safety, TEXT("render_upload_bytes_per_block_rgb"), 128 * 128 * 3) ||
		!Manifest->TryGetObjectField(TEXT("world"), World) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("landblock_min"), 0) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("landblock_max"), 254) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("vertex_dim"), 9) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("cell_size_m"), 24.0) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("control_resolution"), 128) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("grid_origin"), 1024) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("coordinate_step"), 0.1) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("coordinate_bias"), 0.5) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("coordinate_min"), -101.9) ||
		!MattekarMapRuntimePrivate::ExactNumber(*World, TEXT("coordinate_max"), 102.0) ||
		!Manifest->TryGetObjectField(TEXT("source_identity"), Source) ||
		!MattekarMapRuntimePrivate::ExactString(*Source, TEXT("schema"), TEXT("mattekar.map-source-identity.v1")))
	{
		OutError = TEXT("map manifest runtime contract is unsupported");
		return nullptr;
	}
	FString SourceSha;
	if (!(*Source)->TryGetStringField(TEXT("sha256"), SourceSha) || !MattekarMapRuntimePrivate::IsSha256(SourceSha))
	{
		OutError = TEXT("map manifest source identity is invalid");
		return nullptr;
	}
	double LandblockCountNumber = 0.0;
	double PlacementCountNumber = 0.0;
	if (!(*World)->TryGetNumberField(TEXT("landblock_count"), LandblockCountNumber) ||
		LandblockCountNumber < 1 || LandblockCountNumber > MattekarMapRuntimePrivate::MaxLandblocks ||
		FMath::FloorToDouble(LandblockCountNumber) != LandblockCountNumber ||
		!(*World)->TryGetNumberField(TEXT("placement_count"), PlacementCountNumber) ||
		PlacementCountNumber < 0 || PlacementCountNumber > MattekarMapRuntimePrivate::MaxPlacements ||
		FMath::FloorToDouble(PlacementCountNumber) != PlacementCountNumber)
	{
		OutError = TEXT("map manifest landblock count is invalid");
		return nullptr;
	}

	const TArray<TSharedPtr<FJsonValue>>* Components = nullptr;
	if (!Manifest->TryGetArrayField(TEXT("components"), Components) || Components == nullptr ||
		Components->Num() != 4)
	{
		OutError = TEXT("map manifest component set is invalid");
		return nullptr;
	}
	const TCHAR* Ids[] = {TEXT("terrain_world"), TEXT("terrain_control"), TEXT("landblock_objects"),
		TEXT("building_footprints")};
	const ANSICHAR* Magics[] = {"ACTW", "ACTC", "ACPL", "ACMF"};
	const uint32 Versions[] = {1, 3, 2, 1};
	const uint64 PayloadStart = MattekarMapRuntimePrivate::MapHeaderBytes + static_cast<uint64>(ManifestBytes);
	const uint64 PayloadBytes = Size - PayloadStart;
	uint64 ExpectedRelative = 0;
	struct FComponent
	{
		uint64 Offset = 0;
		uint64 Bytes = 0;
		FString Digest;
	} Parsed[4];
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const TSharedPtr<FJsonValue> ItemValue = (*Components)[Index];
		const TSharedPtr<FJsonObject> Item = ItemValue.IsValid() ? ItemValue->AsObject() : nullptr;
		double RelativeNumber = -1.0;
		double BytesNumber = -1.0;
		FString Digest;
		if (!Item.IsValid() || !MattekarMapRuntimePrivate::ExactString(Item, TEXT("id"), Ids[Index]) ||
			!Item->TryGetNumberField(TEXT("relative_offset"), RelativeNumber) ||
			!Item->TryGetNumberField(TEXT("bytes"), BytesNumber) ||
			!Item->TryGetStringField(TEXT("sha256"), Digest) || !MattekarMapRuntimePrivate::IsSha256(Digest) ||
			!FMath::IsFinite(RelativeNumber) || !FMath::IsFinite(BytesNumber) ||
			RelativeNumber < 0 || RelativeNumber > static_cast<double>(PayloadBytes) ||
			BytesNumber < 1 || BytesNumber > static_cast<double>(PayloadBytes) ||
			FMath::FloorToDouble(RelativeNumber) != RelativeNumber ||
			FMath::FloorToDouble(BytesNumber) != BytesNumber)
		{
			OutError = FString::Printf(TEXT("map component %d metadata is invalid"), Index);
			return nullptr;
		}
		const uint64 Relative = static_cast<uint64>(RelativeNumber);
		const uint64 Bytes = static_cast<uint64>(BytesNumber);
		if (Relative != ExpectedRelative || Relative > PayloadBytes || Bytes > PayloadBytes - Relative)
		{
			OutError = TEXT("map components have a gap, overlap, or overflow");
			return nullptr;
		}
		Parsed[Index] = {PayloadStart + Relative, Bytes, Digest};
		ExpectedRelative += Bytes;
		uint8 Prefix[8];
		FString ActualDigest;
		if (!MattekarMapRuntimePrivate::ReadAt(*File, Parsed[Index].Offset, Prefix, 8) ||
			FMemory::Memcmp(Prefix, Magics[Index], 4) != 0 ||
			MattekarMapRuntimePrivate::ReadValue<uint32>(Prefix + 4) != Versions[Index] ||
			!MattekarMapRuntimePrivate::HashRange(*File, Parsed[Index].Offset, Bytes, ActualDigest, CancelRequested) ||
			ActualDigest != Digest.ToLower())
		{
			OutError = FString::Printf(TEXT("map component %s failed format or hash validation"), Ids[Index]);
			return nullptr;
		}
	}
	if (ExpectedRelative != PayloadBytes)
	{
		OutError = TEXT("map component metadata does not describe the complete payload");
		return nullptr;
	}
	const FString ExpectedManifest = FString::Printf(
		TEXT("{\"components\":[{\"bytes\":%llu,\"id\":\"terrain_world\",\"relative_offset\":0,\"sha256\":\"%s\"},")
		TEXT("{\"bytes\":%llu,\"id\":\"terrain_control\",\"relative_offset\":%llu,\"sha256\":\"%s\"},")
		TEXT("{\"bytes\":%llu,\"id\":\"landblock_objects\",\"relative_offset\":%llu,\"sha256\":\"%s\"},")
		TEXT("{\"bytes\":%llu,\"id\":\"building_footprints\",\"relative_offset\":%llu,\"sha256\":\"%s\"}],")
		TEXT("\"generator\":{\"name\":\"tools/map/map_pack.py\",\"version\":1},\"pack_format\":2,")
		TEXT("\"runtime\":{\"maximum_map_format\":2,\"minimum_map_format\":2},")
		TEXT("\"safety\":{\"cache_target_blocks\":256,\"decoded_control_bytes_per_block\":65536,")
		TEXT("\"maximum_components\":16,\"maximum_manifest_bytes\":1048576,\"maximum_pack_bytes\":1610612736,")
		TEXT("\"render_upload_bytes_per_block_rgb\":49152,\"target_pack_bytes\":786432000},")
		TEXT("\"schema\":\"mattekar.map-pack-manifest.v1\",\"source_identity\":")
		TEXT("{\"schema\":\"mattekar.map-source-identity.v1\",\"sha256\":\"%s\"},")
		TEXT("\"style\":{\"id\":\"mattekar-cartographic-v1\",\"meters_per_pixel\":1.5,\"north_up\":true,")
		TEXT("\"pixels_per_landblock\":128,\"retail_texture_pixels_consumed\":false},")
		TEXT("\"world\":{\"cell_size_m\":24.0,\"control_resolution\":128,\"coordinate_bias\":0.5,")
		TEXT("\"coordinate_max\":102.0,\"coordinate_min\":-101.9,\"coordinate_step\":0.1,\"grid_origin\":1024,")
		TEXT("\"landblock_count\":%u,\"landblock_max\":254,\"landblock_min\":0,\"placement_count\":%u,")
		TEXT("\"vertex_dim\":9}}\n"),
		static_cast<unsigned long long>(Parsed[0].Bytes), *Parsed[0].Digest,
		static_cast<unsigned long long>(Parsed[1].Bytes),
		static_cast<unsigned long long>(Parsed[1].Offset - PayloadStart), *Parsed[1].Digest,
		static_cast<unsigned long long>(Parsed[2].Bytes),
		static_cast<unsigned long long>(Parsed[2].Offset - PayloadStart), *Parsed[2].Digest,
		static_cast<unsigned long long>(Parsed[3].Bytes),
		static_cast<unsigned long long>(Parsed[3].Offset - PayloadStart), *Parsed[3].Digest,
		*SourceSha, static_cast<uint32>(LandblockCountNumber),
		static_cast<uint32>(PlacementCountNumber));
	if (ManifestText != ExpectedManifest)
	{
		OutError = TEXT("map manifest is not the canonical compiled v2 contract");
		return nullptr;
	}

	TSharedPtr<FJsonObject> Identity;
	if (!MattekarMapRuntimePrivate::ReadJsonFile(IdentityPath, MattekarMapRuntimePrivate::MaxIdentityBytes, Identity, OutError) ||
		!MattekarMapRuntimePrivate::ExactString(Identity, TEXT("schema"), TEXT("mattekar.map-pack-identity.v1")))
	{
		if (OutError.IsEmpty()) OutError = TEXT("map identity schema is unsupported");
		return nullptr;
	}
	const TSharedPtr<FJsonObject>* IdentityPack = nullptr;
	const TSharedPtr<FJsonObject>* IdentitySource = nullptr;
	const TSharedPtr<FJsonObject>* IdentityRuntime = nullptr;
	FString PackSha;
	FString IdentityManifestSha;
	FString IdentitySourceSha;
	if (!Identity->TryGetObjectField(TEXT("pack"), IdentityPack) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityPack, TEXT("format"), 2) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityPack, TEXT("bytes"), static_cast<double>(Size)) ||
		!(*IdentityPack)->TryGetStringField(TEXT("sha256"), PackSha) || !MattekarMapRuntimePrivate::IsSha256(PackSha) ||
		(!ExpectedPackDigest.IsEmpty() && PackSha != ExpectedPackDigest) ||
		!(*IdentityPack)->TryGetStringField(TEXT("manifest_sha256"), IdentityManifestSha) ||
		!MattekarMapRuntimePrivate::IsSha256(IdentityManifestSha) || IdentityManifestSha != MattekarMapRuntimePrivate::DigestHex(ManifestDigest) ||
		!Identity->TryGetObjectField(TEXT("runtime"), IdentityRuntime) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityRuntime, TEXT("minimum_map_format"), 2) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityRuntime, TEXT("maximum_map_format"), 2) ||
		!Identity->TryGetObjectField(TEXT("source_identity"), IdentitySource) ||
		!MattekarMapRuntimePrivate::ExactString(*IdentitySource, TEXT("schema"), TEXT("mattekar.map-source-identity.v1")) ||
		!(*IdentitySource)->TryGetStringField(TEXT("sha256"), IdentitySourceSha) ||
		!MattekarMapRuntimePrivate::IsSha256(IdentitySourceSha) || IdentitySourceSha != SourceSha)
	{
		OutError = TEXT("map identity is not bound to the manifest and source");
		return nullptr;
	}
	FString ActualPackSha;
	if (!MattekarMapRuntimePrivate::HashRange(*File, 0, Size, ActualPackSha, CancelRequested) || ActualPackSha != PackSha)
	{
		OutError = TEXT("map identity pack SHA-256 mismatch");
		return nullptr;
	}

	TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Result =
		MakeShared<FMattekarMapPack, ESPMode::ThreadSafe>();
	Result->Path = PackPath;
	Result->Format = Version;
	Result->PackBytes = Size;
	Result->SourceIdentity = SourceSha.ToLower();
	uint32 WorldCount = 0;
	uint32 ControlCount = 0;
	uint32 PlacementBlockCount = 0;
	uint64 PlacementTotal = 0;
	uint32 FootprintCount = 0;
	FString RecordDigests[4];
	if (!Result->DecodeWorldComponent(File, Parsed[0].Offset, Parsed[0].Bytes,
			static_cast<uint32>(LandblockCountNumber), WorldCount, RecordDigests[0],
			OutError, CancelRequested) ||
		!Result->DecodeControlComponent(File, Parsed[1].Offset, Parsed[1].Bytes,
			WorldCount, ControlCount, RecordDigests[1], OutError, CancelRequested) ||
		!Result->DecodePlacementComponent(File, Parsed[2].Offset, Parsed[2].Bytes,
			static_cast<uint32>(PlacementCountNumber), PlacementBlockCount, PlacementTotal,
			RecordDigests[2], OutError, CancelRequested) ||
		!Result->DecodeFootprintComponent(File, Parsed[3].Offset, Parsed[3].Bytes, FootprintCount, RecordDigests[3],
			OutError, CancelRequested))
	{
		return nullptr;
	}
	const uint64 ComponentBytes[4] = {Parsed[0].Bytes, Parsed[1].Bytes, Parsed[2].Bytes, Parsed[3].Bytes};
	const FString ComponentDigests[4] = {Parsed[0].Digest, Parsed[1].Digest, Parsed[2].Digest, Parsed[3].Digest};
	if (!VerifySourceIdentity(RecordDigests, WorldCount, ControlCount, PlacementBlockCount,
			PlacementTotal, FootprintCount, SourceSha, IdentitySource, ComponentBytes, ComponentDigests, OutError))
	{
		return nullptr;
	}
	Result->File = MoveTemp(File);
	return Result;
}


bool FMattekarMapPack::DecodeWorldComponent(
	const TUniquePtr<IFileHandle>& PackFile, uint64 ComponentOffset, uint64 ComponentBytes,
	uint32 ExpectedLandblockCount, uint32& OutWorldCount, FString& OutIdentityDigest,
	FString& OutError, const TAtomic<bool>* CancelRequested)
{
	// ACTW v1: fixed header + height table + sorted fixed records.
	uint8 WorldHeader[22];
	if (!MattekarMapRuntimePrivate::ReadAt(*PackFile, ComponentOffset, WorldHeader, 22) ||
		MattekarMapRuntimePrivate::ReadValue<uint16>(WorldHeader + 8) != 9 || MattekarMapRuntimePrivate::ReadValue<float>(WorldHeader + 10) != 24.0f ||
		MattekarMapRuntimePrivate::ReadValue<uint32>(WorldHeader + 18) != 256)
	{
		OutError = TEXT("ACTW dimensions are invalid");
		return false;
	}
	const uint32 WorldCount = MattekarMapRuntimePrivate::ReadValue<uint32>(WorldHeader + 14);
	if (WorldCount < 1 || WorldCount > MattekarMapRuntimePrivate::MaxLandblocks ||
		22ull + 1024ull + static_cast<uint64>(WorldCount) * 245ull != ComponentBytes ||
		WorldCount != ExpectedLandblockCount ||
		!MattekarMapRuntimePrivate::ReadAt(*PackFile, ComponentOffset + 22, HeightTable.GetData(), 1024))
	{
		OutError = TEXT("ACTW length or count is invalid");
		return false;
	}
	for (float Height : HeightTable)
	{
		if (!FMath::IsFinite(Height))
		{
			OutError = TEXT("ACTW contains a non-finite height");
			return false;
		}
	}
	MattekarMapRuntimePrivate::FMapSha256 WorldIdentityHasher;
	static constexpr ANSICHAR WorldIdentityPrefix[] = "ACTW-NORMALIZED-RECORDS-V1";
	WorldIdentityHasher.Update(reinterpret_cast<const uint8*>(WorldIdentityPrefix),
		sizeof(WorldIdentityPrefix));
	MattekarMapRuntimePrivate::HashLittle32(WorldIdentityHasher, 0x13000000u);
	MattekarMapRuntimePrivate::HashLittle32(WorldIdentityHasher, 1024u);
	WorldIdentityHasher.Update(reinterpret_cast<const uint8*>(HeightTable.GetData()), 1024);
	uint16 PreviousWord = 0;
	bool bHavePrevious = false;
	for (uint32 Index = 0; Index < WorldCount; ++Index)
	{
		if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
		{
			OutError = TEXT("map load cancelled");
			return false;
		}
		uint8 Record[245];
		if (!MattekarMapRuntimePrivate::ReadAt(*PackFile, ComponentOffset + 1046ull + Index * 245ull, Record, 245))
		{
			OutError = TEXT("ACTW record read failed");
			return false;
		}
		const uint16 Word = static_cast<uint16>((Record[0] << 8) | Record[1]);
		if (Record[0] > 254 || Record[1] > 254 || (bHavePrevious && Word <= PreviousWord))
		{
			OutError = TEXT("ACTW words are not sorted, unique, and in range");
			return false;
		}
		FWorldRecord& Target = WorldRecords.Add(Word);
		FMemory::Memcpy(Target.Heights.GetData(), Record + 2, 81);
		FMemory::Memcpy(Target.Terrain.GetData(), Record + 83, 162);
		MattekarMapRuntimePrivate::HashLittle32(WorldIdentityHasher, (static_cast<uint32>(Word) << 16) | 0xffffu);
		MattekarMapRuntimePrivate::HashLittle32(WorldIdentityHasher, 243u);
		WorldIdentityHasher.Update(Record + 2, 243);
		PreviousWord = Word;
		bHavePrevious = true;
	}
	OutWorldCount = WorldCount;
	OutIdentityDigest = MattekarMapRuntimePrivate::FinishHex(WorldIdentityHasher);
	return true;
}

bool FMattekarMapPack::DecodeControlComponent(
	const TUniquePtr<IFileHandle>& PackFile, uint64 ComponentOffset, uint64 ComponentBytes,
	uint32 WorldCount, uint32& OutControlCount, FString& OutIdentityDigest,
	FString& OutError, const TAtomic<bool>* CancelRequested)
{
	// ACTC v3 index. Load validates each compressed stream once; tile work inflates it again on demand.
	uint8 ControlHeader[14];
	if (!MattekarMapRuntimePrivate::ReadAt(*PackFile, ComponentOffset, ControlHeader, 14) ||
		MattekarMapRuntimePrivate::ReadValue<uint16>(ControlHeader + 8) != MattekarMapRuntimePrivate::TilePixels)
	{
		OutError = TEXT("ACTC dimensions are invalid");
		return false;
	}
	const uint32 ControlCount = MattekarMapRuntimePrivate::ReadValue<uint32>(ControlHeader + 10);
	const uint64 ControlIndexEnd = 14ull + static_cast<uint64>(ControlCount) * 20ull;
	if (ControlCount != WorldCount || ControlIndexEnd > ComponentBytes)
	{
		OutError = TEXT("ACTC count or index is invalid");
		return false;
	}
	uint16 PreviousWord = 0;
	bool bHavePrevious = false;
	MattekarMapRuntimePrivate::FMapSha256 ControlIdentityHasher;
	static constexpr ANSICHAR ControlIdentityPrefix[] = "ACTC-NORMALIZED-RECORDS-V1";
	ControlIdentityHasher.Update(reinterpret_cast<const uint8*>(ControlIdentityPrefix),
		sizeof(ControlIdentityPrefix));
	MattekarMapRuntimePrivate::FCoarsePaletteAccumulator CoarseAccumulator;
	auto AccumulateCoarsePalette = [&](uint16 Word, const uint8* Control,
		const uint8* Uniform)
	{
		const FWorldRecord* World = WorldRecords.Find(Word);
		if (World == nullptr)
		{
			return;
		}
		for (int32 X = 0; X < 9; ++X)
		{
			for (int32 Y = 0; Y < 9; ++Y)
			{
				const int32 PixelX = (X * (MattekarMapRuntimePrivate::TilePixels - 1) + 4) / 8;
				const int32 PixelY = (Y * (MattekarMapRuntimePrivate::TilePixels - 1) + 4) / 8;
				const FColor Color = Control != nullptr
					? MattekarMapRuntimePrivate::ControlColorAt(Control, PixelX, PixelY)
					: MattekarMapRuntimePrivate::ControlColor(Uniform[0], Uniform[1], Uniform[2], Uniform[3]);
				CoarseAccumulator.Add(World->Terrain[X * 9 + Y], Color);
			}
		}
	};
	uint64 ExpectedControlPayload = ControlIndexEnd;
	for (uint32 Index = 0; Index < ControlCount; ++Index)
	{
		if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
		{
			OutError = TEXT("map load cancelled");
			return false;
		}
		uint8 Entry[20];
		if (!MattekarMapRuntimePrivate::ReadAt(*PackFile, ComponentOffset + 14ull + Index * 20ull, Entry, 20))
		{
			OutError = TEXT("ACTC index read failed");
			return false;
		}
		const uint16 Word = MattekarMapRuntimePrivate::ReadValue<uint16>(Entry);
		const uint8 Kind = Entry[2];
		const uint32 Compressed = MattekarMapRuntimePrivate::ReadValue<uint32>(Entry + 8);
		const uint64 RelativeOffset = MattekarMapRuntimePrivate::ReadValue<uint64>(Entry + 12);
		if ((bHavePrevious && Word <= PreviousWord) || !WorldRecords.Contains(Word) ||
			Entry[3] != 0 || Kind > 1 ||
			(Kind == 0 && (Compressed != 0 || RelativeOffset != 0)) ||
			(Kind == 1 && (Compressed == 0 || Compressed > MattekarMapRuntimePrivate::MaxCompressedControlBytes || RelativeOffset < ControlIndexEnd ||
				RelativeOffset != ExpectedControlPayload || RelativeOffset > ComponentBytes ||
				Compressed > ComponentBytes - RelativeOffset)))
		{
			OutError = TEXT("ACTC index entry is invalid");
			return false;
		}
		FControlEntry& Target = ControlEntries.Add(Word);
		Target.Kind = Kind;
		FMemory::Memcpy(Target.Uniform.GetData(), Entry + 4, 4);
		Target.CompressedBytes = Compressed;
		Target.AbsoluteOffset = Kind == 1 ? ComponentOffset + RelativeOffset : 0;
		MattekarMapRuntimePrivate::HashLittle16(ControlIdentityHasher, Word);
		ControlIdentityHasher.Update(&Kind, 1);
		if (Kind == 0)
		{
			ControlIdentityHasher.Update(Entry + 4, 4);
			AccumulateCoarsePalette(Word, nullptr, Entry + 4);
		}
		if (Kind == 1)
		{
			TArray<uint8> CompressedData;
			TArray<uint8> Raw;
			CompressedData.SetNumUninitialized(Compressed);
			Raw.SetNumUninitialized(MattekarMapRuntimePrivate::ControlBytes);
			if (!MattekarMapRuntimePrivate::ReadAt(*PackFile, Target.AbsoluteOffset, CompressedData.GetData(), CompressedData.Num()) ||
				!MattekarMapRuntimePrivate::InflateExact(CompressedData.GetData(), CompressedData.Num(), Raw.GetData(), Raw.Num()))
			{
				OutError = TEXT("ACTC compressed record is invalid");
				return false;
			}
			MattekarMapRuntimePrivate::HashLittle32(ControlIdentityHasher, Compressed);
			ControlIdentityHasher.Update(CompressedData.GetData(), CompressedData.Num());
			AccumulateCoarsePalette(Word, Raw.GetData(), nullptr);
			ExpectedControlPayload += Compressed;
		}
		PreviousWord = Word;
		bHavePrevious = true;
	}
	if (ExpectedControlPayload != ComponentBytes)
	{
		OutError = TEXT("ACTC component has trailing bytes");
		return false;
	}
	CoarseAccumulator.Resolve(CoarsePalette);
	OutControlCount = ControlCount;
	OutIdentityDigest = MattekarMapRuntimePrivate::FinishHex(ControlIdentityHasher);
	return true;
}

bool FMattekarMapPack::DecodePlacementComponent(
	const TUniquePtr<IFileHandle>& PackFile, uint64 ComponentOffset, uint64 ComponentBytes,
	uint32 ExpectedPlacementCount, uint32& OutBlockCount, uint64& OutPlacementTotal,
	FString& OutIdentityDigest, FString& OutError, const TAtomic<bool>* CancelRequested)
{
	// ACPL v2 table. It is optional for rendering but still fully bounded before use.
	uint8 PlacementHeader[12];
	if (!MattekarMapRuntimePrivate::ReadAt(*PackFile, ComponentOffset, PlacementHeader, 12))
	{
		OutError = TEXT("ACPL header read failed");
		return false;
	}
	const uint32 PlacementBlockCount = MattekarMapRuntimePrivate::ReadValue<uint32>(PlacementHeader + 8);
	const uint64 PlacementTableEnd = 12ull + static_cast<uint64>(PlacementBlockCount) * 14ull;
	if (PlacementBlockCount > MattekarMapRuntimePrivate::MaxLandblocks || PlacementTableEnd > ComponentBytes)
	{
		OutError = TEXT("ACPL table is invalid");
		return false;
	}
	uint64 PlacementTotal = 0;
	MattekarMapRuntimePrivate::FMapSha256 PlacementIdentityHasher;
	static constexpr ANSICHAR PlacementIdentityPrefix[] = "ACPL-NORMALIZED-RECORDS-V1";
	PlacementIdentityHasher.Update(reinterpret_cast<const uint8*>(PlacementIdentityPrefix),
		sizeof(PlacementIdentityPrefix));
	uint64 ExpectedPlacementPayload = PlacementTableEnd;
	uint16 PreviousWord = 0;
	bool bHavePrevious = false;
	for (uint32 Index = 0; Index < PlacementBlockCount; ++Index)
	{
		if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
		{
			OutError = TEXT("map load cancelled");
			return false;
		}
		uint8 Entry[14];
		if (!MattekarMapRuntimePrivate::ReadAt(*PackFile, ComponentOffset + 12ull + Index * 14ull, Entry, 14))
		{
			OutError = TEXT("ACPL table read failed");
			return false;
		}
		const uint16 Word = MattekarMapRuntimePrivate::ReadValue<uint16>(Entry);
		const uint32 Count = MattekarMapRuntimePrivate::ReadValue<uint32>(Entry + 2);
		const uint64 RelativeOffset = MattekarMapRuntimePrivate::ReadValue<uint64>(Entry + 6);
		const uint64 RecordBytes = static_cast<uint64>(Count) * 40ull;
		PlacementTotal += Count;
		if ((bHavePrevious && Word <= PreviousWord) || !WorldRecords.Contains(Word) ||
			PlacementTotal > MattekarMapRuntimePrivate::MaxPlacements || RelativeOffset != ExpectedPlacementPayload ||
			RelativeOffset > ComponentBytes || RecordBytes > ComponentBytes - RelativeOffset)
		{
			OutError = TEXT("ACPL entry is invalid");
			return false;
		}
		PlacementEntries.Add(Word, {Count, ComponentOffset + RelativeOffset});
		ExpectedPlacementPayload += RecordBytes;
		MattekarMapRuntimePrivate::HashLittle32(PlacementIdentityHasher, (static_cast<uint32>(Word) << 16) | 0xfffeu);
		MattekarMapRuntimePrivate::HashLittle32(PlacementIdentityHasher, static_cast<uint32>(RecordBytes));
		constexpr uint32 RecordsPerChunk = 4096;
		TArray<uint8> RecordChunk;
		uint32 Validated = 0;
		while (Validated < Count)
		{
			if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
			{
				OutError = TEXT("map load cancelled");
				return false;
			}
			const uint32 ChunkRecords = FMath::Min(RecordsPerChunk, Count - Validated);
			RecordChunk.SetNumUninitialized(static_cast<int32>(ChunkRecords * 40u));
			if (!MattekarMapRuntimePrivate::ReadAt(*PackFile, ComponentOffset + RelativeOffset + static_cast<uint64>(Validated) * 40ull,
				RecordChunk.GetData(), RecordChunk.Num()))
			{
				OutError = TEXT("ACPL placement payload read failed");
				return false;
			}
			PlacementIdentityHasher.Update(RecordChunk.GetData(), RecordChunk.Num());
			for (uint32 RecordIndex = 0; RecordIndex < ChunkRecords; ++RecordIndex)
			{
				const uint8* Record = RecordChunk.GetData() + RecordIndex * 40u;
				const uint32 ModelId = MattekarMapRuntimePrivate::ReadValue<uint32>(Record + 4);
				for (int32 FloatIndex = 0; FloatIndex < 8; ++FloatIndex)
				{
					if (!FMath::IsFinite(MattekarMapRuntimePrivate::ReadValue<float>(Record + 8 + FloatIndex * 4)))
					{
						OutError = TEXT("ACPL placement contains a non-finite value");
						return false;
					}
				}
				const float Scale = MattekarMapRuntimePrivate::ReadValue<float>(Record + 36);
				if ((ModelId >> 24) != 0x01 && (ModelId >> 24) != 0x02)
				{
					OutError = TEXT("ACPL placement model type is invalid");
					return false;
				}
				if (Scale <= 0.0f || Scale > 100.0f)
				{
					OutError = TEXT("ACPL placement scale is invalid");
					return false;
				}
			}
			Validated += ChunkRecords;
		}
		PreviousWord = Word;
		bHavePrevious = true;
	}
	if (PlacementTotal != ExpectedPlacementCount)
	{
		OutError = TEXT("ACPL placement count differs from the manifest");
		return false;
	}
	if (ExpectedPlacementPayload != ComponentBytes)
	{
		OutError = TEXT("ACPL component has trailing bytes");
		return false;
	}
	OutBlockCount = PlacementBlockCount;
	OutPlacementTotal = PlacementTotal;
	OutIdentityDigest = MattekarMapRuntimePrivate::FinishHex(PlacementIdentityHasher);
	return true;
}

bool FMattekarMapPack::VerifySourceIdentity(
	const FString (&RecordDigests)[4], uint32 WorldCount, uint32 ControlCount,
	uint32 PlacementBlockCount, uint64 PlacementTotal, uint32 FootprintCount, const FString& SourceSha,
	const TSharedPtr<FJsonObject>* IdentitySource, const uint64 (&ComponentBytes)[4],
	const FString (&ComponentDigests)[4], FString& OutError)
{
	const TCHAR* Ids[] = {TEXT("terrain_world"), TEXT("terrain_control"), TEXT("landblock_objects"),
		TEXT("building_footprints")};
	const FString IdentityBasis = FString::Printf(
		TEXT("{\"normalization\":\"little-endian consumed record ids and normalized payloads, version 1\",\"record_sets\":[")
		TEXT("{\"domain\":\"portal-region-and-cell-terrain\",\"record_count\":%u,\"sha256\":\"%s\"},")
		TEXT("{\"domain\":\"derived-control-records\",\"record_count\":%u,\"sha256\":\"%s\"},")
		TEXT("{\"domain\":\"cell-static-placement-records\",\"record_count\":%u,\"sha256\":\"%s\"},")
		TEXT("{\"domain\":\"building-model-footprints\",\"record_count\":%u,\"sha256\":\"%s\"}]")
		TEXT(",\"schema\":\"mattekar.map-source-identity.v1\"}\n"),
		WorldCount + 1, *RecordDigests[0], ControlCount, *RecordDigests[1],
		PlacementBlockCount, *RecordDigests[2], FootprintCount, *RecordDigests[3]);
	FTCHARToUTF8 IdentityBasisUtf8(*IdentityBasis);
	MattekarMapRuntimePrivate::FMapSha256 IdentityBasisHasher;
	IdentityBasisHasher.Update(reinterpret_cast<const uint8*>(IdentityBasisUtf8.Get()),
		IdentityBasisUtf8.Length());
	if (MattekarMapRuntimePrivate::FinishHex(IdentityBasisHasher) != SourceSha)
	{
		OutError = TEXT("map source identity does not match embedded records");
		return false;
	}

	const TSharedPtr<FJsonObject>* IdentityBasisObject = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* IdentityRecordSets = nullptr;
	if (!(*IdentitySource)->TryGetObjectField(TEXT("basis"), IdentityBasisObject) ||
		!MattekarMapRuntimePrivate::ExactString(*IdentityBasisObject, TEXT("schema"), TEXT("mattekar.map-source-identity.v1")) ||
		!MattekarMapRuntimePrivate::ExactString(*IdentityBasisObject, TEXT("normalization"),
			TEXT("little-endian consumed record ids and normalized payloads, version 1")) ||
		!(*IdentityBasisObject)->TryGetArrayField(TEXT("record_sets"), IdentityRecordSets) ||
		IdentityRecordSets == nullptr || IdentityRecordSets->Num() != 4)
	{
		OutError = TEXT("map identity normalized basis is invalid");
		return false;
	}
	const TCHAR* RecordDomains[] = {
		TEXT("portal-region-and-cell-terrain"), TEXT("derived-control-records"),
		TEXT("cell-static-placement-records"), TEXT("building-model-footprints")};
	const uint32 RecordCounts[] = {WorldCount + 1, ControlCount, PlacementBlockCount, FootprintCount};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const TSharedPtr<FJsonValue> RecordValue = (*IdentityRecordSets)[Index];
		const TSharedPtr<FJsonObject> Record = RecordValue.IsValid() ? RecordValue->AsObject() : nullptr;
		FString Digest;
		if (!MattekarMapRuntimePrivate::ExactString(Record, TEXT("domain"), RecordDomains[Index]) ||
			!MattekarMapRuntimePrivate::ExactNumber(Record, TEXT("record_count"), RecordCounts[Index]) ||
			!Record.IsValid() || !Record->TryGetStringField(TEXT("sha256"), Digest) ||
			Digest != RecordDigests[Index])
		{
			OutError = TEXT("map identity normalized record set is invalid");
			return false;
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* IdentityExports = nullptr;
	const TSharedPtr<FJsonObject>* IdentityWorld = nullptr;
	const TCHAR* ExportFiles[] = {
		TEXT("terrain_world.bin"), TEXT("terrain_control.bin"), TEXT("landblock_objects.bin"),
		TEXT("building_footprints.bin")};
	if (!(*IdentitySource)->TryGetArrayField(TEXT("exports"), IdentityExports) ||
		IdentityExports == nullptr || IdentityExports->Num() != 4 ||
		!(*IdentitySource)->TryGetObjectField(TEXT("world"), IdentityWorld) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityWorld, TEXT("landblock_min"), 0) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityWorld, TEXT("landblock_max"), 254) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityWorld, TEXT("landblock_count"), WorldCount) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityWorld, TEXT("vertex_dim"), 9) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityWorld, TEXT("cell_size_m"), 24.0) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityWorld, TEXT("control_resolution"), 128) ||
		!MattekarMapRuntimePrivate::ExactNumber(*IdentityWorld, TEXT("placement_count"), PlacementTotal))
	{
		OutError = TEXT("map identity world record is invalid");
		return false;
	}
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const TSharedPtr<FJsonValue> ExportValue = (*IdentityExports)[Index];
		const TSharedPtr<FJsonObject> Export = ExportValue.IsValid() ? ExportValue->AsObject() : nullptr;
		FString Digest;
		if (!MattekarMapRuntimePrivate::ExactString(Export, TEXT("id"), Ids[Index]) ||
			!MattekarMapRuntimePrivate::ExactString(Export, TEXT("filename"), ExportFiles[Index]) ||
			!MattekarMapRuntimePrivate::ExactNumber(Export, TEXT("bytes"), static_cast<double>(ComponentBytes[Index])) ||
			!Export.IsValid() || !Export->TryGetStringField(TEXT("sha256"), Digest) ||
			Digest != ComponentDigests[Index])
		{
			OutError = TEXT("map identity export record is invalid");
			return false;
		}
	}
	return true;
}

FString FMattekarMapPack::Describe() const
{
	return FString::Printf(TEXT("format=%d bytes=%llu landblocks=%d source=%s"),
		Format, static_cast<unsigned long long>(PackBytes), WorldRecords.Num(), *SourceIdentity);
}
