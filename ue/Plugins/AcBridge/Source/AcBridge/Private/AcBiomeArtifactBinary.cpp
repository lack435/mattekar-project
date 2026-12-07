#include "AcBiomeArtifactBinary.h"

#include "Containers/StringConv.h"
#include "HAL/UnrealMemory.h"
#include "Misc/Crc.h"

namespace AcBiomeDressingArtifactPrivate
{

void Fail(FString& OutError, const TCHAR* Message)
{
	if (OutError.IsEmpty())
	{
		OutError = Message;
	}
}

uint16 ReadU16(const uint8* Data)
{
	return static_cast<uint16>(Data[0]) |
		(static_cast<uint16>(Data[1]) << 8);
}

int16 ReadI16(const uint8* Data)
{
	return static_cast<int16>(ReadU16(Data));
}

uint32 ReadU32(const uint8* Data)
{
	return static_cast<uint32>(Data[0]) |
		(static_cast<uint32>(Data[1]) << 8) |
		(static_cast<uint32>(Data[2]) << 16) |
		(static_cast<uint32>(Data[3]) << 24);
}

int32 ReadI32(const uint8* Data)
{
	return static_cast<int32>(ReadU32(Data));
}

uint64 ReadU64(const uint8* Data)
{
	return static_cast<uint64>(ReadU32(Data)) |
		(static_cast<uint64>(ReadU32(Data + 4)) << 32);
}

FAcBiomeDigest ReadDigest(const uint8* Data)
{
	FAcBiomeDigest Result;
	FMemory::Memcpy(Result.Bytes.GetData(), Data, Result.Bytes.Num());
	return Result;
}

FAcBiomeDigest HashBytes(const uint8* Data, uint64 Bytes)
{
	FAcBiomeDigest Result;
	if (Bytes <= static_cast<uint64>(MAX_int32))
	{
		SHA256(Data, static_cast<size_t>(Bytes), Result.Bytes.GetData());
	}
	return Result;
}

FAcBiomeArtifactIdentities ReadIdentities(const uint8* Data)
{
	FAcBiomeArtifactIdentities Result;
	Result.Source = ReadDigest(Data + 40);
	Result.Input = ReadDigest(Data + 72);
	Result.Registry = ReadDigest(Data + 104);
	Result.Bounds = ReadDigest(Data + 136);
	Result.Water = ReadDigest(Data + 168);
	Result.Exclusion = ReadDigest(Data + 200);
	Result.Classifier = ReadDigest(Data + 232);
	Result.Recipe = ReadDigest(Data + 264);
	Result.Producer = ReadDigest(Data + 296);
	return Result;
}

bool IsZeroRange(const uint8* Data, uint64 Bytes)
{
	for (uint64 Index = 0; Index < Bytes; ++Index)
	{
		if (Data[Index] != 0)
		{
			return false;
		}
	}
	return true;
}

uint64 Align8(uint64 Value)
{
	return (Value + 7u) & ~7ull;
}

bool RangeFits(uint64 Offset, uint64 Count, uint64 Total)
{
	return Offset <= Total && Count <= Total - Offset;
}

void HashUpdateU32(SHA256_CTX& Context, uint32 Value)
{
	uint8 Bytes[4]{
		static_cast<uint8>(Value),
		static_cast<uint8>(Value >> 8),
		static_cast<uint8>(Value >> 16),
		static_cast<uint8>(Value >> 24),
	};
	SHA256_Update(&Context, Bytes, sizeof(Bytes));
}

FAcBiomeDigest DomainHash(
	const ANSICHAR* Domain, std::initializer_list<TConstArrayView<uint8>> Parts)
{
	SHA256_CTX Context;
	FAcBiomeDigest Result;
	SHA256_Init(&Context);
	SHA256_Update(&Context, Domain, FCStringAnsi::Strlen(Domain) + 1);
	for (TConstArrayView<uint8> Part : Parts)
	{
		HashUpdateU32(Context, static_cast<uint32>(Part.Num()));
		if (Part.Num() > 0)
		{
			SHA256_Update(&Context, Part.GetData(), Part.Num());
		}
	}
	SHA256_Final(Result.Bytes.GetData(), &Context);
	return Result;
}

TConstArrayView<uint8> DigestView(const FAcBiomeDigest& Digest)
{
	return MakeArrayView(Digest.Bytes.GetData(), Digest.Bytes.Num());
}

bool ParseKeys(
	TConstArrayView<uint8> Bytes, const FAcBiomeSection& Section,
	TArray<FString>& OutKeys, TArray<TArray<uint8>>& OutKeyBytes, FString& OutError,
	const TCHAR* Label)
{
	uint64 Cursor = Section.Offset;
	const uint64 End = Section.Offset + Section.Bytes;
	TArray<uint8> Prior;
	for (uint32 Index = 0; Index < Section.Count; ++Index)
	{
		if (!RangeFits(Cursor, 2, End))
		{
			Fail(OutError, *FString::Printf(TEXT("%s semantic key table is truncated"), Label));
			return false;
		}
		const uint16 Length = ReadU16(Bytes.GetData() + Cursor);
		Cursor += 2;
		if (Length == 0 || Length > 255 || !RangeFits(Cursor, Length + 32ull, End))
		{
			Fail(OutError, *FString::Printf(TEXT("%s semantic key entry is invalid"), Label));
			return false;
		}
		TArray<uint8> Raw;
		Raw.Append(Bytes.GetData() + Cursor, Length);
		for (uint8 Character : Raw)
		{
			if (Character >= 0x80 || (Character >= 'A' && Character <= 'Z'))
			{
				Fail(OutError, *FString::Printf(TEXT("%s semantic key is not lowercase ASCII"), Label));
				return false;
			}
		}
		if (HashBytes(Raw.GetData(), Raw.Num()) != ReadDigest(Bytes.GetData() + Cursor + Length))
		{
			Fail(OutError, *FString::Printf(TEXT("%s semantic key order or digest is invalid"), Label));
			return false;
		}
		if (!Prior.IsEmpty())
		{
			const int32 Shared = FMath::Min(Prior.Num(), Raw.Num());
			const int32 Compare = FMemory::Memcmp(Prior.GetData(), Raw.GetData(), Shared);
			if (Compare > 0 || (Compare == 0 && Prior.Num() >= Raw.Num()))
			{
				Fail(OutError, *FString::Printf(TEXT("%s semantic keys are unsorted or duplicated"), Label));
				return false;
			}
		}
		FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Raw.GetData()), Raw.Num());
		OutKeys.Emplace(Converted.Length(), Converted.Get());
		OutKeyBytes.Add(Raw);
		Prior = MoveTemp(Raw);
		Cursor += Length + 32ull;
	}
	if (Cursor != End)
	{
		Fail(OutError, *FString::Printf(TEXT("%s semantic key table has trailing bytes"), Label));
		return false;
	}
	return true;
}

}

bool FAcBiomeDigest::IsZero() const
{
	for (uint8 Byte : Bytes)
	{
		if (Byte != 0)
		{
			return false;
		}
	}
	return true;
}

bool FAcBiomeDigest::operator==(const FAcBiomeDigest& Other) const
{
	return FMemory::Memcmp(Bytes.GetData(), Other.Bytes.GetData(), Bytes.Num()) == 0;
}

bool FAcBiomeDigest::operator<(const FAcBiomeDigest& Other) const
{
	return FMemory::Memcmp(Bytes.GetData(), Other.Bytes.GetData(), Bytes.Num()) < 0;
}

uint32 GetTypeHash(const FAcBiomeDigest& Digest)
{
	return FCrc::MemCrc32(Digest.Bytes.GetData(), Digest.Bytes.Num());
}
