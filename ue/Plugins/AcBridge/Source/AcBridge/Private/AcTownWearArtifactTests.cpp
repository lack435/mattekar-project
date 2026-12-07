#if WITH_DEV_AUTOMATION_TESTS
#include "AcTownWearArtifact.h"
#include "AcBiomeArtifactBinary.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

THIRD_PARTY_INCLUDES_START
#include "zlib.h"
THIRD_PARTY_INCLUDES_END

namespace AcTownWearTestPrivate
{
constexpr uint32 Directory = 28 + 7 * 32 + 32;
constexpr uint32 Payload = Directory + 40;

void Put(TArray<uint8>& Data, uint32 Offset, uint64 Value, uint32 Count)
{
	for (uint32 Index = 0; Index < Count; ++Index) { Data[Offset + Index] = uint8(Value >> (Index * 8)); }
}

void RepairHash(TArray<uint8>& Data)
{
	const auto Hash = AcBiomeDressingArtifactPrivate::HashBytes(Data.GetData() + Directory, Data.Num() - Directory);
	FMemory::Memcpy(Data.GetData() + Directory - 32, Hash.Bytes.GetData(), 32);
}

TArray<uint8> Fixture(int32 RawSize = 65536)
{
	TArray<uint8> Raw;
	Raw.SetNumUninitialized(RawSize);
	for (int32 Index = 0; Index < RawSize; ++Index)
	{
		Raw[Index] = Index / 256 < 128 ? (Index % 256 < 128 ? 64 : 128) : 192;
	}
	uLongf CompressedSize = compressBound(Raw.Num());
	TArray<uint8> Compressed;
	Compressed.SetNumUninitialized(CompressedSize);
	check(compress2(Compressed.GetData(), &CompressedSize, Raw.GetData(), Raw.Num(), 9) == Z_OK);
	Compressed.SetNum(CompressedSize);
	TArray<uint8> Data;
	Data.SetNumZeroed(Payload);
	FMemory::Memcpy(Data.GetData(), "ACBW", 4);
	Put(Data, 4, 2, 4); Put(Data, 8, 256, 2); Put(Data, 10, 75, 2); Put(Data, 12, 2, 4);
	Put(Data, 16, 1, 4); Put(Data, 20, 2, 4); Data[24] = 128;
	for (uint32 Input = 0; Input < 7; ++Input)
	{
		FMemory::Memset(Data.GetData() + 28 + Input * 32, Input + 1, 32);
	}
	Put(Data, Directory, 0xA9B4, 2); Data[Directory + 2] = 1;
	Put(Data, Directory + 4, Compressed.Num(), 4); Put(Data, Directory + 8, 65536, 4);
	Put(Data, Directory + 12, Payload, 8);
	Put(Data, Directory + 20, 0xA9B5, 2); Data[Directory + 23] = 2;
	Data.Append(Compressed);
	RepairHash(Data);
	return Data;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownWearCodecTest, "AcBridge.Biome.TownWear.Codec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTownWearCodecTest::RunTest(const FString&)
{
	using namespace AcTownWearTestPrivate;
	FString Error;
	const auto Parse = [&Error](const TArray<uint8>& Data)
	{
		return FAcTownWearArtifact::Parse(Data, Error);
	};
	const auto Data = Fixture();
	const auto Artifact = Parse(Data);
	TestTrue(TEXT("complete typed fixture opens"), Artifact.IsValid());
	if (!Artifact) { return false; }
	TestEqual(TEXT("AC local +X has independent values"), Artifact->Sample(0xA9B4, 14000, 2400), 128.0f / 255);
	TestEqual(TEXT("AC local +Y has independent values"), Artifact->Sample(0xA9B4, 2400, 14000), 192.0f / 255);
	TestEqual(TEXT("four taps interpolate a boundary"), Artifact->Sample(0xA9B4, 9600, 2400), 96.0f / 255);
	TestEqual(TEXT("failed block retains its status"), Artifact->Find(0xA9B5)->Status, uint8(2));
	TestEqual(TEXT("failed block samples zero"), Artifact->Sample(0xA9B5, 2400, 2400), 0.0f);
	TestEqual(TEXT("outside scope samples zero"), Artifact->Sample(0xA9B3, 2400, 2400), 0.0f);
	TestEqual(TEXT("outside block samples zero"), Artifact->Sample(0xA9B4, -1, 2400), 0.0f);
	TestEqual(TEXT("the directory names its towns"), Artifact->Num(), 2);
	TestEqual(TEXT("failed towns are counted"), Artifact->NumFailed(), 1);
	for (const int32 Size : {65535, 65537})
	{
		TestFalse(TEXT("inflate must end at exactly one plane"), Parse(Fixture(Size)).IsValid());
	}
	// A flipped word is a different valid town; the ascending-words case below covers order.
	for (const uint32 Offset : {0u, 4u, 25u, Directory + 2, Directory + 12})
	{
		auto Changed = Data;
		Changed[Offset] ^= 0xFF;
		RepairHash(Changed);
		TestFalse(TEXT("malformed framing rejects before sampling"), Parse(Changed).IsValid());
	}
	auto Trailing = Data;
	Trailing.Add(0); RepairHash(Trailing);
	TestFalse(TEXT("trailing bytes reject"), Parse(Trailing).IsValid());
	auto Corrupt = Data;
	Corrupt.Last() ^= 1;
	TestFalse(TEXT("payload hash rejects corruption"), Parse(Corrupt).IsValid());
	auto Unsorted = Data;
	Put(Unsorted, Directory + 20, 0xA9B3, 2); RepairHash(Unsorted);
	TestFalse(TEXT("directory words must ascend"), Parse(Unsorted).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownWearTierTest, "AcBridge.Biome.TownWear.Tier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTownWearTierTest::RunTest(const FString&)
{
	using namespace AcTownWearTestPrivate;
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("TownWearTier"));
	IFileManager::Get().DeleteDirectory(*Root, false, true);
	FString Error;
	TestFalse(TEXT("no tier opens nothing"), FAcTownWearArtifact::OpenTier(Root, Error).IsValid());
	TestTrue(TEXT("no tier is not an error"), Error.IsEmpty());
	const FString Path = FAcTownWearArtifact::TierFile(Root);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	TestFalse(TEXT("an empty tier directory opens nothing"), FAcTownWearArtifact::OpenTier(Root, Error).IsValid());
	TestFalse(TEXT("an empty tier directory is reported"), Error.IsEmpty());
	TestTrue(TEXT("fixture written"), FFileHelper::SaveArrayToFile(Fixture(), *Path));
	const auto Artifact = FAcTownWearArtifact::OpenTier(Root, Error);
	TestTrue(TEXT("the tier chunk opens"), Artifact.IsValid() && Error.IsEmpty());
	IFileManager::Get().DeleteDirectory(*Root, false, true);
	return true;
}
#endif
