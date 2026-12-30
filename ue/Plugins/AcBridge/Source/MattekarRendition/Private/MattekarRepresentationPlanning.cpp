#include "MattekarRepresentationPlanning.h"

#include "Algo/Sort.h"
#include "Containers/ArrayView.h"
#include "Containers/StringConv.h"
#include "MattekarRenditionCatalog.h"
#include "Templates/Tuple.h"
#if !defined(MATTEKAR_BOOTSTRAP_PARSER_ONLY)
#include "MattekarMeshRepresentation.h"
#endif

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr uint32 KnownRendererCapabilities =
		static_cast<uint32>(EMattekarRendererCapability::DistanceFields) |
		static_cast<uint32>(EMattekarRendererCapability::LumenCards) |
		static_cast<uint32>(EMattekarRendererCapability::SoftwareLumen) |
		static_cast<uint32>(EMattekarRendererCapability::GlobalDistanceField) |
		static_cast<uint32>(EMattekarRendererCapability::RayTracingGeometry);

	TArray<uint8> Adr0033U32Bytes(const uint32 Value)
	{
		TArray<uint8> Result;
		Result.Reserve(4);
		for (int32 Shift = 0; Shift < 32; Shift += 8)
		{
			Result.Add(static_cast<uint8>(Value >> Shift));
		}
		return Result;
	}

	TArray<uint8> Adr0033U64Bytes(const uint64 Value)
	{
		TArray<uint8> Result;
		Result.Reserve(8);
		for (int32 Shift = 0; Shift < 64; Shift += 8)
		{
			Result.Add(static_cast<uint8>(Value >> Shift));
		}
		return Result;
	}

	void Adr0033AppendCounted(TArray<uint8>& Out, const TArrayView<const uint8> Value)
	{
		Out.Append(Adr0033U32Bytes(static_cast<uint32>(Value.Num())));
		Out.Append(Value.GetData(), Value.Num());
	}

	bool Adr0033CanonicalHash(
		const ANSICHAR* Domain,
		const TArray<TArray<uint8>>& Fields,
		TArray<uint8>& OutDigest)
	{
		SHA256_CTX Context;
		if (SHA256_Init(&Context) != 1 ||
			SHA256_Update(&Context, Domain, FCStringAnsi::Strlen(Domain)) != 1)
		{
			return false;
		}
		const uint8 Zero = 0;
		const TArray<uint8> FieldCount = Adr0033U32Bytes(static_cast<uint32>(Fields.Num()));
		if (SHA256_Update(&Context, &Zero, 1) != 1 ||
			SHA256_Update(&Context, FieldCount.GetData(), FieldCount.Num()) != 1)
		{
			return false;
		}
		for (const TArray<uint8>& Field : Fields)
		{
			const TArray<uint8> FieldBytes = Adr0033U32Bytes(static_cast<uint32>(Field.Num()));
			if (SHA256_Update(&Context, FieldBytes.GetData(), FieldBytes.Num()) != 1 ||
				(!Field.IsEmpty() && SHA256_Update(&Context, Field.GetData(), Field.Num()) != 1))
			{
				return false;
			}
		}
		OutDigest.SetNumUninitialized(SHA256_DIGEST_LENGTH);
		return SHA256_Final(OutDigest.GetData(), &Context) == 1;
	}

	template <typename AllocatorA, typename AllocatorB>
	bool Adr0033BytesEqual(const TArray<uint8, AllocatorA>& Left, const TArray<uint8, AllocatorB>& Right)
	{
		return Left.Num() == Right.Num() &&
			(Left.IsEmpty() || FMemory::Memcmp(Left.GetData(), Right.GetData(), Left.Num()) == 0);
	}

	bool Adr0033BytesLess(const TArray<uint8>& Left, const TArray<uint8>& Right)
	{
		const int32 Common = FMath::Min(Left.Num(), Right.Num());
		const int32 Comparison = Common == 0 ? 0 : FMemory::Memcmp(
			Left.GetData(), Right.GetData(), Common);
		return Comparison < 0 || (Comparison == 0 && Left.Num() < Right.Num());
	}

	bool Adr0033IsRuntimeFamily(const uint8 Family)
	{
		// WorldArt(0), Characters(1), Animation(2) are the P0-P3 skeletal/static/animation runtime
		// families; AudioSources(5) is the P3 sounds family. Other families stay cooked.
		return Family <= 2 || Family == 5;
	}

	bool Adr0033IsPortableArchivePath(const FString& Path)
	{
		if (Path.IsEmpty() || Path.Len() > 240 || Path.StartsWith(TEXT("/")) ||
			Path.Contains(TEXT("\\")) || Path.Contains(TEXT(":")) ||
			!Path.EndsWith(TEXT(".accontent"), ESearchCase::IgnoreCase))
		{
			return false;
		}
		TArray<FString> Segments;
		Path.ParseIntoArray(Segments, TEXT("/"), false);
		if (Segments.IsEmpty())
		{
			return false;
		}
		for (const FString& Segment : Segments)
		{
			if (Segment.IsEmpty() || Segment == TEXT(".") || Segment == TEXT("..") ||
				Segment.EndsWith(TEXT(".")) || Segment.EndsWith(TEXT(" ")))
			{
				return false;
			}
			for (const TCHAR Character : Segment)
			{
				if (Character > 0x7f || !(FChar::IsAlnum(Character) ||
					Character == TEXT('.') || Character == TEXT('_') || Character == TEXT('-')))
				{
					return false;
				}
			}
		}
		return true;
	}

	bool Adr0033AsciiBytes(const FString& Value, TArray<uint8>& Out)
	{
		Out.Reset();
		Out.Reserve(Value.Len());
		for (const TCHAR Character : Value)
		{
			if (Character > 0x7f)
			{
				return false;
			}
			Out.Add(static_cast<uint8>(Character));
		}
		return true;
	}

	bool Adr0033IsSlug(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 64)
		{
			return false;
		}
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			const TCHAR Character = Value[Index];
			if (!((Character >= TEXT('a') && Character <= TEXT('z')) ||
				(Character >= TEXT('0') && Character <= TEXT('9')) ||
				(Index > 0 && (Character == TEXT('.') || Character == TEXT('-')))))
			{
				return false;
			}
		}
		return true;
	}

	bool Adr0033RuntimePayload(
		const FMattekarRuntimeRecordReferenceV1& Record,
		TArray<uint8>& Out,
		FString& OutError)
	{
		Out.Reset();
		if (Record.Artifact.PackRole != 1 ||
			Record.Artifact.PackContentId.Num() != SHA256_DIGEST_LENGTH ||
			Record.Artifact.Sha256.Num() != SHA256_DIGEST_LENGTH ||
			!Adr0033IsPortableArchivePath(Record.Artifact.SetRelativePath) ||
			!Adr0033IsSlug(Record.ArchiveContract) ||
			static_cast<uint8>(Record.RecordKind) >
				static_cast<uint8>(EMattekarArchiveRecordKind::AcwvV1) ||
			static_cast<uint8>(Record.ObjectKind) >
				static_cast<uint8>(EMattekarPresentationObjectKind::Sound) ||
			Record.DependencyKeys.Num() > 1048576)
		{
			OutError = TEXT("runtime record reference is malformed or excessive");
			return false;
		}
		FString KeyError;
		if (!FMattekarRenditionCatalog::ValidateCanonicalAssetKey(
			Record.SemanticRecordKey, KeyError))
		{
			OutError = TEXT("runtime semantic record key is noncanonical: ") + KeyError;
			return false;
		}
		TArray<TArray<uint8>> Dependencies = Record.DependencyKeys;
		Algo::Sort(Dependencies, Adr0033BytesLess);
		for (int32 Index = 0; Index < Dependencies.Num(); ++Index)
		{
			if (!FMattekarRenditionCatalog::ValidateCanonicalAssetKey(
				Dependencies[Index], KeyError) ||
				(Index > 0 && Adr0033BytesEqual(Dependencies[Index - 1], Dependencies[Index])))
			{
				OutError = TEXT("runtime dependency key is noncanonical or duplicate");
				return false;
			}
		}
		TArray<uint8> PathBytes;
		TArray<uint8> ContractBytes;
		Adr0033AsciiBytes(Record.Artifact.SetRelativePath, PathBytes);
		Adr0033AsciiBytes(Record.ArchiveContract, ContractBytes);
		Out.Add(Record.Artifact.PackRole);
		Out.Append(Record.Artifact.PackContentId.GetData(), Record.Artifact.PackContentId.Num());
		Adr0033AppendCounted(Out, PathBytes);
		Out.Append(Adr0033U64Bytes(Record.Artifact.Bytes));
		Out.Append(Record.Artifact.Sha256.GetData(), Record.Artifact.Sha256.Num());
		Adr0033AppendCounted(Out, ContractBytes);
		Out.Append(Adr0033U32Bytes(Record.ArchiveVersion));
		Out.Add(static_cast<uint8>(Record.RecordKind));
		Out.Add(static_cast<uint8>(Record.ObjectKind));
		Adr0033AppendCounted(Out, Record.SemanticRecordKey);
		Out.Append(Adr0033U32Bytes(static_cast<uint32>(Dependencies.Num())));
		for (const TArray<uint8>& Dependency : Dependencies)
		{
			Adr0033AppendCounted(Out, Dependency);
		}
		return true;
	}

	bool Adr0033RuntimeReferenceIsEmpty(const FMattekarRuntimeRecordReferenceV1& Record)
	{
		return Record.Artifact.PackRole == 1 && Record.Artifact.PackContentId.IsEmpty() &&
			Record.Artifact.SetRelativePath.IsEmpty() && Record.Artifact.Bytes == 0 &&
			Record.Artifact.Sha256.IsEmpty() && Record.ArchiveContract.IsEmpty() &&
			Record.ArchiveVersion == 0 &&
			Record.RecordKind == EMattekarArchiveRecordKind::ActxV2 &&
			Record.SemanticRecordKey.IsEmpty() &&
			Record.ObjectKind == EMattekarPresentationObjectKind::Texture &&
			Record.DependencyKeys.IsEmpty();
	}

	bool Adr0033IsInitiallyEligible(const FMattekarRuntimeRecordReferenceV1& Record)
	{
		TArray<uint8> Payload;
		FString Error;
		if (!Adr0033RuntimePayload(Record, Payload, Error))
		{
			return false;
		}
		switch (Record.RecordKind)
		{
		case EMattekarArchiveRecordKind::ActxV2:
			return Record.ArchiveContract == TEXT("actx") && Record.ArchiveVersion == 2 &&
				Record.ObjectKind == EMattekarPresentationObjectKind::Texture;
		case EMattekarArchiveRecordKind::AcmbV1:
			return Record.ArchiveContract == TEXT("acmb") && Record.ArchiveVersion == 1 &&
				Record.ObjectKind == EMattekarPresentationObjectKind::MaterialBinding;
		case EMattekarArchiveRecordKind::AcsmV1:
			return Record.ArchiveContract == TEXT("acsm") && Record.ArchiveVersion == 1 &&
				Record.ObjectKind == EMattekarPresentationObjectKind::StaticMesh;
		case EMattekarArchiveRecordKind::AcanV2:
			return Record.ArchiveContract == TEXT("acan") && Record.ArchiveVersion == 2 &&
				Record.ObjectKind == EMattekarPresentationObjectKind::RigidAnimation;
		case EMattekarArchiveRecordKind::AcrgV1:
			// ADR 0033 P3: the ACRG rig record represents the runtime-assembled skeletal mesh
			// (rig + shared-record loop + per-part meshes) for one (Setup, Motion) slice.
			return Record.ArchiveContract == TEXT("acrg") && Record.ArchiveVersion == 1 &&
				Record.ObjectKind == EMattekarPresentationObjectKind::SkeletalMesh;
		case EMattekarArchiveRecordKind::AcwvV1:
			// ADR 0033 P3: the ACWV wave record represents a runtime-built USoundWave (normalized
			// signed-16-bit PCM) for one AudioSources DID.
			return Record.ArchiveContract == TEXT("acwv") && Record.ArchiveVersion == 1 &&
				Record.ObjectKind == EMattekarPresentationObjectKind::Sound;
		default:
			return false;
		}
	}

	bool Adr0033IsUnavailable(
		const TArrayView<const TArray<uint8>> Unavailable,
		const TArray<uint8, TInlineAllocator<32>>& RouteId)
	{
		return Unavailable.ContainsByPredicate(
			[&RouteId](const TArray<uint8>& Value) { return Adr0033BytesEqual(Value, RouteId); });
	}
}

