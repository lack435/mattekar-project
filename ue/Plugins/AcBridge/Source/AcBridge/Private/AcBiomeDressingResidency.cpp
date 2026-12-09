// UAcBiomeDressingDomain residency helpers: which realized landblocks the dressing tick works
// on. Split out of AcBiomeDressingDomain.cpp (issue #1269) so the domain file stays under the
// size ceiling; behavior is unchanged apart from the shared cached realized set.

#include "AcBiomeDressingDomain.h"
#include "AcVolcanicWallDressing.h"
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
			if (Streamer->UsesDatOutdoors(*Block))
			{
				Block.RemoveCurrent();
			}
		}
	}
}

void UAcBiomeDressingDomain::FilterResidentLandblocksToBiomeRadius(
	TSet<uint32>& Resident, uint32 PlayerLandblock, int32 Radius) const
{
	const int32 PlayerX = static_cast<int32>((PlayerLandblock >> 8) & 0xFFu);
	const int32 PlayerY = static_cast<int32>(PlayerLandblock & 0xFFu);
	TArray<uint32> OutsideBiomeRadius;
	for (uint32 Landblock : Resident)
	{
		const int32 DeltaX = FMath::Abs(
			static_cast<int32>((Landblock >> 8) & 0xFFu) - PlayerX);
		const int32 DeltaY = FMath::Abs(
			static_cast<int32>(Landblock & 0xFFu) - PlayerY);
		const int32 EffectiveRadius = bRemasteredOnlyAdmitted && AcVolcanicWall::IsCalderaBlock(Landblock)
			? FMath::Max(Radius, 5) : Radius;
		if (DeltaX > EffectiveRadius || DeltaY > EffectiveRadius)
		{
			OutsideBiomeRadius.Add(Landblock);
		}
	}
	for (uint32 Landblock : OutsideBiomeRadius)
	{
		Resident.Remove(Landblock);
	}
}
