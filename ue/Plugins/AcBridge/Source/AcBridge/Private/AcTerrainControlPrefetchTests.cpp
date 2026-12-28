#include "AcBakedTerrainReader.h"
#include "AcTerrainControlPrefetch.h"
#include "AcTestScratch.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTerrainControlApproachTest,
	"Mattekar.World.Terrain.ControlApproach", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTerrainControlApproachTest::RunTest(const FString& Parameters)
{
	constexpr int32 Radius = 3;
	const auto Collect = [](uint32 Center, double X, double Y)
	{
		TSet<uint32> Words;
		FAcTerrainControlPrefetch::CollectApproachingBlocks(Center, FVector(X, Y, 0.0), 64.0, Radius, Words);
		return Words;
	};
	// Every block of the window around To that the window around From lacks.
	const auto Entering = [](int32 FromX, int32 FromY, int32 ToX, int32 ToY)
	{
		TSet<uint32> Words;
		for (int32 X = ToX - Radius; X <= ToX + Radius; ++X)
		{
			for (int32 Y = ToY - Radius; Y <= ToY + Radius; ++Y)
			{
				const bool bHeld = FMath::Abs(X - FromX) <= Radius && FMath::Abs(Y - FromY) <= Radius;
				if (!bHeld && X >= 0 && X <= 0xFF && Y >= 0 && Y <= 0xFF) { Words.Add((X << 8) | Y); }
			}
		}
		return Words;
	};
	const auto SameSet = [](const TSet<uint32>& A, const TSet<uint32>& B) { return A.Num() == B.Num() && A.Includes(B); };
	TestEqual(TEXT("The middle of a block approaches nothing"), Collect(0x8080, 96.0, 96.0).Num(), 0);
	TestTrue(TEXT("East edge"), SameSet(Collect(0x8080, 150.0, 96.0), Entering(0x80, 0x80, 0x81, 0x80)));
	TestTrue(TEXT("West edge"), SameSet(Collect(0x8080, 10.0, 96.0), Entering(0x80, 0x80, 0x7F, 0x80)));
	TestTrue(TEXT("North edge"), SameSet(Collect(0x8080, 96.0, 191.0), Entering(0x80, 0x80, 0x80, 0x81)));
	TSet<uint32> Corner = Entering(0x80, 0x80, 0x81, 0x7F);
	Corner.Append(Entering(0x80, 0x80, 0x81, 0x80));
	Corner.Append(Entering(0x80, 0x80, 0x80, 0x7F));
	TestTrue(TEXT("South-east corner"), SameSet(Collect(0x8080, 190.0, 5.0), Corner));
	TestEqual(TEXT("Nothing past the world's edge"), Collect(0x0080, 5.0, 96.0).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTerrainControlPrefetchTest,
	"Mattekar.World.Terrain.ControlPrefetch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTerrainControlPrefetchTest::RunTest(const FString& Parameters)
{
	constexpr int32 Resolution = 16, Padding = 10, PlaneBytes = Resolution * Resolution * 2;
	const FString Path = FPaths::CreateTempFilename(*AcTestScratch::Dir(), TEXT("AcControlPrefetch"), TEXT(".bin"));
	FAcBakedTerrainReader Reader;
	Reader.WorldControlRes = Resolution;
	Reader.WorldControlBytesPerTexel = 2;
	// A 6x6 patch of blocks, each with its own planes, beside uniform ground.
	TArray<uint8> Blob;
	for (uint32 X = 0x40; X < 0x46; ++X)
	{
		for (uint32 Y = 0x40; Y < 0x46; ++Y)
		{
			TArray<uint8> Raw;
			Raw.SetNumUninitialized(PlaneBytes * 2);
			for (int32 Index = 0; Index < Raw.Num(); ++Index)
			{
				Raw[Index] = static_cast<uint8>(Index < PlaneBytes ? (X * 5 + Y * 3 + Index / 32) % 33 : (X * 31 + Y * 17 + Index * 7) % 256);
			}
			int32 CompressedBytes = FCompression::CompressMemoryBound(NAME_Zlib, Raw.Num());
			const int64 Offset = Blob.AddUninitialized(CompressedBytes);
			if (!TestTrue(TEXT("Compress a block"), FCompression::CompressMemory(NAME_Zlib, Blob.GetData() + Offset, CompressedBytes, Raw.GetData(), Raw.Num())))
			{
				return false;
			}
			Blob.SetNum(Offset + CompressedBytes);
			FAcBakedTerrainReader::FAcControlV3Entry& Entry = Reader.WorldControlV3.Add((X << 8) | Y);
			Entry.Kind = 1;
			Entry.Offset = Offset;
			Entry.CompLen = CompressedBytes;
		}
	}
	const uint8 Grass[4] = { 1, 1, 0, 255 };
	for (uint32 X = 0x50; X < 0x53; ++X)
	{
		for (uint32 Y = 0x50; Y < 0x53; ++Y)
		{
			FMemory::Memcpy(Reader.WorldControlV3.Add((X << 8) | Y).Uniform, Grass, 4);
		}
	}
	if (!TestTrue(TEXT("Write the blob"), FFileHelper::SaveArrayToFile(Blob, *Path)))
	{
		return false;
	}
	Reader.WorldControlFile.Reset(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	FAcTerrainControlPrefetch& Prefetch = Reader.ControlPrefetch;

	const auto TestSame = [this](const TCHAR* What, const FAcTerrainControlPlanes& A, const FAcTerrainControlPlanes& B)
	{
		TestTrue(What, A.TextureSize == B.TextureSize && A.IdxRgba == B.IdxRgba && A.WtRgba == B.WtRgba &&
			A.bPadded == B.bPadded && A.bHasRoad == B.bHasRoad && A.bShowsObsidian == B.bShowsObsidian && A.Idx == B.Idx && A.Wt == B.Wt &&
			A.Resolution == B.Resolution && A.PaddedIdx == B.PaddedIdx);
	};
	TArray<uint32> Words;
	Reader.WorldControlV3.GetKeys(Words);
	for (const uint32 Word : Words) { Prefetch.Request(Word, Padding, (Word & 1) != 0); }
	TestEqual(TEXT("Each block is prepared once"), Prefetch.Num(), Words.Num());
	TestFalse(TEXT("A block nobody asked for is not ready"), Prefetch.IsReady(0x1111));
	const double GiveUp = FPlatformTime::Seconds() + 30.0;
	while (!Prefetch.IsReady(Words[0]) && FPlatformTime::Seconds() < GiveUp) { FPlatformProcess::Sleep(0.001f); }
	TestTrue(TEXT("One a worker has prepared is"), Prefetch.IsReady(Words[0]));
	// While the workers read, the game thread reads through the same file.
	for (const uint32 Word : Words)
	{
		const FAcTerrainControlPlanes Direct = FAcTerrainControlPrefetch::Build(Reader, Word, Padding, (Word & 1) != 0);
		TestSame(TEXT("A prepared block matches one built in place"), Prefetch.Take(Word, Padding, (Word & 1) != 0), Direct);
	}
	TestEqual(TEXT("A taken block is forgotten"), Prefetch.Num(), 0);
	TestEqual(TEXT("Scratch buffers trim to zero once the burst drains"), Prefetch.GetCachedScratchBytes(), SIZE_T(0));

	// Reusing one FAcControlReadScratch across multiple blocks matches fresh reads byte-for-byte.
	{
		FAcControlReadScratch ReadScratch;
		TArray<uint8> ReusedIdx, ReusedWt;
		bool bSameReads = true;
		for (const uint32 Word : Words)
		{
			TArray<uint8> FreshIdx, FreshWt;
			const bool bFresh = Reader.ReadControlPlanes(Word, FreshIdx, FreshWt);
			const bool bReused = Reader.ReadControlPlanes(Word, ReusedIdx, ReusedWt, ReadScratch);
			bSameReads &= (bFresh == bReused) && (FreshIdx == ReusedIdx) && (FreshWt == ReusedWt);
		}
		TestTrue(TEXT("Reused control read scratch matches fresh reads"), bSameReads);
	}

	const FAcTerrainControlPlanes Inner = Prefetch.Take(0x4343, Padding, true);
	const int32 Size = Resolution + 2 * Padding;
	TArray<uint8> EastIdx, EastWt;
	TestTrue(TEXT("The neighbour reads"), Reader.ReadControlPlanes(0x4443, EastIdx, EastWt));
	TestEqual(TEXT("Padded size"), Inner.TextureSize, Size);
	TestEqual(TEXT("The gutter holds the neighbour's texels"),
		int32(Inner.PaddedIdx[(Padding * Size + Padding + Resolution) * 2]), int32(EastIdx[0]));
	TestEqual(TEXT("The texture keeps the type index"),
		int32(Inner.IdxRgba[(Padding * Size + Padding) * 4]), int32(Inner.Idx[0]));
	const FAcTerrainControlPlanes Uniform = Prefetch.Take(0x5151, Padding, false);
	TestEqual(TEXT("Uniform ground is one texel"), Uniform.TextureSize, 1);
	TestFalse(TEXT("Uniform ground has no gutter"), Uniform.bPadded);
	TestFalse(TEXT("Grass away from the plains takes the common ground"), Uniform.bShowsObsidian);
	TestEqual(TEXT("A block without a record has no textures"), Prefetch.Take(0x1010, Padding, false).TextureSize, 0);

	// A hold that begins while background workers still prepare its blocks (#10122).
	for (const uint32 Word : Words) { Prefetch.Request(Word, Padding, true); }
	for (const uint32 Word : Words) { Prefetch.Request(Word, Padding, true, true); }
	TestEqual(TEXT("A held block is still one block"), Prefetch.Num(), Words.Num());
	for (const uint32 Word : Words)
	{
		TestSame(TEXT("A held block matches one built in place"), Prefetch.Take(Word, Padding, true),
			FAcTerrainControlPrefetch::Build(Reader, Word, Padding, true));
	}
	TestEqual(TEXT("A taken held block is forgotten"), Prefetch.Num(), 0);

	Prefetch.Request(0x4141, Padding, false);
	Prefetch.Request(0x4242, Padding, false);
	Prefetch.Request(0x4242, Padding, false, true);
	Prefetch.Reset();
	TestEqual(TEXT("Reset forgets the blocks being prepared"), Prefetch.Num(), 0);
	Reader.CloseRuntimeTerrainFiles();
	TestTrue(TEXT("Nothing holds the blob after closing"), IFileManager::Get().Delete(*Path));
	return true;
}
#endif
