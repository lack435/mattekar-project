#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"

/**
 * One store's file write on a worker, so the frame does not wait for the disk (#9438). A store has at most one running,
 * which keeps its writes in order. The write must own everything it reads (a copy of the store's data). Game thread only.
 */
class FAcBackgroundSave
{
public:
	struct FResult
	{
		bool bSaved = false;
		/** Why it did not save, or what else went wrong. */
		FString Diagnostic;
	};

	FAcBackgroundSave() = default;
	FAcBackgroundSave(FAcBackgroundSave&&) = default;
	FAcBackgroundSave& operator=(FAcBackgroundSave&&) = default;
	FAcBackgroundSave(const FAcBackgroundSave&) = delete;
	FAcBackgroundSave& operator=(const FAcBackgroundSave&) = delete;

	/** Starts Write; the last one's result must have been taken. */
	void Start(TUniqueFunction<FResult()>&& Write);
	/** Whether a write was started whose result is not taken yet. Until then its data does not count as saved. */
	bool IsPending() const { return Task.IsValid(); }
	/** The write's result, once: unset while it runs (bWait waits for it) and when none was started. */
	TOptional<FResult> Take(bool bWait);

private:
	UE::Tasks::TTask<FResult> Task;
};
