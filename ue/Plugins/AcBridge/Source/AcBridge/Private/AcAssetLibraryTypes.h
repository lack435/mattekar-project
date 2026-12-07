#pragma once

// File-local plan/operation/staging record types for UAcAssetLibrary's mesh rendition
// pipeline. Extracted from AcAssetLibrary.cpp so the domain, its rendition participants
// (AcAssetLibraryRenditionParticipants.*), and the automation tests (AcAssetLibraryTests.cpp)
// share one definition instead of duplicating file-local structs across translation units.
// These are plain aggregate records with no invariants -- public members are intentional.

#include "AcAssetLibrary.h"            // EAcSetupMeshPlanSource, FSoftObjectPath, FStreamableHandle
#include "MattekarRenditionSubsystem.h" // FMattekarRenditionPrepareContext, FMattekarRenditionPreparedHandle
#include "UObject/StrongObjectPtr.h"
#include "Templates/Function.h"

class UStaticMesh;

// Setup-mesh async load in flight: the requested plan (keys + paths + per-candidate metadata)
// and the callbacks fired when the streamable handle resolves.
struct FAcStaticMeshLoadOperation
{
	FMattekarRenditionPrepareContext Context;
	TArray<FString> SemanticKeys;
	TArray<FSoftObjectPath> Paths;
	TArray<FSoftObjectPath> CookedPaths;
	TArray<FString> CandidateIdentities;
	TArray<uint64> CatalogEpochs;
	TArray<EAcSetupMeshPlanSource> Sources;
	TArray<uint32> RuntimeSourceIds;
	// Parallel to RuntimeSourceIds: the wield placement mesh variant (issue #1515), 0 = canonical.
	TArray<uint32> RuntimeVariants;
	TArray<FString> RuntimeRouteIds;
	TSharedPtr<FStreamableHandle> LoadHandle;
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready;
	TFunction<void(FName)> Failed;
};

// Setup meshes that finished loading and are staged for commit into the resident map.
struct FAcPreparedStaticMeshes
{
	TMap<FString, UStaticMesh*> Meshes;
	TMap<FString, uint64> ChargeBytes;
	TArray<TStrongObjectPtr<UStaticMesh>> StrongMeshes;
	TMap<FString, FString> CandidateIdentities;
	TMap<FString, uint64> CatalogEpochs;
	TMap<FString, uint32> RuntimeSourceIds;
	// Keyed like RuntimeSourceIds (by semantic key): the wield placement mesh variant (issue #1515),
	// 0 = canonical. Paired with the source id in every acquire/release so a wield-posed mesh binds.
	TMap<FString, uint32> RuntimeVariants;
	TSharedPtr<FStreamableHandle> LoadHandle;
};

// One resident target in a contextual (landblock/envcell) mesh plan, with its optional bundle.
struct FAcContextualMeshPlanEntry
{
	uint64 ResidentKey = 0;
	FSoftObjectPath PrimaryPath;
	TArray<FSoftObjectPath> BundlePaths;
	TArray<FString> BundleExpectedClasses;
	TArray<bool> BundleRequired;
	FString CandidateIdentity;
	uint64 CatalogEpoch = 0;
	bool bCatalogCandidate = false;
};

// Contextual-mesh async load in flight.
struct FAcContextualMeshLoadOperation
{
	FMattekarRenditionPrepareContext Context;
	TArray<FAcContextualMeshPlanEntry> Entries;
	TArray<FSoftObjectPath> AllPaths;
	TSharedPtr<FStreamableHandle> LoadHandle;
};

// Contextual meshes that finished loading and are staged for commit.
struct FAcPreparedContextualMeshes
{
	TMap<uint64, UStaticMesh*> Meshes;
	TMap<uint64, FString> CandidateIdentities;
	TMap<uint64, uint64> CatalogEpochs;
	TSharedPtr<FStreamableHandle> LoadHandle;
};
