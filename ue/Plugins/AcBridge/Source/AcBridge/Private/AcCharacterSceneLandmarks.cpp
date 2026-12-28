#include "AcCharacterSceneLandmarks.h"

#include "AcBridgeLog.h"
#include "AcCharacterSceneSpots.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "Misc/Paths.h"

/** Whether Landblock has buildings or objects in the world whose DATs are in Directory. */
static bool HasObjects(const FString& Directory, uint16 Landblock)
{
	static constexpr size_t MaximumBytes = 4 * 1024 * 1024;
	/** A record that lists nothing: its id, and the counts of its rooms, objects and buildings. */
	static constexpr size_t EmptyBytes = 16;
	const std::filesystem::path CellDat(*FPaths::Combine(Directory, TEXT("client_cell_1.dat")));
	const uint32 Terrain = (static_cast<uint32>(Landblock) << 16) | 0xFFFFu;
	const uint32 Objects = Terrain - 1u;
	std::vector<uint8> Bytes;
	switch (AcCore::ReadWorldDatOverlayRecord(Objects, Bytes))
	{
	case AcCore::EDatOverlayRecord::Available:
		return Bytes.size() > EmptyBytes;
	case AcCore::EDatOverlayRecord::Purged:
		return false;
	default:
		break;
	}
	if (AcCore::FDatContainer::ReadInstalledRecord(CellDat, Objects, Bytes, MaximumBytes))
	{
		return Bytes.size() > EmptyBytes;
	}
	// A landblock with nothing on it may have no record of that. Its ground, which it always has, tells this from a DAT
	// that can not be read.
	return !AcCore::FDatContainer::ReadInstalledRecord(CellDat, Terrain, Bytes, MaximumBytes);
}

const FAcCharacterSceneSpot& FAcCharacterSceneLandmarks::Choose(uint32 Heritage, TFunctionRef<bool(uint16)> Stands)
{
	const FAcCharacterSceneSpot& Own = AcCharacterSceneSpots::Find(Heritage);
	for (const FAcCharacterSceneSpot* Spot : {&Own, AcCharacterSceneSpots::FindPlainer(Heritage), &AcCharacterSceneSpots::Find(0u)})
	{
		if (Spot && (!Spot->Landmark || Stands(Spot->Landmark)))
		{
			return *Spot;
		}
	}
	return Own;
}

const FAcCharacterSceneSpot& FAcCharacterSceneLandmarks::Find(uint32 Heritage, const FString& DatDirectory)
{
	if (Directory != DatDirectory)
	{
		Directory = DatDirectory;
		Known.Reset();
	}
	return Choose(Heritage, [this](uint16 Landblock)
	{
		if (const bool* bStands = Known.Find(Landblock))
		{
			return *bStands;
		}
		const bool bStands = HasObjects(Directory, Landblock);
		UE_CLOG(!bStands, LogAcBridge, Log, TEXT("Character scene: 0x%04X has no landmark in %s"), Landblock, *Directory);
		return Known.Add(Landblock, bStands);
	});
}
