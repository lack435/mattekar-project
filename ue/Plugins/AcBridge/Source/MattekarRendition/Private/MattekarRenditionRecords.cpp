#include "MattekarRenditionCatalog.h"
#include "MattekarRenditionCatalogUtilities.h"
#include "MattekarRenditionRecordsUtilities.h"

#include "MattekarRepresentationPlanning.h"
#include "Dom/JsonObject.h"

#include <openssl/sha.h>

bool FMattekarRenditionRecords::ParseAuthorityPolicy(
	TArrayView<const uint8> Bytes, bool bForShipping, FString& OutError,
	FMattekarRenditionAuthorityPolicySummary* OutSummary)
{
	using namespace MattekarRenditionRecordsPrivate;
	OutError.Reset();
	if (OutSummary) { *OutSummary = {}; }
	TSharedPtr<FJsonObject> Root;
	if (!RecordJson(Bytes, Root, OutError)) { return false; }
	const TCHAR* Fields[] = {
		TEXT("content_contract_revision"), TEXT("exact_overrides"), TEXT("policy_checksum"),
		TEXT("schema"), TEXT("scope_defaults"),
	};
	FString Schema;
	uint64 Revision = 0;
	if (!ExactMembers(Root, Fields, UE_ARRAY_COUNT(Fields)) ||
		!StringField(Root, TEXT("schema"), Schema) ||
		!Schema.Equals(TEXT("mattekar.rendition-authority.v1"), ESearchCase::CaseSensitive) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("content_contract_revision"), MAX_uint32, Revision))
	{
		OutError = TEXT("authority policy has unknown/missing members or schema/revision");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* ScopeArray = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* ExactArray = nullptr;
	if (!Root->TryGetArrayField(TEXT("scope_defaults"), ScopeArray) ||
		!Root->TryGetArrayField(TEXT("exact_overrides"), ExactArray) ||
		ScopeArray->Num() > static_cast<int32>(MaxScopeDefaults) ||
		ExactArray->Num() > static_cast<int32>(MaxExactOverrides))
	{
		OutError = TEXT("authority policy scope/override arrays are invalid or excessive");
		return false;
	}

	TArray<TArray<uint8>> ScopeRows;
	TArray<FMattekarRenditionAuthorityScope> ParsedScopes;
	TMap<uint32, TArray<int32>> Groups;
	for (const TSharedPtr<FJsonValue>& Element : *ScopeArray)
	{
		const TCHAR* ScopeFields[] = {
			TEXT("family"), TEXT("kind"), TEXT("mode"), TEXT("namespace"), TEXT("rendition"),
		};
		const TSharedPtr<FJsonObject>* Object = nullptr;
		uint64 Namespace = 0, Family = 0, Rendition = 0, Mode = 0;
		if (!Element.IsValid() || !Element->TryGetObject(Object) ||
			!ExactMembers(*Object, ScopeFields, UE_ARRAY_COUNT(ScopeFields)) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("namespace"), 5, Namespace) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("family"), 7, Family) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("rendition"), 2, Rendition) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("mode"), 6, Mode))
		{
			OutError = TEXT("authority scope default is invalid");
			return false;
		}
		uint8 HasKind = 1;
		uint64 Kind = 0;
		if ((*Object)->HasTypedField<EJson::Null>(TEXT("kind")))
		{
			HasKind = 0;
		}
		else if (!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("kind"), 12, Kind))
		{
			OutError = TEXT("authority scope default kind is invalid");
			return false;
		}
		// Coexistence exceptions are exact-override only (ADR 2:199-201), EXCEPT a
		// KIND-qualified higher-rendition ac.* scope (ADR 0027 P3: a bounded per-kind
		// authorization for whole-family icon slices -- thousands of per-target overrides
		// otherwise exceed the policy byte bound; a blanket kind-less scope stays forbidden).
		const bool bAc = Namespace <= 4;
		if (bAc && Rendition != 0 && HasKind == 0)
		{
			OutError = TEXT("a higher-rendition ac.* scope default must be kind-qualified or an exact override");
			return false;
		}
		if (bAc && Rendition == 0 && Mode != 1)
		{
			OutError = TEXT("a Base/Development replacement of an ac.* Classic target must be an exact override");
			return false;
		}
		if (bForShipping && (Mode == 4 || Mode == 5 || Mode == 6))
		{
			OutError = TEXT("editor-only mode is not allowed in a shipping policy");
			return false;
		}
		ScopeRows.Add({static_cast<uint8>(Namespace), HasKind, static_cast<uint8>(Kind),
			static_cast<uint8>(Family), static_cast<uint8>(Rendition), static_cast<uint8>(Mode)});
		ParsedScopes.Add({
			static_cast<uint8>(Namespace), static_cast<uint8>(Kind),
			static_cast<uint8>(Family), static_cast<uint8>(Rendition),
			static_cast<EMattekarRenditionAuthorityMode>(Mode), HasKind != 0});
		const uint32 GroupKey = (static_cast<uint32>(Namespace) << 16) |
			(static_cast<uint32>(Family) << 8) | static_cast<uint32>(Rendition);
		Groups.FindOrAdd(GroupKey).Add(HasKind == 0 ? -1 : static_cast<int32>(Kind));
	}
	if (!NonDecreasing(ScopeRows))
	{
		OutError = TEXT("scope defaults are not in canonical order");
		return false;
	}
	for (const auto& Pair : Groups)
	{
		TSet<int32> Kinds;
		bool bHasNull = false;
		for (int32 Value : Pair.Value)
		{
			if (Value < 0) { bHasNull = true; }
			bool bAlready = false;
			Kinds.Add(Value, &bAlready);
			if (bAlready) { OutError = TEXT("scope defaults overlap: duplicate namespace/kind/family/rendition"); return false; }
		}
		if (bHasNull && Pair.Value.Num() > 1)
		{
			OutError = TEXT("scope defaults overlap: a null-kind default cannot coexist with another");
			return false;
		}
	}

	TArray<TArray<uint8>> ExactRows;
	TArray<FMattekarRenditionAuthorityExact> ParsedExact;
	TSet<FString> ExactIdentities;
	for (const TSharedPtr<FJsonValue>& Element : *ExactArray)
	{
		const TCHAR* ExactFields[] = {
			TEXT("family"), TEXT("mode"), TEXT("rendition"), TEXT("target_key"),
		};
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TSharedPtr<FJsonObject>* KeyObject = nullptr;
		uint64 Family = 0, Rendition = 0, Mode = 0;
		TArray<uint8> KeyBytes;
		if (!Element.IsValid() || !Element->TryGetObject(Object) ||
			!ExactMembers(*Object, ExactFields, UE_ARRAY_COUNT(ExactFields)) ||
			!(*Object)->TryGetObjectField(TEXT("target_key"), KeyObject) ||
			!BuildKeyFromJson(*KeyObject, KeyBytes, OutError) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("family"), 7, Family) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("rendition"), 2, Rendition) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("mode"), 6, Mode))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("authority exact override is invalid"); }
			return false;
		}
		if (bForShipping && (Mode == 4 || Mode == 5 || Mode == 6))
		{
			OutError = TEXT("editor-only mode is not allowed in a shipping policy");
			return false;
		}
		TArray<uint8> Row;
		Row.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(KeyBytes.Num())));
		Row.Append(KeyBytes);
		Row.Add(static_cast<uint8>(Family));
		Row.Add(static_cast<uint8>(Rendition));
		Row.Add(static_cast<uint8>(Mode));
		ExactRows.Add(MoveTemp(Row));
		ParsedExact.Add({
			KeyBytes, static_cast<uint8>(Family), static_cast<uint8>(Rendition),
			static_cast<EMattekarRenditionAuthorityMode>(Mode)});
		FString Identity = HexString(KeyBytes) +
			FString::Printf(TEXT("|%llu|%llu"), Family, Rendition);
		bool bAlready = false;
		ExactIdentities.Add(Identity, &bAlready);
		if (bAlready) { OutError = TEXT("duplicate exact override target/family/rendition"); return false; }
	}
	// Exact rows sort by (key bytes, family, rendition, mode): compare the key
	// prefix as bytes, then the trailing three enum bytes.
	auto ExactLess = [](const TArray<uint8>& A, const TArray<uint8>& B)
	{
		const uint32 KeyLenA = A[0] | (A[1] << 8) | (A[2] << 16) | (static_cast<uint32>(A[3]) << 24);
		const uint32 KeyLenB = B[0] | (B[1] << 8) | (B[2] << 16) | (static_cast<uint32>(B[3]) << 24);
		const int32 Cmp = MattekarRenditionCatalogPrivate::CompareBytes(
			TArrayView<const uint8>(A.GetData() + 4, KeyLenA),
			TArrayView<const uint8>(B.GetData() + 4, KeyLenB));
		if (Cmp != 0) { return Cmp < 0; }
		return MattekarRenditionCatalogPrivate::CompareBytes(
			TArrayView<const uint8>(A.GetData() + 4 + KeyLenA, 3),
			TArrayView<const uint8>(B.GetData() + 4 + KeyLenB, 3)) < 0;
	};
	for (int32 Index = 1; Index < ExactRows.Num(); ++Index)
	{
		if (ExactLess(ExactRows[Index], ExactRows[Index - 1]))
		{
			OutError = TEXT("exact overrides are not in canonical order");
			return false;
		}
	}

	TArray<uint8> Declared;
	if (!HexField(Root, TEXT("policy_checksum"), Declared))
	{
		OutError = TEXT("policy checksum is not lowercase SHA-256");
		return false;
	}
	TArray<TArray<uint8>> Preimage;
	Preimage.Add(MattekarRenditionCatalogPrivate::AsciiBytes(TEXT("mattekar.rendition-authority.v1")));
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Revision)));
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(ScopeRows.Num())));
	for (const TArray<uint8>& Row : ScopeRows) { Preimage.Add(Row); }
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(ExactRows.Num())));
	for (const TArray<uint8>& Row : ExactRows) { Preimage.Add(Row); }
	uint8 Computed[SHA256_DIGEST_LENGTH];
	if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarBaseAuthorityPolicyV1", Preimage, Computed) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(Declared.GetData(), Computed))
	{
		OutError = TEXT("authority policy checksum mismatch");
		return false;
	}
	if (OutSummary)
	{
		OutSummary->ContentContractRevision = static_cast<uint32>(Revision);
		OutSummary->ScopeDefaults = MoveTemp(ParsedScopes);
		OutSummary->ExactOverrides = MoveTemp(ParsedExact);
	}
	return true;
}

