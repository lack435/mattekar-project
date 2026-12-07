#pragma once

#include "AcBiomeDressingArtifact.h"
#include "Containers/ArrayView.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace AcBiomeDressingArtifactPrivate
{

inline constexpr uint32 AcbxMagic =
	static_cast<uint32>('A') |
	(static_cast<uint32>('C') << 8) |
	(static_cast<uint32>('B') << 16) |
	(static_cast<uint32>('X') << 24);
inline constexpr uint32 AcboMagic =
	static_cast<uint32>('A') |
	(static_cast<uint32>('C') << 8) |
	(static_cast<uint32>('B') << 16) |
	(static_cast<uint32>('O') << 24);
inline constexpr uint64 MaximumArtifactBytes = 512ull * 1024ull * 1024ull;
inline constexpr uint32 MaximumSectionRecords = 16'777'216u;
inline constexpr uint32 DynamicBoundsHeaderBytes = 192u;
inline constexpr uint32 DynamicBoundsRecordBytes = 152u;
inline constexpr uint32 CommonHeaderBytes = 336u;
inline constexpr uint32 DirectoryBytes = 64u;
inline constexpr uint32 DressingBlockBytes = 88u;
inline constexpr uint32 PlacementRecordBytes = 216u;
inline constexpr uint32 CoverageRecordBytes = 32u;
inline constexpr uint32 ExclusionBlockBytes = 88u;
inline constexpr uint32 ExclusionZoneBytes = 92u;
inline constexpr uint32 ExclusionMaskBytes = 84u;
inline constexpr uint32 ExclusionCellBytes = 24u;
inline constexpr uint32 ExclusionNeighborBytes = 44u;
inline constexpr uint32 RequiredSectionFlags = 1u;

struct FAcBiomeSection
{
	uint16 Kind = 0;
	uint32 Count = 0;
	uint64 Offset = 0;
	uint64 Bytes = 0;
	uint32 RecordBytes = 0;
	FAcBiomeDigest Digest;
};

void Fail(FString& OutError, const TCHAR* Message);
uint16 ReadU16(const uint8* Data);
int16 ReadI16(const uint8* Data);
uint32 ReadU32(const uint8* Data);
int32 ReadI32(const uint8* Data);
uint64 ReadU64(const uint8* Data);
FAcBiomeDigest ReadDigest(const uint8* Data);
FAcBiomeDigest HashBytes(const uint8* Data, uint64 Bytes);
FAcBiomeArtifactIdentities ReadIdentities(const uint8* Data);
bool IsZeroRange(const uint8* Data, uint64 Bytes);
uint64 Align8(uint64 Value);
bool RangeFits(uint64 Offset, uint64 Count, uint64 Total);
void HashUpdateU32(SHA256_CTX& Context, uint32 Value);
FAcBiomeDigest DomainHash(
	const ANSICHAR* Domain, std::initializer_list<TConstArrayView<uint8>> Parts);
TConstArrayView<uint8> DigestView(const FAcBiomeDigest& Digest);
bool ParseKeys(
	TConstArrayView<uint8> Bytes, const FAcBiomeSection& Section,
	TArray<FString>& OutKeys, TArray<TArray<uint8>>& OutKeyBytes, FString& OutError,
	const TCHAR* Label = TEXT("ACBD"));

}
