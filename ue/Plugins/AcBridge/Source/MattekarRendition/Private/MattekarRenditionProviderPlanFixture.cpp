#include "MattekarRenditionCatalog.h"
#include "MattekarRenditionCatalogUtilities.h"
#include "MattekarRenditionRecordsUtilities.h"

#include "Dom/JsonObject.h"

#include <openssl/sha.h>

namespace
{
	bool ValueUint(const TSharedPtr<FJsonValue>& Value, uint64 Maximum, uint64& Out)
	{
		FString Lexeme;
		if (!Value.IsValid() || Value->Type != EJson::Number ||
			!Value->TryGetString(Lexeme) || Lexeme.IsEmpty())
		{
			return false;
		}
		uint64 Result = 0;
		for (TCHAR Ch : Lexeme)
		{
			if (Ch < '0' || Ch > '9') { return false; }
			const uint64 Digit = static_cast<uint64>(Ch - '0');
			if (Digit > Maximum || Result > (Maximum - Digit) / 10) { return false; }
			Result = Result * 10 + Digit;
		}
		Out = Result;
		return true;
	}

	void AppendCounted(TArray<uint8>& Out, const TArray<uint8>& Value)
	{
		Out.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Value.Num())));
		Out.Append(Value);
	}

	bool ArrayFieldBounded(
		const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, int32 Maximum,
		const TArray<TSharedPtr<FJsonValue>>*& Out)
	{
		return Object.IsValid() && Object->TryGetArrayField(Name, Out) && Out->Num() <= Maximum;
	}

	struct FProviderPlanPackRow
	{
		uint8 Role = 0;
		TArray<uint8> PackId;
		TArray<uint8> ContentId;

		TArray<uint8> Canonical() const
		{
			TArray<uint8> Result;
			Result.Add(Role);
			AppendCounted(Result, PackId);
			Result.Append(ContentId);
			return Result;
		}
	};

	bool PackLess(const FProviderPlanPackRow& Left, const FProviderPlanPackRow& Right)
	{
		if (Left.Role != Right.Role) { return Left.Role < Right.Role; }
		const int32 PackCompare = MattekarRenditionCatalogPrivate::CompareBytes(Left.PackId, Right.PackId);
		return PackCompare != 0 ? PackCompare < 0 : MattekarRenditionCatalogPrivate::CompareBytes(Left.ContentId, Right.ContentId) < 0;
	}

	bool PackEqual(const FProviderPlanPackRow& Left, const FProviderPlanPackRow& Right)
	{
		return Left.Role == Right.Role && MattekarRenditionCatalogPrivate::CompareBytes(Left.PackId, Right.PackId) == 0 &&
			MattekarRenditionCatalogPrivate::CompareBytes(Left.ContentId, Right.ContentId) == 0;
	}

	struct FProviderPlanDependencyRow
	{
		TArray<uint8> Label;
		TArray<uint8> BundleKey;
		uint8 Rendition = 0;
		TArray<uint8> PackContentId;
		TArray<uint8> ProviderCandidateId;

		TArray<uint8> Canonical() const
		{
			TArray<uint8> Result;
			AppendCounted(Result, Label);
			AppendCounted(Result, BundleKey);
			Result.Add(Rendition);
			Result.Append(PackContentId);
			Result.Append(ProviderCandidateId);
			return Result;
		}
	};

	bool DependencyLess(
		const FProviderPlanDependencyRow& Left, const FProviderPlanDependencyRow& Right)
	{
		int32 Compare = MattekarRenditionCatalogPrivate::CompareBytes(Left.Label, Right.Label);
		if (Compare != 0) { return Compare < 0; }
		Compare = MattekarRenditionCatalogPrivate::CompareBytes(Left.BundleKey, Right.BundleKey);
		if (Compare != 0) { return Compare < 0; }
		if (Left.Rendition != Right.Rendition) { return Left.Rendition < Right.Rendition; }
		Compare = MattekarRenditionCatalogPrivate::CompareBytes(Left.PackContentId, Right.PackContentId);
		return Compare != 0 ? Compare < 0 :
			MattekarRenditionCatalogPrivate::CompareBytes(Left.ProviderCandidateId, Right.ProviderCandidateId) < 0;
	}

	bool DependencyEqual(
		const FProviderPlanDependencyRow& Left, const FProviderPlanDependencyRow& Right)
	{
		return MattekarRenditionCatalogPrivate::CompareBytes(Left.Label, Right.Label) == 0 &&
			MattekarRenditionCatalogPrivate::CompareBytes(Left.BundleKey, Right.BundleKey) == 0 &&
			Left.Rendition == Right.Rendition &&
			MattekarRenditionCatalogPrivate::CompareBytes(Left.PackContentId, Right.PackContentId) == 0 &&
			MattekarRenditionCatalogPrivate::CompareBytes(Left.ProviderCandidateId, Right.ProviderCandidateId) == 0;
	}

	struct FProviderPlanTargetRow
	{
		uint8 Family = 0;
		TArray<uint8> TargetKey;
		uint8 Reason = 0;
		TArray<uint8> ProviderCandidateId;

		TArray<uint8> AssignmentBytes() const
		{
			TArray<uint8> Result;
			Result.Add(Family);
			AppendCounted(Result, TargetKey);
			Result.Append(ProviderCandidateId);
			return Result;
		}

		TArray<uint8> ReasonBytes() const
		{
			TArray<uint8> Result;
			Result.Add(Family);
			AppendCounted(Result, TargetKey);
			Result.Add(Reason);
			return Result;
		}
	};

	bool TargetLess(const FProviderPlanTargetRow& Left, const FProviderPlanTargetRow& Right)
	{
		if (Left.Family != Right.Family) { return Left.Family < Right.Family; }
		return MattekarRenditionCatalogPrivate::CompareBytes(Left.TargetKey, Right.TargetKey) < 0;
	}

	bool ReasonLess(const FProviderPlanTargetRow& Left, const FProviderPlanTargetRow& Right)
	{
		if (TargetLess(Left, Right)) { return true; }
		if (TargetLess(Right, Left)) { return false; }
		return Left.Reason < Right.Reason;
	}

	bool TargetIdentityEqual(
		const FProviderPlanTargetRow& Left, const FProviderPlanTargetRow& Right)
	{
		return Left.Family == Right.Family && MattekarRenditionCatalogPrivate::CompareBytes(Left.TargetKey, Right.TargetKey) == 0;
	}
}