bool FMattekarRenditionRecords::ParseRepresentationPolicy(
	TArrayView<const uint8> Bytes,
	FString& OutError,
	FMattekarRepresentationPolicyV1* OutPolicy)
{
	using namespace MattekarRenditionRecordsPrivate;
	OutError.Reset();
	if (OutPolicy != nullptr) { *OutPolicy = {}; }
	TSharedPtr<FJsonObject> Root;
	if (!RecordJson(Bytes, Root, OutError)) { return false; }
	const TCHAR* Fields[] = {
		TEXT("content_contract_revision"), TEXT("exact"), TEXT("schema"), TEXT("scopes"),
	};
	FString Schema;
	uint64 Revision = 0;
	const TArray<TSharedPtr<FJsonValue>>* Scopes = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Exact = nullptr;
	if (!ExactMembers(Root, Fields, UE_ARRAY_COUNT(Fields)) ||
		!StringField(Root, TEXT("schema"), Schema) ||
		!Schema.Equals(TEXT("mattekar.representation-policy.v1"), ESearchCase::CaseSensitive) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("content_contract_revision"), MAX_uint32, Revision) ||
		!Root->TryGetArrayField(TEXT("scopes"), Scopes) ||
		!Root->TryGetArrayField(TEXT("exact"), Exact) ||
		Scopes->Num() > 4096 || Exact->Num() > 262144)
	{
		OutError = TEXT("representation policy has invalid fields, revision, or row bounds");
		return false;
	}
	FMattekarRepresentationPolicyV1 Policy;
	Policy.DeclaredContentContractRevision = static_cast<uint32>(Revision);
	for (const TSharedPtr<FJsonValue>& Element : *Scopes)
	{
		const TCHAR* ScopeFields[] = {
			TEXT("family"), TEXT("namespace"), TEXT("preference"), TEXT("rendition"),
			TEXT("semantic_kind"),
		};
		const TSharedPtr<FJsonObject>* Object = nullptr;
		uint64 Namespace = 0, SemanticKind = 0, Family = 0, Rendition = 0, Preference = 0;
		if (!Element.IsValid() || !Element->TryGetObject(Object) ||
			!ExactMembers(*Object, ScopeFields, UE_ARRAY_COUNT(ScopeFields)) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("namespace"), 5, Namespace) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("family"), 7, Family) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("rendition"), 2, Rendition) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("preference"), 1, Preference))
		{
			OutError = TEXT("representation policy scope is invalid");
			return false;
		}
		const bool bHasSemanticKind =
			!(*Object)->HasTypedField<EJson::Null>(TEXT("semantic_kind"));
		if (bHasSemanticKind &&
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("semantic_kind"), 12, SemanticKind))
		{
			OutError = TEXT("representation policy semantic kind is invalid");
			return false;
		}
		FMattekarRepresentationPolicyScopeV1& Row = Policy.Scopes.AddDefaulted_GetRef();
		Row.Namespace = static_cast<uint8>(Namespace);
		Row.SemanticKind = static_cast<uint8>(SemanticKind);
		Row.Family = static_cast<uint8>(Family);
		Row.Rendition = static_cast<uint8>(Rendition);
		Row.Preference = static_cast<EMattekarRepresentationPreference>(Preference);
		Row.bHasSemanticKind = bHasSemanticKind;
	}
	for (const TSharedPtr<FJsonValue>& Element : *Exact)
	{
		const TCHAR* ExactFields[] = {
			TEXT("family"), TEXT("preference"), TEXT("rendition"), TEXT("target_key"),
		};
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TSharedPtr<FJsonObject>* KeyObject = nullptr;
		uint64 Family = 0, Rendition = 0, Preference = 0;
		TArray<uint8> TargetKey;
		if (!Element.IsValid() || !Element->TryGetObject(Object) ||
			!ExactMembers(*Object, ExactFields, UE_ARRAY_COUNT(ExactFields)) ||
			!(*Object)->TryGetObjectField(TEXT("target_key"), KeyObject) ||
			!BuildKeyFromJson(*KeyObject, TargetKey, OutError) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("family"), 7, Family) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("rendition"), 2, Rendition) ||
			!MattekarRenditionCatalogPrivate::JsonUint(*Object, TEXT("preference"), 1, Preference))
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("representation policy exact row is invalid");
			}
			return false;
		}
		FMattekarRepresentationPolicyExactV1& Row = Policy.Exact.AddDefaulted_GetRef();
		Row.TargetKey = MoveTemp(TargetKey);
		Row.Family = static_cast<uint8>(Family);
		Row.Rendition = static_cast<uint8>(Rendition);
		Row.Preference = static_cast<EMattekarRepresentationPreference>(Preference);
	}
	if (!Policy.Validate(OutError))
	{
		return false;
	}
	if (OutPolicy != nullptr)
	{
		*OutPolicy = MoveTemp(Policy);
	}
	return true;
}

