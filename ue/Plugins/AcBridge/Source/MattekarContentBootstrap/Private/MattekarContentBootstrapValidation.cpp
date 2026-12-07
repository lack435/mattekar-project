// Pre-mount identity validation for the content bootstrap: the installed Base manifest and
// envelope, a Local active/backup pointer with its install record and bootstrap receipt, and
// the pointer ancestry chain. Pure code motion split from MattekarContentBootstrap.cpp -- the
// function bodies are moved verbatim; only their enclosing namespace
// (MattekarContentBootstrapPrivate) is made explicit. They read no module state; the
// stateful lease/mount/snapshot core stays in MattekarContentBootstrap.cpp.

#include "MattekarContentBootstrapValidation.h"
#include "MattekarContentBootstrap.h"
#include "MattekarContentBootstrapFiles.h"
#include "MattekarContentBootstrapLog.h"
#include "MattekarContentBootstrapRecords.h"
#include "MattekarContentBootstrapTypes.h"
#include "MattekarRenditionParserClone.h"

#include "Containers/Set.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/Paths.h"

namespace MattekarContentBootstrapPrivate
{
	// Editor-built binaries (the editor and its -game mirror) load /Game loose; see ValidateBaseIdentity.
	constexpr bool bLooseContentAuthoritative = WITH_EDITOR != 0;

	// Base remains independently versioned at revision 8; its cooked-container contract is unchanged.
	constexpr uint32 BaseContentContractRevision = 8;

	static bool ValidateBootstrapReceipt(const FString& SetRoot, const MattekarContentBootstrapPrivate::FActive& Active,
		TArrayView<const uint8> ActiveBytes, TArrayView<const uint8> InstallBytes,
		FString& OutError)
	{
		TArray<uint8> Receipt;
		const FString ReceiptPath = FPaths::Combine(SetRoot, TEXT("bootstrap.v1.bin"));
		if (!ReadContainedFile(SetRoot, ReceiptPath, 144, Receipt, OutError) ||
			Receipt.Num() != 144 || FMemory::Memcmp(Receipt.GetData(), "MTRB", 4) != 0)
		{
			OutError = TEXT("Local set bootstrap receipt is missing or malformed");
			return false;
		}
		uint32 Version = 0;
		uint64 Generation = 0;
		FMemory::Memcpy(&Version, Receipt.GetData() + 4, sizeof(Version));
		FMemory::Memcpy(&Generation, Receipt.GetData() + 8, sizeof(Generation));
		TArray<uint8> ChecksumPreimage;
		static constexpr ANSICHAR Domain[] = "MattekarLocalBootstrapV1";
		ChecksumPreimage.Append(
			reinterpret_cast<const uint8*>(Domain), sizeof(Domain));
		ChecksumPreimage.Append(Receipt.GetData(), 112);
		uint8 ReceiptDigest[32];
		uint8 ActiveDigest[32];
		uint8 InstallDigest[32];
		if (Version != 1 || Generation != Active.Generation ||
			MattekarContentBootstrapPrivate::Hex32(Receipt.GetData() + 16) != Active.ContentId ||
			!MattekarContentBootstrapPrivate::Sha256Bytes(ChecksumPreimage, ReceiptDigest) ||
			FMemory::Memcmp(ReceiptDigest, Receipt.GetData() + 112, 32) != 0 ||
			!MattekarContentBootstrapPrivate::Sha256Bytes(ActiveBytes, ActiveDigest) ||
			FMemory::Memcmp(ActiveDigest, Receipt.GetData() + 80, 32) != 0 ||
			!MattekarContentBootstrapPrivate::Sha256Bytes(InstallBytes, InstallDigest) ||
			FMemory::Memcmp(InstallDigest, Receipt.GetData() + 48, 32) != 0)
		{
			OutError = TEXT("Local set bootstrap receipt identity is invalid");
			return false;
		}
		return true;
	}

