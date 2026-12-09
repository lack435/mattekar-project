#include "AcBiomeGroundFields.h"

#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

static constexpr uint32 AcbgVersion = 1;
static constexpr int32 AcbgSamples = FAcBiomeGroundFields::GridSide * FAcBiomeGroundFields::GridSide;
static constexpr int32 AcbgGridBytes = AcbgSamples * 2;
static constexpr int32 AcbgWorldSide = 255;
static constexpr int32 AcbgRangeBytes = 24;
/** The rasterizer never stores more than a whole world of blocks. */
static constexpr int32 AcbgMaximumBlocks = AcbgWorldSide * AcbgWorldSide;
static constexpr ANSICHAR AcbgBlockDomain[] = "MattekarGroundFieldBlockV1";

static uint16 AcbgReadU16(const uint8* Data)
{
	return static_cast<uint16>(Data[0]) | static_cast<uint16>(Data[1]) << 8;
}

static uint32 AcbgReadU32(const uint8* Data)
{
	return static_cast<uint32>(AcbgReadU16(Data)) | static_cast<uint32>(AcbgReadU16(Data + 2)) << 16;
}

static uint64 AcbgReadU64(const uint8* Data)
{
	return static_cast<uint64>(AcbgReadU32(Data)) | static_cast<uint64>(AcbgReadU32(Data + 4)) << 32;
}

static double AcbgReadF64(const uint8* Data)
{
	const uint64 Bits = AcbgReadU64(Data);
	double Value = 0.0;
	FMemory::Memcpy(&Value, &Bits, sizeof(Value));
	return Value;
}

double FAcBiomeGroundFields::FChannel::Decode(uint16 Code) const
{
	return Minimum + Code * ((Maximum - Minimum) / 65536.0);
}

int64 FAcBiomeGroundFields::FChannel::EncodeNeutral() const
{
	const double Code = FMath::RoundToDouble((Neutral - Minimum) / ((Maximum - Minimum) / 65536.0));
	return static_cast<int64>(FMath::Clamp(Code, 0.0, 65535.0));
}

TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> FAcBiomeGroundFields::Parse(
	TConstArrayView<uint8> Bytes, FString& OutError)
{
	OutError.Reset();
	const uint8* Data = Bytes.GetData();
	const int64 Size = Bytes.Num();
	if (Size < HeaderBytes)
	{
		OutError = TEXT("ACBG is truncated");
		return nullptr;
	}
	if (FMemory::Memcmp(Data, "ACBG", 4) != 0 || AcbgReadU32(Data + 4) != AcbgVersion ||
		AcbgReadU16(Data + 8) != GridSide || AcbgReadU16(Data + 10) != SpacingCm || AcbgReadU16(Data + 14) != 0)
	{
		OutError = TEXT("ACBG header is not version 1 with a 65-sample 300 cm grid");
		return nullptr;
	}
	const int32 ChannelCount = AcbgReadU16(Data + 12);
	const uint32 BlockCount = AcbgReadU32(Data + 16);
	if (ChannelCount > MaximumChannels || BlockCount > static_cast<uint32>(AcbgMaximumBlocks))
	{
		OutError = TEXT("ACBG declares too many channels or blocks");
		return nullptr;
	}
	const uint8* PayloadDigest = Data + 52;

	TSharedRef<FAcBiomeGroundFields, ESPMode::ThreadSafe> Fields = MakeShared<FAcBiomeGroundFields, ESPMode::ThreadSafe>();
	TArray<TConstArrayView<uint8>> ChannelEntries;
	int64 Offset = HeaderBytes;
	for (int32 Index = 0; Index < ChannelCount; ++Index)
	{
		if (Offset >= Size)
		{
			OutError = TEXT("ACBG channel table is truncated");
			return nullptr;
		}
		const int32 Length = Data[Offset];
		if (Length == 0 || Offset + 1 + Length + AcbgRangeBytes > Size)
		{
			OutError = TEXT("ACBG channel table is truncated or names an empty channel");
			return nullptr;
		}
		FChannel Channel;
		for (int32 Character = 0; Character < Length; ++Character)
		{
			const uint8 Byte = Data[Offset + 1 + Character];
			if (Byte < 0x20 || Byte > 0x7E)
			{
				OutError = TEXT("ACBG channel name is not printable ASCII");
				return nullptr;
			}
			Channel.Name.AppendChar(static_cast<TCHAR>(Byte));
		}
		const uint8* Range = Data + Offset + 1 + Length;
		Channel.Minimum = AcbgReadF64(Range);
		Channel.Maximum = AcbgReadF64(Range + 8);
		Channel.Neutral = AcbgReadF64(Range + 16);
		if (!FMath::IsFinite(Channel.Minimum) || !FMath::IsFinite(Channel.Maximum) ||
			!(Channel.Minimum < Channel.Maximum) ||
			Channel.Decode(static_cast<uint16>(Channel.EncodeNeutral())) != Channel.Neutral)
		{
			OutError = FString::Printf(TEXT("ACBG channel %s has an invalid range"), *Channel.Name);
			return nullptr;
		}
		// Names ascend bytewise and are unique; they are ASCII, so an ordinal compare is bytewise.
		if (Index > 0 && Fields->Channels.Last().Name.Compare(Channel.Name, ESearchCase::CaseSensitive) >= 0)
		{
			OutError = TEXT("ACBG channel names must be unique and sorted");
			return nullptr;
		}
		ChannelEntries.Add(TConstArrayView<uint8>(Data + Offset, 1 + Length + AcbgRangeBytes));
		Fields->Channels.Add(MoveTemp(Channel));
		Offset += 1 + Length + AcbgRangeBytes;
	}

	const int64 PayloadStart = Offset + static_cast<int64>(BlockCount) * EntryBytes;
	if (PayloadStart > Size)
	{
		OutError = TEXT("ACBG directory is truncated");
		return nullptr;
	}
	const uint8* Payload = Data + PayloadStart;
	const int64 PayloadBytes = Size - PayloadStart;
	uint8 Digest[SHA256_DIGEST_LENGTH];
	SHA256(Payload, static_cast<size_t>(PayloadBytes), Digest);
	if (FMemory::Memcmp(Digest, PayloadDigest, SHA256_DIGEST_LENGTH) != 0)
	{
		OutError = TEXT("ACBG payload digest mismatch");
		return nullptr;
	}

	int64 ExpectedOffset = 0;
	int64 PreviousWord = -1;
	for (uint32 Entry = 0; Entry < BlockCount; ++Entry, Offset += EntryBytes)
	{
		const uint8* Row = Data + Offset;
		const uint32 Word = AcbgReadU32(Row);
		const uint32 EntryFlags = AcbgReadU32(Row + 4);
		const uint64 Mask = AcbgReadU64(Row + 8);
		const uint32 BlockOffset = AcbgReadU32(Row + 16);
		const uint32 Length = AcbgReadU32(Row + 20);
		TArray<int32> Present;
		for (int32 Index = 0; Index < ChannelCount; ++Index)
		{
			if ((Mask >> Index) & 1)
			{
				Present.Add(Index);
			}
		}
		const bool bMaskInTable = ChannelCount == 64 || (Mask >> ChannelCount) == 0;
		if (static_cast<int64>(Word) <= PreviousWord || static_cast<int32>(Word >> 8) >= AcbgWorldSide ||
			static_cast<int32>(Word & 0xFF) >= AcbgWorldSide || EntryFlags != 0 || Present.IsEmpty() ||
			!bMaskInTable || BlockOffset != ExpectedOffset ||
			static_cast<int64>(Length) != static_cast<int64>(Present.Num()) * AcbgGridBytes ||
			BlockOffset + static_cast<int64>(Length) > PayloadBytes)
		{
			OutError = FString::Printf(TEXT("ACBG directory entry 0x%04X is invalid"), Word);
			return nullptr;
		}
		SHA256_CTX Context;
		SHA256_Init(&Context);
		SHA256_Update(&Context, AcbgBlockDomain, sizeof(AcbgBlockDomain));
		SHA256_Update(&Context, Row, 4);
		const uint8* Body = Payload + BlockOffset;
		TMap<int32, TArray<uint16>>& Grids = Fields->Blocks.Add(Word);
		for (int32 Slot = 0; Slot < Present.Num(); ++Slot)
		{
			const int32 Index = Present[Slot];
			const uint8* Grid = Body + static_cast<int64>(Slot) * AcbgGridBytes;
			SHA256_Update(&Context, ChannelEntries[Index].GetData(), ChannelEntries[Index].Num());
			SHA256_Update(&Context, Grid, AcbgGridBytes);
			const uint16 NeutralCode = static_cast<uint16>(Fields->Channels[Index].EncodeNeutral());
			TArray<uint16>& Codes = Grids.Add(Index);
			Codes.SetNumUninitialized(AcbgSamples);
			bool bAllNeutral = true;
			for (int32 Sample = 0; Sample < AcbgSamples; ++Sample)
			{
				Codes[Sample] = AcbgReadU16(Grid + Sample * 2);
				bAllNeutral &= Codes[Sample] == NeutralCode;
			}
			if (bAllNeutral)
			{
				OutError = FString::Printf(TEXT("ACBG block 0x%04X stores an all-neutral channel"), Word);
				return nullptr;
			}
		}
		SHA256_Final(Digest, &Context);
		if (FMemory::Memcmp(Digest, Row + 24, SHA256_DIGEST_LENGTH) != 0)
		{
			OutError = FString::Printf(TEXT("ACBG block 0x%04X digest mismatch"), Word);
			return nullptr;
		}
		PreviousWord = Word;
		ExpectedOffset = BlockOffset + static_cast<int64>(Length);
	}
	if (ExpectedOffset != PayloadBytes)
	{
		OutError = TEXT("ACBG payload has trailing bytes");
		return nullptr;
	}
	return Fields;
}

