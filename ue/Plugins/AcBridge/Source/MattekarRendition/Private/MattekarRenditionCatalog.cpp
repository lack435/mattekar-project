#include "MattekarRenditionCatalog.h"

#include "Algo/AllOf.h"
#include "MattekarRepresentationPlanning.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "MattekarRenditionCatalogUtilities.h"
#include "MattekarRenditionCatalogFormat.h"

#if !defined(MATTEKAR_BOOTSTRAP_PARSER_ONLY)
#include "UObject/Object.h"
#endif

#include <openssl/sha.h>

bool FMattekarRenditionCatalog::ValidateCanonicalAssetKey(
	const TArrayView<const uint8> Key,
	FString& OutError)
{
	OutError.Reset();
	return MattekarRenditionCatalogPrivate::ValidateKey(Key, 0, OutError);
}

namespace MattekarRenditionCatalogPrivate
{
	struct FCatalogDigestKey32
	{
		uint8 Data[SHA256_DIGEST_LENGTH] = {};

		static bool FromBytes(TArrayView<const uint8> Value, FCatalogDigestKey32& OutKey)
		{
			if (Value.Num() != SHA256_DIGEST_LENGTH)
			{
				return false;
			}
			FMemory::Memcpy(OutKey.Data, Value.GetData(), SHA256_DIGEST_LENGTH);
			return true;
		}

		bool operator==(const FCatalogDigestKey32& Other) const
		{
			return FMemory::Memcmp(Data, Other.Data, SHA256_DIGEST_LENGTH) == 0;
		}

		friend uint32 GetTypeHash(const FCatalogDigestKey32& Key)
		{
			uint64 Head = 0;
			FMemory::Memcpy(&Head, Key.Data, sizeof(Head));
			return ::GetTypeHash(Head);
		}
	};

	// A bundle candidate's (key, rendition) identity. The rendition sits in the high word: UE hashes a
	// uint64 as low word + 23 x high word, so a key index in the low bits spreads over the buckets
	// (with the rendition in the low byte every identity shared a few hundred buckets, #1983).
	static uint64 CandidateIdentity(uint32 KeyIndex, uint8 Rendition)
	{
		return (static_cast<uint64>(Rendition) << 32) | KeyIndex;
	}

	// Sequential MTRD v1 catalog parse pipeline lifted out of FMattekarRenditionCatalog::Parse.
	// Each phase validates one span of the format and threads its results to later phases through
	// members; Run() drives them in the original order. The phase bodies are the former Parse
	// sections verbatim, so behavior is unchanged.
	class FCatalogParseSession
	{
	public:
		FCatalogParseSession(
			TArrayView<const uint8> InBytes,
			FMattekarRenditionCatalogSummary& InCatalog,
			FString& InError)
			: Bytes(InBytes), OutCatalog(InCatalog), OutError(InError)
		{
		}

		bool Run();

	private:
		bool ValidateHeaderAndDirectory();
		bool ParseStringAndKeyTables();
		bool ParsePathReferences();
		bool ParseAssetRecords();
		bool ParseMemberAndDependencyRows();
		bool ValidateCompatibilityTuples();
		bool ParseBundleCandidates();
		bool ValidateOwnershipAndFamilyClosure();
		bool ValidateCoverageTable();
		bool ParseCompositePreimages();
		bool LinkRuntimeProjection();
		bool ValidateSchemaV2Representations();
		void Finalize();

		TArrayView<const uint8> Bytes;
		FMattekarRenditionCatalogSummary& OutCatalog;
		FString& OutError;

		uint16 Schema = 0;
		uint32 Sections = 0;
		FSection Parsed[MaxSectionCount] = {};

		TArray<TArray<uint8>> RawStrings;
		TArray<TArray<uint8>> RawKeys;
		TArray<uint32> PathRefs;

		TArray<TArray<uint8>> RecordCoreIds;
		TArray<uint32> RecordBundleKeyIndices;
		TArray<uint8> RecordRenditions;
		TArray<uint8> RecordFamilies;
		uint32 ProvenanceCounts[4] = {};
		uint8 FamilyRenditionMasks[8] = {};

		TArray<FMemberRow> MemberRows;
		TArray<FDependencyRow> DependencyRows;
		TArray<FBundleRow> BundleRows;

		TArray<int32> RecordMembership;
		TArray<int32> MemberOwnership;
		TArray<int32> DependencyOwnership;
		TArray<int32> CompatibilityOwnership;

		TMap<uint64, TArray<uint8>> CandidateCoreIdsByIdentity;
		TMap<uint64, uint32> CandidateMemberCountsByIdentity;
		TMap<uint64, uint32> CandidateDependencyCountsByIdentity;

		TArray<TArray<int32>> DependencyGraph;
	};

