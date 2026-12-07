#include "AcAssetLibrary.h"
#include "MattekarRenditionSubsystem.h"

uint8 UAcAssetLibrary::GetRequestedEffectsRendition() const
{
	return GetRequestedFamilyRendition(EMattekarRenditionFamily::Effects);
}

uint8 UAcAssetLibrary::GetRequestedFamilyRendition(EMattekarRenditionFamily Family) const
{
	if (RenditionSubsystem)
	{
		for (const FMattekarRenditionFamilyStatus& Status : RenditionSubsystem->GetStatusSnapshotRef().Families)
		{
			if (Status.Family == Family) { return static_cast<uint8>(Status.Requested); }
		}
	}
	return 0;
}
