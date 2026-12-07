#include "AcNativeAllegianceTitles.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"

#include <initializer_list>

static constexpr uint32 FixtureTextAddress = 0x005b9000;
static constexpr uint32 FixtureTextOffset = 0x200;
static constexpr uint32 FixtureDataAddress = 0x007e0000;
static constexpr uint32 FixtureDataOffset = 0x2200;

template <typename ValueType>
static void PutTitleFixtureValue(TArray<uint8>& Image, uint32 Offset, ValueType Value)
{
	FMemory::Memcpy(Image.GetData() + Offset, &Value, sizeof(Value));
}

static void PutTitleFixtureCode(TArray<uint8>& Image, uint32 Address, std::initializer_list<uint8> Bytes)
{
	FMemory::Memcpy(Image.GetData() + FixtureTextOffset + Address - FixtureTextAddress, Bytes.begin(), Bytes.size());
}

static void PutTitleFixtureSlot(TArray<uint8>& Image, uint32 HeritageEntry, uint32 DataOffset, uint32 RankIndex)
{
	const uint32 Dispatch = 0x005ba300 + DataOffset * 16;
	const uint32 Selector = Dispatch + 0x20;
	const uint32 RankTable = Dispatch + 0x60;
	const uint32 Case = Dispatch + 0xa0;

	const auto PutCodeValue = [&Image](uint32 Address, uint32 Value)
	{
		PutTitleFixtureValue(Image, FixtureTextOffset + Address - FixtureTextAddress, Value);
	};
	PutCodeValue(HeritageEntry, Dispatch);
	PutTitleFixtureCode(Image, Dispatch + 10, {0xe8});
	PutCodeValue(Dispatch + 11, Selector - (Dispatch + 15));
	PutTitleFixtureCode(Image, Selector,
		{0x8b, 0x44, 0x24, 0x04, 0x48, 0x83, 0xf8, 0x09, 0x0f, 0x87, 0xcf, 0, 0, 0, 0xff, 0x24, 0x85});
	PutCodeValue(Selector + 17, RankTable);
	PutCodeValue(RankTable + RankIndex * 4, Case);
	PutTitleFixtureCode(Image, Case, {0x8b, 0x4c, 0x24, 0x08, 0x68});
	PutCodeValue(Case + 5, FixtureDataAddress + DataOffset);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAllegianceTitlesTest,
	"Mattekar.NativeCore.Gameplay.AllegianceTitles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAllegianceTitlesTest::RunTest(const FString& Parameters)
{
	TArray<uint8> Image;
	Image.SetNumZeroed(FixtureDataOffset + 0x100);
	PutTitleFixtureValue(Image, 0, uint16{0x5a4d});
	PutTitleFixtureValue(Image, 0x3c, uint32{0x80});
	PutTitleFixtureValue(Image, 0x80, uint32{0x4550});
	PutTitleFixtureValue(Image, 0x84, uint16{0x14c});
	PutTitleFixtureValue(Image, 0x86, uint16{2});
	PutTitleFixtureValue(Image, 0x88, uint32{0x557a956c});
	PutTitleFixtureValue(Image, 0x94, uint16{0xe0});
	PutTitleFixtureValue(Image, 0x98, uint16{0x10b});
	PutTitleFixtureValue(Image, 0xb4, uint32{0x400000});

	PutTitleFixtureValue(Image, 0x178, uint64{0x747865742e});
	PutTitleFixtureValue(Image, 0x184, FixtureTextAddress - 0x400000);
	PutTitleFixtureValue(Image, 0x188, uint32{0x2000});
	PutTitleFixtureValue(Image, 0x18c, FixtureTextOffset);
	PutTitleFixtureValue(Image, 0x1a0, uint64{0x61746164722e});
	PutTitleFixtureValue(Image, 0x1ac, FixtureDataAddress - 0x400000);
	PutTitleFixtureValue(Image, 0x1b0, uint32{0x100});
	PutTitleFixtureValue(Image, 0x1b4, FixtureDataOffset);

	PutTitleFixtureCode(Image, 0x005b9f30, {0xff, 0x24, 0x85, 0xcc, 0xa0, 0x5b, 0});
	PutTitleFixtureCode(Image, 0x005ba003, {0xff, 0x24, 0x85, 0xf8, 0xa0, 0x5b, 0});
	PutTitleFixtureSlot(Image, 0x005ba0f8, 0, 0);
	PutTitleFixtureSlot(Image, 0x005ba0cc + 4, 32, 1);
	const char First[] = "First fixture title";
	const char Second[] = "Second fixture title";
	FMemory::Memcpy(Image.GetData() + FixtureDataOffset, First, sizeof(First));
	FMemory::Memcpy(Image.GetData() + FixtureDataOffset + 32, Second, sizeof(Second));

	FAcNativeAllegianceTitles Titles;
	Titles.LoadImage(Image);
	const FString* FirstTitle = Titles.Find(1, 1, 1);
	const FString* SecondTitle = Titles.Find(2, 2, 2);
	TestTrue(TEXT("first gender, heritage and rank resolve together"), FirstTitle && *FirstTitle == TEXT("First fixture title"));
	TestTrue(TEXT("second gender, heritage and rank resolve together"), SecondTitle && *SecondTitle == TEXT("Second fixture title"));
	TestNull(TEXT("a missing combination preserves the rank fallback"), Titles.Find(2, 1, 1));
	TestNull(TEXT("an unknown heritage preserves the rank fallback"), Titles.Find(1, 12, 1));

	PutTitleFixtureValue(Image, 0x88, uint32{0});
	Titles.LoadImage(Image);
	TestNull(TEXT("an unsupported executable version clears the lookup"), Titles.Find(1, 1, 1));
	return true;
}

#endif
