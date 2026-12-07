#pragma once

#include "Commandlets/Commandlet.h"
#include "AcMusicAuditionCommandlet.generated.h"

/**
 * Render the shipped adaptive score offline over a scripted timeline and report what a
 * listener would notice: silence gaps, bright windows, coverage misses and any pitched
 * recording over the bank's brightness limit. No client, bridge or play session.
 *
 *   -run=AcMusicAudition -Timeline="0:biome=highlands;20:creature=lugian,danger=0.3"
 *       [-Seconds=60] [-Out=<wav path>]
 *
 * Writes the WAV and a .json report beside it (default Saved/Music/Audition-<time>.wav).
 * Returns 1 for a bad timeline, a missing bank, coverage misses or an over-bright
 * pitched recording; gaps and bright windows are reported for a listener to judge.
 */
UCLASS()
class UAcMusicAuditionCommandlet final : public UCommandlet
{
	GENERATED_BODY()
public:
	UAcMusicAuditionCommandlet();
	int32 Main(const FString& Params) override;
};
