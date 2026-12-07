#pragma once

#include "CoreMinimal.h"

class UWorld;

#if WITH_DEV_AUTOMATION_TESTS
/** Run the DAT-independent ACARCH01 runtime reader proof in the AcBridge runtime module. */
ACBRIDGE_API bool RunAcRuntimeContentArchiveProof(FString& OutResult);

/** Load one ACTX record, create a transient texture, and bind the cooked override master. */
ACBRIDGE_API bool RunAcRuntimeTextureProof(
	const FString& ArchivePath, uint32 SourceId, FString& OutResult,
	UWorld* World = nullptr, const FString* ReferenceBgraPath = nullptr);

/**
 * Load one ACSM record and fast-build a transient UStaticMesh. World is the game world that
 * owns the mesh (the packaged proof passes the viewport world); nullptr is the ownerless
 * editor-console form.
 */
ACBRIDGE_API bool RunAcRuntimeStaticMeshProof(
	const FString& ArchivePath, uint32 SourceId, FString& OutResult,
	const FString* CookedAssetPath = nullptr, UWorld* World = nullptr);

/** Load one ACSM plus its ACMB/ACTX dependencies and bind one real MID per surface section. */
ACBRIDGE_API bool RunAcRuntimeBoundStaticMeshProof(
	const FString& ArchivePath, uint32 SourceId, FString& OutResult,
	UWorld* World = nullptr);

/** Decode a rigid part rig and cycle, build its transient part meshes, and evaluate authored poses. */
ACBRIDGE_API bool RunAcRuntimeRigidAnimationProof(
	const FString& ArchivePath, uint32 SetupId, uint32 MotionKey, FString& OutResult,
	UWorld* World = nullptr);

/** Decode one ACWV record, build a transient runtime wave, and prove re-triggerable PCM playback. */
ACBRIDGE_API bool RunAcRuntimeSoundProof(
	const FString& ArchivePath, uint32 SourceId, FString& OutResult);
#endif
