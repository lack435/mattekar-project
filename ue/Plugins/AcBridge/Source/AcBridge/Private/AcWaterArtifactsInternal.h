#pragma once

#include "AcWaterArtifacts.h"

// Binary-format helpers shared by the water artifact parsers: AcWaterArtifacts.cpp (ACWR, ACWM,
// the group, and these definitions) and AcWaterArtifactsPair.cpp (the ACWB/ACWT pair).
namespace AcWaterArtifactsPrivate
{
static constexpr uint64 MaximumFileBytes = 512ull * 1024ull * 1024ull;

struct FSection
{
	uint32 Count = 0;
	uint64 Offset = 0;
	uint64 Bytes = 0;
	uint32 RecordBytes = 0;
};

uint16 ReadU16(const uint8* Data);
uint32 ReadU32(const uint8* Data);
int32 ReadI32(const uint8* Data);
uint64 ReadU64(const uint8* Data);
FAcWaterDigest ReadDigest(const uint8* Data);
FAcWaterDigest HashBytes(const uint8* Data, uint64 Count);
bool Fail(FString& Error, const TCHAR* Message);

// Validates the common header, identity block, and section directory of one artifact file.
// Defined in AcWaterArtifacts.cpp and explicitly instantiated there for the five-section
// ACWB/ACWT layout the pair parser uses.
template <uint32 SectionCount>
bool ParseEnvelope(
	TConstArrayView<uint8> Bytes, uint32 Magic,
	const uint32 (&Widths)[SectionCount], FSection (&Sections)[SectionCount],
	FAcWaterArtifactIdentities& OutIdentities, FString& OutError,
	bool bAllowRegistryIdentityZeros = false);
}
