#pragma once

// MTRD binary-format constants, section/row record structs, and file-local read/parse
// helpers extracted from MattekarRenditionCatalog.cpp so the format definitions live in a
// dedicated translation unit. Everything lives in namespace MattekarRenditionCatalogPrivate;
// the module uses unity builds, so callers qualify these explicitly (or use a function-scope
// using-directive) instead of a file-scope using-directive. The VisitVariableSection template
// lives here; the non-template helper bodies live in MattekarRenditionCatalogFormat.cpp.

#include "CoreMinimal.h"

#include "MattekarRenditionCatalogUtilities.h"

struct FMattekarCandidateRepresentationsV2;

namespace MattekarRenditionCatalogPrivate
{
	constexpr uint64 MaxCatalogBytes = 512ull * 1024ull * 1024ull;
	constexpr uint32 HeaderBytes = 64;
	constexpr uint32 BaseSectionCount = 10;
	constexpr uint32 V2SectionCount = 11;
	constexpr uint32 MaxSectionCount = V2SectionCount;
	constexpr uint32 SectionBytes = 32;
	constexpr uint32 BaseDirectoryBytes = BaseSectionCount * SectionBytes;
	constexpr uint32 MaxStringBytes = 4096;
	constexpr uint64 MaxStringTableBytes = 256ull * 1024ull * 1024ull;

	constexpr uint32 SectionLimits[MaxSectionCount] = {
		1048576, 524288, 524288, 1048576, 262144,
		1048576, 1048576, 262144, 524288, 262144, 262144,
	};
	constexpr uint32 SectionStrides[MaxSectionCount] = {
		0, 0, 144, 4, 72, 8, 12, 48, 12, 0, 0,
	};

	struct FSection
	{
		uint64 Offset = 0;
		uint64 Bytes = 0;
		uint32 Count = 0;
		uint32 Stride = 0;
	};

	struct FMemberRow
	{
		uint32 RecordIndex = 0;
		uint8 Kind = 0;
		uint8 Role = 0;
	};

	struct FDependencyRow
	{
		uint32 KeyIndex = 0;
		uint8 Minimum = 0;
		uint8 Maximum = 0;
		uint32 LabelIndex = 0;
	};

	struct FBundleRow
	{
		uint32 KeyIndex = 0;
		uint8 Rendition = 0;
		uint8 FamilyMask = 0;
		uint32 FirstMember = 0;
		uint32 MemberCount = 0;
		uint32 FirstDependency = 0;
		uint32 DependencyCount = 0;
		uint32 FirstCompatibility = 0;
		uint32 CompatibilityCount = 0;
	};

	struct FRecordTuple
	{
		uint32 PayloadIndex = 0;
		uint32 TargetIndex = 0;
		uint32 BundleIndex = 0;
		uint8 Family = 0;
		uint8 Rendition = 0;
		uint8 CoverageRole = 0;

		bool operator==(const FRecordTuple& Other) const
		{
			return PayloadIndex == Other.PayloadIndex && TargetIndex == Other.TargetIndex &&
				BundleIndex == Other.BundleIndex && Family == Other.Family &&
				Rendition == Other.Rendition && CoverageRole == Other.CoverageRole;
		}

		friend uint32 GetTypeHash(const FRecordTuple& Value)
		{
			uint32 Hash = HashCombine(GetTypeHash(Value.PayloadIndex), GetTypeHash(Value.TargetIndex));
			Hash = HashCombine(Hash, GetTypeHash(Value.BundleIndex));
			Hash = HashCombine(Hash, GetTypeHash(Value.Family));
			Hash = HashCombine(Hash, GetTypeHash(Value.Rendition));
			return HashCombine(Hash, GetTypeHash(Value.CoverageRole));
		}
	};

	template <typename VisitorType>
	bool VisitVariableSection(
		TArrayView<const uint8> File,
		const FSection& Section,
		const TCHAR* Label,
		VisitorType&& Visitor,
		FString& OutError)
	{
		uint64 Offset = Section.Offset;
		const uint64 End = Section.Offset + Section.Bytes;
		for (uint32 Index = 0; Index < Section.Count; ++Index)
		{
			uint32 EntryBytes = 0;
			if (!MattekarRenditionCatalogPrivate::ReadU32(File, Offset, EntryBytes) || !MattekarRenditionCatalogPrivate::HasRange(File, Offset, EntryBytes) ||
				Offset + EntryBytes > End)
			{
				OutError = FString::Printf(TEXT("MTRD %s entry is truncated"), Label);
				return false;
			}
			const TArrayView<const uint8> Entry = File.Slice(static_cast<int32>(Offset), EntryBytes);
			if (!Visitor(Entry, Index, OutError)) { return false; }
			Offset += EntryBytes;
		}
		if (Offset != End)
		{
			OutError = FString::Printf(TEXT("MTRD %s section has trailing bytes"), Label);
			return false;
		}
		return true;
	}

	bool ReadU64(TArrayView<const uint8> Bytes, uint64& Offset, uint64& Out);
	bool IsZero(TArrayView<const uint8> Bytes, uint64 Offset, uint64 Count);
	bool IsAsciiField(TArrayView<const uint8> Value);
	bool IsApprovedObjectPath(TArrayView<const uint8> Value);
	bool ReadCountedBytes(
		TArrayView<const uint8> Bytes, uint64& Offset, TArray<uint8>& Out,
		uint32 Maximum = MAX_uint32);
	bool ReadCountedAscii(
		TArrayView<const uint8> Bytes, uint64& Offset, FString& Out,
		uint32 Maximum = MaxStringBytes);
	bool ParseRepresentationCandidate(
		TArrayView<const uint8> Entry,
		FMattekarCandidateRepresentationsV2& OutCandidate,
		FString& OutCandidateCoreId,
		FString& OutError);
}
