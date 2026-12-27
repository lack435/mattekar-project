#include "AcMapWorldTowns.h"

#include "AcBridgeLog.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcMapCoordinates.h"
#include "AcMapPoi.h"

#include <filesystem>

static constexpr double LandblockMeters = 192.0;
// The catalog places a name at its label's centre, about 200 m from the town and at most 500 m (Redspire).
static constexpr double TownReachMeters = 600.0;
static constexpr uint32 LandblockInfoLow = 0xFFFE;

/** Whether at least Wanted buildings stand within reach of the spot, nearest landblocks first. */
static bool HasBuildings(const AcCore::FDatContainer& Cell, const FVector2D& Spot, int32 Wanted)
{
	const int32 CenterX = FMath::FloorToInt32(Spot.X / LandblockMeters);
	const int32 CenterY = FMath::FloorToInt32(Spot.Y / LandblockMeters);
	const int32 LastRing = FMath::CeilToInt32(TownReachMeters / LandblockMeters);
	int32 Found = 0;
	for (int32 Ring = 0; Ring <= LastRing; ++Ring)
	{
		for (int32 X = CenterX - Ring; X <= CenterX + Ring; ++X)
		{
			for (int32 Y = CenterY - Ring; Y <= CenterY + Ring; ++Y)
			{
				if (FMath::Max(FMath::Abs(X - CenterX), FMath::Abs(Y - CenterY)) != Ring || X < 0 || Y < 0 || X > 0xFE || Y > 0xFE)
				{
					continue;
				}
				std::vector<uint8> Bytes;
				std::vector<AcCore::FDatBuilding> Buildings;
				const uint32 Id = static_cast<uint32>(X) << 24 | static_cast<uint32>(Y) << 16 | LandblockInfoLow;
				if (!Cell.ReadBytes(Id, Bytes) || !AcCore::DecodeDatBuildingEntrances(Bytes.data(), Bytes.size(), Buildings))
				{
					continue;
				}
				for (const AcCore::FDatBuilding& Building : Buildings)
				{
					const FVector2D Place(X * LandblockMeters + Building.Position.Origin.X,
						Y * LandblockMeters + Building.Position.Origin.Y);
					Found += FVector2D::Distance(Place, Spot) <= TownReachMeters;
				}
				if (Found >= Wanted)
				{
					return true;
				}
			}
		}
	}
	return false;
}

TArray<FAcMapPoiRecord> AcFindTownsInWorld(const FString& DatDirectory, TArray<FAcMapPoiRecord> Towns)
{
	const int32 Known = Towns.Num();
	AcCore::FDatContainer Cell;
	if (!Cell.Open(std::filesystem::path(*DatDirectory) / "client_cell_1.dat"))
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_MAP_POIS no town names: %s has no readable cell DAT"), *DatDirectory);
		return {};
	}
	Towns.RemoveAll([&Cell](const FAcMapPoiRecord& Town)
	{
		FVector Spot;
		// One stray cottage does not make a town. An island is there with any building on it.
		const int32 Wanted = Town.Category == TEXT("landmark") ? 1 : 2;
		return !AcMapCoordinates::ToWorldMeters(Town.EastWest, Town.NorthSouth, 0.0, Spot) ||
			!HasBuildings(Cell, FVector2D(Spot), Wanted);
	});
	UE_LOG(LogAcUi, Log, TEXT("AC_MAP_POIS %d of retail's %d labels stand in this world"), Towns.Num(), Known);
	return Towns;
}
