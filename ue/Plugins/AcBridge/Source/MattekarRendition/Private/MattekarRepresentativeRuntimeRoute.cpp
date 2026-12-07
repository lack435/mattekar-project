#include "MattekarRepresentativeRuntimeRoute.h"

#include "MattekarContentBootstrap.h"
#include "MattekarRenditionSubsystemInternal.h"
#include "MattekarRepresentationPlanning.h"

#include "Misc/SecureHash.h"

namespace MattekarRenditionSubsystemInternal
{
	bool DecodeHexDigest(const FString& Text, TArray<uint8>& Out)
	{
		if (Text.Len() != 64) { return false; }
		Out.Reset(32);
		for (int32 Index = 0; Index < Text.Len(); Index += 2)
		{
			auto Nibble = [](TCHAR Character) -> int32
			{
				if (Character >= '0' && Character <= '9') { return Character - '0'; }
				if (Character >= 'a' && Character <= 'f') { return Character - 'a' + 10; }
				return -1;
			};
			const int32 High = Nibble(Text[Index]);
			const int32 Low = Nibble(Text[Index + 1]);
			if (High < 0 || Low < 0) { Out.Reset(); return false; }
			Out.Add(static_cast<uint8>((High << 4) | Low));
		}
		return true;
	}

	// Zero-cook world-art A1: the broadened bound-mesh corpus carries every renderable Setup, so the
	// catalog-driven representative route reads the family-generic corpus (not the former single-DID
	// runtime-bound-mesh-0x02000001.accontent) and admits any Setup the Local catalog names. Setups the
	// catalog does not name resolve through the self-contained ResolveRuntimeSetupMesh instead.
	static constexpr const TCHAR* RepresentativeRuntimeArchive =
		TEXT("AcAssets/runtime-bound-mesh-corpus.accontent");

