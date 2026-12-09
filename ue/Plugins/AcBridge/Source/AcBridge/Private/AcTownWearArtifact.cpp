#include "AcTownWearArtifact.h"
#include "AcBiomeArtifactBinary.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

THIRD_PARTY_INCLUDES_START
#include "zlib.h"
THIRD_PARTY_INCLUDES_END

namespace
{
bool InflateWear(const uint8* Input, uint32 Bytes, TArray<uint8>& Pixels)
{
	Pixels.SetNumUninitialized(FAcTownWearArtifact::Side * FAcTownWearArtifact::Side);
	z_stream Stream{};
	Stream.next_in = const_cast<Bytef*>(Input);
	Stream.avail_in = Bytes;
	Stream.next_out = Pixels.GetData();
	Stream.avail_out = Pixels.Num();
	if (inflateInit(&Stream) != Z_OK) { return false; }
	const int Result = inflate(&Stream, Z_FINISH);
	const bool bExact = Result == Z_STREAM_END && Stream.avail_in == 0 &&
		Stream.total_out == static_cast<uLong>(Pixels.Num());
	return inflateEnd(&Stream) == Z_OK && bExact;
}
}

TSharedPtr<const FAcTownWearArtifact> FAcTownWearArtifact::Parse(TConstArrayView<uint8> Bytes, FString& Error)
{
	using namespace AcBiomeDressingArtifactPrivate;
	Error = TEXT("ACBW header invalid");
	// Header, then the SHA-256 of the seven world inputs (source, apertures, town index,
	// footprints, terrain cut, terrain control, water masks), then the payload hash.
	constexpr uint64 Fixed = 28 + 7 * 32;
	constexpr uint64 Directory = Fixed + 32;
	if (Bytes.Num() < Directory || Bytes.Num() > MaxBytes)
	{
		return nullptr;
	}
	const uint8* Data = Bytes.GetData();
	const uint32 Count = ReadU32(Data + 12);
	if (FMemory::Memcmp(Data, "ACBW", 4) != 0 || ReadU32(Data + 4) != 2 ||
		ReadU16(Data + 8) != Side || ReadU16(Data + 10) != TexelCm ||
		Count == 0 || Count > MaxBlocks || ReadU32(Data + 16) == 0 ||
		ReadU32(Data + 20) == 0 || Data[24] == 0 || !IsZeroRange(Data + 25, 3))
	{
		return nullptr;
	}
	uint64 Cursor = Directory + uint64(Count) * 20;
	if (Cursor > static_cast<uint64>(Bytes.Num()) ||
		!(HashBytes(Data + Directory, Bytes.Num() - Directory) == ReadDigest(Data + Fixed)))
	{
		Error = TEXT("ACBW directory truncated or payload hash mismatch");
		return nullptr;
	}
	TSharedPtr<FAcTownWearArtifact> Result = MakeShared<FAcTownWearArtifact>();
	uint32 Previous = 0;
	uint64 InflatedBytes = 0;
	Error = TEXT("ACBW directory or payload invalid");
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const uint8* Entry = Data + Directory + Index * 20;
		const uint32 Word = ReadU16(Entry);
		const uint8 Kind = Entry[2], Status = Entry[3];
		const uint32 Compressed = ReadU32(Entry + 4), Raw = ReadU32(Entry + 8);
		const uint64 Offset = ReadU64(Entry + 12);
		if (Word > 0xFEFE || (Word & 255) > 254 || (Index > 0 && Word <= Previous) || Kind > 1 || Status > 4)
		{
			return nullptr;
		}
		Previous = Word;
		FBlock Block;
		Block.Status = Status;
		if (Kind == 0)
		{
			if (Compressed || Raw || Offset) { return nullptr; }
		}
		else
		{
			InflatedBytes += Side * Side;
			if (Status || !Compressed || Raw != Side * Side || Offset != Cursor ||
				Compressed > static_cast<uint64>(Bytes.Num()) - Cursor || InflatedBytes > MaxBytes ||
				!InflateWear(Data + Cursor, Compressed, Block.Pixels))
			{
				return nullptr;
			}
			Cursor += Compressed;
		}
		Result->Blocks.Add(Word, MoveTemp(Block));
	}
	if (Cursor != static_cast<uint64>(Bytes.Num())) { return nullptr; }
	Result->Identity = HashBytes(Data, Bytes.Num());
	Error.Reset();
	return Result;
}

FString FAcTownWearArtifact::TierFile(const FString& ContentRoot)
{
	return ContentRoot / TEXT("Mattekar") / TEXT("Rendition") / TEXT("BiomeTownWear") /
		TEXT("acbw_0000_255.acbw");
}

TSharedPtr<const FAcTownWearArtifact> FAcTownWearArtifact::OpenTier(const FString& ContentRoot, FString& OutError)
{
	return OpenFile(TierFile(ContentRoot), OutError);
}

TSharedPtr<const FAcTownWearArtifact> FAcTownWearArtifact::OpenFile(const FString& Path, FString& OutError)
{
	OutError.Reset();
	if (!IFileManager::Get().FileExists(*Path))
	{
		// No tier directory is an install without town wear; a directory without its chunk is
		// a broken bake, reported so it does not pass for that.
		if (IFileManager::Get().DirectoryExists(*FPaths::GetPath(Path)))
		{
			OutError = FString::Printf(TEXT("%s is missing from its tier directory"), *Path);
		}
		return nullptr;
	}
	if (IFileManager::Get().FileSize(*Path) > MaxBytes)
	{
		OutError = FString::Printf(TEXT("%s exceeds the ACBW size limit"), *Path);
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

int32 FAcTownWearArtifact::NumFailed() const
{
	int32 Failed = 0;
	for (const auto& Pair : Blocks)
	{
		Failed += Pair.Value.Status != 0;
	}
	return Failed;
}

float FAcTownWearArtifact::Sample(uint32 Word, double Xcm, double Ycm) const
{
	const FBlock* Block = Find(Word);
	if (!Block || Block->Status || Block->Pixels.IsEmpty() || !FMath::IsFinite(Xcm) ||
		!FMath::IsFinite(Ycm) || Xcm < 0 || Ycm < 0 || Xcm >= 19200 || Ycm >= 19200)
	{
		return 0;
	}
	const auto Tap = [Block](double X, double Y)
	{
		const double GX = X / TexelCm - .5, GY = Y / TexelCm - .5;
		const int32 IX = FMath::FloorToInt(GX), IY = FMath::FloorToInt(GY);
		const double FX = GX - IX, FY = GY - IY;
		double Value = 0;
		for (int32 DY = 0; DY < 2; ++DY)
		{
			for (int32 DX = 0; DX < 2; ++DX)
			{
				if (IX + DX >= 0 && IX + DX < Side && IY + DY >= 0 && IY + DY < Side)
				{
					Value += Block->Pixels[(IY + DY) * Side + IX + DX] / 255.0 *
						(DX ? FX : 1 - FX) * (DY ? FY : 1 - FY);
				}
			}
		}
		return Value;
	};
	return static_cast<float>((Tap(Xcm - 37.5, Ycm - 37.5) + Tap(Xcm + 37.5, Ycm - 37.5) +
		Tap(Xcm - 37.5, Ycm + 37.5) + Tap(Xcm + 37.5, Ycm + 37.5)) * .25);
}