bool FMattekarRepresentationPolicyV1::Validate(FString& OutError) const
{
	OutError.Reset();
	if (DeclaredContentContractRevision != ContentContractRevision ||
		Scopes.Num() > 4096 || Exact.Num() > 262144)
	{
		OutError = TEXT("representation policy revision or row bounds are invalid");
		return false;
	}
	for (int32 Index = 0; Index < Scopes.Num(); ++Index)
	{
		const FMattekarRepresentationPolicyScopeV1& Row = Scopes[Index];
		if (Row.Namespace > 5 || (Row.bHasSemanticKind ? Row.SemanticKind > 12 : Row.SemanticKind != 0) ||
			Row.Family > 7 || Row.Rendition > 2 ||
			static_cast<uint8>(Row.Preference) > 1 ||
			(Row.Preference == EMattekarRepresentationPreference::PreferRuntimeAllowCooked &&
				!Adr0033IsRuntimeFamily(Row.Family)))
		{
			OutError = TEXT("representation policy scope is invalid or outside the runtime families");
			return false;
		}
		if (Index > 0)
		{
			const FMattekarRepresentationPolicyScopeV1& Prior = Scopes[Index - 1];
			const auto Key = [](const FMattekarRepresentationPolicyScopeV1& Value)
			{
				return TTuple<uint8, bool, uint8, uint8, uint8>(
					Value.Namespace, Value.bHasSemanticKind, Value.SemanticKind,
					Value.Family, Value.Rendition);
			};
			if (!(Key(Prior) < Key(Row)))
			{
				OutError = TEXT("representation policy scopes are duplicate or noncanonical");
				return false;
			}
		}
	}
	for (int32 Index = 0; Index < Exact.Num(); ++Index)
	{
		const FMattekarRepresentationPolicyExactV1& Row = Exact[Index];
		FString KeyError;
		if (!FMattekarRenditionCatalog::ValidateCanonicalAssetKey(Row.TargetKey, KeyError) ||
			Row.Family > 7 || Row.Rendition > 2 ||
			static_cast<uint8>(Row.Preference) > 1 ||
			(Row.Preference == EMattekarRepresentationPreference::PreferRuntimeAllowCooked &&
				!Adr0033IsRuntimeFamily(Row.Family)))
		{
			OutError = TEXT("representation policy exact row is invalid or outside the runtime families");
			return false;
		}
		if (Index > 0)
		{
			const FMattekarRepresentationPolicyExactV1& Prior = Exact[Index - 1];
			const bool bOrdered = Adr0033BytesLess(Prior.TargetKey, Row.TargetKey) ||
				(Adr0033BytesEqual(Prior.TargetKey, Row.TargetKey) &&
					(Prior.Family < Row.Family ||
						(Prior.Family == Row.Family && Prior.Rendition < Row.Rendition)));
			if (!bOrdered)
			{
				OutError = TEXT("representation policy exact rows are duplicate or noncanonical");
				return false;
			}
		}
	}
	return true;
}