	static bool ValidateEnvelopeBinding(const TArray<uint8>& EnvelopeBytes,
		const TArray<uint8>& CatalogBytes, uint8 ExpectedRole, const FString& ExpectedPackId,
		const FString& ExpectedContentId, uint32 ExpectedMinimum, uint32 ExpectedMaximum,
		const FString& ExpectedProducerId, const FString& ExpectedProducerVersion,
		const TArray<MattekarContentBootstrapPrivate::FArtifactRow>& Containers, const TArray<MattekarContentBootstrapPrivate::FArtifactRow>& Loose, FString& OutError)
	{
		// No full record/cross-reference parse of the catalog here (issue #1977; CatalogSummary below
		// still checks its header and section directory): its bytes are digest-bound to the envelope
		// and activation parsed them; rendition discovery runs the one strict parse at startup.
		TSharedPtr<FJsonObject> Object;
		constexpr const TCHAR* Fields[] = {
			TEXT("artifact_table_sha256"), TEXT("catalog_bytes"), TEXT("catalog_schema"),
			TEXT("catalog_sha256"), TEXT("content_contract_max"), TEXT("content_contract_min"),
			TEXT("counts"), TEXT("envelope_core_hash"), TEXT("pack_content_id"), TEXT("pack_id"),
			TEXT("producer_id"), TEXT("producer_version"), TEXT("provenance"), TEXT("role"),
			TEXT("schema")};
		constexpr const TCHAR* CountNames[] = {
			TEXT("strings"), TEXT("keys"), TEXT("records"), TEXT("path_refs"), TEXT("bundles"),
			TEXT("members"), TEXT("dependencies"), TEXT("compatibility"), TEXT("coverage"),
			TEXT("composite_preimages"), TEXT("representations")};
		constexpr const TCHAR* ProvenanceNames[] = {
			TEXT("clean_room"), TEXT("derived_dat"), TEXT("direct_dat"), TEXT("project_authored")};
		FString Schema, PackId, ProducerId, ProducerVersion, ContentId;
		FString CatalogHash, ArtifactHash, CoreHash;
		uint8 Role = 0xff;
		uint32 CatalogSchema = 0, Minimum = 0, Maximum = 0;
		uint64 CatalogBytesField = 0;
		const TSharedPtr<FJsonObject>* Counts = nullptr;
		const TSharedPtr<FJsonObject>* Provenance = nullptr;
		if (!MattekarContentBootstrapPrivate::ParseJson(EnvelopeBytes, Object, OutError) || !MattekarContentBootstrapPrivate::ExactMembers(Object, Fields) ||
			!Object->TryGetStringField(TEXT("schema"), Schema) ||
			(Schema != TEXT("mattekar.rendition-pack.v1") &&
			 Schema != TEXT("mattekar.rendition-pack.v2")) ||
			!Object->TryGetStringField(TEXT("pack_id"), PackId) || PackId != ExpectedPackId || !MattekarContentBootstrapPrivate::IsSlug(PackId) ||
			!Object->TryGetStringField(TEXT("producer_id"), ProducerId) || !MattekarContentBootstrapPrivate::IsSlug(ProducerId) ||
			(!ExpectedProducerId.IsEmpty() && ProducerId != ExpectedProducerId) ||
			!Object->TryGetStringField(TEXT("producer_version"), ProducerVersion) || !MattekarContentBootstrapPrivate::IsSlug(ProducerVersion) ||
			(!ExpectedProducerVersion.IsEmpty() && ProducerVersion != ExpectedProducerVersion) ||
			!Object->TryGetNumberField(TEXT("role"), Role) || Role != ExpectedRole ||
			!Object->TryGetNumberField(TEXT("catalog_schema"), CatalogSchema) ||
			CatalogSchema != (Schema == TEXT("mattekar.rendition-pack.v2") ? 2u : 1u) ||
			!Object->TryGetNumberField(TEXT("content_contract_min"), Minimum) || Minimum != ExpectedMinimum ||
			!Object->TryGetNumberField(TEXT("content_contract_max"), Maximum) || Maximum != ExpectedMaximum ||
			!MattekarContentBootstrapPrivate::ExactUint64(Object, TEXT("catalog_bytes"), CatalogBytesField) || CatalogBytesField != CatalogBytes.Num() ||
			!Object->TryGetStringField(TEXT("catalog_sha256"), CatalogHash) ||
			!Object->TryGetStringField(TEXT("artifact_table_sha256"), ArtifactHash) ||
			!Object->TryGetStringField(TEXT("envelope_core_hash"), CoreHash) ||
			!Object->TryGetStringField(TEXT("pack_content_id"), ContentId) || ContentId != ExpectedContentId ||
			!MattekarContentBootstrapPrivate::IsLowerHex64(CatalogHash) || !MattekarContentBootstrapPrivate::IsLowerHex64(ArtifactHash) || !MattekarContentBootstrapPrivate::IsLowerHex64(CoreHash) ||
			!Object->TryGetObjectField(TEXT("counts"), Counts) ||
			!MattekarContentBootstrapPrivate::ExactBootstrapMembers(*Counts, CountNames, CatalogSchema == 2 ? 11 : 10) ||
			!Object->TryGetObjectField(TEXT("provenance"), Provenance) || !MattekarContentBootstrapPrivate::ExactMembers(*Provenance, ProvenanceNames))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("rendition envelope identity/schema is invalid"); }
			return false;
		}
		FString ActualCatalogHash;
		uint8 CatalogDigest[32];
		if (!MattekarContentBootstrapPrivate::Sha256Bytes(CatalogBytes, CatalogDigest)) { return false; }
		ActualCatalogHash = MattekarContentBootstrapPrivate::Hex32(CatalogDigest);
		FString ActualArtifactHash;
		if (ActualCatalogHash != CatalogHash ||
			!MattekarContentBootstrapPrivate::ArtifactTableHash(ExpectedRole, Containers, Loose, ActualArtifactHash) ||
			ActualArtifactHash != ArtifactHash)
		{
			OutError = TEXT("rendition envelope catalog/artifact binding is invalid"); return false;
		}
		uint32 ActualCounts[11] = {};
		uint32 ActualProvenance[4] = {};
		if (!MattekarContentBootstrapPrivate::CatalogSummary(CatalogBytes, ActualCounts, ActualProvenance, OutError)) { return false; }
		TArray<TArray<uint8>> CoreFields;
		auto AddAscii = [&CoreFields](const FString& Value)
		{
			TArray<uint8> Encoded; if (!MattekarContentBootstrapPrivate::AsciiBytes(Value, Encoded)) { return false; }
			CoreFields.Add(MoveTemp(Encoded)); return true;
		};
		if (!AddAscii(Schema) || !AddAscii(PackId)) { return false; }
		CoreFields.Add(TArray<uint8>({Role}));
		if (!AddAscii(ProducerId) || !AddAscii(ProducerVersion)) { return false; }
		TArray<uint8> Contract = MattekarContentBootstrapPrivate::Le32(CatalogSchema);
		Contract.Append(MattekarContentBootstrapPrivate::Le32(Minimum)); Contract.Append(MattekarContentBootstrapPrivate::Le32(Maximum));
		Contract.Append(MattekarContentBootstrapPrivate::Le64(CatalogBytesField)); CoreFields.Add(MoveTemp(Contract));
		TArray<uint8> DecodedCatalog, DecodedArtifact;
		if (!MattekarContentBootstrapPrivate::DecodeHex32(CatalogHash, DecodedCatalog) || !MattekarContentBootstrapPrivate::DecodeHex32(ArtifactHash, DecodedArtifact)) { return false; }
		CoreFields.Add(DecodedCatalog); CoreFields.Add(DecodedArtifact);
		const int32 SectionCount = CatalogSchema == 2 ? 11 : 10;
		for (int32 Index = 0; Index < SectionCount; ++Index)
		{
			uint32 Declared = 0;
			if (!(*Counts)->TryGetNumberField(CountNames[Index], Declared) || Declared != ActualCounts[Index])
			{
				OutError = TEXT("rendition envelope section counts disagree with the catalog"); return false;
			}
			CoreFields.Add(MattekarContentBootstrapPrivate::Le32(Declared));
		}
		const uint32 ProvenanceOrder[] = {3, 1, 0, 2};
		for (int32 Index = 0; Index < 4; ++Index)
		{
			uint32 Declared = 0;
			if (!(*Provenance)->TryGetNumberField(ProvenanceNames[Index], Declared) ||
				Declared != ActualProvenance[ProvenanceOrder[Index]])
			{
				OutError = TEXT("rendition envelope provenance disagrees with the catalog"); return false;
			}
			CoreFields.Add(MattekarContentBootstrapPrivate::Le32(Declared));
		}
		FString ActualCore;
		const TCHAR* EnvelopeDomain = CatalogSchema == 2
			? TEXT("MattekarEnvelopeCoreV2") : TEXT("MattekarEnvelopeCoreV1");
		if (!MattekarContentBootstrapPrivate::CanonicalHash(EnvelopeDomain, CoreFields, ActualCore) || ActualCore != CoreHash)
		{
			OutError = TEXT("rendition envelope core hash is invalid"); return false;
		}
		TArray<uint8> DecodedCore;
		if (!MattekarContentBootstrapPrivate::DecodeHex32(CoreHash, DecodedCore)) { return false; }
		FString ActualContent;
		const TCHAR* ContentDomain = CatalogSchema == 2
			? TEXT("MattekarPackContentV2") : TEXT("MattekarPackContentV1");
		if (!MattekarContentBootstrapPrivate::CanonicalHash(ContentDomain,
			TArray<TArray<uint8>>({DecodedCore, DecodedCatalog, DecodedArtifact}), ActualContent) ||
			ActualContent != ContentId)
		{
			OutError = TEXT("rendition envelope pack content identity is invalid"); return false;
		}
		return true;
	}

	bool ValidateBaseIdentity(FString& OutContentId, FString& OutError)
	{
		const FString ContentRoot = FMattekarContentBootstrap::GetInstalledContentRoot();
		const FString BaseRoot = FPaths::Combine(
			ContentRoot, TEXT("Mattekar/Rendition/Base"));
		const FString PaksRoot = FPaths::Combine(ContentRoot, TEXT("Paks"));
		const FString ManifestPath = FPaths::Combine(BaseRoot, TEXT("rendition_manifest.json"));
		TArray<uint8> Bytes;
		TSharedPtr<FJsonObject> Object;
		FString Schema;
		FString BasePackId;
		FString DeclaredManifestChecksum;
		uint32 Revision = 0;
		uint32 Minimum = 0;
		uint32 Maximum = 0;
		const TSharedPtr<FJsonObject>* EnvelopeObject = nullptr;
		const TSharedPtr<FJsonObject>* CatalogObject = nullptr;
		MattekarContentBootstrapPrivate::FArtifactRow Envelope;
		MattekarContentBootstrapPrivate::FArtifactRow Catalog;
		TArray<MattekarContentBootstrapPrivate::FArtifactRow> Containers;
		TArray<MattekarContentBootstrapPrivate::FArtifactRow> Loose;
		constexpr const TCHAR* BaseManifestFields[] = {
			TEXT("schema"), TEXT("content_contract_revision"), TEXT("content_contract_min"),
			TEXT("content_contract_max"), TEXT("base_pack_id"), TEXT("base_content_id"),
			TEXT("envelope"), TEXT("catalog"), TEXT("containers"), TEXT("loose"),
			TEXT("manifest_checksum")};
		FMattekarBaseManifestSummary StrictManifest;
		if (!ReadContainedFile(ContentRoot, ManifestPath, MattekarContentBootstrapPrivate::MaxRecordBytes, Bytes, OutError) ||
			!FMattekarBootstrapRenditionRecords::ParseBaseManifest(Bytes, OutError, &StrictManifest) ||
			!MattekarContentBootstrapPrivate::ParseJson(Bytes, Object, OutError) ||
			!MattekarContentBootstrapPrivate::ExactMembers(Object, BaseManifestFields) ||
			!Object->TryGetStringField(TEXT("schema"), Schema) ||
			Schema != TEXT("mattekar.rendition-manifest.v1") ||
			!Object->TryGetNumberField(TEXT("content_contract_revision"), Revision) ||
			!Object->TryGetNumberField(TEXT("content_contract_min"), Minimum) ||
			!Object->TryGetNumberField(TEXT("content_contract_max"), Maximum) ||
			Revision != BaseContentContractRevision ||
			Minimum > BaseContentContractRevision || Maximum < BaseContentContractRevision ||
			!Object->TryGetStringField(TEXT("base_pack_id"), BasePackId) ||
			!Object->TryGetStringField(TEXT("base_content_id"), OutContentId) ||
			!Object->TryGetStringField(TEXT("manifest_checksum"), DeclaredManifestChecksum) ||
			!MattekarContentBootstrapPrivate::IsLowerHex64(DeclaredManifestChecksum) || !MattekarContentBootstrapPrivate::IsSlug(BasePackId) ||
			!MattekarContentBootstrapPrivate::IsLowerHex64(OutContentId) ||
			!Object->TryGetObjectField(TEXT("envelope"), EnvelopeObject) ||
			!Object->TryGetObjectField(TEXT("catalog"), CatalogObject) ||
			!MattekarContentBootstrapPrivate::ParseArtifact(*EnvelopeObject, Envelope) || !MattekarContentBootstrapPrivate::ParseArtifact(*CatalogObject, Catalog) ||
			!MattekarContentBootstrapPrivate::ParseArtifactArray(Object, TEXT("containers"), Containers) ||
			!MattekarContentBootstrapPrivate::ParseArtifactArray(Object, TEXT("loose"), Loose) ||
			Envelope.Name != TEXT("rendition_pack.json") ||
			Catalog.Name != TEXT("rendition_catalog.bin") || Containers.Num() != 3 ||
			Loose.Num() > 256)
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("installed Base rendition identity/contract is invalid");
			}
			return false;
		}
		// An editor-built binary (editor or -game mirror) renders /Game loose and never mounts the cooked
		// Base pak, so a stale/absent container only warns below; the packaged Game target has no /Game, so
		// the canonical names stay a hard requirement there. The test is WITH_EDITOR, not GIsEditor: the
		// -game mirror runs GIsEditor false yet reads the same loose ue/Content (ADR 0042 stage 4).
		if (!bLooseContentAuthoritative &&
			(Containers[0].Name != TEXT("Mattekar-Windows.pak") ||
			 Containers[1].Name != TEXT("Mattekar-Windows.utoc") ||
			 Containers[2].Name != TEXT("Mattekar-Windows.ucas")))
		{
			OutError = TEXT("installed Base rendition identity/contract is invalid");
			return false;
		}
		TArray<TArray<uint8>> ManifestFields;
		TArray<uint8> Encoded;
		if (!MattekarContentBootstrapPrivate::AsciiBytes(Schema, Encoded)) { return false; }
		ManifestFields.Add(MoveTemp(Encoded));
		TArray<uint8> Contract = MattekarContentBootstrapPrivate::Le32(Revision);
		Contract.Append(MattekarContentBootstrapPrivate::Le32(Minimum)); Contract.Append(MattekarContentBootstrapPrivate::Le32(Maximum));
		ManifestFields.Add(MoveTemp(Contract));
		if (!MattekarContentBootstrapPrivate::AsciiBytes(BasePackId, Encoded)) { return false; }
		ManifestFields.Add(MoveTemp(Encoded));
		if (!MattekarContentBootstrapPrivate::ArtifactCanonical(Envelope, Encoded)) { return false; }
		ManifestFields.Add(MoveTemp(Encoded));
		if (!MattekarContentBootstrapPrivate::ArtifactCanonical(Catalog, Encoded)) { return false; }
		ManifestFields.Add(MoveTemp(Encoded));
		ManifestFields.Add(MattekarContentBootstrapPrivate::Le32(Containers.Num()));
		for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : Containers)
		{
			if (!MattekarContentBootstrapPrivate::ArtifactCanonical(Row, Encoded)) { return false; }
			ManifestFields.Add(MoveTemp(Encoded));
		}
		ManifestFields.Add(MattekarContentBootstrapPrivate::Le32(Loose.Num()));
		for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : Loose)
		{
			if (!MattekarContentBootstrapPrivate::ArtifactCanonical(Row, Encoded)) { return false; }
			ManifestFields.Add(MoveTemp(Encoded));
		}
		FString ActualManifestChecksum;
		if (!MattekarContentBootstrapPrivate::CanonicalHash(TEXT("MattekarBasePackManifestV1"), ManifestFields,
				ActualManifestChecksum) || ActualManifestChecksum != DeclaredManifestChecksum)
		{
			OutError = TEXT("installed Base manifest checksum mismatch"); return false;
		}
		bool bHasAuthority = false;
		bool bHasRepresentationPolicy = false;
		auto ValidateAt = [&OutError](const FString& TrustRoot, const FString& ArtifactRoot,
			const MattekarContentBootstrapPrivate::FArtifactRow& Row)
		{
			const FString Path = FPaths::Combine(ArtifactRoot, Row.Name);
			FString Digest;
			if (!Sha256ContainedFile(TrustRoot, Path, Row.Bytes, Digest, OutError) || Digest != Row.Sha256)
			{
				OutError = TEXT("installed Base artifact digest mismatch: ") + Row.Name;
				return false;
			}
			return true;
		};
		if (!ValidateAt(ContentRoot, BaseRoot, Envelope) ||
			!ValidateAt(ContentRoot, BaseRoot, Catalog))
		{
			return false;
		}
		// Base paks are trusted like Local payloads (#1978); the files boot parses stay hashed.
		for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : Containers)
		{
			if (!ValidateArtifactPresent(ContentRoot, PaksRoot, Row, OutError))
			{
				// Editor binary: never mounted, so warn loudly (identity-stamped) and carry on with the loose corpora.
				if (bLooseContentAuthoritative)
				{
					UE_LOG(LogMattekarContentBootstrap, Warning,
						TEXT("Cookless editor: cooked Base container '%s' is absent or stale (%s); using ")
						TEXT("authored /Game content and the activated loose corpora instead. Base content=%s. ")
						TEXT("A packaged player would reject this and require reinstall."),
						*Row.Name, *OutError, *OutContentId);
					OutError.Reset();
					continue;
				}
				return false;
			}
		}
		for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : Loose)
		{
			bHasAuthority |= Row.Name == TEXT("rendition_authority.json");
			bHasRepresentationPolicy |=
				Row.Name == TEXT("rendition_representation_policy.json");
			if (!ValidateAt(ContentRoot, BaseRoot, Row)) { return false; }
		}
		TArray<uint8> EnvelopeBytes;
		TArray<uint8> CatalogBytes;
		TSharedPtr<FJsonObject> EnvelopeJson;
		constexpr const TCHAR* EnvelopeFields[] = {
			TEXT("artifact_table_sha256"), TEXT("catalog_bytes"), TEXT("catalog_schema"),
			TEXT("catalog_sha256"), TEXT("content_contract_max"), TEXT("content_contract_min"),
			TEXT("counts"), TEXT("envelope_core_hash"), TEXT("pack_content_id"), TEXT("pack_id"),
			TEXT("producer_id"), TEXT("producer_version"), TEXT("provenance"), TEXT("role"),
			TEXT("schema")};
		FString EnvelopeSchema;
		FString EnvelopePackId;
		FString EnvelopeContentId;
		FString EnvelopeCatalogSha;
		uint8 Role = 0xff;
		uint32 EnvelopeMinimum = 0;
		uint32 EnvelopeMaximum = 0;
		if (!bHasAuthority || !bHasRepresentationPolicy ||
			!ReadContainedFile(ContentRoot,
				FPaths::Combine(BaseRoot, Envelope.Name), MattekarContentBootstrapPrivate::MaxRecordBytes, EnvelopeBytes, OutError) ||
			!ReadContainedFile(ContentRoot, FPaths::Combine(BaseRoot, Catalog.Name),
				512ull * 1024ull * 1024ull, CatalogBytes, OutError) ||
			!ValidateEnvelopeBinding(EnvelopeBytes, CatalogBytes, 0, BasePackId, OutContentId,
				Minimum, Maximum, FString(), FString(), Containers, Loose, OutError) ||
			!MattekarContentBootstrapPrivate::ParseJson(EnvelopeBytes, EnvelopeJson, OutError) || !MattekarContentBootstrapPrivate::ExactMembers(EnvelopeJson, EnvelopeFields) ||
			!EnvelopeJson->TryGetStringField(TEXT("schema"), EnvelopeSchema) ||
			EnvelopeSchema != TEXT("mattekar.rendition-pack.v2") ||
			!EnvelopeJson->TryGetNumberField(TEXT("role"), Role) || Role != 0 ||
			!EnvelopeJson->TryGetStringField(TEXT("pack_id"), EnvelopePackId) ||
			EnvelopePackId != BasePackId ||
			!EnvelopeJson->TryGetStringField(TEXT("pack_content_id"), EnvelopeContentId) ||
			EnvelopeContentId != OutContentId ||
			!EnvelopeJson->TryGetStringField(TEXT("catalog_sha256"), EnvelopeCatalogSha) ||
			EnvelopeCatalogSha != Catalog.Sha256 ||
			!EnvelopeJson->TryGetNumberField(TEXT("content_contract_min"), EnvelopeMinimum) ||
			!EnvelopeJson->TryGetNumberField(TEXT("content_contract_max"), EnvelopeMaximum) ||
			EnvelopeMinimum != Minimum || EnvelopeMaximum != Maximum)
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("installed Base manifest and envelope disagree");
			}
			return false;
		}
		const FString AuthorityPath = FPaths::Combine(BaseRoot, TEXT("rendition_authority.json"));
		TArray<uint8> AuthorityBytes;
		TSharedPtr<FJsonObject> AuthorityJson;
		constexpr const TCHAR* AuthorityFields[] = {
			TEXT("schema"), TEXT("content_contract_revision"), TEXT("scope_defaults"),
			TEXT("exact_overrides"), TEXT("policy_checksum")};
		FString AuthoritySchema, AuthorityChecksum;
		uint32 AuthorityRevision = 0;
		const TArray<TSharedPtr<FJsonValue>>* ScopeDefaults = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* ExactOverrides = nullptr;
		if (!ReadContainedFile(ContentRoot, AuthorityPath,
				MattekarContentBootstrapPrivate::MaxRecordBytes, AuthorityBytes, OutError) ||
			!FMattekarBootstrapRenditionRecords::ParseAuthorityPolicy(
				AuthorityBytes, UE_BUILD_SHIPPING != 0, OutError, nullptr) ||
			!MattekarContentBootstrapPrivate::ParseJson(AuthorityBytes, AuthorityJson, OutError) ||
			!MattekarContentBootstrapPrivate::ExactMembers(AuthorityJson, AuthorityFields) ||
			!AuthorityJson->TryGetStringField(TEXT("schema"), AuthoritySchema) ||
			AuthoritySchema != TEXT("mattekar.rendition-authority.v1") ||
			!AuthorityJson->TryGetNumberField(TEXT("content_contract_revision"), AuthorityRevision) ||
			AuthorityRevision != Revision ||
			!AuthorityJson->TryGetArrayField(TEXT("scope_defaults"), ScopeDefaults) ||
			!AuthorityJson->TryGetArrayField(TEXT("exact_overrides"), ExactOverrides) ||
			!ScopeDefaults || ScopeDefaults->Num() > 4096 ||
			!ExactOverrides || ExactOverrides->Num() > 65536 ||
			!AuthorityJson->TryGetStringField(TEXT("policy_checksum"), AuthorityChecksum) ||
			!MattekarContentBootstrapPrivate::IsLowerHex64(AuthorityChecksum))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("installed Base authority policy is invalid"); }
			return false;
		}
		const FString RepresentationPolicyPath = FPaths::Combine(
			BaseRoot, TEXT("rendition_representation_policy.json"));
		TArray<uint8> RepresentationPolicyBytes;
		FMattekarBootstrapRepresentationPolicyV1 RepresentationPolicy;
		if (!ReadContainedFile(ContentRoot, RepresentationPolicyPath,
				MattekarContentBootstrapPrivate::MaxRecordBytes, RepresentationPolicyBytes, OutError) ||
			!FMattekarBootstrapRenditionRecords::ParseRepresentationPolicy(
				RepresentationPolicyBytes, OutError, &RepresentationPolicy) ||
			RepresentationPolicy.DeclaredContentContractRevision != Revision)
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("installed Base representation policy is invalid");
			}
			return false;
		}
		return true;
	}

	static bool ValidateArtifact(const FString& LocalRoot, const FString& SetRoot,
		const MattekarContentBootstrapPrivate::FArtifactRow& Row, FString& OutError)
	{
		const FString Path = FPaths::Combine(SetRoot, Row.Name);
		FString Digest;
		if (!Sha256ContainedFile(LocalRoot, Path, Row.Bytes, Digest, OutError) ||
			!Digest.Equals(Row.Sha256, ESearchCase::CaseSensitive))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("artifact digest mismatch: ") + Row.Name; }
			return false;
		}
		return true;
	}

	bool ValidatePointer(const FString& LocalRoot, const FString& PointerPath,
		MattekarContentBootstrapPrivate::FActive& OutActive, MattekarContentBootstrapPrivate::FInstall& OutInstall, FString& OutSetRoot, FString& OutError,
		bool bValidatePayloads)
	{
		TArray<uint8> ActiveBytes;
		TArray<uint8> InstallBytes;
		if (!ReadContainedFile(LocalRoot, PointerPath, MattekarContentBootstrapPrivate::MaxRecordBytes, ActiveBytes, OutError) ||
			!MattekarContentBootstrapPrivate::ParseActive(ActiveBytes, OutActive, OutError))
		{
			return false;
		}
		const FString InstallPath = FPaths::Combine(LocalRoot, OutActive.InstallRecordPath);
		if (!ReadContainedFile(LocalRoot, InstallPath, MattekarContentBootstrapPrivate::MaxRecordBytes, InstallBytes, OutError))
		{
			return false;
		}
		uint8 InstallDigestBytes[32];
		if (!MattekarContentBootstrapPrivate::Sha256Bytes(InstallBytes, InstallDigestBytes) ||
			MattekarContentBootstrapPrivate::Hex32(InstallDigestBytes) != OutActive.InstallRecordSha256)
		{
			OutError = TEXT("active install-record digest mismatch");
			return false;
		}
		if (!MattekarContentBootstrapPrivate::ParseInstall(InstallBytes, OutInstall, OutError, bValidatePayloads))
		{
			return false;
		}
		if (OutInstall.PackId != OutActive.PackId || OutInstall.ContentId != OutActive.ContentId ||
			OutInstall.Generation != OutActive.Generation)
		{
			OutError = TEXT("active and Complete install identities disagree");
			return false;
		}
		OutSetRoot = FPaths::Combine(LocalRoot, OutActive.SetRelativePath);
		if (!ValidateNoReparseTree(LocalRoot, OutSetRoot, OutError) ||
			!ValidateBootstrapReceipt(OutSetRoot, OutActive, ActiveBytes, InstallBytes, OutError))
		{
			return false;
		}
		if (!bValidatePayloads)
		{
			return true;
		}
		// Launch trusts payload bytes (issue #1973, ADR 0028 section 9): activation hashed the sealed
		// set, so only the envelope and catalog, which bind the artifact table, are hashed here;
		// every container and loose artifact is checked for presence, containment and exact length.
		if (!ValidateArtifact(LocalRoot, OutSetRoot, OutInstall.Envelope, OutError) ||
			!ValidateArtifact(LocalRoot, OutSetRoot, OutInstall.Catalog, OutError))
		{
			return false;
		}
		for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : OutInstall.Containers)
		{
			if (!ValidateArtifactPresent(LocalRoot, OutSetRoot, Row, OutError)) { return false; }
		}
		for (const MattekarContentBootstrapPrivate::FArtifactRow& Row : OutInstall.Loose)
		{
			if (!ValidateArtifactPresent(LocalRoot, OutSetRoot, Row, OutError)) { return false; }
		}
		TArray<uint8> EnvelopeBytes;
		TArray<uint8> CatalogBytes;
		if (!ReadContainedFile(LocalRoot, FPaths::Combine(OutSetRoot, OutInstall.Envelope.Name),
				MattekarContentBootstrapPrivate::MaxRecordBytes, EnvelopeBytes, OutError) ||
			!ReadContainedFile(LocalRoot, FPaths::Combine(OutSetRoot, OutInstall.Catalog.Name),
				512ull * 1024ull * 1024ull, CatalogBytes, OutError) ||
			!ValidateEnvelopeBinding(
				EnvelopeBytes, CatalogBytes, 1, OutInstall.PackId, OutInstall.ContentId,
				OutInstall.ContractMinimum, OutInstall.ContractMaximum,
				OutInstall.ProducerId, OutInstall.ProducerVersion,
				OutInstall.Containers, OutInstall.Loose, OutError))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("Local envelope/catalog pre-mount validation failed"); }
			return false;
		}
		TSharedPtr<FJsonObject> LocalEnvelope;
		FString LocalSchema;
		uint32 LocalCatalogSchema = 0;
		if (!MattekarContentBootstrapPrivate::ParseJson(EnvelopeBytes, LocalEnvelope, OutError) ||
			!LocalEnvelope->TryGetStringField(TEXT("schema"), LocalSchema) ||
			LocalSchema != TEXT("mattekar.rendition-pack.v1") ||
			!LocalEnvelope->TryGetNumberField(
				TEXT("catalog_schema"), LocalCatalogSchema) || LocalCatalogSchema != 1)
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("Local activation requires schema-v1 envelope and catalog");
			}
			return false;
		}
		return true;
	}

	// The authoritative Retired terminal for one ancestry link: that node's own active record,
	// published to History/ when activation retired its set (ADR 0028 section 9). Absent is not
	// an error; a terminal that is present but unreadable or names another link is.
	static bool ReadRetiredLink(const FString& LocalRoot, const FString& ContentId, uint64 Generation,
		bool& bOutRetired, FString& OutError)
	{
		bOutRetired = false;
		const FString Path = FPaths::Combine(LocalRoot, TEXT("History"), FString::Printf(
			TEXT("%s-%020llu.retired.json"), *ContentId, Generation));
		if (GetFileAttributesW(*ToWin32Path(Path)) == INVALID_FILE_ATTRIBUTES)
		{
			const DWORD LastError = GetLastError();
			if (LastError == ERROR_FILE_NOT_FOUND || LastError == ERROR_PATH_NOT_FOUND)
			{
				return true;
			}
		}
		TArray<uint8> Bytes;
		MattekarContentBootstrapPrivate::FActive Retired;
		if (!ReadContainedFile(LocalRoot, Path, MattekarContentBootstrapPrivate::MaxRecordBytes, Bytes, OutError) ||
			!MattekarContentBootstrapPrivate::ParseActive(Bytes, Retired, OutError) ||
			Retired.ContentId != ContentId || Retired.Generation != Generation)
		{
			OutError = TEXT("Local ancestry Retired terminal is invalid: ") + Path;
			return false;
		}
		bOutRetired = true;
		return true;
	}

	bool ValidateAncestry(const FString& LocalRoot, const MattekarContentBootstrapPrivate::FActive& Start,
		bool bStartIsActive, FString& OutError)
	{
		TSet<FString> Seen = {Start.ContentId};
		MattekarContentBootstrapPrivate::FActive Node = Start;
		for (int32 Depth = 1; Node.bHasPrevious; ++Depth)
		{
			// Before the Retired check, so a cycle cannot slip through a retired edge.
			if (Depth >= 64 || Seen.Contains(Node.PreviousContentId))
			{
				OutError = TEXT("Local active ancestry is cyclic or excessive");
				return false;
			}
			bool bRetired = false;
			if (!ReadRetiredLink(LocalRoot, Node.PreviousContentId, Node.PreviousGeneration, bRetired, OutError))
			{
				return false;
			}
			if (bRetired)
			{
				return true;
			}
			const FString PointerPath = bStartIsActive && Depth == 1
				? FPaths::Combine(LocalRoot, TEXT("active.backup.json"))
				: FPaths::Combine(LocalRoot, TEXT("History"), FString::Printf(
					TEXT("%s-%020llu.json"), *Node.PreviousContentId, Node.PreviousGeneration));
			MattekarContentBootstrapPrivate::FActive Previous;
			MattekarContentBootstrapPrivate::FInstall PreviousInstall;
			FString PreviousSetRoot;
			if (!ValidatePointer(LocalRoot, PointerPath, Previous, PreviousInstall,
					PreviousSetRoot, OutError, false) ||
				Previous.ContentId != Node.PreviousContentId ||
				Previous.Generation != Node.PreviousGeneration)
			{
				if (OutError.IsEmpty()) { OutError = TEXT("Local ancestry link identity disagrees"); }
				return false;
			}
			Seen.Add(Previous.ContentId);
			Node = MoveTemp(Previous);
		}
		return true;
	}
}