bool FMattekarRenditionRecords::ParseBaseManifest(
	TArrayView<const uint8> Bytes,
	FString& OutError,
	FMattekarBaseManifestSummary* OutSummary)
{
	using namespace MattekarRenditionRecordsPrivate;
	OutError.Reset();
	if (OutSummary != nullptr) { *OutSummary = {}; }
	TSharedPtr<FJsonObject> Root;
	if (!RecordJson(Bytes, Root, OutError)) { return false; }
	const TCHAR* Fields[] = {
		TEXT("base_content_id"), TEXT("base_pack_id"), TEXT("catalog"),
		TEXT("containers"), TEXT("content_contract_max"), TEXT("content_contract_min"),
		TEXT("content_contract_revision"), TEXT("envelope"), TEXT("loose"),
		TEXT("manifest_checksum"), TEXT("schema"),
	};
	FString Schema;
	uint64 Revision = 0, Minimum = 0, Maximum = 0;
	TArray<uint8> ContentId;
	if (!ExactMembers(Root, Fields, UE_ARRAY_COUNT(Fields)) ||
		!StringField(Root, TEXT("schema"), Schema) ||
		!Schema.Equals(TEXT("mattekar.rendition-manifest.v1"), ESearchCase::CaseSensitive) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("content_contract_revision"), MAX_uint32, Revision) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("content_contract_min"), MAX_uint32, Minimum) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("content_contract_max"), MAX_uint32, Maximum) ||
		Minimum > Revision || Revision > Maximum || !SlugField(Root, TEXT("base_pack_id")) ||
		!HexField(Root, TEXT("base_content_id"), ContentId))
	{
		OutError = TEXT("base manifest has invalid header fields");
		return false;
	}
	FString PackId;
	StringField(Root, TEXT("base_pack_id"), PackId);

	const TSharedPtr<FJsonValue> EnvelopeValue = Root->TryGetField(TEXT("envelope"));
	const TSharedPtr<FJsonValue> CatalogValue = Root->TryGetField(TEXT("catalog"));
	FSlot Envelope, Catalog;
	if (!ParseSlot(EnvelopeValue, Envelope, OutError) || !ParseSlot(CatalogValue, Catalog, OutError))
	{
		return false;
	}
	if (!Envelope.Name.Equals(TEXT("rendition_pack.json"), ESearchCase::CaseSensitive))
	{
		OutError = TEXT("Base manifest envelope slot name is not rendition_pack.json");
		return false;
	}
	if (!Catalog.Name.Equals(TEXT("rendition_catalog.bin"), ESearchCase::CaseSensitive))
	{
		OutError = TEXT("Base manifest catalog slot name is not rendition_catalog.bin");
		return false;
	}
	TArray<FSlot> Containers, Loose;
	if (!ParseTrioAndLoose(Root, /*bBase=*/true, Envelope.Name, Catalog.Name, Containers, Loose, OutError)) { return false; }
	const FSlot* RepresentationPolicy = Loose.FindByPredicate([](const FSlot& Slot)
	{
		return Slot.Name == TEXT("rendition_representation_policy.json");
	});
	if (Revision == FMattekarRepresentationPolicyV1::ContentContractRevision &&
		RepresentationPolicy == nullptr)
	{
		OutError = TEXT("revision-8 Base manifest is missing the representation policy sidecar");
		return false;
	}

	TArray<TArray<uint8>> Preimage;
	Preimage.Add(MattekarRenditionCatalogPrivate::AsciiBytes(TEXT("mattekar.rendition-manifest.v1")));
	TArray<uint8> Contract;
	Contract.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Revision)));
	Contract.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Minimum)));
	Contract.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Maximum)));
	Preimage.Add(MoveTemp(Contract));
	{
		TArray<uint8> PackBytes;
		AsciiBytesChecked(PackId, PackBytes);
		Preimage.Add(MoveTemp(PackBytes));
	}
	Preimage.Add(Envelope.Canonical());
	Preimage.Add(Catalog.Canonical());
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Containers.Num())));
	for (const FSlot& Slot : Containers) { Preimage.Add(Slot.Canonical()); }
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Loose.Num())));
	for (const FSlot& Slot : Loose) { Preimage.Add(Slot.Canonical()); }

	TArray<uint8> Declared;
	if (!HexField(Root, TEXT("manifest_checksum"), Declared))
	{
		OutError = TEXT("manifest checksum is not lowercase SHA-256");
		return false;
	}
	uint8 Computed[SHA256_DIGEST_LENGTH];
	if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarBasePackManifestV1", Preimage, Computed) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(Declared.GetData(), Computed))
	{
		OutError = TEXT("base manifest checksum mismatch");
		return false;
	}
	TArray<TArray<uint8>> ArtifactFields;
	ArtifactFields.Add(TArray<uint8>{0}); // Base role.
	ArtifactFields.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Containers.Num())));
	for (const FSlot& Slot : Containers) { ArtifactFields.Add(Slot.Canonical()); }
	ArtifactFields.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Loose.Num())));
	for (const FSlot& Slot : Loose) { ArtifactFields.Add(Slot.Canonical()); }
	uint8 ArtifactTableDigest[SHA256_DIGEST_LENGTH];
	if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarArtifactTableV1", ArtifactFields, ArtifactTableDigest))
	{
		OutError = TEXT("Base manifest artifact-table identity could not be computed");
		return false;
	}
	const TArray<uint8> ArtifactTableHash(ArtifactTableDigest, SHA256_DIGEST_LENGTH);
	if (OutSummary != nullptr)
	{
		OutSummary->ContentContractRevision = static_cast<uint32>(Revision);
		OutSummary->PackId = PackId;
		OutSummary->ContentId = HexString(ContentId);
		OutSummary->ArtifactTableHash = HexString(ArtifactTableHash);
		OutSummary->Envelope = {Envelope.Name, Envelope.Bytes, HexString(Envelope.Sha)};
		OutSummary->Catalog = {Catalog.Name, Catalog.Bytes, HexString(Catalog.Sha)};
		const FSlot* Authority = Loose.FindByPredicate([](const FSlot& Slot)
		{
			return Slot.Name == TEXT("rendition_authority.json");
		});
		if (Authority)
		{
			OutSummary->Authority = {
				Authority->Name, Authority->Bytes, HexString(Authority->Sha)};
		}
		if (RepresentationPolicy != nullptr)
		{
			OutSummary->RepresentationPolicy = {
				RepresentationPolicy->Name, RepresentationPolicy->Bytes,
				HexString(RepresentationPolicy->Sha)};
		}
	}
	return true;
}