EMattekarRepresentationPreference FMattekarRepresentationPolicyV1::Resolve(
	const TArrayView<const uint8> TargetKey, const uint8 Namespace, const uint8 SemanticKind,
	const uint8 Family, const uint8 Rendition) const
{
	for (const FMattekarRepresentationPolicyExactV1& Row : Exact)
	{
		if (Row.Family == Family && Row.Rendition == Rendition &&
			Row.TargetKey.Num() == TargetKey.Num() &&
			(Row.TargetKey.IsEmpty() || FMemory::Memcmp(
				Row.TargetKey.GetData(), TargetKey.GetData(), TargetKey.Num()) == 0))
		{
			return Row.Preference;
		}
	}
	EMattekarRepresentationPreference Result = EMattekarRepresentationPreference::CookedOnly;
	for (const FMattekarRepresentationPolicyScopeV1& Row : Scopes)
	{
		if (Row.Namespace == Namespace && Row.Family == Family && Row.Rendition == Rendition &&
			(!Row.bHasSemanticKind || Row.SemanticKind == SemanticKind))
		{
			Result = Row.Preference;
			if (Row.bHasSemanticKind)
			{
				break;
			}
		}
	}
	return Result;
}

bool FMattekarRepresentationPlannerV1::HashRecordV2(
	const FMattekarRepresentationRecordV2& Record,
	TArray<uint8>& OutRecordCoreId,
	FString& OutError)
{
	OutRecordCoreId.Reset();
	OutError.Reset();
	if (Record.SemanticCoreId.Num() != SHA256_DIGEST_LENGTH ||
		static_cast<uint8>(Record.Kind) > 1 ||
		(static_cast<uint32>(Record.ProvidedRendererCapabilities) & ~KnownRendererCapabilities) != 0)
	{
		OutError = TEXT("representation record identity input is malformed");
		return false;
	}
	TArray<uint8> Payload;
	if (Record.Kind == EMattekarRepresentationKind::CookedObject)
	{
		TArray<uint8> PathBytes;
		if (!Adr0033AsciiBytes(Record.CookedObjectPath, PathBytes) ||
			!(Record.CookedObjectPath.StartsWith(TEXT("/Game/")) ||
				Record.CookedObjectPath.StartsWith(TEXT("/AcBridge/"))) ||
			!Adr0033RuntimeReferenceIsEmpty(Record.Runtime))
		{
			OutError = TEXT("cooked representation path is invalid");
			return false;
		}
		Adr0033AppendCounted(Payload, PathBytes);
	}
	else if (!Record.CookedObjectPath.IsEmpty() ||
		!Adr0033RuntimePayload(Record.Runtime, Payload, OutError))
	{
		if (OutError.IsEmpty())
		{
			OutError = TEXT("runtime representation record has a cooked path");
		}
		return false;
	}
	TArray<TArray<uint8>> Fields;
	Fields.Add(TArray<uint8>(Record.SemanticCoreId));
	Fields.Add({static_cast<uint8>(Record.Kind)});
	Fields.Add(Adr0033U32Bytes(static_cast<uint32>(Record.ProvidedRendererCapabilities)));
	Fields.Add(MoveTemp(Payload));
	if (!Adr0033CanonicalHash("MattekarRecordCoreV2", Fields, OutRecordCoreId))
	{
		OutError = TEXT("record-core v2 identity hash failed");
		return false;
	}
	return true;
}

