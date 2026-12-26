#include "MattekarRenditionCatalog.h"
#include "MattekarRenditionCatalogUtilities.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#if !defined(MATTEKAR_BOOTSTRAP_PARSER_ONLY)
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"
#include "UObject/Object.h"
#endif

#if !defined(MATTEKAR_BOOTSTRAP_PARSER_ONLY)
EMattekarRenditionCachePressure FMattekarRenditionCachePolicy::CheckAdmission(
	const FMattekarRenditionCacheUsage& Usage,
	const FMattekarRenditionCacheUsage& Addition,
	const FMattekarRenditionCacheBudget& Budget)
{
	auto Exceeds = [](uint64 Current, uint64 Added, uint64 Limit)
	{
		return Current > Limit || Added > Limit - Current;
	};
	if (Exceeds(Usage.Entries, Addition.Entries, Budget.Entries))
	{
		return EMattekarRenditionCachePressure::EntryLimit;
	}
	if (Exceeds(Usage.StrongReferenceBytes, Addition.StrongReferenceBytes,
			Budget.StrongReferenceBytes))
	{
		return EMattekarRenditionCachePressure::StrongReferenceByteLimit;
	}
	if (Exceeds(Usage.PendingLoads, Addition.PendingLoads, Budget.PendingLoads))
	{
		return EMattekarRenditionCachePressure::PendingLoadLimit;
	}
	if (Exceeds(Usage.NegativeEntries, Addition.NegativeEntries, Budget.NegativeEntries))
	{
		return EMattekarRenditionCachePressure::NegativeEntryLimit;
	}
	return EMattekarRenditionCachePressure::None;
}

uint64 FMattekarRenditionCachePolicy::BoundedEvictionCount(
	uint64 CurrentEntries, uint64 TargetEntries,
	const FMattekarRenditionCacheBudget& Budget)
{
	return CurrentEntries > TargetEntries
		? FMath::Min(CurrentEntries - TargetEntries, Budget.EvictionsPerPass) : 0;
}

bool FMattekarRenditionCachePolicy::IsReusable(
	const FString& CachedCandidateIdentity, uint64 CachedCatalogEpoch,
	const FString& PlannedCandidateIdentity, uint64 PlannedCatalogEpoch)
{
	return CachedCandidateIdentity == PlannedCandidateIdentity &&
		CachedCatalogEpoch == PlannedCatalogEpoch;
}

uint64 FMattekarRenditionCachePolicy::EstimateTriangleMeshBytes(const Chaos::FTriangleMeshImplicitObject& Triangles)
{
	constexpr uint64 BytesPerVertex = 16;
	constexpr uint64 BytesPerTriangle = 80;
	return Triangles.Particles().Size() * BytesPerVertex + Triangles.Elements().GetNumTriangles() * BytesPerTriangle;
}

static uint64 EstimateStaticMeshBytes(const UStaticMesh& Mesh)
{
	// The object itself, its material slots and its simple collision are small beside these.
	constexpr uint64 ObjectBytes = 4096;
	FResourceSizeEx Size(EResourceSizeMode::EstimatedTotal);
	if (const FStaticMeshRenderData* RenderData = Mesh.GetRenderData()) { RenderData->GetResourceSizeEx(Size); }
	uint64 TriangleBytes = 0;
	const UBodySetup* Body = Mesh.GetBodySetup();
	if (Body && !Body->bSharedCookedData)
	{
		for (const Chaos::FTriangleMeshImplicitObjectPtr& Triangles : Body->TriMeshGeometries)
		{
			if (Triangles) { TriangleBytes += FMattekarRenditionCachePolicy::EstimateTriangleMeshBytes(*Triangles); }
		}
	}
	return ObjectBytes + Size.GetTotalMemoryBytes() + TriangleBytes;
}

uint64 FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(UObject* Object)
{
	if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Object)) { return EstimateStaticMeshBytes(*Mesh); }
	return Object ? Object->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal) : 0;
}
#endif

int32 FMattekarRenditionAuthorityPolicySummary::EvaluateProvider(
	TArrayView<const uint8> TargetKey, uint8 Family, uint8 Rendition,
	uint8 ProviderRole, bool bAllowDevelopmentPreview) const
{
	if (TargetKey.Num() < 4 || TargetKey[0] != 1 || TargetKey[1] != 0 ||
		TargetKey[2] > 5 || TargetKey[3] > 12 || Family > 7 || Rendition > 2 ||
		ProviderRole > 2 || (ProviderRole == 2 && !bAllowDevelopmentPreview))
	{
		return -1;
	}
	TOptional<EMattekarRenditionAuthorityMode> Mode;
	for (const FMattekarRenditionAuthorityExact& Exact : ExactOverrides)
	{
		if (Exact.TargetKey.Num() == TargetKey.Num() &&
			FMemory::Memcmp(Exact.TargetKey.GetData(), TargetKey.GetData(), TargetKey.Num()) == 0 &&
			Exact.Family == Family &&
			Exact.Rendition == Rendition)
		{
			Mode = Exact.Mode;
			break;
		}
	}
	if (!Mode.IsSet())
	{
		for (const FMattekarRenditionAuthorityScope& Scope : ScopeDefaults)
		{
			if (Scope.Namespace == TargetKey[2] && Scope.Family == Family &&
				Scope.Rendition == Rendition &&
				(!Scope.bHasKind || Scope.Kind == TargetKey[3]))
			{
				Mode = Scope.Mode;
				break;
			}
		}
	}
	if (!Mode.IsSet())
	{
		if (TargetKey[2] <= 4 && Rendition == 0)
		{
			Mode = EMattekarRenditionAuthorityMode::LocalOnly;
		}
		else if (TargetKey[2] == 5)
		{
			Mode = EMattekarRenditionAuthorityMode::BaseOnly;
		}
		else
		{
			return -1;
		}
	}
	switch (Mode.GetValue())
	{
	case EMattekarRenditionAuthorityMode::BaseOnly:
		return ProviderRole == 0 ? 1 : -1;
	case EMattekarRenditionAuthorityMode::LocalOnly:
		return ProviderRole == 1 ? 1 : -1;
	case EMattekarRenditionAuthorityMode::PreferBaseAllowLocal:
		return ProviderRole == 0 ? 1 : ProviderRole == 1 ? 0 : -1;
	case EMattekarRenditionAuthorityMode::PreferLocalAllowBase:
		return ProviderRole == 1 ? 1 : ProviderRole == 0 ? 0 : -1;
	case EMattekarRenditionAuthorityMode::DevelopmentOnly:
		return ProviderRole == 2 ? 1 : -1;
	case EMattekarRenditionAuthorityMode::PreferDevelopmentAllowBase:
		return ProviderRole == 2 ? 1 : ProviderRole == 0 ? 0 : -1;
	case EMattekarRenditionAuthorityMode::PreferDevelopmentAllowLocal:
		return ProviderRole == 2 ? 1 : ProviderRole == 1 ? 0 : -1;
	default:
		return -1;
	}
}