FString FAcBiomeGroundFields::TierFile(const FString& ContentRoot)
{
	return ContentRoot / TEXT("Mattekar") / TEXT("Rendition") / TEXT("BiomeGroundFields") /
		TEXT("acbg_0000_255.acbg");
}

TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> FAcBiomeGroundFields::OpenTier(
	const FString& ContentRoot, FString& OutError)
{
	return OpenFile(TierFile(ContentRoot), OutError);
}

TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> FAcBiomeGroundFields::OpenFile(
	const FString& Path, FString& OutError)
{
	OutError.Reset();
	if (!IFileManager::Get().FileExists(*Path))
	{
		// No tier directory is a world without regions; a directory without its chunk is a
		// broken bake, reported so it does not pass for that.
		if (IFileManager::Get().DirectoryExists(*FPaths::GetPath(Path)))
		{
			OutError = FString::Printf(TEXT("%s is missing from its tier directory"), *Path);
		}
		return nullptr;
	}
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		OutError = FString::Printf(TEXT("cannot read %s"), *Path);
		return nullptr;
	}
	return Parse(Bytes, OutError);
}

int32 FAcBiomeGroundFields::FindChannel(const FString& Name) const
{
	return Channels.IndexOfByPredicate([&Name](const FChannel& Channel)
	{
		return Channel.Name.Equals(Name, ESearchCase::CaseSensitive);
	});
}

bool FAcBiomeGroundFields::StoresAny(uint32 Landblock) const
{
	return Blocks.Contains(Landblock);
}

double FAcBiomeGroundFields::Sample(int32 Channel, double XCm, double YCm) const
{
	// Mirrors ground_cover_fields_v1.Fields.sample so both sides read the same values.
	const FChannel& Field = Channels[Channel];
	const int32 BlockX = FMath::Clamp(FMath::FloorToInt32(XCm / BlockCm), 0, AcbgWorldSide - 1);
	const int32 BlockY = FMath::Clamp(FMath::FloorToInt32(YCm / BlockCm), 0, AcbgWorldSide - 1);
	const TMap<int32, TArray<uint16>>* Grids = Blocks.Find(static_cast<uint32>(BlockX << 8 | BlockY));
	const TArray<uint16>* Grid = Grids ? Grids->Find(Channel) : nullptr;
	if (!Grid)
	{
		return Field.Neutral;
	}
	const double U = FMath::Clamp((XCm - static_cast<double>(BlockX) * BlockCm) / SpacingCm, 0.0, GridSide - 1.0);
	const double V = FMath::Clamp((YCm - static_cast<double>(BlockY) * BlockCm) / SpacingCm, 0.0, GridSide - 1.0);
	const int32 I = FMath::Min(GridSide - 2, static_cast<int32>(U));
	const int32 J = FMath::Min(GridSide - 2, static_cast<int32>(V));
	const double FractionU = U - I;
	const double FractionV = V - J;
	const double Corner00 = Field.Decode((*Grid)[J * GridSide + I]);
	const double Corner10 = Field.Decode((*Grid)[J * GridSide + I + 1]);
	const double Corner01 = Field.Decode((*Grid)[(J + 1) * GridSide + I]);
	const double Corner11 = Field.Decode((*Grid)[(J + 1) * GridSide + I + 1]);
	if (Corner00 == Corner10 && Corner00 == Corner01 && Corner00 == Corner11)
	{
		return Corner00;
	}
	const double Lower = Corner00 + (Corner10 - Corner00) * FractionU;
	const double Upper = Corner01 + (Corner11 - Corner01) * FractionU;
	return Lower + (Upper - Lower) * FractionV;
}
