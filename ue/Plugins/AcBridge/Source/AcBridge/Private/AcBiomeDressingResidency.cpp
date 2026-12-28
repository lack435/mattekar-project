// UAcBiomeDressingDomain residency helpers: which realized landblocks the dressing tick works
// on. Split out of AcBiomeDressingDomain.cpp (issue #1269) so the domain file stays under the
// size ceiling; behavior is unchanged apart from the shared cached realized set.

#include "AcBiomeDressingDomain.h"
#include "AcGroundWindow.h"
#include "AcVolcanicWallDressing.h"
#include "AcWorldSet.h"
#include "AcWorldStreamer.h"

void UAcBiomeDressingDomain::CollectResidentLandblocks(TSet<uint32>& OutLandblocks) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bUseTestResidentLandblocks)
	{
		OutLandblocks = TestResidentLandblocks;
		return;
	}
#endif
	if (Streamer)
	{
		// One change-detected walk shared with the water domain (issue #1269).
		OutLandblocks = Streamer->GetRealizedExteriorLandblocksCached();
		for (auto Block = OutLandblocks.CreateIterator(); Block; ++Block)
		{
			if (Streamer->UsesDatOutdoorTerrain(*Block))
			{
				Block.RemoveCurrent();
			}
		}
	}
}

void UAcBiomeDressingDomain::RemoveUncoveredLandblocks(TSet<uint32>& Landblocks) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bUseTestResidentLandblocks)
	{
		return;
	}
#endif
	for (auto Block = Landblocks.CreateIterator(); Block; ++Block)
	{
		if (!AcWorldSet::CoversLandblock(*Block))
		{
			Block.RemoveCurrent();
		}
	}
}

void UAcBiomeDressingDomain::FilterResidentLandblocksToBiomeRadius(
	TSet<uint32>& Resident, uint32 PlayerLandblock, int32 Radius) const
{
	TArray<uint32> OutsideBiomeRadius;
	const int32 CoverRadius = AcGroundWindow::IsScene() ? FMath::Min(Radius, AcGroundWindow::SceneCoverRadius) : Radius;
	for (uint32 Landblock : Resident)
	{
		const int32 EffectiveRadius = bRemasteredOnlyAdmitted && AcVolcanicWall::IsCalderaBlock(Landblock)
			? FMath::Max(Radius, 5) : CoverRadius;
		// Every place of a character scene keeps its cover, so the next town is dressed when it is shown (#9476).
		if (!AcGroundWindow::IsNear(Landblock, PlayerLandblock, EffectiveRadius) ||
			!AcGroundWindow::WantsLandblock(Landblock))
		{
			OutsideBiomeRadius.Add(Landblock);
		}
	}
	for (uint32 Landblock : OutsideBiomeRadius)
	{
		Resident.Remove(Landblock);
	}
}

bool UAcBiomeDressingDomain::IsSettled() const
{
	if (bRegionalWaits || (bWorldTiersLoading && !WantedLandblocks.IsEmpty()))
	{
		return false;
	}
	for (const uint32 Landblock : WantedLandblocks)
	{
		if (!IsBlockDressingSettled(Landblock))
		{
			return false;
		}
	}
	return true;
}
