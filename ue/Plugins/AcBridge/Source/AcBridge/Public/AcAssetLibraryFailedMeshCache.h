#pragma once

// Encapsulates UAcAssetLibrary's setup-mesh negative (failed-representation) cache: the catalog
// candidates and the runtime routes plus their fallback reasons that failed to resolve at a given
// catalog epoch. It owns two invariants the domain previously maintained by hand across several
// methods:
//   1. the runtime route ids and their fallback reasons stay in lockstep (identical key sets), and
//   2. a catalog-epoch change clears the whole cache before anything new is recorded.
// It is bounded by the rendition negative-entry budget, evicting one entry under pressure. All
// mutation goes through the record/reset/evict/prune members so those invariants hold; the reads
// are const accessors for the resolve path and the domain's automation tests.

// This is a Public header, so it cannot include MattekarRendition (a private dependency of the
// module); EMattekarRepresentationFallbackReason is only stored and passed here (never a named
// enumerator), so a forward declaration of its fixed-underlying-type enum suffices. The .cpp
// includes the full MattekarRendition headers for the record/evict budget policy.
#include "Containers/Map.h"          // TMap
#include "Containers/Set.h"          // TSet
#include "Containers/UnrealString.h" // FString
#include "Templates/Function.h"      // TFunctionRef

enum class EMattekarRepresentationFallbackReason : uint8;

class FAcFailedSetupMeshCache
{
public:
	uint64 Epoch() const { return CatalogEpoch; }

	// Clear the whole cache and adopt InCatalogEpoch as the current epoch.
	void ResetForEpoch(uint64 InCatalogEpoch);

	// Total negative entries across candidates and runtime routes.
	uint64 Count() const;

	// Evict one negative entry under budget pressure, preferring a key other than ProtectedKey.
	bool EvictOne(const FString& ProtectedKey);

	// Record a failed catalog candidate / runtime route. Each first resets the cache if
	// InCatalogEpoch differs from the current epoch, then admits under the negative budget.
	void RecordCatalogCandidate(const FString& SemanticKey, const FString& CandidateIdentity,
		uint64 InCatalogEpoch);
	void RecordRuntimeRoute(const FString& SemanticKey, const FString& RouteId,
		EMattekarRepresentationFallbackReason Reason, uint64 InCatalogEpoch);

	// Read accessors used by the setup-mesh resolve path.
	bool HasRuntimeRoute(const FString& SemanticKey) const
	{
		return RuntimeRouteIds.Contains(SemanticKey);
	}
	const TSet<FString>* FindCandidateIdentities(const FString& SemanticKey) const
	{
		return CandidateIdentities.Find(SemanticKey);
	}
	const TSet<FString>* FindRuntimeRouteIds(const FString& SemanticKey) const
	{
		return RuntimeRouteIds.Find(SemanticKey);
	}
	EMattekarRepresentationFallbackReason FindRuntimeReason(const FString& SemanticKey) const
	{
		return RuntimeReasons.FindRef(SemanticKey);
	}

	// Reconcile: drop every entry whose key is no longer active. Prunes all three maps with one
	// predicate, so the route/reason lockstep is preserved.
	void PruneWhere(TFunctionRef<bool(const FString&)> IsInactive);

	// Query counts (also read by the domain's automation tests).
	uint64 CountCandidateIdentities() const;
	int32 RuntimeRouteKeyCount() const { return RuntimeRouteIds.Num(); }
	int32 RuntimeReasonCount() const { return RuntimeReasons.Num(); }

private:
	TMap<FString, TSet<FString>> CandidateIdentities;
	TMap<FString, TSet<FString>> RuntimeRouteIds;
	TMap<FString, EMattekarRepresentationFallbackReason> RuntimeReasons;
	uint64 CatalogEpoch = 0;
};