namespace MattekarRenditionRecordsPrivate
{
	// Sequential provider-plan-fixture parse pipeline lifted out of
	// FMattekarRenditionRecords::ParseProviderPlanFixture. Each phase validates one JSON
	// section and threads its results to later phases through members; Run() drives them in
	// the original order. The phase bodies are the former function sections verbatim, so
	// behavior is unchanged. Living in MattekarRenditionRecordsPrivate keeps the record-parser
	// helpers (RecordJson/ExactMembers/...) in scope without a using-directive, and the
	// bootstrap parser-clone's existing namespace-rename gate already covers it.
	class FProviderPlanFixtureParse
	{
	public:
		FProviderPlanFixtureParse(TArrayView<const uint8> InBytes, FString& InError)
			: Bytes(InBytes), OutError(InError)
		{
		}

		bool Run();

	private:
		bool ParseHeader();
		bool ParsePacks();
		bool ParseProviderCandidates();
		bool ParseFamilyVectors();
		bool ParseSelectedTuple();
		bool ParseAssignmentsAndReasons();
		bool ParseFallbackChain();
		bool ValidateProviderCases();
		bool ValidateResolutionCases();
		bool ParseVector(
			const TSharedPtr<FJsonObject>& Owner, const TCHAR* Name, TArray<uint8>& Out);
		bool IsAcceptedContent(const TArray<uint8>& Id) const;

		TArrayView<const uint8> Bytes;
		FString& OutError;
		TSharedPtr<FJsonObject> Root;
		uint64 Revision = 0;
		TArray<TArray<uint8>> AcceptedContentIds;
		TArray<uint8> DeclaredSnapshot;
		TArray<TArray<uint8>> ProviderIds;
		TArray<uint8> Requested;
		TArray<uint8> Effective;
		TArray<uint8> TupleField;
	};

