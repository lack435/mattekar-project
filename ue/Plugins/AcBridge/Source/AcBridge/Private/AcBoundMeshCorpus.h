#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class FAcRuntimeContentArchive;

/**
 * The selected content slot's bound-mesh corpus (runtime-bound-mesh-corpus.accontent), opened once and shared by the
 * Setup part tables and the item replacements. Game thread only; a worker keeps the archive it was handed.
 */
namespace AcBoundMeshCorpus
{
	/** The open corpus, or null when the slot has none (not looked for again until Reload). */
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Get();
	/** Another slot was selected (UAcBridgeSubsystem::SelectSessionContent): let this one go, with all that was read
	 *  or built from it. The next read opens the selected slot's. */
	void Reload();
#if WITH_DEV_AUTOMATION_TESTS
	/** From the next Reload, open Path instead of the selected slot's corpus; empty for the slot's again. */
	void SetPathForTesting(const FString& Path);
#endif
}
