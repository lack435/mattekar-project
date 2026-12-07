#include "AcIconResolver.h"

#include "AcRuntimeContentCacheDomain.h" // UAcRuntimeContentCacheDomain, EAcRuntimeContentRequestFailure
#include "MattekarContentBootstrap.h"    // FMattekarContentBootstrap::GetSnapshot
#include "Engine/Texture2D.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Util/AcManifest.h"             // AcUtil::AcLooseArtifactPath
#include "AcBridgeLog.h"

void UAcIconResolver::Configure(UAcRuntimeContentCacheDomain* InCache, const TCHAR* ArchiveCliKey,
	const TCHAR* ArchiveFileName, const TCHAR* InLabel)
{
	RuntimeCache = InCache;
	Label = InLabel;
	bRuntimeReady = false;
	bProvenanceLocalSet = false;
	if (!RuntimeCache)
	{
		return;
	}
	FString ArchivePath;
	FString Override;
	// An explicit override is trusted as-mounted and never claims installed-set provenance.
	bool bOverride = false;
	if (FParse::Value(FCommandLine::Get(), ArchiveCliKey, Override) && !Override.IsEmpty())
	{
		ArchivePath = Override;
		bOverride = true;
	}
	else
	{
		ArchivePath = AcUtil::AcLooseArtifactPath(ArchiveFileName);
	}
	if (ArchivePath.IsEmpty())
	{
		return;
	}
	FString Error;
	uint64 BudgetBytes = RuntimeCache->GetStats().BudgetBytes;
	FString BudgetText;
	if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentBudgetBytes="), BudgetText))
	{
		BudgetBytes = FCString::Strtoui64(*BudgetText, nullptr, 10);
	}
	bRuntimeReady = RuntimeCache->ConfigureArchive(ArchivePath, BudgetBytes, Error);
	if (!bRuntimeReady)
	{
		UE_LOG(LogAcAssets, Warning,
			TEXT("ADR0033 %s-icon runtime archive rejected: %s"), *Label, *Error);
	}
	if (bRuntimeReady && !bOverride)
	{
		const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
		bProvenanceLocalSet = Snapshot.HasAcceptedLocal() &&
			Snapshot.FindLooseArtifact(*(FString(TEXT("AcAssets/")) + ArchiveFileName)) != nullptr;
	}
}

UTexture2D* UAcIconResolver::FindResidentTexture(uint32 IconDid)
{
	if (const TObjectPtr<UTexture2D>* Cached = TextureCache.Find(IconDid))
	{
		return *Cached;
	}
	// A resolved texture is pinned for the session and memoized.
	if (!bRuntimeReady || RuntimeCache == nullptr ||
		IconDid == 0 || FailedRuntime.Contains(IconDid))
	{
		return nullptr;
	}
	UTexture2D* Runtime = RuntimeCache->FindRuntimeTexture(IconDid);
	if (!Runtime)
	{
		return nullptr;
	}
	if (!RuntimePins.Contains(IconDid))
	{
		UTexture2D* Acquired = RuntimeCache->AcquireRuntimeTexture(IconDid);
		if (Acquired == Runtime)
		{
			RuntimePins.Add(IconDid);
		}
		else
		{
			if (Acquired != nullptr) { RuntimeCache->ReleaseRuntimeTexture(IconDid); }
			FailedRuntime.Add(IconDid);
			return nullptr;  // pin race: retry/fail dry; imported Classic is not a fallback
		}
	}
	TextureCache.Add(IconDid, Runtime);
	return Runtime;
}