	bool FCatalogParseSession::Run()
	{
		if (!ValidateHeaderAndDirectory()) { return false; }
		if (!ParseStringAndKeyTables()) { return false; }
		if (!ParsePathReferences()) { return false; }
		if (!ParseAssetRecords()) { return false; }
		if (!ParseMemberAndDependencyRows()) { return false; }
		if (!ValidateCompatibilityTuples()) { return false; }
		if (!ParseBundleCandidates()) { return false; }
		if (!ValidateOwnershipAndFamilyClosure()) { return false; }
		if (!ValidateCoverageTable()) { return false; }
		if (!ParseCompositePreimages()) { return false; }
		if (!LinkRuntimeProjection()) { return false; }
		if (!ValidateSchemaV2Representations()) { return false; }
		Finalize();
		return true;
	}
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ValidateHeaderAndDirectory()
{
	if (Bytes.Num() < static_cast<int32>(MattekarRenditionCatalogPrivate::HeaderBytes + MattekarRenditionCatalogPrivate::BaseDirectoryBytes) ||
		static_cast<uint64>(Bytes.Num()) > MattekarRenditionCatalogPrivate::MaxCatalogBytes)
	{
		OutError = TEXT("MTRD file byte length is outside v1 bounds");
		return false;
	}
	uint64 Offset = 0;
	if (Bytes[0] != 'M' || Bytes[1] != 'T' || Bytes[2] != 'R' || Bytes[3] != 'D')
	{
		OutError = TEXT("MTRD magic is invalid");
		return false;
	}
	Offset = 4;
	uint16 HeaderSize = 0;
	uint64 FileSize = 0, DirectoryOffset = 0, DirectorySize = 0;
	uint32 Flags = 0;
	if (!MattekarRenditionCatalogPrivate::ReadU16(Bytes, Offset, Schema) || !MattekarRenditionCatalogPrivate::ReadU16(Bytes, Offset, HeaderSize) ||
		!MattekarRenditionCatalogPrivate::ReadU64(Bytes, Offset, FileSize) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Offset, Sections) ||
		!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Offset, Flags) || !MattekarRenditionCatalogPrivate::ReadU64(Bytes, Offset, DirectoryOffset) ||
		!MattekarRenditionCatalogPrivate::ReadU64(Bytes, Offset, DirectorySize) || (Schema != 1 && Schema != 2) ||
		HeaderSize != MattekarRenditionCatalogPrivate::HeaderBytes || FileSize != static_cast<uint64>(Bytes.Num()) ||
		Sections != (Schema == 1 ? MattekarRenditionCatalogPrivate::BaseSectionCount : MattekarRenditionCatalogPrivate::V2SectionCount) || Flags != 0 ||
		DirectoryOffset != MattekarRenditionCatalogPrivate::HeaderBytes || DirectorySize != Sections * MattekarRenditionCatalogPrivate::SectionBytes ||
		!MattekarRenditionCatalogPrivate::IsZero(Bytes, 40, 24))
	{
		OutError = TEXT("MTRD header is invalid");
		return false;
	}

	uint64 ClaimedEnd = MattekarRenditionCatalogPrivate::HeaderBytes + DirectorySize;
	for (uint32 Index = 0; Index < Sections; ++Index)
	{
		Offset = MattekarRenditionCatalogPrivate::HeaderBytes + Index * MattekarRenditionCatalogPrivate::SectionBytes;
		uint16 Kind = 0, Version = 0;
		uint32 SectionFlags = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU16(Bytes, Offset, Kind) || !MattekarRenditionCatalogPrivate::ReadU16(Bytes, Offset, Version) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Offset, SectionFlags) || !MattekarRenditionCatalogPrivate::ReadU64(Bytes, Offset, Parsed[Index].Offset) ||
			!MattekarRenditionCatalogPrivate::ReadU64(Bytes, Offset, Parsed[Index].Bytes) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Offset, Parsed[Index].Count) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Offset, Parsed[Index].Stride) || Kind != Index + 1 || Version != 1 ||
			SectionFlags != 0 || Parsed[Index].Count > MattekarRenditionCatalogPrivate::SectionLimits[Index] ||
			Parsed[Index].Stride != MattekarRenditionCatalogPrivate::SectionStrides[Index] || Parsed[Index].Offset % 8 != 0 ||
			(Index == 0 && Parsed[Index].Bytes > MattekarRenditionCatalogPrivate::MaxStringTableBytes) ||
			Parsed[Index].Offset < ClaimedEnd || !MattekarRenditionCatalogPrivate::HasRange(Bytes, Parsed[Index].Offset, Parsed[Index].Bytes) ||
			!MattekarRenditionCatalogPrivate::IsZero(Bytes, ClaimedEnd, Parsed[Index].Offset - ClaimedEnd))
		{
			OutError = TEXT("MTRD section descriptor is invalid");
			return false;
		}
		if (Parsed[Index].Stride != 0 &&
			(Parsed[Index].Count > MAX_uint64 / Parsed[Index].Stride ||
			 Parsed[Index].Bytes != static_cast<uint64>(Parsed[Index].Count) * Parsed[Index].Stride))
		{
			OutError = TEXT("MTRD fixed section byte length is invalid");
			return false;
		}
		ClaimedEnd = Parsed[Index].Offset + Parsed[Index].Bytes;
	}
	if (ClaimedEnd != static_cast<uint64>(Bytes.Num()))
	{
		OutError = TEXT("MTRD has trailing bytes");
		return false;
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ParseStringAndKeyTables()
{
	TArray<uint8> Previous;
	if (!MattekarRenditionCatalogPrivate::VisitVariableSection(Bytes, Parsed[0], TEXT("string"),
		[&Previous](TArrayView<const uint8> Entry, uint32, FString& Error)
		{
			if (Entry.Num() < 1 || Entry.Num() > static_cast<int32>(MattekarRenditionCatalogPrivate::MaxStringBytes) || !MattekarRenditionCatalogPrivate::IsUtf8(Entry) ||
				(!Previous.IsEmpty() && MattekarRenditionCatalogPrivate::CompareBytes(Previous, Entry) >= 0))
			{
				Error = TEXT("MTRD string table is invalid or noncanonical");
				return false;
			}
			Previous = TArray<uint8>(Entry);
			return true;
		}, OutError))
	{
		return false;
	}
	Previous.Reset();
	if (!MattekarRenditionCatalogPrivate::VisitVariableSection(Bytes, Parsed[1], TEXT("key"),
		[&Previous](TArrayView<const uint8> Entry, uint32, FString& Error)
		{
			if (!MattekarRenditionCatalogPrivate::ValidateKey(Entry, 0, Error) || (!Previous.IsEmpty() && MattekarRenditionCatalogPrivate::CompareBytes(Previous, Entry) >= 0))
			{
				if (Error.IsEmpty()) { Error = TEXT("MTRD key table is noncanonical"); }
				return false;
			}
			Previous = TArray<uint8>(Entry);
			return true;
		}, OutError))
	{
		return false;
	}

	RawStrings.Reserve(Parsed[0].Count);
	RawKeys.Reserve(Parsed[1].Count);
	if (!MattekarRenditionCatalogPrivate::VisitVariableSection(Bytes, Parsed[0], TEXT("string"),
		[this](TArrayView<const uint8> Entry, uint32, FString&)
		{
			RawStrings.Emplace(Entry);
			return true;
		}, OutError) ||
		!MattekarRenditionCatalogPrivate::VisitVariableSection(Bytes, Parsed[1], TEXT("key"),
		[this](TArrayView<const uint8> Entry, uint32, FString&)
		{
			RawKeys.Emplace(Entry);
			return true;
		}, OutError))
	{
		return false;
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ParsePathReferences()
{
	PathRefs.Reserve(Parsed[3].Count);
	for (uint32 Index = 0; Index < Parsed[3].Count; ++Index)
	{
		uint64 Cursor = Parsed[3].Offset + static_cast<uint64>(Index) * 4;
		uint32 StringIndex = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, StringIndex) || StringIndex >= static_cast<uint32>(RawStrings.Num()))
		{
			OutError = TEXT("MTRD path reference names a missing string");
			return false;
		}
		PathRefs.Add(StringIndex);
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ParseAssetRecords()
{
	TArray<bool> UsedPaths;
	UsedPaths.Init(false, PathRefs.Num());
	TArrayView<const uint8> PreviousRecordId;
	RecordCoreIds.Reserve(Parsed[2].Count);
	RecordBundleKeyIndices.Reserve(Parsed[2].Count);
	RecordRenditions.Reserve(Parsed[2].Count);
	RecordFamilies.Reserve(Parsed[2].Count);
	TSet<MattekarRenditionCatalogPrivate::FRecordTuple> RecordTuples;
	RecordTuples.Reserve(Parsed[2].Count);
	OutCatalog.RuntimeRecords.Reserve(OutCatalog.RuntimeRecords.Num() + Parsed[2].Count);
	for (uint32 Index = 0; Index < Parsed[2].Count; ++Index)
	{
		const uint64 RowOffset = Parsed[2].Offset + static_cast<uint64>(Index) * 144;
		const TArrayView<const uint8> CoreId = Bytes.Slice(static_cast<int32>(RowOffset), 32);
		uint64 Cursor = RowOffset + 32;
		uint32 PayloadIndex = 0, TargetIndex = 0, ClassIndex = 0;
		uint32 FirstPath = 0, BundleIndex = 0, RecipeIndex = 0, LicenseIndex = 0, ProvidesIndex = 0;
		uint32 RecipeRevision = 0, ProvidesRevision = 0;
		uint16 PathCount = 0;
		uint8 Family = 0, Rendition = 0, Coverage = 0, Provenance = 0, Relation = 0, CoverageRole = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, PayloadIndex) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, TargetIndex) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Family) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Rendition) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Coverage) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Provenance) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, ClassIndex) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, FirstPath) ||
			!MattekarRenditionCatalogPrivate::ReadU16(Bytes, Cursor, PathCount) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Relation) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, CoverageRole) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, BundleIndex) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, RecipeIndex) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, LicenseIndex) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, ProvidesIndex) || !MattekarRenditionCatalogPrivate::HasRange(Bytes, Cursor, 64))
		{
			OutError = TEXT("MTRD asset record is truncated");
			return false;
		}
		const TArrayView<const uint8> SourceHash = Bytes.Slice(static_cast<int32>(Cursor), 32);
		Cursor += 32;
		const TArrayView<const uint8> AuthoringHash = Bytes.Slice(static_cast<int32>(Cursor), 32);
		Cursor += 32;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, RecipeRevision) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, ProvidesRevision) ||
			PayloadIndex >= static_cast<uint32>(RawKeys.Num()) ||
			TargetIndex >= static_cast<uint32>(RawKeys.Num()) ||
			BundleIndex >= static_cast<uint32>(RawKeys.Num()) ||
			ClassIndex >= static_cast<uint32>(RawStrings.Num()) ||
			RecipeIndex >= static_cast<uint32>(RawStrings.Num()) ||
			LicenseIndex >= static_cast<uint32>(RawStrings.Num()) ||
			ProvidesIndex >= static_cast<uint32>(RawStrings.Num()) ||
			Family > 7 || Rendition > 2 || Coverage > 3 || Provenance > 3 || Relation > 2 ||
			!MattekarRenditionCatalogPrivate::IsAsciiField(RawStrings[ClassIndex]) || !MattekarRenditionCatalogPrivate::IsAsciiField(RawStrings[RecipeIndex]) ||
			!MattekarRenditionCatalogPrivate::IsAsciiField(RawStrings[LicenseIndex]) || !MattekarRenditionCatalogPrivate::IsAsciiField(RawStrings[ProvidesIndex]) ||
			(Relation == 0 && PayloadIndex != TargetIndex) ||
			(Relation != 0 && PayloadIndex == TargetIndex) ||
			PathCount == 0 || FirstPath > static_cast<uint32>(PathRefs.Num()) ||
			PathCount > static_cast<uint32>(PathRefs.Num()) - FirstPath)
		{
			OutError = TEXT("MTRD asset record contains an invalid index, enum, or range");
			return false;
		}
		// The RecordCoreId preimage, hashed as it is read (#1983).
		MattekarRenditionCatalogPrivate::FCanonicalHasher Hasher("MattekarRecordCoreV1", 12u + PathCount);
		const uint8 EnumField[] = {Family, Rendition, Coverage, Provenance, Relation, CoverageRole};
		Hasher.AddField(RawKeys[PayloadIndex]);
		Hasher.AddField(RawKeys[TargetIndex]);
		Hasher.AddField(EnumField);
		Hasher.AddField(RawStrings[ClassIndex]);
		Hasher.AddField(RawKeys[BundleIndex]);
		Hasher.AddField(RawStrings[RecipeIndex]);
		Hasher.AddU32Field(RecipeRevision);
		Hasher.AddField(RawStrings[LicenseIndex]);
		Hasher.AddField(SourceHash);
		Hasher.AddField(AuthoringHash);
		Hasher.AddField(RawStrings[ProvidesIndex]);
		Hasher.AddU32Field(ProvidesRevision);
		const TArray<uint8>* PreviousPath = nullptr;
		for (uint32 PathIndex = FirstPath; PathIndex < FirstPath + PathCount; ++PathIndex)
		{
			if (UsedPaths[PathIndex])
			{
				OutError = TEXT("MTRD asset record path ranges overlap");
				return false;
			}
			UsedPaths[PathIndex] = true;
			const TArray<uint8>& Path = RawStrings[PathRefs[PathIndex]];
			if (!MattekarRenditionCatalogPrivate::IsApprovedObjectPath(Path) ||
				(PreviousPath && !PreviousPath->IsEmpty() &&
				 MattekarRenditionCatalogPrivate::CompareBytes(*PreviousPath, Path) >= 0))
			{
				OutError = TEXT("MTRD asset record path is invalid or noncanonical");
				return false;
			}
			PreviousPath = &Path;
			Hasher.AddField(Path);
		}
		uint8 Computed[SHA256_DIGEST_LENGTH];
		if (!Hasher.Finish(Computed) ||
			!MattekarRenditionCatalogPrivate::EqualDigest(CoreId.GetData(), Computed))
		{
			OutError = TEXT("MTRD RecordCoreId digest mismatch");
			return false;
		}
		if (!PreviousRecordId.IsEmpty() && MattekarRenditionCatalogPrivate::CompareBytes(PreviousRecordId, CoreId) >= 0)
		{
			OutError = TEXT("MTRD asset record table is noncanonical");
			return false;
		}
		PreviousRecordId = CoreId;
		const MattekarRenditionCatalogPrivate::FRecordTuple Tuple = {
			PayloadIndex, TargetIndex, BundleIndex, Family, Rendition, CoverageRole,
		};
		if (RecordTuples.Contains(Tuple))
		{
			OutError = TEXT("MTRD asset-record target tuple is duplicate");
			return false;
		}
		RecordTuples.Add(Tuple);
		++ProvenanceCounts[Provenance];
		FamilyRenditionMasks[Family] |= static_cast<uint8>(1u << Rendition);
		RecordCoreIds.Emplace(CoreId);
		RecordBundleKeyIndices.Add(BundleIndex);
		RecordRenditions.Add(Rendition);
		RecordFamilies.Add(Family);
		FMattekarRenditionCatalogSummary::FRuntimeRecord& RuntimeRecord =
			OutCatalog.RuntimeRecords.AddDefaulted_GetRef();
		RuntimeRecord.RecordCoreId.Append(CoreId.GetData(), CoreId.Num());
		RuntimeRecord.PayloadKeyIndex = PayloadIndex;
		RuntimeRecord.TargetKeyIndex = TargetIndex;
		RuntimeRecord.ProvidesContractStringIndex = ProvidesIndex;
		RuntimeRecord.ProvidesContractRevision = ProvidesRevision;
		RuntimeRecord.ExpectedClassIndex = ClassIndex;
		RuntimeRecord.FirstPathReference = FirstPath;
		RuntimeRecord.PathCount = PathCount;
		RuntimeRecord.Family = Family;
		RuntimeRecord.Rendition = Rendition;
		RuntimeRecord.Coverage = Coverage;
		RuntimeRecord.Relation = Relation;
		RuntimeRecord.CoverageRole = CoverageRole;
	}
	for (bool bUsed : UsedPaths)
	{
		if (!bUsed)
		{
			OutError = TEXT("MTRD path-reference table contains an unclaimed row");
			return false;
		}
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ParseMemberAndDependencyRows()
{
	MemberRows.Reserve(Parsed[5].Count);
	for (uint32 Index = 0; Index < Parsed[5].Count; ++Index)
	{
		uint64 Cursor = Parsed[5].Offset + static_cast<uint64>(Index) * 8;
		uint32 RecordIndex = 0;
		uint8 Kind = 0, Role = 0;
		uint16 Reserved = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, RecordIndex) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Kind) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Role) || !MattekarRenditionCatalogPrivate::ReadU16(Bytes, Cursor, Reserved) ||
			RecordIndex >= Parsed[2].Count || Kind > 1 || Reserved != 0)
		{
			OutError = TEXT("MTRD bundle member is invalid");
			return false;
		}
		MemberRows.Add({RecordIndex, Kind, Role});
	}
	DependencyRows.Reserve(Parsed[6].Count);
	for (uint32 Index = 0; Index < Parsed[6].Count; ++Index)
	{
		uint64 Cursor = Parsed[6].Offset + static_cast<uint64>(Index) * 12;
		uint32 KeyIndex = 0, LabelIndex = 0;
		uint8 Minimum = 0, Maximum = 0;
		uint16 DependencyFlags = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, KeyIndex) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Minimum) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Maximum) || !MattekarRenditionCatalogPrivate::ReadU16(Bytes, Cursor, DependencyFlags) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, LabelIndex) || KeyIndex >= static_cast<uint32>(RawKeys.Num()) ||
			LabelIndex >= static_cast<uint32>(RawStrings.Num()) || Minimum > Maximum ||
			Maximum > 2 || DependencyFlags != 0 || !MattekarRenditionCatalogPrivate::IsAsciiField(RawStrings[LabelIndex]))
		{
			OutError = TEXT("MTRD dependency row is invalid");
			return false;
		}
		DependencyRows.Add({KeyIndex, Minimum, Maximum, LabelIndex});
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ValidateCompatibilityTuples()
{
	for (uint32 Index = 0; Index < Parsed[7].Count; ++Index)
	{
		const uint64 RowOffset = Parsed[7].Offset + static_cast<uint64>(Index) * 48;
		const TArrayView<const uint8> TupleId = Bytes.Slice(static_cast<int32>(RowOffset), 32);
		const TArrayView<const uint8> Vector = Bytes.Slice(static_cast<int32>(RowOffset + 32), 16);
		for (int32 Family = 0; Family < 8; ++Family)
		{
			if (Vector[Family] > 2 || Vector[Family + 8] > Vector[Family])
			{
				OutError = TEXT("MTRD compatibility tuple promotes or contains an unknown rendition");
				return false;
			}
		}
		MattekarRenditionCatalogPrivate::FCanonicalHasher Hasher("MattekarCompatibilityTupleV1", 1);
		Hasher.AddField(Vector);
		uint8 Computed[SHA256_DIGEST_LENGTH];
		if (!Hasher.Finish(Computed) ||
			!MattekarRenditionCatalogPrivate::EqualDigest(TupleId.GetData(), Computed))
		{
			OutError = TEXT("MTRD compatibility tuple digest mismatch");
			return false;
		}
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ParseBundleCandidates()
{
	RecordMembership.Init(0, RecordCoreIds.Num());
	MemberOwnership.Init(0, MemberRows.Num());
	DependencyOwnership.Init(0, DependencyRows.Num());
	CompatibilityOwnership.Init(0, Parsed[7].Count);
	TArrayView<const uint8> PreviousBundleId;
	TSet<uint64> BundleIdentities;
	BundleIdentities.Reserve(Parsed[4].Count);
	CandidateCoreIdsByIdentity.Reserve(Parsed[4].Count);
	CandidateMemberCountsByIdentity.Reserve(Parsed[4].Count);
	CandidateDependencyCountsByIdentity.Reserve(Parsed[4].Count);
	OutCatalog.RuntimeCandidates.Reserve(OutCatalog.RuntimeCandidates.Num() + Parsed[4].Count);
	BundleRows.Reserve(Parsed[4].Count);
	// Reused across bundles so the loop does not allocate per bundle (#1983).
	TSet<uint32> CandidateRecordIndices;
	TArray<uint8> DependencyField;
	TArray<uint8> PreviousDependencyField;
	for (uint32 Index = 0; Index < Parsed[4].Count; ++Index)
	{
		const uint64 RowOffset = Parsed[4].Offset + static_cast<uint64>(Index) * 72;
		const TArrayView<const uint8> CoreId = Bytes.Slice(static_cast<int32>(RowOffset), 32);
		uint64 Cursor = RowOffset + 32;
		uint32 KeyIndex = 0, RecipeIndex = 0, RecipeRevision = 0;
		uint32 FirstMember = 0, MemberCount = 0, FirstDependency = 0, DependencyCount = 0;
		uint32 FirstCompatibility = 0, CompatibilityCount = 0;
		uint8 Rendition = 0, FamilyMask = 0, Coverage = 0, Fallback = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, KeyIndex) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Rendition) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, FamilyMask) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Coverage) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Fallback) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, RecipeIndex) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, RecipeRevision) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, FirstMember) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, MemberCount) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, FirstDependency) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, DependencyCount) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, FirstCompatibility) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, CompatibilityCount) ||
			KeyIndex >= static_cast<uint32>(RawKeys.Num()) ||
			RecipeIndex >= static_cast<uint32>(RawStrings.Num()) || Rendition > 2 ||
			FamilyMask == 0 || Coverage > 3 || Fallback > 1 || MemberCount == 0 ||
			!MattekarRenditionCatalogPrivate::IsAsciiField(RawStrings[RecipeIndex]) ||
			FirstMember > static_cast<uint32>(MemberRows.Num()) ||
			MemberCount > static_cast<uint32>(MemberRows.Num()) - FirstMember ||
			FirstDependency > static_cast<uint32>(DependencyRows.Num()) ||
			DependencyCount > static_cast<uint32>(DependencyRows.Num()) - FirstDependency ||
			FirstCompatibility > Parsed[7].Count ||
			CompatibilityCount > Parsed[7].Count - FirstCompatibility)
		{
			OutError = TEXT("MTRD bundle candidate contains an invalid index, enum, or range");
			return false;
		}

		// The CandidateCoreId preimage: key, enums, recipe, revision, then a field per member,
		// dependency and compatibility tuple, hashed as it is read.
		MattekarRenditionCatalogPrivate::FCanonicalHasher Hasher("MattekarCandidateCoreV1",
			4 + MemberCount + DependencyCount + CompatibilityCount);
		Hasher.AddField(RawKeys[KeyIndex]);
		const uint8 EnumField[] = {Rendition, FamilyMask, Coverage, Fallback};
		Hasher.AddField(EnumField);
		Hasher.AddField(RawStrings[RecipeIndex]);
		Hasher.AddU32Field(RecipeRevision);
		int32 PreviousMemberKind = -1;
		const TArray<uint8>* PreviousMemberCoreId = nullptr;
		CandidateRecordIndices.Reset();
		for (uint32 MemberIndex = FirstMember; MemberIndex < FirstMember + MemberCount; ++MemberIndex)
		{
			const MattekarRenditionCatalogPrivate::FMemberRow& Member = MemberRows[MemberIndex];
			const TArray<uint8>& MemberCoreId = RecordCoreIds[Member.RecordIndex];
			if (CandidateRecordIndices.Contains(Member.RecordIndex) ||
				Member.Kind < PreviousMemberKind ||
				(Member.Kind == PreviousMemberKind && PreviousMemberCoreId && !PreviousMemberCoreId->IsEmpty() &&
				 MattekarRenditionCatalogPrivate::CompareBytes(*PreviousMemberCoreId, MemberCoreId) >= 0))
			{
				OutError = TEXT("MTRD bundle members are duplicate or noncanonical");
				return false;
			}
			CandidateRecordIndices.Add(Member.RecordIndex);
			PreviousMemberKind = Member.Kind;
			PreviousMemberCoreId = &MemberCoreId;
			Hasher.BeginField(2 + static_cast<uint32>(MemberCoreId.Num()));
			Hasher.AppendU8(Member.Kind);
			Hasher.AppendU8(Member.Role);
			Hasher.Append(MemberCoreId);
			++MemberOwnership[MemberIndex];
			++RecordMembership[Member.RecordIndex];
			if (RecordBundleKeyIndices[Member.RecordIndex] != KeyIndex ||
				RecordRenditions[Member.RecordIndex] != Rendition)
			{
				OutError = TEXT("MTRD record and bundle logical membership disagree");
				return false;
			}
		}
		PreviousDependencyField.Reset();
		for (uint32 DependencyIndex = FirstDependency;
			DependencyIndex < FirstDependency + DependencyCount; ++DependencyIndex)
		{
			const MattekarRenditionCatalogPrivate::FDependencyRow& Dependency = DependencyRows[DependencyIndex];
			const TArray<uint8>& DependencyKey = RawKeys[Dependency.KeyIndex];
			const TArray<uint8>& DependencyLabel = RawStrings[Dependency.LabelIndex];
			DependencyField.Reset();
			MattekarRenditionCatalogPrivate::AppendU32Bytes(DependencyField, static_cast<uint32>(DependencyKey.Num()));
			DependencyField.Append(DependencyKey);
			DependencyField.Add(Dependency.Minimum);
			DependencyField.Add(Dependency.Maximum);
			MattekarRenditionCatalogPrivate::AppendU32Bytes(DependencyField, static_cast<uint32>(DependencyLabel.Num()));
			DependencyField.Append(DependencyLabel);
			if (!PreviousDependencyField.IsEmpty() && MattekarRenditionCatalogPrivate::CompareBytes(PreviousDependencyField, DependencyField) >= 0)
			{
				OutError = TEXT("MTRD bundle dependencies are duplicate or noncanonical");
				return false;
			}
			Hasher.AddField(DependencyField);
			Swap(PreviousDependencyField, DependencyField);
			++DependencyOwnership[DependencyIndex];
		}
		TArrayView<const uint8> PreviousCompatibilityId;
		for (uint32 CompatibilityIndex = FirstCompatibility;
			CompatibilityIndex < FirstCompatibility + CompatibilityCount; ++CompatibilityIndex)
		{
			const uint64 CompatibilityOffset = Parsed[7].Offset +
				static_cast<uint64>(CompatibilityIndex) * 48;
			const TArrayView<const uint8> CompatibilityId = Bytes.Slice(
				static_cast<int32>(CompatibilityOffset), 32);
			if (!PreviousCompatibilityId.IsEmpty() &&
				MattekarRenditionCatalogPrivate::CompareBytes(PreviousCompatibilityId, CompatibilityId) >= 0)
			{
				OutError = TEXT("MTRD compatibility tuples are duplicate or noncanonical");
				return false;
			}
			PreviousCompatibilityId = CompatibilityId;
			Hasher.AddField(Bytes.Slice(static_cast<int32>(CompatibilityOffset), 48));
			++CompatibilityOwnership[CompatibilityIndex];
		}
		uint8 Computed[SHA256_DIGEST_LENGTH];
		if (!Hasher.Finish(Computed) ||
			!MattekarRenditionCatalogPrivate::EqualDigest(CoreId.GetData(), Computed))
		{
			OutError = TEXT("MTRD CandidateCoreId digest mismatch");
			return false;
		}
		if (!PreviousBundleId.IsEmpty() && MattekarRenditionCatalogPrivate::CompareBytes(PreviousBundleId, CoreId) >= 0)
		{
			OutError = TEXT("MTRD bundle table is noncanonical");
			return false;
		}
		PreviousBundleId = CoreId;
		const uint64 Identity = MattekarRenditionCatalogPrivate::CandidateIdentity(KeyIndex, Rendition);
		if (BundleIdentities.Contains(Identity))
		{
			OutError = TEXT("MTRD bundle key/rendition is duplicate");
			return false;
		}
		BundleIdentities.Add(Identity);
		CandidateCoreIdsByIdentity.Add(Identity, TArray<uint8>(CoreId));
		CandidateMemberCountsByIdentity.Add(Identity, MemberCount);
		CandidateDependencyCountsByIdentity.Add(Identity, DependencyCount);
		BundleRows.Add({
			KeyIndex, Rendition, FamilyMask, FirstMember, MemberCount,
			FirstDependency, DependencyCount, FirstCompatibility, CompatibilityCount,
		});
		FMattekarRenditionCatalogSummary::FRuntimeCandidate& RuntimeCandidate =
			OutCatalog.RuntimeCandidates.AddDefaulted_GetRef();
		RuntimeCandidate.CandidateCoreId.Append(CoreId.GetData(), CoreId.Num());
		RuntimeCandidate.BundleKeyIndex = KeyIndex;
		RuntimeCandidate.RecipeStringIndex = RecipeIndex;
		RuntimeCandidate.RecipeRevision = RecipeRevision;
		RuntimeCandidate.Rendition = Rendition;
		RuntimeCandidate.FamilyMask = FamilyMask;
		RuntimeCandidate.Coverage = Coverage;
		RuntimeCandidate.Fallback = Fallback;
		RuntimeCandidate.Members.Reserve(MemberCount);
		for (uint32 MemberIndex = FirstMember;
			MemberIndex < FirstMember + MemberCount; ++MemberIndex)
		{
			const MattekarRenditionCatalogPrivate::FMemberRow& Member = MemberRows[MemberIndex];
			RuntimeCandidate.Members.Add({Member.RecordIndex, Member.Kind, Member.Role});
		}
		RuntimeCandidate.Dependencies.Reserve(DependencyCount);
		for (uint32 DependencyIndex = FirstDependency;
			DependencyIndex < FirstDependency + DependencyCount; ++DependencyIndex)
		{
			const MattekarRenditionCatalogPrivate::FDependencyRow& Dependency = DependencyRows[DependencyIndex];
			RuntimeCandidate.Dependencies.Add({
				Dependency.KeyIndex, Dependency.LabelIndex,
				Dependency.Minimum, Dependency.Maximum,
			});
		}
		RuntimeCandidate.Compatibility.Reserve(CompatibilityCount);
		for (uint32 CompatibilityIndex = FirstCompatibility;
			CompatibilityIndex < FirstCompatibility + CompatibilityCount; ++CompatibilityIndex)
		{
			const uint64 CompatibilityOffset = Parsed[7].Offset +
				static_cast<uint64>(CompatibilityIndex) * 48 + 32;
			FMattekarRenditionCatalogSummary::FRuntimeCompatibility& Compatibility =
				RuntimeCandidate.Compatibility.AddDefaulted_GetRef();
			FMemory::Memcpy(Compatibility.Requested,
				Bytes.GetData() + CompatibilityOffset, 8);
			FMemory::Memcpy(Compatibility.Effective,
				Bytes.GetData() + CompatibilityOffset + 8, 8);
		}
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ValidateOwnershipAndFamilyClosure()
{
	for (int32 Count : RecordMembership)
	{
		if (Count != 1) { OutError = TEXT("MTRD record membership is not exactly one"); return false; }
	}
	for (int32 Count : MemberOwnership)
	{
		if (Count != 1) { OutError = TEXT("MTRD member ownership is not exactly one"); return false; }
	}
	for (int32 Count : DependencyOwnership)
	{
		if (Count != 1) { OutError = TEXT("MTRD dependency ownership is not exactly one"); return false; }
	}
	for (int32 Count : CompatibilityOwnership)
	{
		if (Count != 1) { OutError = TEXT("MTRD compatibility ownership is not exactly one"); return false; }
	}

	TMap<uint32, TArray<int32>> CandidatesByKey;
	for (int32 BundleIndex = 0; BundleIndex < BundleRows.Num(); ++BundleIndex)
	{
		CandidatesByKey.FindOrAdd(BundleRows[BundleIndex].KeyIndex).Add(BundleIndex);
	}
	DependencyGraph.SetNum(BundleRows.Num());
	for (int32 BundleIndex = 0; BundleIndex < BundleRows.Num(); ++BundleIndex)
	{
		const MattekarRenditionCatalogPrivate::FBundleRow& Bundle = BundleRows[BundleIndex];
		for (uint32 DependencyIndex = Bundle.FirstDependency;
			DependencyIndex < Bundle.FirstDependency + Bundle.DependencyCount; ++DependencyIndex)
		{
			const MattekarRenditionCatalogPrivate::FDependencyRow& Dependency = DependencyRows[DependencyIndex];
			const TArray<int32>* Candidates = CandidatesByKey.Find(Dependency.KeyIndex);
			bool bMatched = false;
			if (Candidates != nullptr)
			{
				for (int32 CandidateIndex : *Candidates)
				{
					const uint8 CandidateRendition = BundleRows[CandidateIndex].Rendition;
					if (CandidateRendition >= Dependency.Minimum && CandidateRendition <= Dependency.Maximum)
					{
						DependencyGraph[BundleIndex].Add(CandidateIndex);
						bMatched = true;
					}
				}
			}
			if (!bMatched)
			{
				OutError = TEXT("MTRD dependency closure is missing");
				return false;
			}
		}
	}
	TArray<uint8> VisitState;
	VisitState.Init(0, BundleRows.Num());
	TFunction<bool(int32, int32)> VisitBundle = [&](int32 BundleIndex, int32 Depth)
	{
		if (Depth > 64) { OutError = TEXT("MTRD dependency depth exceeds v1 bound"); return false; }
		if (VisitState[BundleIndex] == 1) { OutError = TEXT("MTRD dependency graph contains a cycle"); return false; }
		if (VisitState[BundleIndex] == 2) { return true; }
		VisitState[BundleIndex] = 1;
		for (int32 ChildIndex : DependencyGraph[BundleIndex])
		{
			if (!VisitBundle(ChildIndex, Depth + 1)) { return false; }
		}
		VisitState[BundleIndex] = 2;
		return true;
	};
	for (int32 BundleIndex = 0; BundleIndex < BundleRows.Num(); ++BundleIndex)
	{
		if (!VisitBundle(BundleIndex, 1)) { return false; }
		const MattekarRenditionCatalogPrivate::FBundleRow& Bundle = BundleRows[BundleIndex];
		uint8 DerivedMask = 0;
		for (uint32 MemberIndex = Bundle.FirstMember;
			MemberIndex < Bundle.FirstMember + Bundle.MemberCount; ++MemberIndex)
		{
			DerivedMask |= static_cast<uint8>(1u << RecordFamilies[MemberRows[MemberIndex].RecordIndex]);
		}
		TArray<int32> Pending = DependencyGraph[BundleIndex];
		TSet<int32> Closure;
		while (!Pending.IsEmpty())
		{
			const int32 DependencyIndex = Pending.Pop(EAllowShrinking::No);
			if (Closure.Contains(DependencyIndex)) { continue; }
			Closure.Add(DependencyIndex);
			DerivedMask |= BundleRows[DependencyIndex].FamilyMask;
			Pending.Append(DependencyGraph[DependencyIndex]);
		}
		for (uint32 CompatibilityIndex = Bundle.FirstCompatibility;
			CompatibilityIndex < Bundle.FirstCompatibility + Bundle.CompatibilityCount;
			++CompatibilityIndex)
		{
			const uint64 VectorOffset = Parsed[7].Offset +
				static_cast<uint64>(CompatibilityIndex) * 48 + 32;
			for (int32 Family = 0; Family < 8; ++Family)
			{
				if (Bytes[static_cast<int32>(VectorOffset + Family)] != 0 ||
					Bytes[static_cast<int32>(VectorOffset + Family + 8)] != 0)
				{
					DerivedMask |= static_cast<uint8>(1u << Family);
				}
			}
		}
		if (DerivedMask != Bundle.FamilyMask)
		{
			OutError = TEXT("MTRD bundle family mask does not match transitive closure");
			return false;
		}
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ValidateCoverageTable()
{
	uint64 PreviousCoverageOrder = 0;
	bool bHasPreviousCoverage = false;
	for (uint32 Index = 0; Index < Parsed[8].Count; ++Index)
	{
		uint64 Cursor = Parsed[8].Offset + static_cast<uint64>(Index) * 12;
		uint32 KeyIndex = 0, ReasonIndex = 0;
		uint8 Family = 0, Rendition = 0, Disposition = 0, Role = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, KeyIndex) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Family) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Rendition) || !MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Disposition) ||
			!MattekarRenditionCatalogPrivate::ReadU8(Bytes, Cursor, Role) || !MattekarRenditionCatalogPrivate::ReadU32(Bytes, Cursor, ReasonIndex) ||
			KeyIndex >= static_cast<uint32>(RawKeys.Num()) ||
			ReasonIndex >= static_cast<uint32>(RawStrings.Num()) ||
			Family > 7 || Rendition > 2 || Disposition > 3)
		{
			OutError = TEXT("MTRD coverage row is invalid");
			return false;
		}
		const uint64 Order = (static_cast<uint64>(KeyIndex) << 32) |
			(static_cast<uint64>(Family) << 24) | (static_cast<uint64>(Rendition) << 16) |
			(static_cast<uint64>(Role) << 8) | Disposition;
		if (bHasPreviousCoverage && PreviousCoverageOrder >= Order)
		{
			OutError = TEXT("MTRD coverage table is noncanonical");
			return false;
		}
		PreviousCoverageOrder = Order;
		bHasPreviousCoverage = true;
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ParseCompositePreimages()
{
	TArray<uint32> ExpectedCompositeKeys;
	for (int32 KeyIndex = 0; KeyIndex < RawKeys.Num(); ++KeyIndex)
	{
		if (RawKeys[KeyIndex].Num() >= 42 && RawKeys[KeyIndex][2] == 4)
		{
			ExpectedCompositeKeys.Add(static_cast<uint32>(KeyIndex));
		}
	}
	uint64 CompositeCursor = Parsed[9].Offset;
	const uint64 CompositeEnd = Parsed[9].Offset + Parsed[9].Bytes;
	TArray<uint32> CompositeKeys;
	CompositeKeys.Reserve(Parsed[9].Count);
	OutCatalog.CompositePreimages.SetNum(RawKeys.Num());
	for (uint32 Index = 0; Index < Parsed[9].Count; ++Index)
	{
		uint32 KeyIndex = 0, PreimageBytes = 0;
		if (!MattekarRenditionCatalogPrivate::ReadU32(Bytes, CompositeCursor, KeyIndex) ||
			!MattekarRenditionCatalogPrivate::ReadU32(Bytes, CompositeCursor, PreimageBytes) ||
			KeyIndex >= static_cast<uint32>(RawKeys.Num()) ||
			CompositeCursor > CompositeEnd || PreimageBytes > CompositeEnd - CompositeCursor ||
			RawKeys[KeyIndex].Num() < 42 || RawKeys[KeyIndex][2] != 4)
		{
			OutError = TEXT("MTRD composite preimage row is invalid");
			return false;
		}
		uint8 Digest[SHA256_DIGEST_LENGTH];
		if (SHA256(Bytes.GetData() + CompositeCursor, PreimageBytes, Digest) == nullptr ||
			!MattekarRenditionCatalogPrivate::EqualDigest(Digest, RawKeys[KeyIndex].GetData() + 10))
		{
			OutError = TEXT("MTRD composite preimage digest mismatch");
			return false;
		}
		CompositeKeys.Add(KeyIndex);
		OutCatalog.CompositePreimages[KeyIndex] = TArray<uint8>(Bytes.Slice(
			static_cast<int32>(CompositeCursor), static_cast<int32>(PreimageBytes)));
		CompositeCursor += PreimageBytes;
	}
	if (CompositeCursor != CompositeEnd || CompositeKeys != ExpectedCompositeKeys)
	{
		OutError = TEXT("MTRD composite preimages are missing, duplicate, or noncanonical");
		return false;
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::LinkRuntimeProjection()
{
	if (OutCatalog.RuntimeRecords.Num() != RecordBundleKeyIndices.Num())
	{
		OutError = TEXT("MTRD runtime record projection is incomplete");
		return false;
	}
	if (OutCatalog.RuntimeCandidates.Num() != BundleRows.Num())
	{
		OutError = TEXT("MTRD runtime candidate projection is incomplete");
		return false;
	}
	for (int32 RecordIndex = 0; RecordIndex < OutCatalog.RuntimeRecords.Num(); ++RecordIndex)
	{
		const uint64 Identity = MattekarRenditionCatalogPrivate::CandidateIdentity(
			RecordBundleKeyIndices[RecordIndex], RecordRenditions[RecordIndex]);
		const TArray<uint8>* CandidateCoreId = CandidateCoreIdsByIdentity.Find(Identity);
		const uint32* MemberCount = CandidateMemberCountsByIdentity.Find(Identity);
		const uint32* DependencyCount = CandidateDependencyCountsByIdentity.Find(Identity);
		if (!CandidateCoreId || !MemberCount || !DependencyCount)
		{
			OutError = TEXT("MTRD runtime record names a missing candidate identity");
			return false;
		}
		OutCatalog.RuntimeRecords[RecordIndex].CandidateCoreId.Append(
			CandidateCoreId->GetData(), CandidateCoreId->Num());
		OutCatalog.RuntimeRecords[RecordIndex].BundleMemberCount = *MemberCount;
		OutCatalog.RuntimeRecords[RecordIndex].DependencyCount = *DependencyCount;
	}
	return true;
}

bool MattekarRenditionCatalogPrivate::FCatalogParseSession::ValidateSchemaV2Representations()
{
	if (Schema != 2)
	{
		return true;
	}
	TMap<MattekarRenditionCatalogPrivate::FCatalogDigestKey32, int32> RecordIndexById;
	RecordIndexById.Reserve(RecordCoreIds.Num());
	for (int32 Index = 0; Index < RecordCoreIds.Num(); ++Index)
	{
		MattekarRenditionCatalogPrivate::FCatalogDigestKey32 Key;
		if (MattekarRenditionCatalogPrivate::FCatalogDigestKey32::FromBytes(RecordCoreIds[Index], Key))
		{
			RecordIndexById.Add(Key, Index);
		}
	}
	TMap<MattekarRenditionCatalogPrivate::FCatalogDigestKey32, int32> CandidateIndexById;
	CandidateIndexById.Reserve(OutCatalog.RuntimeCandidates.Num());
	for (int32 Index = 0; Index < OutCatalog.RuntimeCandidates.Num(); ++Index)
	{
		MattekarRenditionCatalogPrivate::FCatalogDigestKey32 Key;
		if (MattekarRenditionCatalogPrivate::FCatalogDigestKey32::FromBytes(
			OutCatalog.RuntimeCandidates[Index].CandidateCoreId, Key))
		{
			CandidateIndexById.Add(Key, Index);
		}
	}
	TSet<int32> BoundCandidates;
	BoundCandidates.Reserve(OutCatalog.RuntimeCandidates.Num());
	OutCatalog.RepresentationCandidates.Reserve(OutCatalog.RuntimeCandidates.Num());
	TSet<int32> ClosureRecordIndices;
	TSet<int32> RequiredRecordIndices;
	TSet<int32> CandidateClosure;
	TArray<int32> PendingCandidates;
	TSet<int32> RouteRecordIndices;
	FString PreviousRepresentationId;
	if (!MattekarRenditionCatalogPrivate::VisitVariableSection(Bytes, Parsed[10], TEXT("representation"),
		[&](TArrayView<const uint8> Entry, uint32, FString& Error)
		{
			FMattekarCandidateRepresentationsV2 Candidate;
			FString CandidateV2Id;
			if (!MattekarRenditionCatalogPrivate::ParseRepresentationCandidate(Entry, Candidate, CandidateV2Id, Error) ||
				(!PreviousRepresentationId.IsEmpty() &&
				 PreviousRepresentationId.Compare(
					 CandidateV2Id, ESearchCase::CaseSensitive) >= 0))
			{
				if (Error.IsEmpty())
				{
					Error = TEXT("schema-v2 representation table is duplicate or noncanonical");
				}
				return false;
			}
			PreviousRepresentationId = MoveTemp(CandidateV2Id);
			MattekarRenditionCatalogPrivate::FCatalogDigestKey32 CandidateKey;
			const int32* SemanticCandidateIndex =
				MattekarRenditionCatalogPrivate::FCatalogDigestKey32::FromBytes(
					Candidate.SemanticCandidateCoreId, CandidateKey)
					? CandidateIndexById.Find(CandidateKey)
					: nullptr;
			if (SemanticCandidateIndex == nullptr || BoundCandidates.Contains(*SemanticCandidateIndex))
			{
				Error = TEXT("schema-v2 representation candidate does not bind uniquely to a semantic candidate");
				return false;
			}
			ClosureRecordIndices.Reset();
			RequiredRecordIndices.Reset();
			CandidateClosure.Reset();
			PendingCandidates.Reset();
			PendingCandidates.Add(*SemanticCandidateIndex);
			while (!PendingCandidates.IsEmpty())
			{
				const int32 CandidateIndex = PendingCandidates.Pop(EAllowShrinking::No);
				if (CandidateClosure.Contains(CandidateIndex)) { continue; }
				CandidateClosure.Add(CandidateIndex);
				const MattekarRenditionCatalogPrivate::FBundleRow& ClosureBundle = BundleRows[CandidateIndex];
				for (uint32 MemberIndex = ClosureBundle.FirstMember;
					MemberIndex < ClosureBundle.FirstMember + ClosureBundle.MemberCount;
					++MemberIndex)
				{
					const MattekarRenditionCatalogPrivate::FMemberRow& Member = MemberRows[MemberIndex];
					ClosureRecordIndices.Add(static_cast<int32>(Member.RecordIndex));
					if (Member.Kind == 0)
					{
						RequiredRecordIndices.Add(static_cast<int32>(Member.RecordIndex));
					}
				}
				PendingCandidates.Append(DependencyGraph[CandidateIndex]);
			}
			for (const FMattekarRepresentationRouteV1& Route : Candidate.Routes)
			{
				RouteRecordIndices.Reset();
				for (const FMattekarRepresentationRecordV2& Record : Route.Records)
				{
					MattekarRenditionCatalogPrivate::FCatalogDigestKey32 RecordKey;
					const int32* SemanticRecordIndex =
						MattekarRenditionCatalogPrivate::FCatalogDigestKey32::FromBytes(
							Record.SemanticCoreId, RecordKey)
							? RecordIndexById.Find(RecordKey)
							: nullptr;
					if (SemanticRecordIndex == nullptr)
					{
						Error = TEXT("schema-v2 representation record names a missing semantic record");
						return false;
					}
					RouteRecordIndices.Add(*SemanticRecordIndex);
					if (Record.Kind == EMattekarRepresentationKind::CookedObject)
					{
						const FMattekarRenditionCatalogSummary::FRuntimeRecord& SemanticRecord =
							OutCatalog.RuntimeRecords[*SemanticRecordIndex];
						const TArray<uint8> CookedPath = MattekarRenditionCatalogPrivate::AsciiBytes(Record.CookedObjectPath);
						bool bOwnedPath = false;
						for (uint32 PathIndex = SemanticRecord.FirstPathReference;
							PathIndex < SemanticRecord.FirstPathReference + SemanticRecord.PathCount;
							++PathIndex)
						{
							bOwnedPath |= MattekarRenditionCatalogPrivate::CompareBytes(
								CookedPath, RawStrings[PathRefs[PathIndex]]) == 0;
						}
						if (!bOwnedPath)
						{
							Error = TEXT("schema-v2 cooked path is not owned by its semantic record");
							return false;
						}
					}
				}
				for (int32 RouteRecordIndex : RouteRecordIndices)
				{
					if (!ClosureRecordIndices.Contains(RouteRecordIndex))
					{
						Error = TEXT("schema-v2 representation route names a record outside its semantic dependency closure");
						return false;
					}
				}
				for (int32 RequiredRecordIndex : RequiredRecordIndices)
				{
					if (!RouteRecordIndices.Contains(RequiredRecordIndex))
					{
						Error = TEXT("schema-v2 representation route does not close required semantic dependencies");
						return false;
					}
				}
			}
			BoundCandidates.Add(*SemanticCandidateIndex);
			OutCatalog.RepresentationCandidates.Add(MoveTemp(Candidate));
			return true;
		}, OutError))
	{
		return false;
	}
	if (BoundCandidates.Num() != OutCatalog.RuntimeCandidates.Num())
	{
		OutError = TEXT("schema-v2 representation candidates do not cover the semantic candidate table");
		return false;
	}
	return true;
}

void MattekarRenditionCatalogPrivate::FCatalogParseSession::Finalize()
{
	OutCatalog.FileBytes = Bytes.Num();
	OutCatalog.SchemaVersion = Schema;
	OutCatalog.SectionCounts.Reserve(Sections);
	for (uint32 Index = 0; Index < Sections; ++Index)
	{
		OutCatalog.SectionCounts.Add(Parsed[Index].Count);
	}
	for (const TArray<uint8>& Entry : RawStrings)
	{
		const FUTF8ToTCHAR Converted(reinterpret_cast<const UTF8CHAR*>(Entry.GetData()), Entry.Num());
		OutCatalog.Strings.Emplace(Converted.Length(), Converted.Get());
	}
	OutCatalog.CanonicalKeys = MoveTemp(RawKeys);
	OutCatalog.PathReferences = MoveTemp(PathRefs);
	OutCatalog.ProvenanceCounts.Append(ProvenanceCounts, UE_ARRAY_COUNT(ProvenanceCounts));
	OutCatalog.FamilyRenditionMasks.Append(
		FamilyRenditionMasks, UE_ARRAY_COUNT(FamilyRenditionMasks));
}

bool FMattekarRenditionCatalog::Parse(
	TArrayView<const uint8> Bytes,
	FMattekarRenditionCatalogSummary& OutCatalog,
	FString& OutError)
{
	OutCatalog = {};
	OutError.Reset();
	MattekarRenditionCatalogPrivate::FCatalogParseSession Session(Bytes, OutCatalog, OutError);
	return Session.Run();
}

bool FMattekarRenditionCatalog::ParseEnvelope(
	TArrayView<const uint8> EnvelopeBytes,
	TArrayView<const uint8> CatalogBytes,
	uint8 ExpectedRole,
	FMattekarRenditionEnvelopeSummary& OutEnvelope,
	FString& OutError,
	FMattekarRenditionCatalogSummary* OutCatalog)
{
	OutEnvelope = {};
	if (OutCatalog != nullptr) { *OutCatalog = {}; }
	OutError.Reset();
	if (EnvelopeBytes.IsEmpty() || EnvelopeBytes.Num() > 1024 * 1024 || ExpectedRole > 2 ||
		!MattekarRenditionCatalogPrivate::IsUtf8(EnvelopeBytes))
	{
		OutError = TEXT("rendition envelope bytes or expected role are outside v1 bounds");
		return false;
	}
	const FUTF8ToTCHAR Converted(
		reinterpret_cast<const UTF8CHAR*>(EnvelopeBytes.GetData()), EnvelopeBytes.Num());
	const FString Text(Converted.Length(), Converted.Get());
	if (!MattekarRenditionCatalogPrivate::PreflightEnvelopeJson(Text, OutError)) { return false; }
	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("rendition envelope root is not a JSON object");
		return false;
	}
	constexpr const TCHAR* RootFields[] = {
		TEXT("artifact_table_sha256"), TEXT("catalog_bytes"), TEXT("catalog_schema"),
		TEXT("catalog_sha256"), TEXT("content_contract_max"), TEXT("content_contract_min"),
		TEXT("counts"), TEXT("envelope_core_hash"), TEXT("pack_content_id"), TEXT("pack_id"),
		TEXT("producer_id"), TEXT("producer_version"), TEXT("provenance"), TEXT("role"), TEXT("schema"),
	};
	if (Root->Values.Num() != UE_ARRAY_COUNT(RootFields))
	{
		OutError = TEXT("rendition envelope has unknown or missing root members");
		return false;
	}
	for (const TCHAR* Field : RootFields)
	{
		if (!Root->HasField(Field))
		{
			OutError = TEXT("rendition envelope has unknown or missing root members");
			return false;
		}
	}
	FString Schema, PackId, ProducerId, ProducerVersion;
	FString CatalogHashText, ArtifactHashText, CoreHashText, ContentIdText;
	if (!Root->TryGetStringField(TEXT("schema"), Schema) ||
		!Root->TryGetStringField(TEXT("pack_id"), PackId) ||
		!Root->TryGetStringField(TEXT("producer_id"), ProducerId) ||
		!Root->TryGetStringField(TEXT("producer_version"), ProducerVersion) ||
		!Root->TryGetStringField(TEXT("catalog_sha256"), CatalogHashText) ||
		!Root->TryGetStringField(TEXT("artifact_table_sha256"), ArtifactHashText) ||
		!Root->TryGetStringField(TEXT("envelope_core_hash"), CoreHashText) ||
		!Root->TryGetStringField(TEXT("pack_content_id"), ContentIdText) ||
		(Schema != TEXT("mattekar.rendition-pack.v1") &&
		 Schema != TEXT("mattekar.rendition-pack.v2")))
	{
		OutError = TEXT("rendition envelope string fields or schema are invalid");
		return false;
	}
	auto ValidSlug = [](const FString& Value)
	{
		TArray<uint8> Bytes;
		Bytes.Reserve(Value.Len());
		for (TCHAR Ch : Value)
		{
			if (Ch > 0x7F) { return false; }
			Bytes.Add(static_cast<uint8>(Ch));
		}
		return MattekarRenditionCatalogPrivate::IsProjectSlug(Bytes);
	};
	if (!ValidSlug(PackId) || !ValidSlug(ProducerId) || !ValidSlug(ProducerVersion))
	{
		OutError = TEXT("rendition envelope id is not a canonical ProjectSlug");
		return false;
	}
	const uint32 ExpectedCatalogSchema =
		Schema == TEXT("mattekar.rendition-pack.v2") ? 2u : 1u;
	uint64 Role = 0, CatalogSchema = 0, ContractMinimum = 0, ContractMaximum = 0;
	uint64 DeclaredCatalogBytes = 0;
	if (!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("role"), 2, Role) || Role != ExpectedRole ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("catalog_schema"), 2, CatalogSchema) ||
		CatalogSchema != ExpectedCatalogSchema ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("content_contract_min"), MAX_uint32, ContractMinimum) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("content_contract_max"), MAX_uint32, ContractMaximum) ||
		ContractMinimum > ContractMaximum ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("catalog_bytes"), MattekarRenditionCatalogPrivate::MaxCatalogBytes, DeclaredCatalogBytes) ||
		DeclaredCatalogBytes != static_cast<uint64>(CatalogBytes.Num()))
	{
		OutError = TEXT("rendition envelope role, contract, schema, or catalog bytes are invalid");
		return false;
	}
	TArray<uint8> CatalogHash, ArtifactHash, DeclaredCoreHash, DeclaredContentId;
	if (!MattekarRenditionCatalogPrivate::DecodeHex32(CatalogHashText, CatalogHash) || !MattekarRenditionCatalogPrivate::DecodeHex32(ArtifactHashText, ArtifactHash) ||
		!MattekarRenditionCatalogPrivate::DecodeHex32(CoreHashText, DeclaredCoreHash) || !MattekarRenditionCatalogPrivate::DecodeHex32(ContentIdText, DeclaredContentId))
	{
		OutError = TEXT("rendition envelope hash is not lowercase SHA-256");
		return false;
	}
	uint8 ComputedCatalogHash[SHA256_DIGEST_LENGTH];
	if (SHA256(CatalogBytes.GetData(), CatalogBytes.Num(), ComputedCatalogHash) == nullptr ||
		!MattekarRenditionCatalogPrivate::EqualDigest(CatalogHash.GetData(), ComputedCatalogHash))
	{
		OutError = TEXT("rendition envelope catalog digest mismatch");
		return false;
	}
	FMattekarRenditionCatalogSummary ParsedCatalog;
	if (!Parse(CatalogBytes, ParsedCatalog, OutError) ||
		ParsedCatalog.SchemaVersion != ExpectedCatalogSchema)
	{
		if (OutError.IsEmpty())
		{
			OutError = TEXT("rendition envelope and catalog schema disagree");
		}
		return false;
	}
	const TSharedPtr<FJsonObject>* Counts = nullptr;
	const TSharedPtr<FJsonObject>* Provenance = nullptr;
	constexpr const TCHAR* CountNames[] = {
		TEXT("strings"), TEXT("keys"), TEXT("records"), TEXT("path_refs"), TEXT("bundles"),
		TEXT("members"), TEXT("dependencies"), TEXT("compatibility"), TEXT("coverage"),
		TEXT("composite_preimages"), TEXT("representations"),
	};
	const int32 CountNameCount =
		ExpectedCatalogSchema == 2 ? static_cast<int32>(MattekarRenditionCatalogPrivate::V2SectionCount) :
		static_cast<int32>(MattekarRenditionCatalogPrivate::BaseSectionCount);
	constexpr const TCHAR* ProvenanceNames[] = {
		TEXT("clean_room"), TEXT("derived_dat"), TEXT("direct_dat"), TEXT("project_authored"),
	};
	constexpr uint8 ProvenanceIndices[] = {3, 1, 0, 2};
	if (!Root->TryGetObjectField(TEXT("counts"), Counts) || !Root->TryGetObjectField(TEXT("provenance"), Provenance) ||
		!Counts->IsValid() || !Provenance->IsValid() ||
		(*Counts)->Values.Num() != CountNameCount ||
		(*Provenance)->Values.Num() != UE_ARRAY_COUNT(ProvenanceNames))
	{
		OutError = TEXT("rendition envelope counts or provenance object is invalid");
		return false;
	}
	TArray<uint32> DeclaredCounts;
	TArray<uint32> DeclaredProvenance;
	for (int32 Index = 0; Index < CountNameCount; ++Index)
	{
		uint64 Value = 0;
		if (!MattekarRenditionCatalogPrivate::JsonUint(*Counts, CountNames[Index], MattekarRenditionCatalogPrivate::SectionLimits[Index], Value) ||
			Value != ParsedCatalog.SectionCounts[Index])
		{
			OutError = TEXT("rendition envelope section count mismatch");
			return false;
		}
		DeclaredCounts.Add(static_cast<uint32>(Value));
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ProvenanceNames); ++Index)
	{
		uint64 Value = 0;
		if (!MattekarRenditionCatalogPrivate::JsonUint(*Provenance, ProvenanceNames[Index], MAX_uint32, Value) ||
			Value != ParsedCatalog.ProvenanceCounts[ProvenanceIndices[Index]])
		{
			OutError = TEXT("rendition envelope provenance summary mismatch");
			return false;
		}
		DeclaredProvenance.Add(static_cast<uint32>(Value));
	}
	TArray<TArray<uint8>> CoreFields;
	CoreFields.Add(MattekarRenditionCatalogPrivate::AsciiBytes(Schema));
	CoreFields.Add(MattekarRenditionCatalogPrivate::AsciiBytes(PackId));
	TArray<uint8> RoleField;
	RoleField.Add(static_cast<uint8>(Role));
	CoreFields.Add(MoveTemp(RoleField));
	CoreFields.Add(MattekarRenditionCatalogPrivate::AsciiBytes(ProducerId));
	CoreFields.Add(MattekarRenditionCatalogPrivate::AsciiBytes(ProducerVersion));
	TArray<uint8> ContractField;
	ContractField.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(CatalogSchema)));
	ContractField.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(ContractMinimum)));
	ContractField.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(ContractMaximum)));
	ContractField.Append(MattekarRenditionCatalogPrivate::U64Bytes(DeclaredCatalogBytes));
	CoreFields.Add(MoveTemp(ContractField));
	CoreFields.Add(CatalogHash);
	CoreFields.Add(ArtifactHash);
	for (uint32 Count : DeclaredCounts) { CoreFields.Add(MattekarRenditionCatalogPrivate::U32Bytes(Count)); }
	for (uint32 Count : DeclaredProvenance) { CoreFields.Add(MattekarRenditionCatalogPrivate::U32Bytes(Count)); }
	uint8 ComputedCoreHash[SHA256_DIGEST_LENGTH];
	const ANSICHAR* EnvelopeDomain = ExpectedCatalogSchema == 2
		? "MattekarEnvelopeCoreV2" : "MattekarEnvelopeCoreV1";
	if (!MattekarRenditionCatalogPrivate::CanonicalHash(EnvelopeDomain, CoreFields, ComputedCoreHash) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(DeclaredCoreHash.GetData(), ComputedCoreHash))
	{
		OutError = TEXT("rendition envelope core digest mismatch");
		return false;
	}
	TArray<TArray<uint8>> ContentFields;
	ContentFields.Add(TArray<uint8>(ComputedCoreHash, SHA256_DIGEST_LENGTH));
	ContentFields.Add(CatalogHash);
	ContentFields.Add(ArtifactHash);
	uint8 ComputedContentId[SHA256_DIGEST_LENGTH];
	const ANSICHAR* ContentDomain = ExpectedCatalogSchema == 2
		? "MattekarPackContentV2" : "MattekarPackContentV1";
	if (!MattekarRenditionCatalogPrivate::CanonicalHash(ContentDomain, ContentFields, ComputedContentId) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(DeclaredContentId.GetData(), ComputedContentId))
	{
		OutError = TEXT("rendition envelope pack content identity mismatch");
		return false;
	}
	OutEnvelope.SchemaVersion = static_cast<uint16>(ExpectedCatalogSchema);
	OutEnvelope.PackId = PackId;
	OutEnvelope.Role = static_cast<uint8>(Role);
	OutEnvelope.ContentContractMin = static_cast<uint32>(ContractMinimum);
	OutEnvelope.ContentContractMax = static_cast<uint32>(ContractMaximum);
	OutEnvelope.PackContentId = ContentIdText;
	OutEnvelope.CatalogHash = CatalogHashText;
	OutEnvelope.ArtifactTableHash = ArtifactHashText;
	if (OutCatalog != nullptr)
	{
		*OutCatalog = MoveTemp(ParsedCatalog);
	}
	return true;
}