	bool AttachRepresentativeRuntimeRoute(FMattekarRenditionAssetResolution& Resolution)
	{
		if (!Resolution.RepresentationCandidates.Routes.IsEmpty() ||
			Resolution.ProviderRole != EMattekarRenditionPackRole::Local ||
			Resolution.Family != EMattekarRenditionFamily::WorldArt ||
			Resolution.EffectiveRendition != EMattekarRenditionChoiceV1::Classic ||
			Resolution.BundleObjects.Num() != 1 ||
			Resolution.BundleObjects[0].ObjectPaths.Num() != 1 ||
			Resolution.BundleObjects[0].SemanticCoreId.Num() != SHA256_DIGEST_LENGTH)
		{
			return false;
		}
		uint32 SetupDid = 0;
		TOptional<uint32> PlacementVariant;
		if (!MattekarRenditionSubsystemInternal::ParseAcPortalSetupKeyImpl(Resolution.TargetKey, SetupDid, PlacementVariant) ||
			(SetupDid >> 24) != 0x02 || PlacementVariant.IsSet())
		{
			return false;
		}
		const FMattekarLocalBootstrapSnapshot& Snapshot =
			FMattekarContentBootstrap::GetSnapshot();
		const FMattekarLocalLooseArtifactSnapshot* Artifact =
			Snapshot.FindLooseArtifact(RepresentativeRuntimeArchive);
		TArray<uint8> ContentId;
		TArray<uint8> ArtifactSha;
		if (!Snapshot.HasAcceptedLocal() || Artifact == nullptr || Artifact->Bytes == 0 ||
			!DecodeHexDigest(Snapshot.ContentId, ContentId) ||
			!DecodeHexDigest(Artifact->Sha256, ArtifactSha))
		{
			return false;
		}

		FMattekarCandidateRepresentationsV2& Candidate =
			Resolution.RepresentationCandidates;
		Candidate.SemanticCandidateCoreId.Append(Resolution.SemanticCandidateCoreId);
		// Keep both route references valid through construction and hashing.
		Candidate.Routes.Reserve(2);
		FMattekarRepresentationRouteV1& Runtime = Candidate.Routes.AddDefaulted_GetRef();
		Runtime.Kind = EMattekarRepresentationKind::RuntimeArchive;
		FMattekarRepresentationRecordV2& RuntimeRecord = Runtime.Records.AddDefaulted_GetRef();
		RuntimeRecord.SemanticCoreId.Append(Resolution.BundleObjects[0].SemanticCoreId);
		RuntimeRecord.Kind = EMattekarRepresentationKind::RuntimeArchive;
		RuntimeRecord.Runtime.Artifact.PackContentId.Append(ContentId);
		RuntimeRecord.Runtime.Artifact.PackRole =
			static_cast<uint8>(EMattekarRenditionPackRole::Local);
		RuntimeRecord.Runtime.Artifact.SetRelativePath = Artifact->SetRelativePath;
		RuntimeRecord.Runtime.Artifact.Bytes = Artifact->Bytes;
		RuntimeRecord.Runtime.Artifact.Sha256.Append(ArtifactSha);
		RuntimeRecord.Runtime.ArchiveContract = TEXT("acsm");
		RuntimeRecord.Runtime.ArchiveVersion = 1;
		RuntimeRecord.Runtime.RecordKind = EMattekarArchiveRecordKind::AcsmV1;
		RuntimeRecord.Runtime.SemanticRecordKey = Resolution.TargetKey;
		RuntimeRecord.Runtime.ObjectKind = EMattekarPresentationObjectKind::StaticMesh;

		FMattekarRepresentationRouteV1& Cooked = Candidate.Routes.AddDefaulted_GetRef();
		Cooked.Kind = EMattekarRepresentationKind::CookedObject;
		FMattekarRepresentationRecordV2& CookedRecord = Cooked.Records.AddDefaulted_GetRef();
		CookedRecord.SemanticCoreId.Append(Resolution.BundleObjects[0].SemanticCoreId);
		CookedRecord.Kind = EMattekarRepresentationKind::CookedObject;
		CookedRecord.CookedObjectPath = Resolution.BundleObjects[0].ObjectPaths[0];

		FString Error;
		TArray<uint8> RuntimeRouteId;
		TArray<uint8> CookedRouteId;
		TArray<uint8> CandidateCoreId;
		if (!FMattekarRepresentationPlannerV1::HashRouteV1(
				Runtime, RuntimeRouteId, Error) ||
			!FMattekarRepresentationPlannerV1::HashRouteV1(
				Cooked, CookedRouteId, Error))
		{
			Candidate = {};
			UE_LOG(LogMattekarRendition, Error,
				TEXT("ADR0033 representative route rejected: %s"), *Error);
			return false;
		}
		Runtime.RouteId.Append(RuntimeRouteId);
		Cooked.RouteId.Append(CookedRouteId);
		if (!FMattekarRepresentationPlannerV1::HashCandidateV2(
				Candidate, CandidateCoreId, Error))
		{
			Candidate = {};
			UE_LOG(LogMattekarRendition, Error,
				TEXT("ADR0033 representative candidate rejected: %s"), *Error);
			return false;
		}
		return true;
	}