bool FMattekarRepresentationPlannerV1::HashRouteV1(
	const FMattekarRepresentationRouteV1& Route,
	TArray<uint8>& OutRouteId,
	FString& OutError)
{
	OutRouteId.Reset();
	OutError.Reset();
	if (static_cast<uint8>(Route.Kind) > 1 || Route.Records.IsEmpty() ||
		Route.Records.Num() > 262144)
	{
		OutError = TEXT("representation route kind or record bound is invalid");
		return false;
	}
	bool bHasRuntime = false;
	TArray<TArray<uint8>> RecordIds;
	for (const FMattekarRepresentationRecordV2& Record : Route.Records)
	{
		if (Route.Kind == EMattekarRepresentationKind::CookedObject &&
			Record.Kind != EMattekarRepresentationKind::CookedObject)
		{
			OutError = TEXT("cooked route contains a runtime record");
			return false;
		}
		bHasRuntime |= Record.Kind == EMattekarRepresentationKind::RuntimeArchive;
		TArray<uint8> RecordId;
		if (!HashRecordV2(Record, RecordId, OutError))
		{
			return false;
		}
		if (!RecordIds.IsEmpty() && !Adr0033BytesLess(RecordIds.Last(), RecordId))
		{
			OutError = TEXT("representation route records are duplicate or noncanonical");
			return false;
		}
		RecordIds.Add(MoveTemp(RecordId));
	}
	if (Route.Kind == EMattekarRepresentationKind::RuntimeArchive && !bHasRuntime)
	{
		OutError = TEXT("runtime route contains no runtime record");
		return false;
	}
	TArray<TArray<uint8>> Fields;
	Fields.Add({static_cast<uint8>(Route.Kind)});
	Fields.Add(Adr0033U32Bytes(static_cast<uint32>(RecordIds.Num())));
	Fields.Append(RecordIds);
	if (!Adr0033CanonicalHash("MattekarRepresentationRouteV1", Fields, OutRouteId))
	{
		OutError = TEXT("representation route identity hash failed");
		return false;
	}
	return true;
}

