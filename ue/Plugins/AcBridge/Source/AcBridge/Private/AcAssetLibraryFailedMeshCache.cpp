#include "AcAssetLibraryFailedMeshCache.h"

#include "AcAssetLibraryUtilities.h"  // CountFailedCandidateIdentities, EvictFailedCandidateIdentity, EvictFailedRuntimeRoute
#include "MattekarRenditionCatalog.h" // FMattekarRenditionCacheUsage/Policy/Pressure
#include "AcBridgeLog.h"

void FAcFailedSetupMeshCache::ResetForEpoch(uint64 InCatalogEpoch)
{
	CatalogEpoch = InCatalogEpoch;
	CandidateIdentities.Reset();
	RuntimeRouteIds.Reset();
	RuntimeReasons.Reset();
}

uint64 FAcFailedSetupMeshCache::Count() const
{
	return AcAssetLibraryPrivate::CountFailedCandidateIdentities(CandidateIdentities) +
		AcAssetLibraryPrivate::CountFailedCandidateIdentities(RuntimeRouteIds);
}

uint64 FAcFailedSetupMeshCache::CountCandidateIdentities() const
{
	return AcAssetLibraryPrivate::CountFailedCandidateIdentities(CandidateIdentities);
}

bool FAcFailedSetupMeshCache::EvictOne(const FString& ProtectedKey)
{
	return AcAssetLibraryPrivate::EvictFailedCandidateIdentity(CandidateIdentities, ProtectedKey) ||
		AcAssetLibraryPrivate::EvictFailedRuntimeRoute(
			RuntimeRouteIds, RuntimeReasons, ProtectedKey);
}

void FAcFailedSetupMeshCache::RecordCatalogCandidate(
	const FString& SemanticKey,
	const FString& CandidateIdentity,
	uint64 InCatalogEpoch)
{
	if (CatalogEpoch != InCatalogEpoch)
	{
		ResetForEpoch(InCatalogEpoch);
	}
	FMattekarRenditionCacheUsage Usage;
	Usage.NegativeEntries = Count();
	FMattekarRenditionCacheUsage Addition;
	const TSet<FString>* Existing = CandidateIdentities.Find(SemanticKey);
	Addition.NegativeEntries = Existing && Existing->Contains(CandidateIdentity) ? 0 : 1;
	if (FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition) ==
		EMattekarRenditionCachePressure::NegativeEntryLimit)
	{
		EvictOne(SemanticKey);
		UE_LOG(LogAcAssets, Display,
			TEXT("Setup meshes: evicted one negative rendition entry under cache pressure"));
	}
	CandidateIdentities.FindOrAdd(SemanticKey).Add(CandidateIdentity);
}

void FAcFailedSetupMeshCache::RecordRuntimeRoute(
	const FString& SemanticKey,
	const FString& RouteId,
	EMattekarRepresentationFallbackReason Reason,
	uint64 InCatalogEpoch)
{
	if (CatalogEpoch != InCatalogEpoch)
	{
		ResetForEpoch(InCatalogEpoch);
	}
	if (!RouteId.IsEmpty())
	{
		FMattekarRenditionCacheUsage Usage;
		Usage.NegativeEntries = Count();
		FMattekarRenditionCacheUsage Addition;
		const TSet<FString>* Existing = RuntimeRouteIds.Find(SemanticKey);
		Addition.NegativeEntries = Existing && Existing->Contains(RouteId) ? 0 : 1;
		if (FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition) ==
			EMattekarRenditionCachePressure::NegativeEntryLimit)
		{
			EvictOne(SemanticKey);
			UE_LOG(LogAcAssets, Display,
				TEXT("Setup meshes: evicted one negative rendition entry under cache pressure"));
		}
		RuntimeRouteIds.FindOrAdd(SemanticKey).Add(RouteId);
		RuntimeReasons.Add(SemanticKey, Reason);
	}
}

void FAcFailedSetupMeshCache::PruneWhere(TFunctionRef<bool(const FString&)> IsInactive)
{
	auto PruneMap = [&IsInactive](auto& Map)
	{
		for (auto Iterator = Map.CreateIterator(); Iterator; ++Iterator)
		{
			if (IsInactive(Iterator.Key()))
			{
				Iterator.RemoveCurrent();
			}
		}
	};
	PruneMap(CandidateIdentities);
	PruneMap(RuntimeRouteIds);
	PruneMap(RuntimeReasons);
}