	// ADR 0033 P3: a 14-byte canonical AC-portal Setup asset key (schema 1, namespace 0, kind 0,
	// DID identity, no qualifiers/locale) -- the same key shape the WorldArt setup route uses,
	// reused here for the CHARACTERS-family skeletal route so the policy resolves by DID.
	static TArray<uint8> MakeAcPortalSetupKey(uint32 SetupDid)
	{
		TArray<uint8> Key;
		Key.Reserve(14);
		const uint8 Prefix[10] = {1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
		Key.Append(Prefix, 10);
		Key.Add(static_cast<uint8>(SetupDid));
		Key.Add(static_cast<uint8>(SetupDid >> 8));
		Key.Add(static_cast<uint8>(SetupDid >> 16));
		Key.Add(static_cast<uint8>(SetupDid >> 24));
		return Key;
	}

	// Build a self-contained runtime(ACRG/SkeletalMesh)+cooked candidate pair for one Setup from
	// the supplied skeletal archive artifact. Unlike the setup-mesh representative route this does
	// not read a Local-set catalog record: the caller owns the configured archive, so the record's
	// artifact fields come straight from it. The runtime and cooked records share the archive-derived
	// semantic core id, exactly as the setup-mesh representative route shares its bundle core id.
	bool BuildRepresentativeSkeletalRoute(
		FMattekarRenditionAssetResolution& Resolution,
		uint32 SetupDid,
		const FMattekarExactArchiveArtifactV1& Artifact)
	{
		if (SetupDid == 0 || Artifact.Sha256.Num() != SHA256_DIGEST_LENGTH ||
			Artifact.PackContentId.Num() != SHA256_DIGEST_LENGTH ||
			Artifact.Bytes == 0 || Artifact.SetRelativePath.IsEmpty())
		{
			return false;
		}
		Resolution.TargetKey = MakeAcPortalSetupKey(SetupDid);
		Resolution.Family = EMattekarRenditionFamily::Characters;
		Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Classic;
		Resolution.ProviderRole = EMattekarRenditionPackRole::Local;
		// A 64-hex provider candidate id lets ApplyRepresentationPlan complete the PlanHashV2
		// (it decodes this and the catalog snapshot id); derive it from the archive digest.
		{
			static constexpr TCHAR HexDigits[] = TEXT("0123456789abcdef");
			FString CandidateId;
			CandidateId.Reserve(Artifact.Sha256.Num() * 2);
			for (uint8 Byte : Artifact.Sha256)
			{
				CandidateId.AppendChar(HexDigits[Byte >> 4]);
				CandidateId.AppendChar(HexDigits[Byte & 0x0F]);
			}
			Resolution.ProviderCandidateId = MoveTemp(CandidateId);
		}

		FMattekarCandidateRepresentationsV2& Candidate = Resolution.RepresentationCandidates;
		Candidate = {};
		Candidate.SemanticCandidateCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		Resolution.SemanticCandidateCoreId = Candidate.SemanticCandidateCoreId;

		// Keep both route references valid through construction and hashing.
		Candidate.Routes.Reserve(2);
		FMattekarRepresentationRouteV1& Runtime = Candidate.Routes.AddDefaulted_GetRef();
		Runtime.Kind = EMattekarRepresentationKind::RuntimeArchive;
		FMattekarRepresentationRecordV2& RuntimeRecord = Runtime.Records.AddDefaulted_GetRef();
		RuntimeRecord.SemanticCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		RuntimeRecord.Kind = EMattekarRepresentationKind::RuntimeArchive;
		RuntimeRecord.Runtime.Artifact = Artifact;
		RuntimeRecord.Runtime.ArchiveContract = TEXT("acrg");
		RuntimeRecord.Runtime.ArchiveVersion = 1;
		RuntimeRecord.Runtime.RecordKind = EMattekarArchiveRecordKind::AcrgV1;
		RuntimeRecord.Runtime.SemanticRecordKey = Resolution.TargetKey;
		RuntimeRecord.Runtime.ObjectKind = EMattekarPresentationObjectKind::SkeletalMesh;

		FMattekarRepresentationRouteV1& Cooked = Candidate.Routes.AddDefaulted_GetRef();
		Cooked.Kind = EMattekarRepresentationKind::CookedObject;
		FMattekarRepresentationRecordV2& CookedRecord = Cooked.Records.AddDefaulted_GetRef();
		CookedRecord.SemanticCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		CookedRecord.Kind = EMattekarRepresentationKind::CookedObject;
		CookedRecord.CookedObjectPath =
			TEXT("/Game/Mattekar/Rendition/RuntimeSkeletalCookedFallback."
				 "RuntimeSkeletalCookedFallback");

		FString Error;
		TArray<uint8> RuntimeRouteId;
		TArray<uint8> CookedRouteId;
		TArray<uint8> CandidateCoreId;
		if (!FMattekarRepresentationPlannerV1::HashRouteV1(Runtime, RuntimeRouteId, Error) ||
			!FMattekarRepresentationPlannerV1::HashRouteV1(Cooked, CookedRouteId, Error))
		{
			Candidate = {};
			UE_LOG(LogMattekarRendition, Error,
				TEXT("ADR0033 representative skeletal route rejected: %s"), *Error);
			return false;
		}
		Runtime.RouteId.Append(RuntimeRouteId);
		Cooked.RouteId.Append(CookedRouteId);
		if (!FMattekarRepresentationPlannerV1::HashCandidateV2(Candidate, CandidateCoreId, Error))
		{
			Candidate = {};
			UE_LOG(LogMattekarRendition, Error,
				TEXT("ADR0033 representative skeletal candidate rejected: %s"), *Error);
			return false;
		}
		return true;
	}

	// Zero-cook world-art A1: build a self-contained runtime(ACSM/StaticMesh)+cooked candidate pair
	// for one WorldArt model (0x02 Setup or 0x01 GfxObj) from the supplied bound-mesh corpus artifact. Mirrors
	// BuildRepresentativeSkeletalRoute: the caller (the asset library) owns the configured corpus
	// archive, so the record's artifact fields come straight from it and no Local-set catalog record
	// is read. This is what generalizes the runtime route past the single catalog-named representative
	// Setup -- any Setup or GfxObj DID present in the corpus resolves by key. The cooked route is a
	// nominal placeholder: when the runtime route retreats the asset library falls through to its own
	// legacy/placeholder path, not this asset (which is never committed).
	bool BuildRepresentativeSetupMeshRoute(
		FMattekarRenditionAssetResolution& Resolution,
		uint32 SetupDid,
		const FMattekarExactArchiveArtifactV1& Artifact,
		TOptional<uint32> PlacementVariant)
	{
		TArray<uint8> TargetKey;
		if (!MattekarRenditionSubsystemInternal::TryMakeAcPortalWorldArtModelKey(
				SetupDid, TargetKey, PlacementVariant) || Artifact.Sha256.Num() != SHA256_DIGEST_LENGTH ||
			Artifact.PackContentId.Num() != SHA256_DIGEST_LENGTH ||
			Artifact.Bytes == 0 || Artifact.SetRelativePath.IsEmpty())
		{
			return false;
		}
		Resolution.TargetKey = MoveTemp(TargetKey);
		Resolution.Family = EMattekarRenditionFamily::WorldArt;
		Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Classic;
		Resolution.ProviderRole = EMattekarRenditionPackRole::Local;
		{
			static constexpr TCHAR HexDigits[] = TEXT("0123456789abcdef");
			FString CandidateId;
			CandidateId.Reserve(Artifact.Sha256.Num() * 2);
			for (uint8 Byte : Artifact.Sha256)
			{
				CandidateId.AppendChar(HexDigits[Byte >> 4]);
				CandidateId.AppendChar(HexDigits[Byte & 0x0F]);
			}
			Resolution.ProviderCandidateId = MoveTemp(CandidateId);
		}

		FMattekarCandidateRepresentationsV2& Candidate = Resolution.RepresentationCandidates;
		Candidate = {};
		Candidate.SemanticCandidateCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		Resolution.SemanticCandidateCoreId = Candidate.SemanticCandidateCoreId;

		// Keep both route references valid through construction and hashing.
		Candidate.Routes.Reserve(2);
		FMattekarRepresentationRouteV1& Runtime = Candidate.Routes.AddDefaulted_GetRef();
		Runtime.Kind = EMattekarRepresentationKind::RuntimeArchive;
		FMattekarRepresentationRecordV2& RuntimeRecord = Runtime.Records.AddDefaulted_GetRef();
		RuntimeRecord.SemanticCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		RuntimeRecord.Kind = EMattekarRepresentationKind::RuntimeArchive;
		RuntimeRecord.Runtime.Artifact = Artifact;
		RuntimeRecord.Runtime.ArchiveContract = TEXT("acsm");
		RuntimeRecord.Runtime.ArchiveVersion = 1;
		RuntimeRecord.Runtime.RecordKind = EMattekarArchiveRecordKind::AcsmV1;
		RuntimeRecord.Runtime.SemanticRecordKey = Resolution.TargetKey;
		RuntimeRecord.Runtime.ObjectKind = EMattekarPresentationObjectKind::StaticMesh;

		FMattekarRepresentationRouteV1& Cooked = Candidate.Routes.AddDefaulted_GetRef();
		Cooked.Kind = EMattekarRepresentationKind::CookedObject;
		FMattekarRepresentationRecordV2& CookedRecord = Cooked.Records.AddDefaulted_GetRef();
		CookedRecord.SemanticCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		CookedRecord.Kind = EMattekarRepresentationKind::CookedObject;
		CookedRecord.CookedObjectPath =
			TEXT("/Game/Mattekar/Rendition/RuntimeSetupMeshCookedFallback."
				 "RuntimeSetupMeshCookedFallback");

		FString Error;
		TArray<uint8> RuntimeRouteId;
		TArray<uint8> CookedRouteId;
		TArray<uint8> CandidateCoreId;
		if (!FMattekarRepresentationPlannerV1::HashRouteV1(Runtime, RuntimeRouteId, Error) ||
			!FMattekarRepresentationPlannerV1::HashRouteV1(Cooked, CookedRouteId, Error))
		{
			Candidate = {};
			UE_LOG(LogMattekarRendition, Error,
				TEXT("zero-cook setup-mesh representative route rejected: %s"), *Error);
			return false;
		}
		Runtime.RouteId.Append(RuntimeRouteId);
		Cooked.RouteId.Append(CookedRouteId);
		if (!FMattekarRepresentationPlannerV1::HashCandidateV2(Candidate, CandidateCoreId, Error))
		{
			Candidate = {};
			UE_LOG(LogMattekarRendition, Error,
				TEXT("zero-cook setup-mesh representative candidate rejected: %s"), *Error);
			return false;
		}
		return true;
	}

	// ADR 0033 P3: a 14-byte canonical AC-portal Wave asset key (schema 1, namespace 0,
	// kind 6 = Wave, DID identity). This is the AudioSources-family key shape the base policy row
	// targets and ParseAcPortalWaveKey accepts, so the policy resolves the runtime preference by DID.
	static TArray<uint8> MakeAcPortalWaveKey(uint32 WaveDid)
	{
		TArray<uint8> Key;
		Key.Reserve(14);
		const uint8 Prefix[10] = {1, 0, 0, 6, 0, 0, 0, 0, 0, 0};
		Key.Append(Prefix, 10);
		Key.Add(static_cast<uint8>(WaveDid));
		Key.Add(static_cast<uint8>(WaveDid >> 8));
		Key.Add(static_cast<uint8>(WaveDid >> 16));
		Key.Add(static_cast<uint8>(WaveDid >> 24));
		return Key;
	}

	// Build a self-contained runtime(ACWV/Sound)+cooked candidate pair for one wave DID from the
	// supplied sound archive artifact. Mirrors BuildRepresentativeSkeletalRoute: the caller owns the
	// configured archive, so the record's artifact fields come straight from it and no Local-set
	// catalog record is read. The cooked route is a nominal placeholder -- when the runtime route
	// retreats, the audio domain serves its own cooked registry soft-ref, not this path.
	bool BuildRepresentativeWaveRoute(
		FMattekarRenditionAssetResolution& Resolution,
		uint32 WaveDid,
		const FMattekarExactArchiveArtifactV1& Artifact,
		EMattekarRenditionChoiceV1 Requested)
	{
		if ((WaveDid >> 24) != 0x0A || Artifact.Sha256.Num() != SHA256_DIGEST_LENGTH ||
			Artifact.PackContentId.Num() != SHA256_DIGEST_LENGTH ||
			Artifact.Bytes == 0 || Artifact.SetRelativePath.IsEmpty())
		{
			return false;
		}
		Resolution.TargetKey = MakeAcPortalWaveKey(WaveDid);
		Resolution.Family = EMattekarRenditionFamily::AudioSources;
		Resolution.EffectiveRendition = Requested;
		Resolution.ProviderRole = EMattekarRenditionPackRole::Local;
		{
			static constexpr TCHAR HexDigits[] = TEXT("0123456789abcdef");
			FString CandidateId;
			CandidateId.Reserve(Artifact.Sha256.Num() * 2);
			for (uint8 Byte : Artifact.Sha256)
			{
				CandidateId.AppendChar(HexDigits[Byte >> 4]);
				CandidateId.AppendChar(HexDigits[Byte & 0x0F]);
			}
			Resolution.ProviderCandidateId = MoveTemp(CandidateId);
		}

		FMattekarCandidateRepresentationsV2& Candidate = Resolution.RepresentationCandidates;
		Candidate = {};
		Candidate.SemanticCandidateCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		Resolution.SemanticCandidateCoreId = Candidate.SemanticCandidateCoreId;

		// Keep both route references valid through construction and hashing.
		Candidate.Routes.Reserve(2);
		FMattekarRepresentationRouteV1& Runtime = Candidate.Routes.AddDefaulted_GetRef();
		Runtime.Kind = EMattekarRepresentationKind::RuntimeArchive;
		FMattekarRepresentationRecordV2& RuntimeRecord = Runtime.Records.AddDefaulted_GetRef();
		RuntimeRecord.SemanticCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		RuntimeRecord.Kind = EMattekarRepresentationKind::RuntimeArchive;
		RuntimeRecord.Runtime.Artifact = Artifact;
		RuntimeRecord.Runtime.ArchiveContract = TEXT("acwv");
		RuntimeRecord.Runtime.ArchiveVersion = 1;
		RuntimeRecord.Runtime.RecordKind = EMattekarArchiveRecordKind::AcwvV1;
		RuntimeRecord.Runtime.SemanticRecordKey = Resolution.TargetKey;
		RuntimeRecord.Runtime.ObjectKind = EMattekarPresentationObjectKind::Sound;

		FMattekarRepresentationRouteV1& Cooked = Candidate.Routes.AddDefaulted_GetRef();
		Cooked.Kind = EMattekarRepresentationKind::CookedObject;
		FMattekarRepresentationRecordV2& CookedRecord = Cooked.Records.AddDefaulted_GetRef();
		CookedRecord.SemanticCoreId.Append(Artifact.Sha256.GetData(), Artifact.Sha256.Num());
		CookedRecord.Kind = EMattekarRepresentationKind::CookedObject;
		CookedRecord.CookedObjectPath =
			TEXT("/Game/Mattekar/Rendition/RuntimeSoundCookedFallback."
				 "RuntimeSoundCookedFallback");

		FString Error;
		TArray<uint8> RuntimeRouteId;
		TArray<uint8> CookedRouteId;
		TArray<uint8> CandidateCoreId;
		if (!FMattekarRepresentationPlannerV1::HashRouteV1(Runtime, RuntimeRouteId, Error) ||
			!FMattekarRepresentationPlannerV1::HashRouteV1(Cooked, CookedRouteId, Error))
		{
			Candidate = {};
			UE_LOG(LogMattekarRendition, Error,
				TEXT("ADR0033 representative wave route rejected: %s"), *Error);
			return false;
		}
		Runtime.RouteId.Append(RuntimeRouteId);
		Cooked.RouteId.Append(CookedRouteId);
		if (!FMattekarRepresentationPlannerV1::HashCandidateV2(Candidate, CandidateCoreId, Error))
		{
			Candidate = {};
			UE_LOG(LogMattekarRendition, Error,
				TEXT("ADR0033 representative wave candidate rejected: %s"), *Error);
			return false;
		}
		return true;
	}
}