bool FMattekarRenditionRecords::ParseInstallRecord(
	TArrayView<const uint8> Bytes,
	FString& OutError,
	FMattekarInstallRecordSummary* OutSummary)
{
	using namespace MattekarRenditionRecordsPrivate;
	OutError.Reset();
	if (OutSummary != nullptr) { *OutSummary = {}; }
	TSharedPtr<FJsonObject> Root;
	if (!RecordJson(Bytes, Root, OutError)) { return false; }
	const TCHAR* Fields[] = {
		TEXT("accepted_contract_max"), TEXT("accepted_contract_min"),
		TEXT("accepted_contract_revision"), TEXT("built_against_base_content_id"),
		TEXT("catalog"), TEXT("commit_generation"), TEXT("containers"), TEXT("corpus_id"),
		TEXT("envelope"), TEXT("install_record_checksum"), TEXT("local_content_id"),
		TEXT("local_pack_id"), TEXT("loose"), TEXT("producer_id"), TEXT("producer_version"),
		TEXT("record_version"), TEXT("required_capabilities"), TEXT("schema"), TEXT("state"),
	};
	FString Schema;
	uint64 RecordVersion = 0, State = 0, Revision = 0, Minimum = 0, Maximum = 0, Generation = 0;
	TArray<uint8> BuiltAgainst, LocalContentId, CorpusId;
	if (!ExactMembers(Root, Fields, UE_ARRAY_COUNT(Fields)) ||
		!StringField(Root, TEXT("schema"), Schema) ||
		!Schema.Equals(TEXT("mattekar.rendition-install.v1"), ESearchCase::CaseSensitive) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("record_version"), MAX_uint32, RecordVersion) || RecordVersion != 1 ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("state"), 1, State) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("accepted_contract_revision"), MAX_uint32, Revision) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("accepted_contract_min"), MAX_uint32, Minimum) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("accepted_contract_max"), MAX_uint32, Maximum) ||
		Minimum > Revision || Revision > Maximum ||
		!HexField(Root, TEXT("built_against_base_content_id"), BuiltAgainst) ||
		!SlugField(Root, TEXT("local_pack_id")) ||
		!HexField(Root, TEXT("local_content_id"), LocalContentId) ||
		!SlugField(Root, TEXT("producer_id")) || !SlugField(Root, TEXT("producer_version")) ||
		!HexField(Root, TEXT("corpus_id"), CorpusId) ||
		!JsonUint64(Root, TEXT("commit_generation"), Generation))
	{
		OutError = TEXT("install record has invalid header fields");
		return false;
	}
	FString PackId, ProducerId, ProducerVersion;
	StringField(Root, TEXT("local_pack_id"), PackId);
	StringField(Root, TEXT("producer_id"), ProducerId);
	StringField(Root, TEXT("producer_version"), ProducerVersion);

	const TArray<TSharedPtr<FJsonValue>>* Capabilities = nullptr;
	if (!Root->TryGetArrayField(TEXT("required_capabilities"), Capabilities) ||
		Capabilities->Num() > static_cast<int32>(MaxRequiredCapabilities))
	{
		OutError = TEXT("install required_capabilities is invalid or excessive");
		return false;
	}
	TArray<TArray<uint8>> CapabilityRows;
	TArray<TArray<uint8>> CapabilityKeys;
	TArray<TArray<uint8>> CapabilityIds;
	TSet<FString> CapabilityIdentities;
	for (const TSharedPtr<FJsonValue>& Element : *Capabilities)
	{
		const TCHAR* CapFields[] = {TEXT("capability_id"), TEXT("capability_key")};
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TSharedPtr<FJsonObject>* KeyObject = nullptr;
		TArray<uint8> KeyBytes, Id;
		if (!Element.IsValid() || !Element->TryGetObject(Object) ||
			!ExactMembers(*Object, CapFields, UE_ARRAY_COUNT(CapFields)) ||
			!(*Object)->TryGetObjectField(TEXT("capability_key"), KeyObject) ||
			!BuildKeyFromJson(*KeyObject, KeyBytes, OutError) ||
			!HexField(*Object, TEXT("capability_id"), Id))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("required capability is invalid"); }
			return false;
		}
		TArray<uint8> Row;
		Row.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(KeyBytes.Num())));
		Row.Append(KeyBytes);
		Row.Append(Id);
		CapabilityRows.Add(MoveTemp(Row));
		FString Identity = HexString(KeyBytes) + TEXT("|") + HexString(Id);
		bool bAlready = false;
		CapabilityIdentities.Add(Identity, &bAlready);
		if (bAlready) { OutError = TEXT("duplicate required capability"); return false; }
		CapabilityKeys.Add(MoveTemp(KeyBytes));
		CapabilityIds.Add(MoveTemp(Id));
	}
	// Sort key is the (key bytes, id) tuple, not a byte concatenation: compare the
	// full key first, then the id, so a key that is a byte-prefix of another orders
	// exactly as the Python reference's tuple sort.
	for (int32 Index = 1; Index < CapabilityKeys.Num(); ++Index)
	{
		const int32 KeyCompare = MattekarRenditionCatalogPrivate::CompareBytes(CapabilityKeys[Index - 1], CapabilityKeys[Index]);
		if (KeyCompare > 0 ||
			(KeyCompare == 0 && MattekarRenditionCatalogPrivate::CompareBytes(CapabilityIds[Index - 1], CapabilityIds[Index]) > 0))
		{
			OutError = TEXT("required capabilities are not in canonical order");
			return false;
		}
	}

	FSlot Envelope, Catalog;
	if (!ParseSlot(Root->TryGetField(TEXT("envelope")), Envelope, OutError) ||
		!ParseSlot(Root->TryGetField(TEXT("catalog")), Catalog, OutError))
	{
		return false;
	}
	if (!Envelope.Name.Equals(TEXT("rendition_pack.json"), ESearchCase::CaseSensitive) ||
		!Catalog.Name.Equals(TEXT("rendition_catalog.bin"), ESearchCase::CaseSensitive))
	{
		OutError = TEXT("install envelope/catalog slot name is fixed");
		return false;
	}
	TArray<FSlot> Containers, Loose;
	if (!ParseTrioAndLoose(Root, /*bBase=*/false, Envelope.Name, Catalog.Name, Containers, Loose, OutError)) { return false; }

	TArray<TArray<uint8>> Preimage;
	Preimage.Add(MattekarRenditionCatalogPrivate::AsciiBytes(TEXT("mattekar.rendition-install.v1")));
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(RecordVersion)));
	Preimage.Add(TArray<uint8>({static_cast<uint8>(State)}));
	TArray<uint8> Contract;
	Contract.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Revision)));
	Contract.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Minimum)));
	Contract.Append(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Maximum)));
	Preimage.Add(MoveTemp(Contract));
	Preimage.Add(BuiltAgainst);
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(CapabilityRows.Num())));
	for (const TArray<uint8>& Row : CapabilityRows) { Preimage.Add(Row); }
	{
		TArray<uint8> PackBytes;
		AsciiBytesChecked(PackId, PackBytes);
		Preimage.Add(MoveTemp(PackBytes));
	}
	Preimage.Add(LocalContentId);
	Preimage.Add(Envelope.Canonical());
	Preimage.Add(Catalog.Canonical());
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Containers.Num())));
	for (const FSlot& Slot : Containers) { Preimage.Add(Slot.Canonical()); }
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Loose.Num())));
	for (const FSlot& Slot : Loose) { Preimage.Add(Slot.Canonical()); }
	{
		TArray<uint8> ProducerBytes, VersionBytes;
		AsciiBytesChecked(ProducerId, ProducerBytes);
		AsciiBytesChecked(ProducerVersion, VersionBytes);
		Preimage.Add(MoveTemp(ProducerBytes));
		Preimage.Add(MoveTemp(VersionBytes));
	}
	Preimage.Add(CorpusId);
	Preimage.Add(MattekarRenditionCatalogPrivate::U64Bytes(Generation));

	TArray<uint8> Declared;
	if (!HexField(Root, TEXT("install_record_checksum"), Declared))
	{
		OutError = TEXT("install record checksum is not lowercase SHA-256");
		return false;
	}
	uint8 Computed[SHA256_DIGEST_LENGTH];
	if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarInstallRecordV1", Preimage, Computed) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(Declared.GetData(), Computed))
	{
		OutError = TEXT("install record checksum mismatch");
		return false;
	}
	if (OutSummary != nullptr)
	{
		OutSummary->AcceptedContractRevision = static_cast<uint32>(Revision);
		OutSummary->CommitGeneration = Generation;
		OutSummary->bComplete = State == 1;
		OutSummary->PackId = PackId;
		OutSummary->ContentId = HexString(LocalContentId);
		OutSummary->Envelope = {Envelope.Name, Envelope.Bytes, HexString(Envelope.Sha)};
		OutSummary->Catalog = {Catalog.Name, Catalog.Bytes, HexString(Catalog.Sha)};
	}
	return true;
}