	bool FProviderPlanFixtureParse::Run()
	{
		return ParseHeader() && ParsePacks() && ParseProviderCandidates() &&
			ParseFamilyVectors() && ParseSelectedTuple() && ParseAssignmentsAndReasons() &&
			ParseFallbackChain() && ValidateProviderCases() && ValidateResolutionCases();
	}
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ParseVector(
	const TSharedPtr<FJsonObject>& Owner, const TCHAR* Name, TArray<uint8>& Out)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!ArrayFieldBounded(Owner, Name, 8, Values) || Values->Num() != 8)
	{
		OutError = TEXT("family vector must contain eight renditions");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		uint64 Rendition = 0;
		if (!ValueUint(Value, 2, Rendition))
		{
			OutError = TEXT("family vector contains an unknown rendition");
			return false;
		}
		Out.Add(static_cast<uint8>(Rendition));
	}
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::IsAcceptedContent(
	const TArray<uint8>& Id) const
{
	for (const TArray<uint8>& Accepted : AcceptedContentIds)
	{
		if (MattekarRenditionCatalogPrivate::CompareBytes(Accepted, Id) == 0) { return true; }
	}
	return false;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ParseHeader()
{
	if (!RecordJson(Bytes, Root, OutError)) { return false; }
	const TCHAR* Fields[] = {
		TEXT("assignments"), TEXT("catalog_snapshot_id"), TEXT("content_contract_revision"),
		TEXT("effective"), TEXT("fallback_chain"), TEXT("packs"), TEXT("plan_chain_id"),
		TEXT("plan_hash"), TEXT("provider_candidates"), TEXT("provider_cases"),
		TEXT("reasons"), TEXT("requested"),
		TEXT("resolution_cases"), TEXT("schema"), TEXT("selected_tuple_id"),
	};
	FString Schema;
	if (!ExactMembers(Root, Fields, UE_ARRAY_COUNT(Fields)) ||
		!StringField(Root, TEXT("schema"), Schema) ||
		!Schema.Equals(TEXT("mattekar.rendition-provider-plan-fixture.v1"), ESearchCase::CaseSensitive) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("content_contract_revision"), MAX_uint32, Revision))
	{
		OutError = TEXT("provider-plan fixture header is invalid");
		return false;
	}
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ParsePacks()
{
	const TArray<TSharedPtr<FJsonValue>>* PackValues = nullptr;
	if (!ArrayFieldBounded(Root, TEXT("packs"), 3, PackValues))
	{
		OutError = TEXT("provider-plan accepted packs are invalid");
		return false;
	}
	TArray<FProviderPlanPackRow> Packs;
	for (const TSharedPtr<FJsonValue>& Value : *PackValues)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TCHAR* Names[] = {TEXT("content_id"), TEXT("pack_id"), TEXT("role")};
		uint64 Role = 0;
		FString PackId;
		FProviderPlanPackRow Row;
		if (!Value.IsValid() || !Value->TryGetObject(Object) ||
			!ExactMembers(*Object, Names, UE_ARRAY_COUNT(Names)) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("role"), 2, Role) ||
			!StringField(*Object, TEXT("pack_id"), PackId) ||
			!AsciiBytesChecked(PackId, Row.PackId) || !MattekarRenditionCatalogPrivate::IsProjectSlug(Row.PackId) ||
			!HexField(*Object, TEXT("content_id"), Row.ContentId))
		{
			OutError = TEXT("accepted pack row is invalid");
			return false;
		}
		Row.Role = static_cast<uint8>(Role);
		Packs.Add(MoveTemp(Row));
	}
	Packs.Sort(PackLess);
	int32 BaseCount = 0;
	for (const FProviderPlanPackRow& Pack : Packs)
	{
		if (Pack.Role == 0) { ++BaseCount; }
	}
	for (int32 Index = 1; Index < Packs.Num(); ++Index)
	{
		if (PackEqual(Packs[Index - 1], Packs[Index]))
		{
			OutError = TEXT("duplicate accepted pack");
			return false;
		}
		if (Packs[Index - 1].Role == Packs[Index].Role)
		{
			OutError = TEXT("snapshot contains more than one pack for an active role");
			return false;
		}
	}
	if (BaseCount != 1)
	{
		OutError = TEXT("snapshot requires exactly one Base pack");
		return false;
	}
	TArray<TArray<uint8>> SnapshotPreimage;
	SnapshotPreimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Revision)));
	SnapshotPreimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Packs.Num())));
	for (const FProviderPlanPackRow& Row : Packs) { SnapshotPreimage.Add(Row.Canonical()); }
	uint8 SnapshotDigest[SHA256_DIGEST_LENGTH];
	if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarCatalogSnapshotV1", SnapshotPreimage, SnapshotDigest) ||
		!HexField(Root, TEXT("catalog_snapshot_id"), DeclaredSnapshot) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(DeclaredSnapshot.GetData(), SnapshotDigest))
	{
		OutError = TEXT("CatalogSnapshotId mismatch");
		return false;
	}
	for (const FProviderPlanPackRow& Row : Packs) { AcceptedContentIds.Add(Row.ContentId); }
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ParseProviderCandidates()
{
	const TArray<TSharedPtr<FJsonValue>>* ProviderValues = nullptr;
	if (!ArrayFieldBounded(Root, TEXT("provider_candidates"), 262144, ProviderValues))
	{
		OutError = TEXT("provider candidate array is invalid");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *ProviderValues)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TCHAR* Names[] = {
			TEXT("candidate_core_id"), TEXT("dependencies"), TEXT("pack_content_id"),
			TEXT("provider_candidate_id"),
		};
		TArray<uint8> CandidateCoreId, PackContentId, DeclaredProviderId;
		const TArray<TSharedPtr<FJsonValue>>* DependencyValues = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(Object) ||
			!ExactMembers(*Object, Names, UE_ARRAY_COUNT(Names)) ||
			!HexField(*Object, TEXT("candidate_core_id"), CandidateCoreId) ||
			!HexField(*Object, TEXT("pack_content_id"), PackContentId) ||
			!HexField(*Object, TEXT("provider_candidate_id"), DeclaredProviderId) ||
			!ArrayFieldBounded(*Object, TEXT("dependencies"), 1048576, DependencyValues))
		{
			OutError = TEXT("provider candidate row is invalid");
			return false;
		}
		TArray<FProviderPlanDependencyRow> Dependencies;
		for (const TSharedPtr<FJsonValue>& DependencyValue : *DependencyValues)
		{
			const TSharedPtr<FJsonObject>* DependencyObject = nullptr;
			const TCHAR* DependencyNames[] = {
				TEXT("bundle_key"), TEXT("label"), TEXT("pack_content_id"),
				TEXT("provider_candidate_id"), TEXT("rendition"),
			};
			FString Label;
			uint64 Rendition = 0;
			const TSharedPtr<FJsonObject>* KeyObject = nullptr;
			FProviderPlanDependencyRow Row;
			if (!DependencyValue.IsValid() || !DependencyValue->TryGetObject(DependencyObject) ||
				!ExactMembers(*DependencyObject, DependencyNames, UE_ARRAY_COUNT(DependencyNames)) ||
				!StringField(*DependencyObject, TEXT("label"), Label) ||
				!AsciiBytesChecked(Label, Row.Label) || !MattekarRenditionCatalogPrivate::IsProjectSlug(Row.Label) ||
				!MattekarRenditionCatalogPrivate::JsonUint(*DependencyObject, TEXT("rendition"), 2, Rendition) ||
				!(*DependencyObject)->TryGetObjectField(TEXT("bundle_key"), KeyObject) ||
				!BuildKeyFromJson(*KeyObject, Row.BundleKey, OutError) ||
				!HexField(*DependencyObject, TEXT("pack_content_id"), Row.PackContentId) ||
				!HexField(*DependencyObject, TEXT("provider_candidate_id"), Row.ProviderCandidateId))
			{
				if (OutError.IsEmpty()) { OutError = TEXT("resolved dependency row is invalid"); }
				return false;
			}
			Row.Rendition = static_cast<uint8>(Rendition);
			Dependencies.Add(MoveTemp(Row));
		}
		Dependencies.Sort(DependencyLess);
		for (int32 Index = 1; Index < Dependencies.Num(); ++Index)
		{
			if (DependencyEqual(Dependencies[Index - 1], Dependencies[Index]))
			{
				OutError = TEXT("duplicate resolved dependency");
				return false;
			}
		}
		if (!IsAcceptedContent(PackContentId))
		{
			OutError = TEXT("provider candidate references a pack outside the snapshot");
			return false;
		}
		for (const FProviderPlanDependencyRow& Row : Dependencies)
		{
			if (!IsAcceptedContent(Row.PackContentId))
			{
				OutError = TEXT("provider candidate references a pack outside the snapshot");
				return false;
			}
		}
		TArray<TArray<uint8>> ProviderPreimage;
		ProviderPreimage.Add(CandidateCoreId);
		ProviderPreimage.Add(PackContentId);
		ProviderPreimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Dependencies.Num())));
		for (const FProviderPlanDependencyRow& Row : Dependencies)
		{
			ProviderPreimage.Add(Row.Canonical());
		}
		uint8 ProviderDigest[SHA256_DIGEST_LENGTH];
		if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarProviderCandidateV1", ProviderPreimage, ProviderDigest) ||
			!MattekarRenditionCatalogPrivate::EqualDigest(DeclaredProviderId.GetData(), ProviderDigest))
		{
			OutError = TEXT("ProviderCandidateId mismatch");
			return false;
		}
		ProviderIds.Add(DeclaredProviderId);
	}
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ParseFamilyVectors()
{
	if (!ParseVector(Root, TEXT("requested"), Requested) ||
		!ParseVector(Root, TEXT("effective"), Effective))
	{
		return false;
	}
	for (int32 Index = 0; Index < 8; ++Index)
	{
		if (Effective[Index] > Requested[Index])
		{
			OutError = TEXT("effective family vector promotes above the request");
			return false;
		}
	}
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ParseSelectedTuple()
{
	if (Root->HasTypedField<EJson::Null>(TEXT("selected_tuple_id")))
	{
		TupleField.Add(0);
	}
	else
	{
		TArray<uint8> TupleId;
		if (!HexField(Root, TEXT("selected_tuple_id"), TupleId))
		{
			OutError = TEXT("selected tuple id is invalid");
			return false;
		}
		TupleField.Add(1);
		TupleField.Append(TupleId);
	}
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ParseAssignmentsAndReasons()
{
	auto ParseTargets = [this](
		const TCHAR* Name, bool bReasons, int32 Maximum, TArray<FProviderPlanTargetRow>& Out) -> bool
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!ArrayFieldBounded(Root, Name, Maximum, Values))
		{
			OutError = TEXT("plan target row array is invalid");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			const TCHAR* AssignmentNames[] = {
				TEXT("family"), TEXT("provider_candidate_id"), TEXT("target_key")};
			const TCHAR* ReasonNames[] = {TEXT("family"), TEXT("reason"), TEXT("target_key")};
			uint64 Family = 0, Reason = 0;
			const TSharedPtr<FJsonObject>* KeyObject = nullptr;
			FProviderPlanTargetRow Row;
			if (!Value.IsValid() || !Value->TryGetObject(Object) ||
				!ExactMembers(*Object, bReasons ? ReasonNames : AssignmentNames, 3) ||
				!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("family"), 7, Family) ||
				!(*Object)->TryGetObjectField(TEXT("target_key"), KeyObject) ||
				!BuildKeyFromJson(*KeyObject, Row.TargetKey, OutError))
			{
				if (OutError.IsEmpty()) { OutError = TEXT("plan target row is invalid"); }
				return false;
			}
			Row.Family = static_cast<uint8>(Family);
			if (bReasons)
			{
				if (!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("reason"), 7, Reason))
				{
					OutError = TEXT("plan reason is an unknown enum");
					return false;
				}
				Row.Reason = static_cast<uint8>(Reason);
			}
			else if (!HexField(*Object, TEXT("provider_candidate_id"), Row.ProviderCandidateId))
			{
				OutError = TEXT("assignment ProviderCandidateId is invalid");
				return false;
			}
			Out.Add(MoveTemp(Row));
		}
		Out.Sort(bReasons ? ReasonLess : TargetLess);
		for (int32 Index = 1; Index < Out.Num(); ++Index)
		{
			if (TargetIdentityEqual(Out[Index - 1], Out[Index]))
			{
				OutError = bReasons ? TEXT("duplicate plan reason target") :
					TEXT("duplicate plan assignment");
				return false;
			}
		}
		return true;
	};

	TArray<FProviderPlanTargetRow> Assignments, Reasons;
	if (!ParseTargets(TEXT("assignments"), false, 524288, Assignments) ||
		!ParseTargets(TEXT("reasons"), true, 524288, Reasons))
	{
		return false;
	}
	for (const FProviderPlanTargetRow& Assignment : Assignments)
	{
		bool bFound = false;
		for (const TArray<uint8>& ProviderId : ProviderIds)
		{
			if (MattekarRenditionCatalogPrivate::CompareBytes(Assignment.ProviderCandidateId, ProviderId) == 0)
			{
				bFound = true;
				break;
			}
		}
		if (!bFound)
		{
			OutError = TEXT("plan assignment references an unknown ProviderCandidateId");
			return false;
		}
	}
	TArray<TArray<uint8>> PlanPreimage;
	PlanPreimage.Add(DeclaredSnapshot);
	PlanPreimage.Add(Requested);
	PlanPreimage.Add(Effective);
	PlanPreimage.Add(TupleField);
	PlanPreimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Assignments.Num())));
	for (const FProviderPlanTargetRow& Row : Assignments) { PlanPreimage.Add(Row.AssignmentBytes()); }
	PlanPreimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Reasons.Num())));
	for (const FProviderPlanTargetRow& Row : Reasons) { PlanPreimage.Add(Row.ReasonBytes()); }
	uint8 PlanDigest[SHA256_DIGEST_LENGTH];
	TArray<uint8> DeclaredPlan;
	if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarPlanV1", PlanPreimage, PlanDigest) ||
		!HexField(Root, TEXT("plan_hash"), DeclaredPlan) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(DeclaredPlan.GetData(), PlanDigest))
	{
		OutError = TEXT("PlanHash mismatch");
		return false;
	}
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ParseFallbackChain()
{
	const TArray<TSharedPtr<FJsonValue>>* ChainValues = nullptr;
	if (!ArrayFieldBounded(Root, TEXT("fallback_chain"), 6561, ChainValues) || ChainValues->IsEmpty())
	{
		OutError = TEXT("fallback chain length is outside v1 bounds");
		return false;
	}
	TArray<TArray<uint8>> ChainRows;
	TSet<FString> ChainSet;
	for (const TSharedPtr<FJsonValue>& Value : *ChainValues)
	{
		FString Hex;
		TArray<uint8> Hash;
		if (!Value.IsValid() || Value->Type != EJson::String || !Value->TryGetString(Hex) ||
			!MattekarRenditionCatalogPrivate::DecodeHex32(Hex, Hash) || ChainSet.Contains(Hex))
		{
			OutError = TEXT("fallback chain contains a malformed or duplicate PlanHash");
			return false;
		}
		ChainSet.Add(Hex);
		ChainRows.Add(MoveTemp(Hash));
	}
	TArray<TArray<uint8>> ChainPreimage;
	ChainPreimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(ChainRows.Num())));
	for (const TArray<uint8>& Row : ChainRows) { ChainPreimage.Add(Row); }
	uint8 ChainDigest[SHA256_DIGEST_LENGTH];
	TArray<uint8> DeclaredChain;
	if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarPlanChainV1", ChainPreimage, ChainDigest) ||
		!HexField(Root, TEXT("plan_chain_id"), DeclaredChain) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(DeclaredChain.GetData(), ChainDigest))
	{
		OutError = TEXT("PlanChainId mismatch");
		return false;
	}
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ValidateProviderCases()
{
	const TArray<TSharedPtr<FJsonValue>>* ProviderCaseValues = nullptr;
	if (!ArrayFieldBounded(Root, TEXT("provider_cases"), 256, ProviderCaseValues))
	{
		OutError = TEXT("provider case array is invalid");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& ProviderCaseValue : *ProviderCaseValues)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TCHAR* Names[] = {
			TEXT("choices"), TEXT("compatibility"), TEXT("dependency_family_masks"),
			TEXT("expected_role"), TEXT("family_mask"), TEXT("targets"),
		};
		uint64 DeclaredFamilyMask = 0;
		const TArray<TSharedPtr<FJsonValue>>* TargetValues = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* DependencyMaskValues = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* CompatibilityValues = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* ChoiceValues = nullptr;
		if (!ProviderCaseValue.IsValid() || !ProviderCaseValue->TryGetObject(Object) ||
			!ExactMembers(*Object, Names, UE_ARRAY_COUNT(Names)) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("family_mask"), 255, DeclaredFamilyMask) ||
			!ArrayFieldBounded(*Object, TEXT("targets"), 256, TargetValues) ||
			!ArrayFieldBounded(
				*Object, TEXT("dependency_family_masks"), 256, DependencyMaskValues) ||
			!ArrayFieldBounded(*Object, TEXT("compatibility"), 256, CompatibilityValues) ||
			!ArrayFieldBounded(*Object, TEXT("choices"), 16, ChoiceValues))
		{
			OutError = TEXT("provider case is invalid");
			return false;
		}

		TArray<uint8> Modes;
		TArray<FProviderPlanTargetRow> ProviderTargets;
		uint64 DerivedFamilyMask = 0;
		bool bSemanticValid = true;
		for (const TSharedPtr<FJsonValue>& TargetValue : *TargetValues)
		{
			const TSharedPtr<FJsonObject>* TargetObject = nullptr;
			const TCHAR* TargetNames[] = {TEXT("family"), TEXT("mode"), TEXT("target_key")};
			uint64 Family = 0, Mode = 0;
			const TSharedPtr<FJsonObject>* KeyObject = nullptr;
			FProviderPlanTargetRow TargetRow;
			if (!TargetValue.IsValid() || !TargetValue->TryGetObject(TargetObject) ||
				!ExactMembers(*TargetObject, TargetNames, 3) ||
				!MattekarRenditionCatalogPrivate::JsonUint(*TargetObject, TEXT("family"), 7, Family) ||
				!MattekarRenditionCatalogPrivate::JsonUint(*TargetObject, TEXT("mode"), 6, Mode) ||
				!(*TargetObject)->TryGetObjectField(TEXT("target_key"), KeyObject) ||
				!BuildKeyFromJson(*KeyObject, TargetRow.TargetKey, OutError))
			{
				if (OutError.IsEmpty()) { OutError = TEXT("provider target is invalid"); }
				return false;
			}
			TargetRow.Family = static_cast<uint8>(Family);
			DerivedFamilyMask |= uint64{1} << Family;
			Modes.Add(static_cast<uint8>(Mode));
			ProviderTargets.Add(MoveTemp(TargetRow));
		}
		if (ProviderTargets.IsEmpty()) { bSemanticValid = false; }
		for (int32 Index = 1; Index < ProviderTargets.Num(); ++Index)
		{
			if (TargetLess(ProviderTargets[Index], ProviderTargets[Index - 1]) ||
				TargetIdentityEqual(ProviderTargets[Index - 1], ProviderTargets[Index]))
			{
				bSemanticValid = false;
			}
		}
		for (const TSharedPtr<FJsonValue>& MaskValue : *DependencyMaskValues)
		{
			uint64 Mask = 0;
			if (!ValueUint(MaskValue, 255, Mask))
			{
				OutError = TEXT("provider dependency family mask is invalid");
				return false;
			}
			if (Mask == 0) { bSemanticValid = false; }
			DerivedFamilyMask |= Mask;
		}
		for (const TSharedPtr<FJsonValue>& CompatibilityValue : *CompatibilityValues)
		{
			const TSharedPtr<FJsonObject>* CompatibilityObject = nullptr;
			const TCHAR* CompatibilityNames[] = {TEXT("effective"), TEXT("requested")};
			TArray<uint8> CompatibilityRequested, CompatibilityEffective;
			if (!CompatibilityValue.IsValid() ||
				!CompatibilityValue->TryGetObject(CompatibilityObject) ||
				!ExactMembers(*CompatibilityObject, CompatibilityNames, 2) ||
				!ParseVector(
					*CompatibilityObject, TEXT("requested"), CompatibilityRequested) ||
				!ParseVector(
					*CompatibilityObject, TEXT("effective"), CompatibilityEffective))
			{
				if (OutError.IsEmpty()) { OutError = TEXT("provider compatibility is invalid"); }
				return false;
			}
			for (int32 Family = 0; Family < 8; ++Family)
			{
				if (CompatibilityEffective[Family] > CompatibilityRequested[Family])
				{
					bSemanticValid = false;
				}
				if (CompatibilityRequested[Family] != 0 || CompatibilityEffective[Family] != 0)
				{
					DerivedFamilyMask |= uint64{1} << Family;
				}
			}
		}
		if (DeclaredFamilyMask == 0 || DerivedFamilyMask != DeclaredFamilyMask)
		{
			bSemanticValid = false;
		}

		TArray<uint8> Roles;
		TArray<TArray<uint8>> ClosureIds;
		for (const TSharedPtr<FJsonValue>& ChoiceValue : *ChoiceValues)
		{
			const TSharedPtr<FJsonObject>* ChoiceObject = nullptr;
			const TCHAR* ChoiceNames[] = {TEXT("closure_id"), TEXT("role")};
			uint64 Role = 0;
			TArray<uint8> ClosureId;
			if (!ChoiceValue.IsValid() || !ChoiceValue->TryGetObject(ChoiceObject) ||
				!ExactMembers(*ChoiceObject, ChoiceNames, 2) ||
				!MattekarRenditionCatalogPrivate::JsonUint(*ChoiceObject, TEXT("role"), 2, Role) ||
				!HexField(*ChoiceObject, TEXT("closure_id"), ClosureId))
			{
				OutError = TEXT("provider choice role is invalid");
				return false;
			}
			Roles.Add(static_cast<uint8>(Role));
			ClosureIds.Add(MoveTemp(ClosureId));
		}
		for (int32 Index = 1; Index < ClosureIds.Num(); ++Index)
		{
			if (MattekarRenditionCatalogPrivate::CompareBytes(ClosureIds[0], ClosureIds[Index]) != 0)
			{
				bSemanticValid = false;
			}
		}
		auto RoleRank = [](uint8 Mode, uint8 Role, uint8& OutRank) -> bool
		{
			switch (Mode)
			{
			case 0: if (Role == 0) { OutRank = 0; return true; } return false;
			case 1: if (Role == 1) { OutRank = 0; return true; } return false;
			case 2:
				if (Role == 0) { OutRank = 0; return true; }
				if (Role == 1) { OutRank = 1; return true; }
				return false;
			case 3:
				if (Role == 1) { OutRank = 0; return true; }
				if (Role == 0) { OutRank = 1; return true; }
				return false;
			case 4: if (Role == 2) { OutRank = 0; return true; } return false;
			case 5:
				if (Role == 2) { OutRank = 0; return true; }
				if (Role == 0) { OutRank = 1; return true; }
				return false;
			default:
				if (Role == 2) { OutRank = 0; return true; }
				if (Role == 1) { OutRank = 1; return true; }
				return false;
			}
		};
		struct FRankedRole { uint8 Role = 0; TArray<uint8> Ranks; };
		TArray<FRankedRole> Ranked;
		if (bSemanticValid)
		{
			for (uint8 Role : Roles)
			{
				FRankedRole Row;
				Row.Role = Role;
				bool bAllowed = true;
				for (uint8 Mode : Modes)
				{
					uint8 Rank = 0;
					if (!RoleRank(Mode, Role, Rank)) { bAllowed = false; break; }
					Row.Ranks.Add(Rank);
				}
				if (bAllowed) { Ranked.Add(MoveTemp(Row)); }
			}
		}
		TArray<uint8> WinningRoles;
		for (const FRankedRole& Candidate : Ranked)
		{
			bool bNoWorse = true;
			for (const FRankedRole& Other : Ranked)
			{
				for (int32 Index = 0; Index < Candidate.Ranks.Num(); ++Index)
				{
					if (Candidate.Ranks[Index] > Other.Ranks[Index])
					{
						bNoWorse = false;
						break;
					}
				}
				if (!bNoWorse) { break; }
			}
			if (bNoWorse) { WinningRoles.Add(Candidate.Role); }
		}
		const bool bHasActualRole = WinningRoles.Num() == 1;
		const bool bHasExpectedRole = !(*Object)->HasTypedField<EJson::Null>(TEXT("expected_role"));
		uint64 ExpectedRole = 0;
		if (bHasExpectedRole && !MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("expected_role"), 2, ExpectedRole))
		{
			OutError = TEXT("expected provider role is invalid");
			return false;
		}
		if (bHasActualRole != bHasExpectedRole ||
			(bHasExpectedRole && WinningRoles[0] != ExpectedRole))
		{
			OutError = TEXT("provider case result mismatch");
			return false;
		}
	}
	return true;
}

