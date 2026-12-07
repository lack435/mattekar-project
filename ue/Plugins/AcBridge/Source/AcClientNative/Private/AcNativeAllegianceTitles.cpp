#include "AcNativeAllegianceTitles.h"

#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"
#include "Math/UnrealMathUtility.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

static constexpr uint32 RetailImageBase = 0x00400000u;
static constexpr uint32 RetailImageTimestamp = 0x557a956cu;
static constexpr uint32 HeritageTables[] = {0x005ba0f8u, 0x005ba0ccu};
static constexpr uint32 HeritageCount = 11;
static constexpr uint32 RankCount = 10;

namespace
{
	struct FTitleImageSection
	{
		TConstArrayView<uint8> Bytes;
		uint32 Address = 0;

		TConstArrayView<uint8> FromAddress(uint32 Start) const
		{
			return Start >= Address && Start - Address < static_cast<uint32>(Bytes.Num())
				? Bytes.RightChop(static_cast<int32>(Start - Address)) : TConstArrayView<uint8>();
		}
	};
}

template <typename ValueType>
static bool ReadTitleImageValue(TConstArrayView<uint8> Bytes, uint32 Offset, ValueType& OutValue)
{
	if (uint64{Offset} + sizeof(ValueType) > static_cast<uint32>(Bytes.Num()))
	{
		return false;
	}
	FMemory::Memcpy(&OutValue, Bytes.GetData() + Offset, sizeof(ValueType));
	return true;
}

static bool MatchesTitleInstruction(TConstArrayView<uint8> Bytes, std::initializer_list<uint8> Signature)
{
	return Signature.size() <= static_cast<size_t>(Bytes.Num()) &&
		FMemory::Memcmp(Bytes.GetData(), Signature.begin(), Signature.size()) == 0;
}

static bool ReadTitleImage(TConstArrayView<uint8> File, FTitleImageSection& OutText, FTitleImageSection& OutReadOnly)
{
	uint16 DosMagic = 0, Machine = 0, SectionCount = 0, OptionalSize = 0, OptionalMagic = 0;
	uint32 Header = 0, Signature = 0, Timestamp = 0, ImageBase = 0;
	if (!ReadTitleImageValue(File, 0, DosMagic) || DosMagic != 0x5a4d ||
		!ReadTitleImageValue(File, 0x3c, Header) || uint64{Header} + 56 > static_cast<uint64>(File.Num()) ||
		!ReadTitleImageValue(File, Header, Signature) || Signature != 0x00004550u ||
		!ReadTitleImageValue(File, Header + 4, Machine) || Machine != 0x014c ||
		!ReadTitleImageValue(File, Header + 6, SectionCount) || SectionCount > 96 ||
		!ReadTitleImageValue(File, Header + 8, Timestamp) || Timestamp != RetailImageTimestamp ||
		!ReadTitleImageValue(File, Header + 20, OptionalSize) || OptionalSize < 32 ||
		!ReadTitleImageValue(File, Header + 24, OptionalMagic) || OptionalMagic != 0x010b ||
		!ReadTitleImageValue(File, Header + 52, ImageBase) || ImageBase != RetailImageBase)
	{
		return false;
	}

	const uint32 SectionTable = Header + 24 + OptionalSize;
	for (uint32 Index = 0; Index < SectionCount; ++Index)
	{
		const uint32 Offset = SectionTable + Index * 40;
		uint32 Address = 0, RawSize = 0, RawOffset = 0;
		uint64 Name = 0;
		if (!ReadTitleImageValue(File, Offset, Name) ||
			!ReadTitleImageValue(File, Offset + 12, Address) ||
			!ReadTitleImageValue(File, Offset + 16, RawSize) ||
			!ReadTitleImageValue(File, Offset + 20, RawOffset) ||
			uint64{RawOffset} + RawSize > static_cast<uint64>(File.Num()) ||
			Address > MAX_uint32 - ImageBase)
		{
			return false;
		}
		if (Name == 0x000000747865742eull) // .text
		{
			OutText = {File.Slice(static_cast<int32>(RawOffset), static_cast<int32>(RawSize)), ImageBase + Address};
		}
		else if (Name == 0x000061746164722eull) // .rdata
		{
			OutReadOnly = {File.Slice(static_cast<int32>(RawOffset), static_cast<int32>(RawSize)), ImageBase + Address};
		}
	}
	return MatchesTitleInstruction(OutText.FromAddress(0x005b9f30u), {0xff, 0x24, 0x85, 0xcc, 0xa0, 0x5b, 0}) &&
		MatchesTitleInstruction(OutText.FromAddress(0x005ba003u), {0xff, 0x24, 0x85, 0xf8, 0xa0, 0x5b, 0}) &&
		!OutReadOnly.Bytes.IsEmpty();
}