bool FMattekarRenditionRecords::ParseActiveRecord(
	TArrayView<const uint8> Bytes,
	FString& OutError,
	FMattekarActiveRecordSummary* OutSummary)
{
	using namespace MattekarRenditionRecordsPrivate;
	OutError.Reset();
	if (OutSummary != nullptr) { *OutSummary = {}; }
	TSharedPtr<FJsonObject> Root;
	if (!RecordJson(Bytes, Root, OutError)) { return false; }
	const TCHAR* Fields[] = {
		TEXT("active_checksum"), TEXT("commit_generation"), TEXT("content_id"),
		TEXT("install_record_path"), TEXT("install_record_sha256"), TEXT("pack_id"),
		TEXT("previous_content_id"), TEXT("previous_generation"), TEXT("record_version"),
		TEXT("schema"), TEXT("set_relative_path"),
	};
	FString Schema, ContentIdText, SetPath, InstallPath;
	uint64 RecordVersion = 0, Generation = 0;
	TArray<uint8> ContentId, InstallSha;
	if (!ExactMembers(Root, Fields, UE_ARRAY_COUNT(Fields)) ||
		!StringField(Root, TEXT("schema"), Schema) ||
		!Schema.Equals(TEXT("mattekar.rendition-active.v1"), ESearchCase::CaseSensitive) ||
		!MattekarRenditionCatalogPrivate::JsonUint(Root, TEXT("record_version"), MAX_uint32, RecordVersion) || RecordVersion != 1 ||
		!JsonUint64(Root, TEXT("commit_generation"), Generation) ||
		!StringField(Root, TEXT("set_relative_path"), SetPath) ||
		!StringField(Root, TEXT("install_record_path"), InstallPath) ||
		!SlugField(Root, TEXT("pack_id")) ||
		!StringField(Root, TEXT("content_id"), ContentIdText) ||
		!HexField(Root, TEXT("content_id"), ContentId) ||
		!HexField(Root, TEXT("install_record_sha256"), InstallSha))
	{
		OutError = TEXT("active record has invalid header fields");
		return false;
	}
	if (!SetPath.Equals(FString::Printf(TEXT("Sets/%s"), *ContentIdText), ESearchCase::CaseSensitive) ||
		!InstallPath.Equals(FString::Printf(TEXT("Sets/%s/install.json"), *ContentIdText), ESearchCase::CaseSensitive) ||
		!IsPortableName(SetPath) || !IsPortableName(InstallPath))
	{
		OutError = TEXT("active record set/install path is not canonical");
		return false;
	}

	const bool bHasPreviousId = !Root->HasTypedField<EJson::Null>(TEXT("previous_content_id"));
	const bool bHasPreviousGen = !Root->HasTypedField<EJson::Null>(TEXT("previous_generation"));
	if (bHasPreviousId != bHasPreviousGen)
	{
		OutError = TEXT("previous content id and generation must both be present or both absent");
		return false;
	}
	TArray<uint8> PreviousId;
	uint64 PreviousGeneration = 0;
	if (bHasPreviousId)
	{
		FString PreviousText;
		if (!HexField(Root, TEXT("previous_content_id"), PreviousId) ||
			!JsonUint64(Root, TEXT("previous_generation"), PreviousGeneration))
		{
			OutError = TEXT("active previous link is invalid");
			return false;
		}
		StringField(Root, TEXT("previous_content_id"), PreviousText);
		if (PreviousGeneration >= Generation)
		{
			OutError = TEXT("previous generation must be below the commit generation");
			return false;
		}
		if (PreviousText.Equals(ContentIdText, ESearchCase::CaseSensitive))
		{
			OutError = TEXT("previous content id must differ from the current content id");
			return false;
		}
	}

	TArray<TArray<uint8>> Preimage;
	Preimage.Add(MattekarRenditionCatalogPrivate::AsciiBytes(TEXT("mattekar.rendition-active.v1")));
	Preimage.Add(MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(RecordVersion)));
	Preimage.Add(MattekarRenditionCatalogPrivate::U64Bytes(Generation));
	{
		TArray<uint8> Bytes32;
		AsciiBytesChecked(SetPath, Bytes32);
		TArray<uint8> Field = MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(Bytes32.Num()));
		Field.Append(Bytes32);
		Preimage.Add(MoveTemp(Field));
	}
	{
		TArray<uint8> PackBytes;
		AsciiBytesChecked(Root->GetStringField(TEXT("pack_id")), PackBytes);
		Preimage.Add(MoveTemp(PackBytes));
	}
	Preimage.Add(ContentId);
	{
		TArray<uint8> PathBytes;
		AsciiBytesChecked(InstallPath, PathBytes);
		TArray<uint8> Field = MattekarRenditionCatalogPrivate::U32Bytes(static_cast<uint32>(PathBytes.Num()));
		Field.Append(PathBytes);
		Preimage.Add(MoveTemp(Field));
	}
	Preimage.Add(InstallSha);
	{
		TArray<uint8> Link;
		Link.Add(bHasPreviousId ? 1 : 0);
		if (bHasPreviousId) { Link.Append(PreviousId); }
		else { Link.AddZeroed(32); }
		Link.Append(MattekarRenditionCatalogPrivate::U64Bytes(bHasPreviousId ? PreviousGeneration : 0));
		Preimage.Add(MoveTemp(Link));
	}

	TArray<uint8> Declared;
	if (!HexField(Root, TEXT("active_checksum"), Declared))
	{
		OutError = TEXT("active checksum is not lowercase SHA-256");
		return false;
	}
	uint8 Computed[SHA256_DIGEST_LENGTH];
	if (!MattekarRenditionCatalogPrivate::CanonicalHash("MattekarActivePackV1", Preimage, Computed) ||
		!MattekarRenditionCatalogPrivate::EqualDigest(Declared.GetData(), Computed))
	{
		OutError = TEXT("active record checksum mismatch");
		return false;
	}
	if (OutSummary != nullptr)
	{
		OutSummary->CommitGeneration = Generation;
		OutSummary->SetRelativePath = SetPath;
		OutSummary->InstallRecordPath = InstallPath;
		OutSummary->InstallRecordSha256 = HexString(InstallSha);
		OutSummary->PackId = Root->GetStringField(TEXT("pack_id"));
		OutSummary->ContentId = ContentIdText;
	}
	return true;
}