bool FMattekarRepresentationPlannerV1::HashCandidateV2(
	const FMattekarCandidateRepresentationsV2& Candidate,
	TArray<uint8>& OutCandidateCoreId,
	FString& OutError)
{
	OutCandidateCoreId.Reset();
	OutError.Reset();
	if (Candidate.SemanticCandidateCoreId.Num() != SHA256_DIGEST_LENGTH ||
		Candidate.Routes.IsEmpty() || Candidate.Routes.Num() > 2)
	{
		OutError = TEXT("candidate representation input is malformed or excessive");
		return false;
	}
	TArray<TArray<uint8>> Rows;
	TArray<TArray<uint8>> RouteIds;
	bool bSawRuntime = false;
	bool bSawCooked = false;
	for (int32 Index = 0; Index < Candidate.Routes.Num(); ++Index)
	{
		const FMattekarRepresentationRouteV1& Route = Candidate.Routes[Index];
		bSawRuntime |= Route.Kind == EMattekarRepresentationKind::RuntimeArchive;
		bSawCooked |= Route.Kind == EMattekarRepresentationKind::CookedObject;
		if ((Index == 0 && Candidate.Routes.Num() == 2 &&
				Route.Kind != EMattekarRepresentationKind::RuntimeArchive) ||
			(Index == 1 && Route.Kind != EMattekarRepresentationKind::CookedObject))
		{
			OutError = TEXT("candidate routes are duplicate or outside runtime/cooked order");
			return false;
		}
		TArray<uint8> RouteId;
		if (!HashRouteV1(Route, RouteId, OutError) ||
			!Adr0033BytesEqual(Route.RouteId, RouteId))
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("declared representation route identity does not match its closure");
			}
			return false;
		}
		if (RouteIds.ContainsByPredicate(
			[&RouteId](const TArray<uint8>& Existing) { return Adr0033BytesEqual(Existing, RouteId); }))
		{
			OutError = TEXT("candidate contains duplicate representation route identities");
			return false;
		}
		RouteIds.Add(RouteId);
		TArray<uint8> Row = {static_cast<uint8>(Route.Kind)};
		Row.Append(RouteId);
		Rows.Add(MoveTemp(Row));
	}
	if (bSawRuntime && !bSawCooked)
	{
		OutError = TEXT("runtime candidate requires its cooked counterpart in P0-P2");
		return false;
	}
	TArray<TArray<uint8>> Fields;
	Fields.Add(TArray<uint8>(Candidate.SemanticCandidateCoreId));
	Fields.Add(Adr0033U32Bytes(static_cast<uint32>(Rows.Num())));
	Fields.Append(Rows);
	if (!Adr0033CanonicalHash("MattekarCandidateCoreV2", Fields, OutCandidateCoreId))
	{
		OutError = TEXT("candidate-core v2 identity hash failed");
		return false;
	}
	return true;
}

bool FMattekarRendererCapabilityV1::Validate(FString& OutError) const
{
	OutError.Reset();
	const bool bLumenActive = DynamicGIMode == EMattekarDynamicGIMode::Lumen ||
		ReflectionMode == EMattekarReflectionMode::Lumen;
	if (RHIFeatureLevel > 2 || static_cast<uint8>(DynamicGIMode) > 2 ||
		static_cast<uint8>(ReflectionMode) > 2 || static_cast<uint8>(LumenMode) > 2 ||
		(bDistanceFieldsEnabled && !bPlatformSupportsDistanceFields) ||
		(bHardwareRayTracingEnabled && !bPlatformSupportsHardwareRayTracing) ||
		(bLumenActive != (LumenMode != EMattekarLumenMode::Disabled)) ||
		(LumenMode == EMattekarLumenMode::Hardware && !bHardwareRayTracingEnabled))
	{
		OutError = TEXT("renderer capability snapshot is inconsistent");
		return false;
	}
	return true;
}

