#include "AcRegionalPageFile.h"

#include "AcRuntimeTexture.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRegionalPageFileTest, "AcBridge.RegionalScenery.PageFile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRegionalPageFileTest::RunTest(const FString&)
{
	const FString Path = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("PageFile"), TEXT(".bin"));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
	// Longer than one checksum chunk, so the running checksum is covered.
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(static_cast<int32>(FAcRegionalPageFile::HeaderBytes) + 1024 * 1024 + 777);
	for (int32 Index = FAcRegionalPageFile::HeaderBytes; Index < Bytes.Num(); ++Index)
	{
		Bytes[Index] = static_cast<uint8>(Index * 31 + Index / 251);
	}
	const uint32 Magic = 0x31545354;
	const uint32 Checksum = FCrc::MemCrc32(Bytes.GetData() + 40, Bytes.Num() - 40);
	FMemory::Memcpy(Bytes.GetData(), &Magic, 4);
	FMemory::Memcpy(Bytes.GetData() + 36, &Checksum, 4);
	TestTrue(TEXT("The test file is written"), FFileHelper::SaveArrayToFile(Bytes, *Path));

	uint32 ReadMagic = 0;
	{
		const TSharedPtr<FAcRegionalPageFile, ESPMode::ThreadSafe> File = FAcRegionalPageFile::Open(Path, ReadMagic);
		if (!TestTrue(TEXT("A sound file opens"), File.IsValid()))
		{
			return false;
		}
		TestEqual(TEXT("Magic"), ReadMagic, Magic);
		TestEqual(TEXT("The file is left at the first page"), File->GetArchive().Tell(), FAcRegionalPageFile::HeaderBytes);
		const auto IsPage = [&Bytes](const TArray<uint8>& Page, int64 Offset, int32 Size)
		{
			return Page.Num() == Size && FMemory::Memcmp(Page.GetData(), Bytes.GetData() + Offset, Size) == 0;
		};
		// More pages than are read at once, from the file's end to its start.
		FAcRegionalPageFile::FPageRead Reads[7];
		const auto OffsetOf = [&Bytes](int32 Index) { return static_cast<int64>(Bytes.Num()) - 5000 - Index * 100000; };
		int32 Under = 0;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Reads); ++Index)
		{
			File->PollPage(Reads[Index], OffsetOf(Index), 5000, Under);
		}
		TestTrue(TEXT("The first page is under way"), Reads[0].IsValid());
		TestFalse(TEXT("The last page waits its turn"), Reads[6].IsValid());
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Reads); ++Index)
		{
			int32 None = 0;
			File->PollPage(Reads[Index], OffsetOf(Index), 5000, None);
			TestTrue(TEXT("A page read on a worker has its bytes"), IsPage(Reads[Index].GetResult(), OffsetOf(Index), 5000));
		}
		// A page that the worker also unpacks.
		UE::Tasks::TTask<int32> Unpacked;
		int32 Count = 0;
		File->PollPage(Unpacked, OffsetOf(2), 5000, Count, [&IsPage, &OffsetOf](TArray<uint8>&& Page)
		{
			return !IsInGameThread() && IsPage(Page, OffsetOf(2), 5000) ? Page.Num() : 0;
		});
		TestEqual(TEXT("It counts as a read"), Count, 1);
		FPlatformProcess::ConditionalSleep([&Unpacked]() { return Unpacked.IsCompleted(); });
		TestEqual(TEXT("A page is unpacked on the worker that read it"), Unpacked.GetResult(), 5000);
		TestTrue(TEXT("A page past the end is refused"), File->ReadPage(OffsetOf(0), 5001).IsEmpty());
		TestTrue(TEXT("The next page still reads"), IsPage(File->ReadPage(100, 64), 100, 64));
	}
	Bytes.Last() ^= 1;
	FFileHelper::SaveArrayToFile(Bytes, *Path);
	TestFalse(TEXT("A damaged file is refused"), FAcRegionalPageFile::Open(Path, ReadMagic).IsValid());
	Bytes.SetNum(40);
	FFileHelper::SaveArrayToFile(Bytes, *Path);
	TestFalse(TEXT("A file without pages is refused"), FAcRegionalPageFile::Open(Path, ReadMagic).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRegionalFieldTextureTest, "AcBridge.RegionalScenery.FieldTexture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRegionalFieldTextureTest::RunTest(const FString&)
{
	constexpr int32 Side = 260;
	FImage Image(Side, Side, ERawImageFormat::BGRA8, EGammaSpace::Linear);
	for (int64 Index = 0; Index < Image.RawData.Num(); ++Index)
	{
		Image.RawData[Index] = static_cast<uint8>(Index * 7 + Index / Side);
	}
	TArray64<uint8> Png;
	if (!TestTrue(TEXT("The test field is packed"), FImageUtils::CompressImage(Png, TEXT("png"), Image)))
	{
		return false;
	}
	const TArray64<uint8> Pixels = FAcRuntimeTexture::DecodeLinearField(Png.GetData(), static_cast<int32>(Png.Num()), Side);
	TestTrue(TEXT("A field unpacks to its own texels"), Pixels == Image.RawData);
	TestTrue(TEXT("A field of another size is refused"),
		FAcRuntimeTexture::DecodeLinearField(Png.GetData(), static_cast<int32>(Png.Num()), 516).IsEmpty());
	TestNull(TEXT("A field that did not unpack has no texture"), FAcRuntimeTexture::CreateLinearField(TArray64<uint8>(), Side));
	const UTexture2D* Texture = FAcRuntimeTexture::CreateLinearField(Pixels, Side);
	if (TestNotNull(TEXT("An unpacked field has a texture"), Texture))
	{
		TestEqual(TEXT("Its width"), Texture->GetSizeX(), Side);
		TestFalse(TEXT("It is linear"), Texture->SRGB);
	}
	return true;
}

#endif
