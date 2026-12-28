#pragma once

#include "CoreMinimal.h"

enum class EMattekarLocalBootstrapState : uint8
{
	NoLocalContent,
	LegacyClassicNeedsMigration,
	Mounted,
	ActivePointerRecovered,
	ActiveMountFailedRolledBack,
	RepairRequired,
	// A zero-container (cookless) Local set was accepted: no pak is mounted; the loose
	// corpora are leased and served from the set root (ADR 0033 zero-cook).
	AcceptedCookless,
};

/** One loose member of the already hash-validated immutable Local install set. */
struct MATTEKARCONTENTBOOTSTRAP_API FMattekarLocalLooseArtifactSnapshot
{
	FString SetRelativePath;
	uint64 Bytes = 0;
	FString Sha256;
};

struct MATTEKARCONTENTBOOTSTRAP_API FMattekarLocalBootstrapSnapshot
{
	EMattekarLocalBootstrapState State = EMattekarLocalBootstrapState::NoLocalContent;
	FString LocalRoot;
	FString SetRoot;
	FString PackId;
	FString ContentId;
	uint64 CommitGeneration = 0;
	FString Diagnostic;
	TArray<FMattekarLocalLooseArtifactSnapshot> LooseArtifacts;
	// Cooked container count of the ACCEPTED install (0 for a zero-cook set). Populated for every
	// accepted/recovery state from the actual install record, so cookless can be judged by container
	// count rather than the state enum -- the AcceptedCookless enum only covers a fresh cookless accept,
	// not a recovered zero-container backup (which publishes ActivePointerRecovered / -RolledBack).
	int32 AcceptedContainerCount = 0;

	bool HasAcceptedLocal() const
	{
		return State == EMattekarLocalBootstrapState::Mounted ||
			State == EMattekarLocalBootstrapState::AcceptedCookless ||
			State == EMattekarLocalBootstrapState::ActivePointerRecovered ||
			State == EMattekarLocalBootstrapState::ActiveMountFailedRolledBack;
	}

	// True for a zero-container (cookless / zero-cook) accepted Local set -- whether freshly accepted
	// (AcceptedCookless) or recovered from a zero-container backup (ActivePointerRecovered /
	// ActiveMountFailedRolledBack). This is the correct predicate for "no cooked pak exists," robust
	// across recovery, unlike a bare State == AcceptedCookless check.
	bool IsCookless() const
	{
		return HasAcceptedLocal() && AcceptedContainerCount == 0;
	}

	const FMattekarLocalLooseArtifactSnapshot* FindLooseArtifact(
		const FString& SetRelativePath) const
	{
		return LooseArtifacts.FindByPredicate(
			[&SetRelativePath](const FMattekarLocalLooseArtifactSnapshot& Artifact)
			{
				return Artifact.SetRelativePath.Equals(
					SetRelativePath, ESearchCase::CaseSensitive);
			});
	}
};

class MATTEKARCONTENTBOOTSTRAP_API FMattekarContentBootstrap
{
public:
	static const FMattekarLocalBootstrapSnapshot& GetSnapshot();
	// Select a prepared zero-container Local set on the game thread after DDD negotiation. IsEarlierSlotUsable is
	// asked about a slot (its root folder) prepared before the server's latest records.
	static bool SelectSessionSource(const FString& DatDirectory, const FString& OverlayDirectory,
		const TFunction<bool(const FString&)>& IsEarlierSlotUsable, bool& bOutChanged, FString& OutError);
	// Return the prepared base slot key without changing the selected Local set.
	static FString FindPreparedBaseSourceKey(const FString& DatDirectory, bool& bOutHasSourceIndex);
	/** Installed Base/Local root: always the project Content tree, shared by editor and packaged
	 *  player (issue #1008 removed the private editor content root). */
	static FString GetInstalledContentRoot();
	/** True for an editor booting an accepted zero-container (cookless) Local set; derived purely
	 *  from the snapshot, not a launch flag (issue #1008). */
	static bool IsCooklessFirstEditorLaunch();
	static FString ResolveLooseArtifact(const TCHAR* RelativeName);
	/** Read one accepted immutable Local artifact and re-bind its recorded size/hash. */
	static bool LoadLooseArtifact(
		const FMattekarLocalBootstrapSnapshot& SelectedSnapshot,
		const TCHAR* RelativeName,
		uint64 MaximumBytes,
		TArray<uint8>& OutBytes,
		FString& OutError);
#if WITH_DEV_AUTOMATION_TESTS
	/** Opens Path as a lease lock file and takes then drops its exclusive lock (#9058). */
	static bool OpenLeaseFileForTesting(const FString& Path, FString& OutError);
	/** Worker-safe direct seam for the accepted-byte loader's containment/hash checks. */
	static bool LoadLooseArtifactForTesting(
		const FString& Path,
		uint64 ExpectedBytes,
		const FString& ExpectedSha256,
		uint64 MaximumBytes,
		TArray<uint8>& OutBytes,
		FString& OutError);
#endif
};