static uint32 FindRankTable(const FTitleImageSection& Text, uint32 HeritageAddress)
{
	uint32 Dispatch = 0;
	if (!ReadTitleImageValue(Text.FromAddress(HeritageAddress), 0, Dispatch))
	{
		return 0;
	}
	const TConstArrayView<uint8> Call = Text.FromAddress(Dispatch + 10);
	int32 Relative = 0;
	if (!MatchesTitleInstruction(Call, {0xe8}) || !ReadTitleImageValue(Call, 1, Relative))
	{
		return 0;
	}

	const int64 RankSelector = int64{Dispatch} + 15 + Relative;
	if (RankSelector < RetailImageBase || RankSelector > MAX_uint32)
	{
		return 0;
	}
	const TConstArrayView<uint8> Selector = Text.FromAddress(static_cast<uint32>(RankSelector));
	if (!MatchesTitleInstruction(Selector,
		{0x8b, 0x44, 0x24, 0x04, 0x48, 0x83, 0xf8, 0x09, 0x0f, 0x87, 0xcf, 0, 0, 0, 0xff, 0x24, 0x85}))
	{
		return 0;
	}
	uint32 Table = 0;
	ReadTitleImageValue(Selector, 17, Table);
	return Table;
}

static FString ReadRankTitle(const FTitleImageSection& Text, const FTitleImageSection& ReadOnly, uint32 RankAddress)
{
	uint32 CaseAddress = 0, StringAddress = 0;
	if (!ReadTitleImageValue(Text.FromAddress(RankAddress), 0, CaseAddress))
	{
		return {};
	}
	const TConstArrayView<uint8> Case = Text.FromAddress(CaseAddress);
	if (!MatchesTitleInstruction(Case, {0x8b, 0x4c, 0x24, 0x08, 0x68}) ||
		!ReadTitleImageValue(Case, 5, StringAddress))
	{
		return {};
	}
	const TConstArrayView<uint8> Bytes = ReadOnly.FromAddress(StringAddress);
	for (int32 Index = 0; Index < FMath::Min(Bytes.Num(), 64); ++Index)
	{
		const uint8 Character = Bytes[Index];
		if (!Character)
		{
			return FString(Index, ANSI_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Bytes.GetData())));
		}
		if (Character < 0x20 || Character > 0x7e)
		{
			break;
		}
	}
	return {};
}

void FAcNativeAllegianceTitles::LoadInstalled(const FString& DatDirectory)
{
	FString Path = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_EXE"));
	if (Path.IsEmpty())
	{
		Path = FPaths::Combine(DatDirectory, TEXT("acclient.exe"));
#if WITH_EDITOR
		if (!FPaths::FileExists(Path))
		{
			Path = TEXT("C:/Turbine/Asheron's Call/acclient.exe");
		}
#endif
	}
	Load(Path);
}

void FAcNativeAllegianceTitles::Load(const FString& Path)
{
	Titles.Reset();
	const TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!File || File->TotalSize() <= 0 || File->TotalSize() > 32 * 1024 * 1024)
	{
		return;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(File->TotalSize()));
	File->Serialize(Bytes.GetData(), Bytes.Num());
	if (!File->IsError())
	{
		LoadImage(Bytes);
	}
}

void FAcNativeAllegianceTitles::LoadImage(TConstArrayView<uint8> Bytes)
{
	Titles.Reset();
	FTitleImageSection Text;
	FTitleImageSection ReadOnly;
	if (!ReadTitleImage(Bytes, Text, ReadOnly))
	{
		return;
	}

	for (uint32 HeritageTable : HeritageTables)
	{
		for (uint32 Heritage = 0; Heritage < HeritageCount; ++Heritage)
		{
			const uint32 RankTable = FindRankTable(Text, HeritageTable + Heritage * 4);
			for (uint32 Rank = 0; Rank < RankCount; ++Rank)
			{
				Titles.Add(ReadRankTitle(Text, ReadOnly, RankTable + Rank * 4));
			}
		}
	}
}

const FString* FAcNativeAllegianceTitles::Find(uint32 Rank, uint32 Heritage, uint32 Gender) const
{
	if (Rank == 0 || Rank > RankCount || Heritage == 0 || Heritage > HeritageCount ||
		Gender == 0 || Gender > UE_ARRAY_COUNT(HeritageTables))
	{
		return nullptr;
	}
	const int32 Index = static_cast<int32>(((Gender - 1) * HeritageCount + Heritage - 1) * RankCount + Rank - 1);
	return Titles.IsValidIndex(Index) && !Titles[Index].IsEmpty() ? &Titles[Index] : nullptr;
}
