#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarMeshRepresentation.h"

#include "DistanceFieldAtlas.h"
#include "HAL/FileManager.h"
#include "MeshCardBuild.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PixelFormat.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace
{
	using namespace MattekarMeshRepresentation;

	FMeshRepCacheFile MakeCacheFile(int64 Bytes, int32 AgeMinutes)
	{
		FMeshRepCacheFile File;
		File.Bytes = Bytes;
		File.LastUsed = FDateTime(2026, 9, 2) - FTimespan::FromMinutes(AgeMinutes);
		return File;
	}

	// Redirects the cache to a scratch directory for the test's lifetime and wipes it both ways.
	struct FScopedTestCacheDirectory
	{
		FString Directory;

		FScopedTestCacheDirectory()
			: Directory(FPaths::ProjectIntermediateDir() / TEXT("AcMeshRepCacheTest"))
		{
			IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/ false, /*Tree*/ true);
			SetMeshRepresentationDiskCacheDirectoryOverride(Directory);
		}

		~FScopedTestCacheDirectory()
		{
			SetMeshRepresentationDiskCacheDirectoryOverride(FString());
			IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/ false, /*Tree*/ true);
		}

		FString FilePath(uint64 GeometryHash) const
		{
			return Directory / FString::Printf(TEXT("%016llx.mkrep"), GeometryHash);
		}

		int64 FileSize(uint64 GeometryHash) const
		{
			return IFileManager::Get().FileSize(*FilePath(GeometryHash));
		}

		// The raw (pre-compression) payload size recorded in the file header:
		// magic u32, version u32, checksum u64, raw size i64.
		int64 RawPayloadBytes(uint64 GeometryHash) const
		{
			TArray<uint8> Bytes;
			if (!FFileHelper::LoadFileToArray(Bytes, *FilePath(GeometryHash)))
			{
				return -1;
			}
			FMemoryReader Ar(Bytes);
			uint32 Magic = 0;
			uint32 Version = 0;
			uint64 Checksum = 0;
			int64 RawBytes = 0;
			Ar << Magic << Version << Checksum << RawBytes;
			return RawBytes;
		}

		static constexpr int64 HeaderBytes =
			sizeof(uint32) + sizeof(uint32) + sizeof(uint64) + sizeof(int64);
	};

	FCardRepresentationData MakeCards(int32 CardCount)
	{
		FCardRepresentationData Data;
		FMeshCardsBuildData& Build = Data.MeshCardsBuildData;
		Build.Bounds = FBox(FVector(-100.0, -200.0, -300.0), FVector(100.0, 200.0, 300.0));
		Build.bMostlyTwoSided = true;
		for (int32 CardIndex = 0; CardIndex < CardCount; ++CardIndex)
		{
			FLumenCardBuildData& Card = Build.CardBuildData.AddDefaulted_GetRef();
			Card.OBB.AxisX = FVector3f(1.0f, 0.0f, 0.0f);
			Card.OBB.AxisY = FVector3f(0.0f, 1.0f, 0.0f);
			Card.OBB.AxisZ = FVector3f(0.0f, 0.0f, 1.0f);
			Card.OBB.Origin = FVector3f(static_cast<float>(CardIndex) * 10.0f, 5.0f, -5.0f);
			Card.OBB.Extent = FVector3f(50.0f, 40.0f, 1.0f);
			Card.AxisAlignedDirectionIndex = static_cast<uint8>(CardIndex % 6);
		}
		return Data;
	}

	// A structurally valid volume in the builder's layout: a 1x1x1 indirection table per mip,
	// one brick in mip 0 (streamed), none in the middle mips, one in the always-loaded last mip.
	// Byte patterns are runs so the compressed file is measurably smaller than the raw payload.
	void MakeDistanceField(FDistanceFieldVolumeData& Data, TArray<uint8>& OutStreamable)
	{
		const int32 BrickBytes = DistanceField::BrickSize * DistanceField::BrickSize
			* DistanceField::BrickSize
			* GPixelFormats[DistanceField::DistanceFieldFormat].BlockBytes;
		Data.LocalSpaceMeshBounds = FBox3f(FVector3f(-1.0f, -2.0f, -3.0f), FVector3f(4.0f, 5.0f, 6.0f));
		Data.bMostlyTwoSided = true;
		uint32 Offset = 0;
		for (int32 MipIndex = 0; MipIndex < DistanceField::NumMips; ++MipIndex)
		{
			FSparseDistanceFieldMip& Mip = Data.Mips[MipIndex];
			Mip.IndirectionDimensions = FInt32Vector(1, 1, 1);
			Mip.VolumeToVirtualUVScale = FVector3f(1.0f, 1.0f, 1.0f);
			Mip.VolumeToVirtualUVAdd = FVector3f(0.0f, 0.0f, 0.0f);
			Mip.DistanceFieldToVolumeScaleBias = FVector2f(1.0f, 0.0f);
			const bool bLast = MipIndex == DistanceField::NumMips - 1;
			Mip.NumDistanceFieldBricks = (MipIndex == 0 || bLast) ? 1 : 0;
			if (!bLast)
			{
				Mip.BulkOffset = Offset;
				Mip.BulkSize = sizeof(uint32) + Mip.NumDistanceFieldBricks * BrickBytes;
				Offset += Mip.BulkSize;
			}
		}
		OutStreamable.SetNumUninitialized(Offset);
		for (int32 Index = 0; Index < OutStreamable.Num(); ++Index)
		{
			OutStreamable[Index] = static_cast<uint8>((Index / 16) & 0xFF);
		}
		Data.AlwaysLoadedMip.SetNumUninitialized(sizeof(uint32) + BrickBytes);
		for (int32 Index = 0; Index < Data.AlwaysLoadedMip.Num(); ++Index)
		{
			Data.AlwaysLoadedMip[Index] = static_cast<uint8>((Index / 8) & 0xFF);
		}
		Data.StreamableMips.Lock(LOCK_READ_WRITE);
		uint8* Ptr = static_cast<uint8*>(Data.StreamableMips.Realloc(OutStreamable.Num()));
		FMemory::Memcpy(Ptr, OutStreamable.GetData(), OutStreamable.Num());
		Data.StreamableMips.Unlock();
		Data.StreamableMips.SetBulkDataFlags(BULKDATA_Force_NOT_InlinePayload);
	}

	TArray<uint8> ReadStreamable(const FDistanceFieldVolumeData& Data)
	{
		TArray<uint8> Bytes;
		const int64 PayloadBytes = Data.StreamableMips.GetBulkDataSize();
		Bytes.SetNumUninitialized(PayloadBytes);
		if (PayloadBytes > 0)
		{
			const void* Payload = Data.StreamableMips.LockReadOnly();
			FMemory::Memcpy(Bytes.GetData(), Payload, PayloadBytes);
			Data.StreamableMips.Unlock();
		}
		return Bytes;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkRepresentationDiskCacheEvictionSelectionTest,
	"Mattekar.MeshRepresentation.DiskCache.EvictionSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMkRepresentationDiskCacheEvictionSelectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Newest first in the input so the policy must actually order by recency, not by index.
	TArray<FMeshRepCacheFile> Files;
	Files.Add(MakeCacheFile(100, /*AgeMinutes*/ 1));
	Files.Add(MakeCacheFile(300, /*AgeMinutes*/ 30));
	Files.Add(MakeCacheFile(200, /*AgeMinutes*/ 10));
	Files.Add(MakeCacheFile(400, /*AgeMinutes*/ 60));

	TestTrue(TEXT("Nothing is evicted when the total already fits"),
		SelectMeshRepCacheEvictions(Files, 5000).IsEmpty());
	TestTrue(TEXT("Nothing is evicted at exactly the target"),
		SelectMeshRepCacheEvictions(Files, 1000).IsEmpty());

	const TArray<int32> Down = SelectMeshRepCacheEvictions(Files, 350);
	TestEqual(TEXT("Oldest files go first until the total fits"), Down, TArray<int32>({ 3, 1 }));

	const TArray<int32> All = SelectMeshRepCacheEvictions(Files, 0);
	TestEqual(TEXT("A zero target evicts everything, oldest first"),
		All, TArray<int32>({ 3, 1, 2, 0 }));

	TArray<FMeshRepCacheFile> Ties;
	Ties.Add(MakeCacheFile(10, 5));
	Ties.Add(MakeCacheFile(10, 5));
	Ties.Add(MakeCacheFile(10, 5));
	TestEqual(TEXT("Equal recency falls back to index order"),
		SelectMeshRepCacheEvictions(Ties, 10), TArray<int32>({ 0, 1 }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkDistanceFieldCompressedInMemoryTest,
	"Mattekar.MeshRepresentation.CompressedInMemory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMkDistanceFieldCompressedInMemoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FDistanceFieldVolumeData Data;
	TArray<uint8> Streamable;
	MakeDistanceField(Data, Streamable);
	if (!TestTrue(TEXT("The streamed mips compress"), Data.CompressStreamableMips()))
	{
		return false;
	}
	TestEqual(TEXT("The full-size copy is released"), Data.StreamableMips.GetBulkDataSize(), static_cast<int64>(0));
	TestFalse(TEXT("A compressed field does not compress again"), Data.CompressStreamableMips());

	// The renderer may still unpack after the mesh is gone, so read through the shared part only.
	const TSharedPtr<const FDistanceFieldCompressedMips, ESPMode::ThreadSafe> Compressed = Data.CompressedStreamableMips;
	for (int32 MipIndex = 0; MipIndex < DistanceField::NumMips - 1; ++MipIndex)
	{
		const FSparseDistanceFieldMip& Mip = Data.Mips[MipIndex];
		TArray<uint8> Unpacked;
		Unpacked.SetNumZeroed(Mip.BulkSize);
		TestTrue(TEXT("The mip unpacks"), Compressed->Unpack(MipIndex, Unpacked));
		TestTrue(TEXT("The mip is the same bytes as before"),
			FMemory::Memcmp(Unpacked.GetData(), Streamable.GetData() + Mip.BulkOffset, Mip.BulkSize) == 0);
	}

	FDistanceFieldCompressedMips Damaged = *Compressed;
	Damaged.Mips[0].SetNum(Damaged.Mips[0].Num() / 2);
	TArray<uint8> Unpacked;
	Unpacked.SetNumZeroed(Data.Mips[0].BulkSize);
	TestFalse(TEXT("Damaged data is reported, not used"), Damaged.Unpack(0, Unpacked));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkRepresentationDiskCacheHashCardDirectionMaskTest,
	"Mattekar.MeshRepresentation.DiskCache.HashCardDirectionMask",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMkRepresentationDiskCacheHashCardDirectionMaskTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Issue #1177: the card-direction mask is a build input, so a restricted mask must key a
	// different cache entry -- but the full default must hash exactly as it did before the
	// mask existed, so nothing outside the restricted corpus regenerates.
	using namespace MattekarMeshRepresentation;
	const TArray<FVector3f> Positions = {
		FVector3f(0.0f, 0.0f, 0.0f), FVector3f(100.0f, 0.0f, 0.0f), FVector3f(0.0f, 100.0f, 0.0f) };
	const TArray<uint32> Indices = { 0, 1, 2 };
	FRuntimeMeshGeometry Full;
	Full.Positions = Positions;
	Full.Indices = Indices;
	Full.bGenerateAsIfTwoSided = true;
	FRuntimeMeshGeometry Implicit = Full; // never assigned a mask: the struct default
	FRuntimeMeshGeometry Explicit = Full;
	Explicit.CardDirectionMask = CardDirectionsAll;
	FRuntimeMeshGeometry NoDown = Full;
	NoDown.CardDirectionMask = static_cast<uint8>(CardDirectionsAll & ~CardDirectionNegZ);
	FRuntimeMeshGeometry OnlyUp = Full;
	OnlyUp.CardDirectionMask = CardDirectionPosZ;

	const uint64 HashImplicit = ComputeMeshRepresentationHash(Implicit, 1.0f);
	const uint64 HashExplicit = ComputeMeshRepresentationHash(Explicit, 1.0f);
	const uint64 HashNoDown = ComputeMeshRepresentationHash(NoDown, 1.0f);
	const uint64 HashOnlyUp = ComputeMeshRepresentationHash(OnlyUp, 1.0f);
	TestEqual(TEXT("The full mask (default) hashes like an explicit full mask"), HashImplicit, HashExplicit);
	TestNotEqual(TEXT("Dropping the downward card keys a different entry"), HashNoDown, HashImplicit);
	TestNotEqual(TEXT("Different restricted masks key different entries"), HashOnlyUp, HashNoDown);
	// Bits above the six directions are not a build input.
	FRuntimeMeshGeometry Junk = NoDown;
	Junk.CardDirectionMask = static_cast<uint8>(NoDown.CardDirectionMask | 0xC0);
	TestEqual(TEXT("Bits outside the six directions do not change the hash"),
		ComputeMeshRepresentationHash(Junk, 1.0f), HashNoDown);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkRepresentationDiskCacheRoundTripTest,
	"Mattekar.MeshRepresentation.DiskCache.RoundTripCompressedAndCapped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMkRepresentationDiskCacheRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FScopedTestCacheDirectory Cache;
	IFileManager& FileManager = IFileManager::Get();
	constexpr uint64 HashA = 0x00c0ffee00000001ull;
	constexpr uint64 HashB = 0x00c0ffee00000002ull;
	constexpr uint64 HashC = 0x00c0ffee00000003ull;

	// Cards-only store, then a DF-only store of the same hash merges with the cards on disk.
	const FCardRepresentationData Cards = MakeCards(2);
	TestTrue(TEXT("Cards-only store succeeds"),
		StoreMeshRepresentationToDisk(HashA, nullptr, &Cards));
	{
		FDistanceFieldVolumeData LoadedDf;
		FCardRepresentationData LoadedCards;
		const FMeshRepDiskCacheLoad Loaded =
			LoadMeshRepresentationFromDisk(HashA, &LoadedDf, &LoadedCards);
		TestFalse(TEXT("No distance field yet"), Loaded.bDistanceField);
		TestTrue(TEXT("Cards load back"), Loaded.bCards);
		TestEqual(TEXT("Card count survives"),
			LoadedCards.MeshCardsBuildData.CardBuildData.Num(), 2);
		if (LoadedCards.MeshCardsBuildData.CardBuildData.Num() == 2)
		{
			TestEqual(TEXT("Card origin survives"),
				LoadedCards.MeshCardsBuildData.CardBuildData[1].OBB.Origin,
				FVector3f(10.0f, 5.0f, -5.0f));
			TestEqual(TEXT("Card axis index survives"),
				static_cast<int32>(
					LoadedCards.MeshCardsBuildData.CardBuildData[1].AxisAlignedDirectionIndex), 1);
		}
		TestEqual(TEXT("Card bounds survive"),
			LoadedCards.MeshCardsBuildData.Bounds.Max, FVector(100.0, 200.0, 300.0));
	}

	FDistanceFieldVolumeData Df;
	TArray<uint8> Streamable;
	MakeDistanceField(Df, Streamable);
	TestTrue(TEXT("DF-only store succeeds"),
		StoreMeshRepresentationToDisk(HashA, &Df, nullptr));
	{
		FDistanceFieldVolumeData LoadedDf;
		FCardRepresentationData LoadedCards;
		const FMeshRepDiskCacheLoad Loaded =
			LoadMeshRepresentationFromDisk(HashA, &LoadedDf, &LoadedCards);
		TestTrue(TEXT("Distance field loads back"), Loaded.bDistanceField);
		TestTrue(TEXT("Cards were merged, not discarded"), Loaded.bCards);
		TestEqual(TEXT("DF bounds survive"), LoadedDf.LocalSpaceMeshBounds.Max,
			FVector3f(4.0f, 5.0f, 6.0f));
		TestTrue(TEXT("DF two-sided flag survives"), LoadedDf.bMostlyTwoSided);
		TestEqual(TEXT("Mip 0 brick count survives"), LoadedDf.Mips[0].NumDistanceFieldBricks, 1);
		TestEqual(TEXT("Always-loaded mip bytes survive"), LoadedDf.AlwaysLoadedMip,
			Df.AlwaysLoadedMip);
		TestEqual(TEXT("Streamed mip bytes survive"), ReadStreamable(LoadedDf), Streamable);
		// Exact comparison: the stored (compressed) payload against the raw serialized payload
		// size the header records, which must at least cover the DF byte arrays.
		const int64 RawPayloadBytes = Cache.RawPayloadBytes(HashA);
		const int64 StoredPayloadBytes =
			Cache.FileSize(HashA) - FScopedTestCacheDirectory::HeaderBytes;
		TestTrue(TEXT("The header records a raw payload covering the DF byte arrays"),
			RawPayloadBytes >= Df.AlwaysLoadedMip.Num() + Streamable.Num());
		TestTrue(TEXT("The stored payload is smaller than the raw payload (compressed on disk)"),
			StoredPayloadBytes < RawPayloadBytes);
	}

	// A file in a previous format is deleted on sight, not just skipped.
	{
		TArray<uint8> Stale;
		FMemoryWriter Ar(Stale);
		uint32 Magic = 0x4D4B5250;
		uint32 Version = 2;
		uint64 Checksum = 0;
		int64 RawBytes = 0;
		Ar << Magic << Version << Checksum << RawBytes;
		TestTrue(TEXT("Stale-format fixture written"),
			FFileHelper::SaveArrayToFile(Stale, *Cache.FilePath(HashB)));
		FCardRepresentationData LoadedCards;
		TestFalse(TEXT("A stale-format file misses"),
			LoadMeshRepresentationFromDisk(HashB, nullptr, &LoadedCards).bCards);
		TestFalse(TEXT("The stale-format file is gone"),
			FileManager.FileExists(*Cache.FilePath(HashB)));
	}

	// Cap enforcement evicts least recently used first and leaves the newest alone.
	TestTrue(TEXT("Second cards store"), StoreMeshRepresentationToDisk(HashB, nullptr, &Cards));
	TestTrue(TEXT("Third cards store"), StoreMeshRepresentationToDisk(HashC, nullptr, &Cards));
	const FDateTime Now = FDateTime::UtcNow();
	FileManager.SetTimeStamp(*Cache.FilePath(HashA), Now - FTimespan::FromHours(3.0));
	FileManager.SetTimeStamp(*Cache.FilePath(HashB), Now - FTimespan::FromHours(2.0));
	FileManager.SetTimeStamp(*Cache.FilePath(HashC), Now - FTimespan::FromHours(1.0));
	const int64 BytesA = Cache.FileSize(HashA);
	const int64 BytesB = Cache.FileSize(HashB);
	const int64 BytesC = Cache.FileSize(HashC);
	const int64 TotalBytes = BytesA + BytesB + BytesC;
	TestEqual(TEXT("Under the cap nothing is deleted"),
		EnforceMeshRepresentationDiskCacheCap(TotalBytes), 0);
	TestEqual(TEXT("An unbounded cap deletes nothing"),
		EnforceMeshRepresentationDiskCacheCap(0), 0);
	// Just over the cap. The policy drains to 7/8 of the cap (integer: cap / 8 * 7); establish
	// here that the oldest file alone gets there, so exactly one eviction is the right answer
	// whatever sizes Oodle produced.
	const int64 Cap1 = TotalBytes - 1;
	const int64 Target1 = Cap1 / 8 * 7;
	TestTrue(TEXT("Fixture: the two newest files fit the first target"), BytesB + BytesC <= Target1);
	TestEqual(TEXT("Over the cap the least recently used file is evicted"),
		EnforceMeshRepresentationDiskCacheCap(Cap1), 1);
	TestFalse(TEXT("Oldest file evicted"), FileManager.FileExists(*Cache.FilePath(HashA)));
	TestTrue(TEXT("Middle file kept"), FileManager.FileExists(*Cache.FilePath(HashB)));
	TestTrue(TEXT("Newest file kept"), FileManager.FileExists(*Cache.FilePath(HashC)));
	TestEqual(TEXT("Post-eviction total is the two survivors"),
		Cache.FileSize(HashB) + Cache.FileSize(HashC), BytesB + BytesC);
	FCardRepresentationData Survivor;
	TestTrue(TEXT("A surviving entry still loads"),
		LoadMeshRepresentationFromDisk(HashC, nullptr, &Survivor).bCards);
	// A cap below a single file forces multiple evictions: B (older) then C.
	const int64 Cap2 = BytesC - 1;
	TestTrue(TEXT("Fixture: the newest file alone exceeds the second target"),
		BytesC > Cap2 / 8 * 7);
	TestEqual(TEXT("A cap below one file evicts both survivors"),
		EnforceMeshRepresentationDiskCacheCap(Cap2), 2);
	TestFalse(TEXT("Middle file evicted"), FileManager.FileExists(*Cache.FilePath(HashB)));
	TestFalse(TEXT("Newest file evicted"), FileManager.FileExists(*Cache.FilePath(HashC)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkRepresentationDiskCacheShippedTierTest,
	"Mattekar.MeshRepresentation.DiskCache.ShippedTierReadOnlyFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMkRepresentationDiskCacheShippedTierTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Issue #1182: a read-only shipped tier sits below the local one. A local miss falls through
	// to it, a hit there writes nothing and touches nothing, a local file wins when both exist,
	// and a damaged shipped file is a miss -- never a delete.
	IFileManager& FileManager = IFileManager::Get();
	const FString ShippedDirectory = FPaths::ProjectIntermediateDir() / TEXT("AcMeshRepShippedTest");
	FileManager.DeleteDirectory(*ShippedDirectory, /*RequireExists*/ false, /*Tree*/ true);
	constexpr uint64 HashShipped = 0x00c0ffee00000011ull;
	constexpr uint64 HashBoth = 0x00c0ffee00000012ull;
	constexpr uint64 HashDamaged = 0x00c0ffee00000013ull;
	const FCardRepresentationData ShippedCards = MakeCards(3);
	const FCardRepresentationData LocalCards = MakeCards(1);

	// Author the shipped directory through the ordinary store path (what the precompute
	// commandlet does), then hand it to the shipped tier.
	{
		FScopedTestCacheDirectory Author;
		SetMeshRepresentationDiskCacheDirectoryOverride(ShippedDirectory);
		TestTrue(TEXT("Shipped fixture A stored"),
			StoreMeshRepresentationToDisk(HashShipped, nullptr, &ShippedCards));
		TestTrue(TEXT("Shipped fixture B stored"),
			StoreMeshRepresentationToDisk(HashBoth, nullptr, &ShippedCards));
		TestTrue(TEXT("Shipped fixture C stored"),
			StoreMeshRepresentationToDisk(HashDamaged, nullptr, &ShippedCards));
		SetMeshRepresentationDiskCacheDirectoryOverride(Author.Directory);
	}
	const FString DamagedPath = ShippedDirectory / FString::Printf(TEXT("%016llx.mkrep"), HashDamaged);
	{
		TArray<uint8> Bytes;
		TestTrue(TEXT("Damaged fixture read"), FFileHelper::LoadFileToArray(Bytes, *DamagedPath));
		if (Bytes.Num() > FScopedTestCacheDirectory::HeaderBytes)
		{
			Bytes.Last() ^= 0xFF; // flip a payload byte: the checksum no longer matches
		}
		TestTrue(TEXT("Damaged fixture written"), FFileHelper::SaveArrayToFile(Bytes, *DamagedPath));
	}

	FScopedTestCacheDirectory Local;
	SetMeshRepresentationShippedCacheDirectoryOverride(ShippedDirectory);
	TestEqual(TEXT("The override is what the shipped tier reads"),
		GetMeshRepresentationShippedCacheDirectory(), ShippedDirectory);
	const FString ShippedPath = ShippedDirectory / FString::Printf(TEXT("%016llx.mkrep"), HashShipped);
	const FDateTime ShippedStamp = FileManager.GetTimeStamp(*ShippedPath);
	{
		FCardRepresentationData Loaded;
		const FMeshRepDiskCacheLoad Hit = LoadMeshRepresentationFromDisk(HashShipped, nullptr, &Loaded);
		TestTrue(TEXT("A local miss falls through to the shipped tier"), Hit.bCards);
		TestTrue(TEXT("The hit is reported as shipped"), Hit.bFromShippedTier);
		TestEqual(TEXT("Shipped payload survives"), Loaded.MeshCardsBuildData.CardBuildData.Num(), 3);
		TestFalse(TEXT("A shipped hit writes nothing locally"),
			FileManager.FileExists(*Local.FilePath(HashShipped)));
		TestEqual(TEXT("A shipped hit refreshes no timestamp"),
			FileManager.GetTimeStamp(*ShippedPath), ShippedStamp);
	}
	{
		// A local entry shadows the shipped one.
		TestTrue(TEXT("Local store"), StoreMeshRepresentationToDisk(HashBoth, nullptr, &LocalCards));
		FCardRepresentationData Loaded;
		const FMeshRepDiskCacheLoad Hit = LoadMeshRepresentationFromDisk(HashBoth, nullptr, &Loaded);
		TestTrue(TEXT("Local hit"), Hit.bCards);
		TestFalse(TEXT("Local wins over shipped"), Hit.bFromShippedTier);
		TestEqual(TEXT("Local payload served"), Loaded.MeshCardsBuildData.CardBuildData.Num(), 1);
	}
	{
		// A store that carries only the part the shipped tier lacks merges with the shipped
		// part, so the local file converges on the union.
		FDistanceFieldVolumeData Df;
		TArray<uint8> Streamable;
		MakeDistanceField(Df, Streamable);
		TestTrue(TEXT("DF-only local store over a shipped cards entry"),
			StoreMeshRepresentationToDisk(HashShipped, &Df, nullptr));
		FDistanceFieldVolumeData LoadedDf;
		FCardRepresentationData LoadedCards;
		const FMeshRepDiskCacheLoad Hit =
			LoadMeshRepresentationFromDisk(HashShipped, &LoadedDf, &LoadedCards);
		TestTrue(TEXT("Merged DF loads locally"), Hit.bDistanceField);
		TestTrue(TEXT("Shipped cards were merged into the local file"), Hit.bCards);
		TestFalse(TEXT("The merged entry is local"), Hit.bFromShippedTier);
		TestEqual(TEXT("Merged cards are the shipped ones"),
			LoadedCards.MeshCardsBuildData.CardBuildData.Num(), 3);
	}
	{
		FCardRepresentationData Loaded;
		TestFalse(TEXT("A damaged shipped file misses"),
			LoadMeshRepresentationFromDisk(HashDamaged, nullptr, &Loaded).bCards);
		TestTrue(TEXT("A damaged shipped file is never deleted"), FileManager.FileExists(*DamagedPath));
	}
	// Cap enforcement never scans the shipped tier: the two local files (HashBoth, and the
	// merged HashShipped) go; the shipped directory is untouched.
	TestEqual(TEXT("The cap sees only local files"), EnforceMeshRepresentationDiskCacheCap(1), 2);
	TestTrue(TEXT("Shipped files survive eviction"), FileManager.FileExists(*ShippedPath));

	SetMeshRepresentationShippedCacheDirectoryOverride(FString());
	FileManager.DeleteDirectory(*ShippedDirectory, /*RequireExists*/ false, /*Tree*/ true);
	return true;
}

#endif
