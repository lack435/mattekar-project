#pragma once

// File-local staging record types for UAcPreWorldArtSubsystem's pre-world interface-art
// rendition pipeline. Extracted from AcPreWorldArt.cpp so the subsystem, its rendition
// participant (AcPreWorldArtParticipants.*), and the automation tests (AcPreWorldArtTests.cpp)
// share one definition instead of duplicating file-local structs across translation units.
// These are plain aggregate records with no invariants -- public members are intentional.

#include "CoreMinimal.h"
#include "MattekarRenditionSubsystem.h" // FMattekarRenditionPrepareContext (value member)
#include "Engine/StreamableManager.h"   // FStreamableManager, FStreamableHandle
#include "UObject/SoftObjectPath.h"     // FSoftObjectPath
#include "UObject/StrongObjectPtr.h"    // TStrongObjectPtr

class UTexture2D;
class UMattekarRenditionSubsystem;
class FAcPreWorldArtRenditionParticipant;

struct FAcPreWorldArtPlan
{
	FString PointerHash;
	uint64 ResidentKey = 0;
	FSoftObjectPath PrimaryPath;
	TArray<FSoftObjectPath> Paths;
	TArray<FString> ExpectedClasses;
	TArray<bool> Required;
	FString CandidateIdentity;
	uint64 CatalogEpoch = 1;
	bool bCatalogCandidate = false;
};

struct FAcPreWorldArtPendingLoad
{
	FAcPreWorldArtPlan Plan;
	int32 AttemptIndex = 0;
	TSharedPtr<FStreamableHandle> Handle;
};

struct FAcPreWorldArtPrepared
{
	TMap<uint64, UTexture2D*> Textures;
	TMap<uint64, FString> CandidateIdentities;
	TMap<uint64, uint64> CatalogEpochs;
	TArray<TStrongObjectPtr<UTexture2D>> StrongTextures;
	TSharedPtr<FStreamableHandle> LoadHandle;
};

struct FAcPreWorldArtPrepareOperation
{
	FMattekarRenditionPrepareContext Context;
	TArray<FAcPreWorldArtPlan> Plans;
	TArray<FSoftObjectPath> AllPaths;
	TSharedPtr<FStreamableHandle> LoadHandle;
};

struct FAcPreWorldArtState
{
	TWeakObjectPtr<UMattekarRenditionSubsystem> Rendition;
	FStreamableManager StreamableManager;
	TMap<FString, uint64> ResidentKeysByHash;
	TMap<uint64, FString> HashesByResidentKey;
	// Raw lookup pointers are mirrored by StrongTextures. Every LoadedTextures
	// mutation must rebuild that owning array before yielding or broadcasting.
	TMap<FString, UTexture2D*> LoadedTextures;
	TMap<FString, FString> LoadedCandidateIdentities;
	TMap<FString, uint64> LoadedCatalogEpochs;
	TMap<FString, TSharedPtr<FStreamableHandle>> LoadedHandles;
	TMap<FString, FAcPreWorldArtPendingLoad> PendingLoads;
	TMap<FString, TSet<FString>> FailedCandidateIdentities;
	uint64 FailedCatalogEpoch = 0;
	uint64 ObservedCatalogEpoch = 0;
	TArray<TStrongObjectPtr<UTexture2D>> StrongTextures;
	TSharedPtr<FAcPreWorldArtRenditionParticipant> Participant;
	uint64 Generation = 1;
};