UTexture2D* UAcIconResolver::ResolveTexture(uint32 IconDid, bool bForUI)
{
	if (UTexture2D* Resident = FindResidentTexture(IconDid))
	{
		return Resident;
	}
	// A pending worker build returns null WITHOUT caching so the next refresh retries; a typed
	// budget/construction failure is sticky. On any null the caller keeps an authored
	// higher-rendition plan, if one exists.
	if (!bRuntimeReady || RuntimeCache == nullptr ||
		IconDid == 0 || FailedRuntime.Contains(IconDid))
	{
		return nullptr;
	}
	EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
	FString RuntimeError;
	auto RecordTerminalFailure = [&]()
	{
		if (!RuntimeCache->GetRequestFailure(IconDid, 0, Failure, RuntimeError))
		{
			return false;
		}
		FailedRuntime.Add(IconDid);
		UE_LOG(LogAcAssets, Warning,
			TEXT("ADR0033 %s icon 0x%08X runtime resolve failed terminally: %s"), *Label, IconDid,
			*RuntimeError);
		return true;
	};
	if (RecordTerminalFailure())
	{
		return nullptr;
	}
	if (RuntimeCache->RequestRuntimeTexture(IconDid, 0, bForUI))
	{
		return nullptr;  // worker build in flight; retried on the next refresh (not cached)
	}
	// Enqueue can synchronously publish a typed failure. If it merely refused transiently (for
	// example, a full worker queue), leave the icon retryable. Archive loss or shutdown is terminal
	// for this configured route; the cache already logged its specific refusal, so make it sticky
	// without repeating that cache-level warning on every icon refresh.
	if (!RecordTerminalFailure() && !RuntimeCache->IsRequestRouteAvailable())
	{
		bRuntimeReady = false;
		FailedRuntime.Add(IconDid);
	}
	return nullptr;
}

UTexture2D* UAcIconResolver::ResolveTextureVariant(uint32 IconDid, uint32 Variant, bool bForUI)
{
	if (Variant == 0)
	{
		return ResolveTexture(IconDid, bForUI);
	}
	const uint64 Key = (static_cast<uint64>(Variant) << 32) | IconDid;
	if (const TObjectPtr<UTexture2D>* Cached = VariantTextureCache.Find(Key))
	{
		return *Cached;
	}
	if (!bRuntimeReady || RuntimeCache == nullptr || IconDid == 0 || VariantFailed.Contains(Key))
	{
		return nullptr;
	}
	if (UTexture2D* Runtime = RuntimeCache->FindRuntimeTexture(IconDid, Variant))
	{
		if (!VariantPins.Contains(Key))
		{
			UTexture2D* Acquired = RuntimeCache->AcquireRuntimeTexture(IconDid, Variant);
			if (Acquired == Runtime)
			{
				VariantPins.Add(Key);
			}
			else
			{
				if (Acquired != nullptr) { RuntimeCache->ReleaseRuntimeTexture(IconDid, Variant); }
				VariantFailed.Add(Key);
				return nullptr;
			}
		}
		VariantTextureCache.Add(Key, Runtime);
		return Runtime;
	}
	EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
	FString RuntimeError;
	if (RuntimeCache->GetRequestFailure(IconDid, Variant, Failure, RuntimeError))
	{
		VariantFailed.Add(Key);
		UE_LOG(LogAcAssets, Warning,
			TEXT("ADR0033 %s icon 0x%08X variant %u runtime resolve failed terminally: %s"), *Label,
			IconDid, Variant, *RuntimeError);
		return nullptr;
	}
	if (RuntimeCache->RequestRuntimeTexture(IconDid, Variant, bForUI))
	{
		return nullptr;  // worker build in flight; retried on the next call
	}
	if (RuntimeCache->GetRequestFailure(IconDid, Variant, Failure, RuntimeError))
	{
		VariantFailed.Add(Key);
		UE_LOG(LogAcAssets, Warning,
			TEXT("ADR0033 %s icon 0x%08X variant %u runtime resolve failed terminally: %s"), *Label,
			IconDid, Variant, *RuntimeError);
	}
	else if (!RuntimeCache->IsRequestRouteAvailable())
	{
		VariantFailed.Add(Key);
	}
	return nullptr;
}

uint64 UAcIconResolver::GetResidencyGeneration() const
{
	// The dedicated cache holds only this icon family's textures, so its commit count advances exactly
	// when a runtime icon becomes resident -- the signal the ActionBar / inventory needs to re-resolve.
	// A build that settles as a failure advances it too (#2334): a caller waiting on a missing record
	// (a spell's Reversed variant in a corpus from before it) re-resolves and takes its fallback.
	if (RuntimeCache == nullptr)
	{
		return 0;
	}
	const FAcRuntimeContentCacheStats Stats = RuntimeCache->GetStats();
	return Stats.CommitCount + Stats.LoadFailures + Stats.Rejections;
}