bool MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse::ValidateResolutionCases()
{
	const TArray<TSharedPtr<FJsonValue>>* ResolutionValues = nullptr;
	if (!ArrayFieldBounded(Root, TEXT("resolution_cases"), 1024, ResolutionValues))
	{
		OutError = TEXT("resolution case array is invalid");
		return false;
	}
	auto VectorEqual = [](const TArray<uint8>& Left, const TArray<uint8>& Right) -> bool
	{
		return MattekarRenditionCatalogPrivate::CompareBytes(Left, Right) == 0;
	};
	for (const TSharedPtr<FJsonValue>& ResolutionValue : *ResolutionValues)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TCHAR* Names[] = {
			TEXT("available"), TEXT("compatibility"), TEXT("expected_effective"),
			TEXT("expected_reason"), TEXT("expected_tuple_id"), TEXT("family_mask"),
			TEXT("requested"),
		};
		uint64 FamilyMask = 0, ExpectedReason = 0;
		TArray<uint8> CaseRequested;
		const TArray<TSharedPtr<FJsonValue>>* AvailableValues = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* CompatibilityValues = nullptr;
		if (!ResolutionValue.IsValid() || !ResolutionValue->TryGetObject(Object) ||
			!ExactMembers(*Object, Names, UE_ARRAY_COUNT(Names)) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("family_mask"), 255, FamilyMask) || FamilyMask == 0 ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("expected_reason"), 7, ExpectedReason) ||
			!ParseVector(*Object, TEXT("requested"), CaseRequested) ||
			!ArrayFieldBounded(*Object, TEXT("available"), 6561, AvailableValues) ||
			!ArrayFieldBounded(*Object, TEXT("compatibility"), 262144, CompatibilityValues))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("resolution case is invalid"); }
			return false;
		}
		TArray<TArray<uint8>> Available;
		for (const TSharedPtr<FJsonValue>& AvailableValue : *AvailableValues)
		{
			const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
			if (!AvailableValue.IsValid() || !AvailableValue->TryGetArray(Values) || Values->Num() != 8)
			{
				OutError = TEXT("available family vector must contain eight renditions");
				return false;
			}
			TArray<uint8> Vector;
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				uint64 Rendition = 0;
				if (!ValueUint(Value, 2, Rendition))
				{
					OutError = TEXT("available family vector contains an unknown rendition");
					return false;
				}
				Vector.Add(static_cast<uint8>(Rendition));
			}
			Available.Add(MoveTemp(Vector));
		}
		auto IsAvailable = [&Available, &VectorEqual](const TArray<uint8>& Vector) -> bool
		{
			for (const TArray<uint8>& Row : Available)
			{
				if (VectorEqual(Row, Vector)) { return true; }
			}
			return false;
		};

		struct FCompatibilityRow
		{
			TArray<uint8> Requested;
			TArray<uint8> Effective;
			TArray<uint8> TupleId;
		};
		TArray<FCompatibilityRow> Compatible;
		for (const TSharedPtr<FJsonValue>& CompatibilityValue : *CompatibilityValues)
		{
			const TSharedPtr<FJsonObject>* CompatibilityObject = nullptr;
			const TCHAR* CompatibilityNames[] = {TEXT("effective"), TEXT("requested")};
			FCompatibilityRow Row;
			if (!CompatibilityValue.IsValid() ||
				!CompatibilityValue->TryGetObject(CompatibilityObject) ||
				!ExactMembers(*CompatibilityObject, CompatibilityNames, 2) ||
				!ParseVector(*CompatibilityObject, TEXT("requested"), Row.Requested) ||
				!ParseVector(*CompatibilityObject, TEXT("effective"), Row.Effective))
			{
				if (OutError.IsEmpty()) { OutError = TEXT("resolution compatibility tuple is invalid"); }
				return false;
			}
			for (int32 Index = 0; Index < 8; ++Index)
			{
				if (Row.Effective[Index] > Row.Requested[Index])
				{
					OutError = TEXT("resolution compatibility tuple promotes above its request");
					return false;
				}
				if ((Row.Requested[Index] != 0 || Row.Effective[Index] != 0) &&
					(FamilyMask & (uint64{1} << Index)) == 0)
				{
					OutError = TEXT("compatibility tuple hides a family outside the component mask");
					return false;
				}
			}
			TArray<uint8> TupleBytes = Row.Requested;
			TupleBytes.Append(Row.Effective);
			TArray<TArray<uint8>> TuplePreimage;
			TuplePreimage.Add(MoveTemp(TupleBytes));
			uint8 TupleDigest[SHA256_DIGEST_LENGTH];
			if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarCompatibilityTupleV1", TuplePreimage, TupleDigest))
			{
				OutError = TEXT("compatibility tuple hash failed");
				return false;
			}
			Row.TupleId.Append(TupleDigest, SHA256_DIGEST_LENGTH);
			if (VectorEqual(Row.Requested, CaseRequested) && IsAvailable(Row.Effective))
			{
				Compatible.Add(MoveTemp(Row));
			}
		}
		Compatible.Sort([](const FCompatibilityRow& Left, const FCompatibilityRow& Right)
		{
			for (int32 Index = 0; Index < 8; ++Index)
			{
				if (Left.Effective[Index] != Right.Effective[Index])
				{
					return Left.Effective[Index] > Right.Effective[Index];
				}
			}
			return false;
		});

		TArray<uint8> ActualEffective, ActualTuple;
		uint8 ActualReason = 4;
		if (IsAvailable(CaseRequested))
		{
			ActualEffective = CaseRequested;
			ActualReason = 0;
		}
		else if (!Compatible.IsEmpty())
		{
			ActualEffective = Compatible[0].Effective;
			ActualTuple = Compatible[0].TupleId;
			ActualReason = 1;
		}
		else
		{
			uint8 Ceiling = 2;
			for (int32 Family = 0; Family < 8; ++Family)
			{
				if ((FamilyMask & (uint64{1} << Family)) != 0)
				{
					Ceiling = FMath::Min(Ceiling, CaseRequested[Family]);
				}
			}
			for (int32 Rendition = static_cast<int32>(Ceiling); Rendition >= 0; --Rendition)
			{
				TArray<uint8> Candidate = CaseRequested;
				for (int32 Family = 0; Family < 8; ++Family)
				{
					if ((FamilyMask & (uint64{1} << Family)) != 0)
					{
						Candidate[Family] = static_cast<uint8>(Rendition);
					}
				}
				if (IsAvailable(Candidate))
				{
					ActualEffective = MoveTemp(Candidate);
					ActualReason = 2;
					break;
				}
			}
		}

		const bool bExpectedEffective = !(*Object)->HasTypedField<EJson::Null>(TEXT("expected_effective"));
		TArray<uint8> ExpectedEffective;
		if (bExpectedEffective && !ParseVector(*Object, TEXT("expected_effective"), ExpectedEffective))
		{
			return false;
		}
		const bool bExpectedTuple = !(*Object)->HasTypedField<EJson::Null>(TEXT("expected_tuple_id"));
		TArray<uint8> ExpectedTuple;
		if (bExpectedTuple && !HexField(*Object, TEXT("expected_tuple_id"), ExpectedTuple))
		{
			OutError = TEXT("expected tuple id is invalid");
			return false;
		}
		if (bExpectedEffective != !ActualEffective.IsEmpty() ||
			(bExpectedEffective && !VectorEqual(ExpectedEffective, ActualEffective)) ||
			bExpectedTuple != !ActualTuple.IsEmpty() ||
			(bExpectedTuple && !VectorEqual(ExpectedTuple, ActualTuple)) ||
			ExpectedReason != ActualReason)
		{
			OutError = TEXT("resolution case result mismatch");
			return false;
		}
	}
	return true;
}

bool FMattekarRenditionRecords::ParseProviderPlanFixture(
	TArrayView<const uint8> Bytes, FString& OutError)
{
	OutError.Reset();
	MattekarRenditionRecordsPrivate::FProviderPlanFixtureParse Parser(Bytes, OutError);
	return Parser.Run();
}