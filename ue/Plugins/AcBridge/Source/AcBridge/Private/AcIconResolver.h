#pragma once

#include "UObject/Object.h"
#include "AcIconResolver.generated.h"

class UAcRuntimeContentCacheDomain;
class UTexture2D;

// One runtime UI-icon resolver (ADR 0033 P3 Interface Art). Resolves a UI icon texture by AC icon
// DID from a dedicated runtime content cache: a direct by-key texture route (standalone ACTX textures
// keyed by icon DID), pinning + memoizing a resolved texture for the session, returning null while a
// worker build is in flight (retried on the next refresh, not cached), and failing closed (sticky) to
// the caller's cooked soft-path plan on a typed budget/construction failure.
//
// UAcAssetLibrary owns two instances -- one for spell icons, one for item icons -- so the spell/item
// paths, formerly duplicated method-for-method, share this single implementation parameterized only
// by cache, archive, and log label.
UCLASS()
class UAcIconResolver : public UObject
{
	GENERATED_BODY()

public:
	// Open the icon ACTX corpus on the dedicated cache (called from UAcAssetLibrary::Initialize).
	// ArchiveCliKey overrides the default loose ArchiveFileName; an explicit override is trusted
	// as-mounted and never claims installed-set provenance. The resolve branch is taken only after
	// this succeeds. Opening reads only the archive header and index; each icon record is verified
	// when it is read (FAcRuntimeContentArchive).
	void Configure(UAcRuntimeContentCacheDomain* InCache, const TCHAR* ArchiveCliKey,
		const TCHAR* ArchiveFileName, const TCHAR* InLabel);

	// Resolve the runtime icon texture for IconDid, or null to keep the cooked plan (pending build or
	// sticky failure). Pins + memoizes on success.
	UTexture2D* ResolveTexture(uint32 IconDid, bool bForUI = true);
	// The same texture only if it is already resident (pinned + memoized as above); never asks for a
	// build, so a caller that wants it only as a stand-in queues no work it will throw away (#3560).
	UTexture2D* FindResidentTexture(uint32 IconDid);
	// Same contract for a non-zero corpus variant of a DID (issue #1468: the celestial corpus keys
	// Alb'arel's additive glow surface as (gfx_id, 1)). Kept on its own (DID, variant) keyed state so
	// the variant-0 icon path and its IsRuntimeFailed / proof contracts are untouched.
	UTexture2D* ResolveTextureVariant(uint32 IconDid, uint32 Variant, bool bForUI = true);

	// Commit count of the dedicated cache -- advances exactly when a runtime icon becomes resident,
	// the signal the ActionBar / inventory needs to re-resolve.
	uint64 GetResidencyGeneration() const;
	// A build is queued, running or prepared on the dedicated cache: an icon asked for may still land.
	bool IsBuilding() const;
	// A build of this (DID, variant) is queued, running or prepared: what it builds may still land.
	bool IsBuildPending(uint32 IconDid, uint32 Variant = 0) const;
	// The dedicated cache's build queue and residency counters, as key=value pairs.
	FString DescribeBuild() const;

	bool IsRuntimeReady() const { return bRuntimeReady; }

	bool IsRuntimeFailed(uint32 IconDid) const { return FailedRuntime.Contains(IconDid); }
	bool IsVariantPending(uint32 SourceId, uint32 Variant) const
	{
		return bRuntimeReady && (Variant == 0 ? !FailedRuntime.Contains(SourceId)
			: !VariantFailed.Contains((static_cast<uint64>(Variant) << 32) | SourceId));
	}

	bool IsRuntimeProvenanceLocalSet() const { return bProvenanceLocalSet; }

	// Drop all per-session icon state (Deinitialize).
	void Reset();

#if WITH_DEV_AUTOMATION_TESTS
	// Drive one icon from a clean per-icon state and report what happened, so a proof can re-attempt
	// the worker build every tick until it lands (or fails): bOutRuntime = resolved+pinned from the
	// cache; bOutPending = null with no typed failure (build in flight); bOutBudgetFailure = the
	// one-byte-budget retreat specifically, distinct from a missing-record/construction failure.
	void ResolveForProof(uint32 IconDid, bool& bOutRuntime, bool& bOutPending,
		bool& bOutBudgetFailure, UTexture2D*& OutRuntimeTexture);
#endif

private:
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeCache = nullptr;

	// Memoized resolved textures (kept alive for the session; a UPROPERTY so the runtime textures are
	// GC-rooted exactly as they were on the owning library).
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UTexture2D>> TextureCache;

	TSet<uint32> RuntimePins;
	TSet<uint32> FailedRuntime;
	// Non-zero variants (ResolveTextureVariant): key = Variant << 32 | DID.
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<UTexture2D>> VariantTextureCache;
	TSet<uint64> VariantPins;
	TSet<uint64> VariantFailed;
	bool bRuntimeReady = false;
	bool bProvenanceLocalSet = false;
	FString Label;
};