EMattekarRendererCapability FMattekarRendererCapabilityV1::RequiredCapabilities() const
{
	EMattekarRendererCapability Result = EMattekarRendererCapability::None;
	if (bDistanceFieldsEnabled)
	{
		Result |= EMattekarRendererCapability::DistanceFields;
	}
	if (LumenMode != EMattekarLumenMode::Disabled)
	{
		Result |= EMattekarRendererCapability::LumenCards;
	}
	if (LumenMode == EMattekarLumenMode::Software)
	{
		Result |= EMattekarRendererCapability::SoftwareLumen;
		Result |= EMattekarRendererCapability::GlobalDistanceField;
	}
	if (bRouteRequiresRayTracingGeometry)
	{
		Result |= EMattekarRendererCapability::RayTracingGeometry;
	}
	return Result;
}

FMattekarRepresentationSelectionV1 FMattekarRepresentationPlannerV1::SelectRoute(
	const TArrayView<const FMattekarRepresentationRouteV1> Routes,
	const EMattekarRepresentationPreference Preference,
	const FMattekarRendererCapabilityV1& Renderer,
	const bool bParticipantHasRuntimeContentCacheV1,
	const TArrayView<const TArray<uint8>> UnavailableRouteIds)
{
	FMattekarRepresentationSelectionV1 Result;
	FString RendererError;
	if (Routes.IsEmpty() || static_cast<uint8>(Preference) > 1 ||
		!Renderer.Validate(RendererError))
	{
		Result.bInputValid = false;
		return Result;
	}
	int32 RuntimeIndex = INDEX_NONE;
	int32 CookedIndex = INDEX_NONE;
	bool bDuplicateKind = false;
	for (const TArray<uint8>& Unavailable : UnavailableRouteIds)
	{
		if (Unavailable.Num() != SHA256_DIGEST_LENGTH)
		{
			Result.bInputValid = false;
			return Result;
		}
	}
	for (int32 Index = 0; Index < Routes.Num(); ++Index)
	{
		TArray<uint8> ComputedRouteId;
		FString RouteError;
		if (!HashRouteV1(Routes[Index], ComputedRouteId, RouteError) ||
			!Adr0033BytesEqual(Routes[Index].RouteId, ComputedRouteId))
		{
			bDuplicateKind = true;
			continue;
		}
		if (Routes[Index].Kind == EMattekarRepresentationKind::RuntimeArchive && RuntimeIndex == INDEX_NONE)
		{
			RuntimeIndex = Index;
		}
		else if (Routes[Index].Kind == EMattekarRepresentationKind::CookedObject && CookedIndex == INDEX_NONE)
		{
			CookedIndex = Index;
		}
		else
		{
			bDuplicateKind = true;
		}
	}
	if (Routes.Num() > 2 || bDuplicateKind ||
		(RuntimeIndex != INDEX_NONE && CookedIndex == INDEX_NONE) ||
		(RuntimeIndex != INDEX_NONE && CookedIndex != INDEX_NONE && RuntimeIndex > CookedIndex))
	{
		Result.bInputValid = false;
		return Result;
	}

	if (RuntimeIndex != INDEX_NONE)
	{
		Result.AttemptedRuntimeRouteId = Routes[RuntimeIndex].RouteId;
	}
	if (Preference == EMattekarRepresentationPreference::PreferRuntimeAllowCooked &&
		RuntimeIndex != INDEX_NONE)
	{
		const FMattekarRepresentationRouteV1& Runtime = Routes[RuntimeIndex];
		uint32 DerivedCapabilities = KnownRendererCapabilities;
		bool bRuntimeEligible = true;
		// Issue #1009 prototype seam: runtime STATIC meshes carry a signed distance field and/or
		// Lumen mesh cards built at load (UAcRuntimeContentCacheDomain + MattekarMeshRepresentation),
		// so they genuinely provide those capabilities. The build may complete after the mesh
		// commits and draws (issue #1181); the route is planned on the flags, never on whether a
		// given mesh's payload has arrived yet. Sampled once here from ac.RuntimeDistanceFields
		// / ac.RuntimeLumenCards (both default ON since the raster retirement, ADR 0041 s7 item 3;
		// the planner test therefore proves RendererUnsupported with a ray-tracing-geometry
		// requirement, which no runtime record provides, rather than with distance fields).
		// Production stamps these bits on the record at authoring time instead of reading cvars in
		// planning; this is the prototype stand-in.
		// Read through the owning module's accessors, not a cached IConsoleVariable*: this runs per
		// route selection (re-finding by name tripped the console manager's 500-lookup warning),
		// and a Live Coding patch can re-register a plugin-owned cvar and free the old object,
		// leaving a cached pointer dangling (issue #1976).
		// A static mesh with a runtime distance field also feeds the scene's global distance field,
		// which is the software-Lumen input -- so DF generation implies those mesh-SDF-derived bits.
		const uint32 MeshSdfDerivedCaps =
			static_cast<uint32>(EMattekarRendererCapability::DistanceFields) |
			static_cast<uint32>(EMattekarRendererCapability::GlobalDistanceField) |
			static_cast<uint32>(EMattekarRendererCapability::SoftwareLumen);
#if defined(MATTEKAR_BOOTSTRAP_PARSER_ONLY)
		// The pre-mount bootstrap compiles this planner with its parser but never selects a route,
		// and links no mesh-representation module: it assumes neither runtime representation.
		const uint32 RuntimeStaticProvidedCaps = 0u;
#else
		const uint32 RuntimeStaticProvidedCaps =
			(MattekarMeshRepresentation::IsRuntimeDistanceFieldGenerationEnabled() ? MeshSdfDerivedCaps : 0u) |
			(MattekarMeshRepresentation::IsRuntimeLumenCardGenerationEnabled()
				? static_cast<uint32>(EMattekarRendererCapability::LumenCards) : 0u);
#endif
		// Skeletal meshes have no mesh distance field in UE and (in this prototype) no runtime cards,
		// yet they must not retreat a distance-field / Lumen renderer to cooked (TerminalMissing in a
		// cookless install -> every character vanishes). Exempt them from the mesh-SDF and card bits;
		// they still satisfy ray-tracing requirements through their declared capabilities.
		const uint32 SkeletalExemptCaps =
			MeshSdfDerivedCaps | static_cast<uint32>(EMattekarRendererCapability::LumenCards);
		for (const FMattekarRepresentationRecordV2& Record : Runtime.Records)
		{
			if (Record.Kind != EMattekarRepresentationKind::RuntimeArchive)
			{
				continue;
			}
			bRuntimeEligible &= Adr0033IsInitiallyEligible(Record.Runtime);
			// A runtime route provides only the renderer capabilities its record declares; anything
			// the renderer additionally requires forces the cooked fallback before Prepare.
			if (Record.Runtime.ObjectKind == EMattekarPresentationObjectKind::StaticMesh ||
				Record.Runtime.ObjectKind == EMattekarPresentationObjectKind::SkeletalMesh)
			{
				uint32 Provided = static_cast<uint32>(Record.ProvidedRendererCapabilities);
				if (Record.Runtime.ObjectKind == EMattekarPresentationObjectKind::SkeletalMesh)
				{
					Provided |= SkeletalExemptCaps;
				}
				else
				{
					Provided |= RuntimeStaticProvidedCaps;
				}
				DerivedCapabilities &= Provided;
			}
		}
		if (!bParticipantHasRuntimeContentCacheV1)
		{
			Result.RuntimeFailureReason =
				EMattekarRepresentationFallbackReason::ParticipantCapabilityMissing;
		}
		else if (!bRuntimeEligible)
		{
			Result.RuntimeFailureReason =
				EMattekarRepresentationFallbackReason::RuntimeRecordIneligible;
		}
		else if (Adr0033IsUnavailable(UnavailableRouteIds, Runtime.RouteId))
		{
			Result.RuntimeFailureReason =
				EMattekarRepresentationFallbackReason::TransactionUnavailable;
		}
		else if ((static_cast<uint32>(Renderer.RequiredCapabilities()) &
			~DerivedCapabilities) != 0)
		{
			Result.RuntimeFailureReason =
				EMattekarRepresentationFallbackReason::RendererUnsupported;
		}
		else
		{
			Result.RouteIndex = RuntimeIndex;
			Result.Reason = EMattekarRepresentationFallbackReason::Selected;
			return Result;
		}
	}
	if (CookedIndex != INDEX_NONE && !Adr0033IsUnavailable(UnavailableRouteIds, Routes[CookedIndex].RouteId))
	{
		Result.RouteIndex = CookedIndex;
		Result.Reason = EMattekarRepresentationFallbackReason::CookedFallback;
		return Result;
	}
	Result.Reason = EMattekarRepresentationFallbackReason::TerminalMissing;
	return Result;
}

