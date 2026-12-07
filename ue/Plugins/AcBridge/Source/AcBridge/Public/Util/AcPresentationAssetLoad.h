#pragma once

#include "Engine/StreamableManager.h"
#include "UObject/SoftObjectPath.h"

// A decoration owns one request until its identity/lifetime ends. No callback
// can attach stale parts to a recycled actor. A failed load is terminal too;
// the caller's lookup-only attachment retains the original presentation.
class FAcPresentationAssetLoad
{
public:
	~FAcPresentationAssetLoad() { Reset(); }
	bool IsRequested() const { return bRequested; }
	void Request(const TArray<FSoftObjectPath>& Paths);
	bool IsComplete() const;
	void Reset();
	/** Cancels every active in-flight FAcPresentationAssetLoad handle (component- and domain-owned) before PIE FlushAsyncLoading (#7359). */
	static void CancelAllActive();

private:
	friend class FAcPresentationAssetLoadTest;
	bool bRequested = false;
	TSharedPtr<FStreamableHandle> Handle;
};
