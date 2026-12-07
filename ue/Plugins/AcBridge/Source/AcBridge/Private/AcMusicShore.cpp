#include "AcMusicShore.h"

#include "AcAssetLibrary.h"
#include "AcPresentationFrame.h"

bool IsAcMusicCoast(EAcTerrainFootingV1 Underfoot, float NearestWaterMeters, bool bWasCoast)
{
	switch (Underfoot)
	{
	case EAcTerrainFootingV1::YellowSand:
	case EAcTerrainFootingV1::GreySand:
	case EAcTerrainFootingV1::Water:
		return NearestWaterMeters <= (bWasCoast ? AcMusicShoreStayMeters : AcMusicShoreEnterMeters);
	default:
		return false;
	}
}

bool IsAcMusicCoastHeld(EAcMusicBiome PreviousBiome, const FPresentationSourceEpochV1& PreviousEpoch,
	const FPresentationSourceEpochV1& Epoch)
{
	return PreviousBiome == EAcMusicBiome::Coast && PreviousEpoch.IsValid() && PreviousEpoch == Epoch;
}