bool UAcIconResolver::IsBuilding() const
{
	if (RuntimeCache == nullptr)
	{
		return false;
	}
	const FAcRuntimeContentCacheStats Stats = RuntimeCache->GetStats();
	return Stats.QueuedCount > 0 || Stats.ActiveTasks > 0 || Stats.PreparedCount > 0;
}

bool UAcIconResolver::IsBuildPending(uint32 IconDid, uint32 Variant) const
{
	return RuntimeCache != nullptr && RuntimeCache->IsRequestPending(IconDid, Variant);
}

FString UAcIconResolver::DescribeBuild() const
{
	if (RuntimeCache == nullptr)
	{
		return TEXT("unconfigured");
	}
	const FAcRuntimeContentCacheStats Stats = RuntimeCache->GetStats();
	return FString::Printf(TEXT("queued=%d active=%d prepared=%d commits=%llu failures=%llu rejections=%llu "
		"resident=%d bytes=%llu budget=%llu evictions=%llu"),
		Stats.QueuedCount, Stats.ActiveTasks, Stats.PreparedCount, Stats.CommitCount, Stats.LoadFailures,
		Stats.Rejections, Stats.ResidentCount, Stats.ResidentBytes, Stats.BudgetBytes, Stats.Evictions);
}

void UAcIconResolver::Reset()
{
	// Release every pinned runtime texture back to the cache before dropping the session state, exactly
	// as the owning library's Deinitialize did.
	for (uint32 IconDid : RuntimePins)
	{
		if (RuntimeCache) { RuntimeCache->ReleaseRuntimeTexture(IconDid); }
	}
	for (uint64 Key : VariantPins)
	{
		if (RuntimeCache)
		{
			RuntimeCache->ReleaseRuntimeTexture(static_cast<uint32>(Key), static_cast<uint32>(Key >> 32));
		}
	}
	VariantPins.Reset();
	VariantFailed.Reset();
	VariantTextureCache.Reset();
	RuntimePins.Reset();
	FailedRuntime.Reset();
	TextureCache.Reset();
	RuntimeCache = nullptr;
	bRuntimeReady = false;
	bProvenanceLocalSet = false;
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcIconResolver::ResolveForProof(uint32 IconDid, bool& bOutRuntime, bool& bOutPending,
	bool& bOutBudgetFailure, UTexture2D*& OutRuntimeTexture)
{
	bOutRuntime = false;
	bOutPending = false;
	bOutBudgetFailure = false;
	OutRuntimeTexture = nullptr;
	// Start each drive from a clean per-icon state so the worker build is re-attempted every tick
	// until it lands (or fails), exactly as a fresh icon refresh would.
	TextureCache.Remove(IconDid);
	FailedRuntime.Remove(IconDid);
	if (RuntimePins.Contains(IconDid))
	{
		if (RuntimeCache != nullptr) { RuntimeCache->ReleaseRuntimeTexture(IconDid); }
		RuntimePins.Remove(IconDid);
	}
	UTexture2D* Runtime = ResolveTexture(IconDid);
	OutRuntimeTexture = Runtime;
	// ResolveTexture returns the pinned+memoized runtime texture, or null. A null with no typed
	// failure recorded is a build still in flight.
	bOutRuntime = Runtime != nullptr && RuntimePins.Contains(IconDid);
	bOutPending = Runtime == nullptr && !FailedRuntime.Contains(IconDid);
	// Distinguish the one-byte-budget retreat (BudgetPressure) from a missing-record/construction
	// failure, so the cooked-retreat gate arm proves the budget path specifically.
	if (Runtime == nullptr && RuntimeCache != nullptr)
	{
		EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
		FString FailureError;
		if (RuntimeCache->GetRequestFailure(IconDid, 0, Failure, FailureError))
		{
			bOutBudgetFailure = Failure == EAcRuntimeContentRequestFailure::BudgetPressure;
		}
	}
}
#endif
