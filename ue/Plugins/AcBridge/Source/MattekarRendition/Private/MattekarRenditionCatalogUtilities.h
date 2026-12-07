#pragma once

// File-local parsing helpers extracted from MattekarRenditionCatalog.cpp so the catalog
// parser (MattekarRenditionCatalog.cpp) and the record parsers (MattekarRenditionRecords.cpp)
// share one definition across translation units. Everything lives in namespace
// MattekarRenditionCatalogPrivate; the module uses unity builds, so callers qualify these
// explicitly instead of a file-scope using-directive. Trivial predicates are inline here;
// the larger bodies live in MattekarRenditionCatalogUtilities.cpp.

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

#include <openssl/sha.h>

class FJsonObject;

namespace MattekarRenditionCatalogPrivate
{
	constexpr uint32 MaxKeyBytes = 4096;
	constexpr uint32 MaxQualifiers = 16;
	constexpr uint32 MaxKeyDepth = 4;

	inline bool IsAsciiLower(uint8 Ch) { return Ch >= 'a' && Ch <= 'z'; }
	inline bool IsAsciiUpper(uint8 Ch) { return Ch >= 'A' && Ch <= 'Z'; }
	inline bool IsAsciiDigit(uint8 Ch) { return Ch >= '0' && Ch <= '9'; }
	inline bool IsAsciiLowerAlnum(uint8 Ch) { return IsAsciiLower(Ch) || IsAsciiDigit(Ch); }

	inline bool HasRange(TArrayView<const uint8> Bytes, uint64 Offset, uint64 Count)
	{
		return Offset <= static_cast<uint64>(Bytes.Num()) &&
			Count <= static_cast<uint64>(Bytes.Num()) - Offset;
	}

	inline bool ReadU8(TArrayView<const uint8> Bytes, uint64& Offset, uint8& Out)
	{
		if (!HasRange(Bytes, Offset, 1)) { return false; }
		Out = Bytes[static_cast<int32>(Offset++)];
		return true;
	}

	inline TArray<uint8> U32Bytes(uint32 Value)
	{
		TArray<uint8> Result;
		Result.Add(static_cast<uint8>(Value));
		Result.Add(static_cast<uint8>(Value >> 8));
		Result.Add(static_cast<uint8>(Value >> 16));
		Result.Add(static_cast<uint8>(Value >> 24));
		return Result;
	}

	inline TArray<uint8> U64Bytes(uint64 Value)
	{
		TArray<uint8> Result;
		Result.Reserve(8);
		for (int32 Shift = 0; Shift < 64; Shift += 8)
		{
			Result.Add(static_cast<uint8>(Value >> Shift));
		}
		return Result;
	}

	inline bool EqualDigest(const uint8* A, const uint8* B)
	{
		uint8 Difference = 0;
		for (int32 Index = 0; Index < SHA256_DIGEST_LENGTH; ++Index)
		{
			Difference |= A[Index] ^ B[Index];
		}
		return Difference == 0;
	}

	inline TArray<uint8> AsciiBytes(const FString& Value)
	{
		TArray<uint8> Result;
		Result.Reserve(Value.Len());
		for (TCHAR Ch : Value) { Result.Add(static_cast<uint8>(Ch)); }
		return Result;
	}

	bool ReadU16(TArrayView<const uint8> Bytes, uint64& Offset, uint16& Out);
	bool ReadU32(TArrayView<const uint8> Bytes, uint64& Offset, uint32& Out);
	int32 CompareBytes(TArrayView<const uint8> A, TArrayView<const uint8> B);
	bool IsProjectSlug(TArrayView<const uint8> Value);
	bool IsLocalePart(
		TArrayView<const uint8> Part,
		int32 Position,
		bool& bSawScript,
		bool& bSawRegion,
		bool& bSawVariant);
	bool IsLocale(TArrayView<const uint8> Value);
	bool IsUtf8(TArrayView<const uint8> Value);
	bool CanonicalHash(
		const ANSICHAR* Domain,
		const TArray<TArray<uint8>>& Fields,
		uint8 (&OutDigest)[SHA256_DIGEST_LENGTH]);

	/**
	 * CanonicalHash's digest, streamed: the same preimage (the domain, a zero byte, the u32 field
	 * count, then each field as its u32 length and bytes, little-endian) without building the
	 * fields first. A field is added whole (AddField) or in parts after BeginField(Length). Finish
	 * fails unless exactly FieldCount fields of exactly their declared lengths arrived.
	 */
	class FCanonicalHasher final
	{
	public:
		FCanonicalHasher(const ANSICHAR* Domain, uint32 FieldCount);

		void AddField(TArrayView<const uint8> Field);
		void AddU32Field(uint32 Value);
		void BeginField(uint32 Length);
		void Append(TArrayView<const uint8> Part);
		void AppendU8(uint8 Value);
		bool Finish(uint8 (&OutDigest)[SHA256_DIGEST_LENGTH]);

	private:
		void Update(const void* Data, uint32 Length);
		void UpdateU32(uint32 Value);

		SHA256_CTX Context{};
		uint32 FieldsLeft = 0;
		uint32 FieldBytesLeft = 0;
		bool bValid = false;
	};

	/** Appends Value's four little-endian bytes (a field's length prefix, a revision). */
	inline void AppendU32Bytes(TArray<uint8>& Out, uint32 Value)
	{
		const uint8 Bytes[4] = {
			static_cast<uint8>(Value), static_cast<uint8>(Value >> 8),
			static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 24),
		};
		Out.Append(Bytes, 4);
	}
	bool ValidateKey(TArrayView<const uint8> Key, uint32 Depth, FString& OutError);
	bool IsValidJsonString(const FString& Value, int32& OutUtf8Bytes);
	bool PreflightEnvelopeJson(const FString& Text, FString& OutError);
	bool JsonUint(
		const TSharedPtr<FJsonObject>& Object,
		const TCHAR* Name,
		uint64 Maximum,
		uint64& OutValue);
	bool DecodeHex32(const FString& Value, TArray<uint8>& OutBytes);
}