bool FMattekarRepresentationPlannerV1::HashPlanV2(
	const TArrayView<const uint8> CatalogSnapshotId,
	const TArrayView<const uint8> Requested,
	const TArrayView<const uint8> Effective,
	const TArrayView<const uint8> SelectedTupleId,
	const TArrayView<const FMattekarRepresentationPlanAssignmentV2> Assignments,
	const TArrayView<const FMattekarRepresentationPlanReasonV2> Reasons,
	TArray<uint8>& OutPlanHash,
	FString& OutError)
{
	OutPlanHash.Reset();
	OutError.Reset();
	if (CatalogSnapshotId.Num() != SHA256_DIGEST_LENGTH || Requested.Num() != 8 ||
		Effective.Num() != 8 || Assignments.Num() > 524288 || Reasons.Num() > 524288 ||
		(!SelectedTupleId.IsEmpty() && SelectedTupleId.Num() != SHA256_DIGEST_LENGTH))
	{
		OutError = TEXT("v2 plan identity input has an invalid bound");
		return false;
	}
	for (int32 Index = 0; Index < 8; ++Index)
	{
		if (Requested[Index] > 2 || Effective[Index] > Requested[Index])
		{
			OutError = TEXT("v2 plan family vector is invalid or promotes above the request");
			return false;
		}
	}
	TArray<FMattekarRepresentationPlanAssignmentV2> Rows(Assignments);
	Algo::Sort(Rows, [](const FMattekarRepresentationPlanAssignmentV2& Left,
		const FMattekarRepresentationPlanAssignmentV2& Right)
	{
		return Left.Family < Right.Family ||
			(Left.Family == Right.Family && Adr0033BytesLess(Left.TargetKey, Right.TargetKey));
	});
	TArray<TArray<uint8>> Fields;
	Fields.Add(TArray<uint8>(CatalogSnapshotId));
	Fields.Add(TArray<uint8>(Requested));
	Fields.Add(TArray<uint8>(Effective));
	TArray<uint8> TupleField;
	TupleField.Add(SelectedTupleId.IsEmpty() ? 0 : 1);
	TupleField.Append(SelectedTupleId.GetData(), SelectedTupleId.Num());
	Fields.Add(MoveTemp(TupleField));
	Fields.Add(Adr0033U32Bytes(static_cast<uint32>(Rows.Num())));
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const FMattekarRepresentationPlanAssignmentV2& Row = Rows[Index];
		FString KeyError;
		if (Row.Family > 7 ||
			!FMattekarRenditionCatalog::ValidateCanonicalAssetKey(Row.TargetKey, KeyError) ||
			Row.ProviderCandidateId.Num() != SHA256_DIGEST_LENGTH ||
			Row.RepresentationRouteId.Num() != SHA256_DIGEST_LENGTH ||
			(Index > 0 && Row.Family == Rows[Index - 1].Family &&
				Adr0033BytesEqual(Row.TargetKey, Rows[Index - 1].TargetKey)))
		{
			OutError = TEXT("v2 plan assignment is invalid or duplicate");
			return false;
		}
		TArray<uint8> Encoded;
		Encoded.Add(Row.Family);
		Adr0033AppendCounted(Encoded, Row.TargetKey);
		Encoded.Append(Row.ProviderCandidateId.GetData(), Row.ProviderCandidateId.Num());
		Encoded.Append(Row.RepresentationRouteId.GetData(), Row.RepresentationRouteId.Num());
		Fields.Add(MoveTemp(Encoded));
	}
	TArray<FMattekarRepresentationPlanReasonV2> ReasonRows(Reasons);
	Algo::Sort(ReasonRows, [](const FMattekarRepresentationPlanReasonV2& Left,
		const FMattekarRepresentationPlanReasonV2& Right)
	{
		return Left.Family < Right.Family ||
			(Left.Family == Right.Family &&
				(Adr0033BytesLess(Left.TargetKey, Right.TargetKey) ||
					(Adr0033BytesEqual(Left.TargetKey, Right.TargetKey) && Left.Reason < Right.Reason)));
	});
	Fields.Add(Adr0033U32Bytes(static_cast<uint32>(ReasonRows.Num())));
	for (int32 Index = 0; Index < ReasonRows.Num(); ++Index)
	{
		const FMattekarRepresentationPlanReasonV2& Row = ReasonRows[Index];
		FString KeyError;
		if (Row.Family > 7 ||
			!FMattekarRenditionCatalog::ValidateCanonicalAssetKey(Row.TargetKey, KeyError) ||
			Row.Reason > static_cast<uint8>(
				EMattekarRepresentationFallbackReason::RuntimeSourceUnsupported) ||
			(Index > 0 && Row.Family == ReasonRows[Index - 1].Family &&
				Adr0033BytesEqual(Row.TargetKey, ReasonRows[Index - 1].TargetKey)))
		{
			OutError = TEXT("v2 plan reason is invalid or duplicate");
			return false;
		}
		TArray<uint8> Encoded;
		Encoded.Add(Row.Family);
		Adr0033AppendCounted(Encoded, Row.TargetKey);
		Encoded.Add(Row.Reason);
		Fields.Add(MoveTemp(Encoded));
	}
	if (!Adr0033CanonicalHash("MattekarPlanV2", Fields, OutPlanHash))
	{
		OutError = TEXT("v2 plan identity hash failed");
		return false;
	}
	return true;
}

bool FMattekarRepresentationPlannerV1::HashPlanChainV2(
	const TArrayView<const TArray<uint8>> PlanHashes,
	TArray<uint8>& OutPlanChainId,
	FString& OutError)
{
	OutPlanChainId.Reset();
	OutError.Reset();
	if (PlanHashes.IsEmpty() || PlanHashes.Num() > 6561)
	{
		OutError = TEXT("v2 fallback chain is empty or excessive");
		return false;
	}
	TArray<TArray<uint8>> Fields;
	Fields.Add(Adr0033U32Bytes(static_cast<uint32>(PlanHashes.Num())));
	for (int32 Index = 0; Index < PlanHashes.Num(); ++Index)
	{
		if (PlanHashes[Index].Num() != SHA256_DIGEST_LENGTH ||
			PlanHashes.Find(PlanHashes[Index]) != Index)
		{
			OutError = TEXT("v2 fallback chain contains a malformed or duplicate PlanHash");
			return false;
		}
		Fields.Add(PlanHashes[Index]);
	}
	if (!Adr0033CanonicalHash("MattekarPlanChainV2", Fields, OutPlanChainId))
	{
		OutError = TEXT("v2 plan-chain identity hash failed");
		return false;
	}
	return true;
}
