#include "AcMusicTownContext.h"

#include "AcMapCoordinates.h"
#include "AcMapPoi.h"
#include "AcMusicNamedRegionTable.h"
#include "Containers/ArrayView.h"
#include "Interfaces/IPluginManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"
#include "Templates/Tuple.h"

// The landblock (0xXXYY) under a map coordinate, as the client places it.
static uint32 GetAcMusicTownLandblock(double EastWest, double NorthSouth)
{
	constexpr double MetersPerCoordinate = 240.0;
	constexpr double LandblockMeters = 192.0;
	const int32 East = FMath::FloorToInt32((EastWest + AcMapCoordinates::CoordinateOrigin) * MetersPerCoordinate / LandblockMeters);
	const int32 North = FMath::FloorToInt32((NorthSouth + AcMapCoordinates::CoordinateOrigin) * MetersPerCoordinate / LandblockMeters);
	return (static_cast<uint32>(FMath::Clamp(East, 0, 0xFE)) << 8) | static_cast<uint32>(FMath::Clamp(North, 0, 0xFE));
}

// Each culture's cities by catalog id, from their people's names and town signs in the ACE world
// data. Kryst and MacNiall's Freehold lie in the Vesayen Isles and defer to the region (below),
// so they carry no culture here. Tou-Tou keeps its Sho culture for its meeting hall, though the
// destroyed town itself adds neither town activity nor a culture outdoors.
static const TCHAR* const AcMusicShoTowns[] =
{
	TEXT("shoushi"), TEXT("hebian_to"), TEXT("baishi"), TEXT("nanto"), TEXT("mayoi"), TEXT("sawato"), TEXT("yanshi"),
	TEXT("lin"), TEXT("wai_jhou"), TEXT("kara"), TEXT("tou_tou")
};
static const TCHAR* const AcMusicAluvianTowns[] =
{
	TEXT("holtburg"), TEXT("cragstone"), TEXT("arwic"), TEXT("rithwic"), TEXT("glenden_wood"), TEXT("eastham"),
	TEXT("lytelthorpe")
};
static const TCHAR* const AcMusicGharundimTowns[] =
{
	TEXT("yaraq"), TEXT("samsur"), TEXT("zaikhal"), TEXT("qalabar"), TEXT("ayan_baqur"), TEXT("tufa"), TEXT("al_jalima"),
	TEXT("al_arqas"), TEXT("uziz"), TEXT("khayyaban"), TEXT("xarabydun")
};
// Towns the map still marks but the world no longer holds: the Shadows destroyed Tou-Tou.
static const TCHAR* const AcMusicDestroyedTowns[] =
{
	TEXT("tou_tou")
};

static bool IsAcMusicTownIn(const FString& Town, TConstArrayView<const TCHAR*> Towns)
{
	for (const TCHAR* Candidate : Towns)
	{
		if (Town == Candidate)
		{
			return true;
		}
	}
	return false;
}

EAcMusicRegion GetAcMusicTownCulture(const FString& Town)
{
	return IsAcMusicTownIn(Town, AcMusicShoTowns) ? EAcMusicRegion::Sho
		: IsAcMusicTownIn(Town, AcMusicAluvianTowns) ? EAcMusicRegion::Aluvian
		: IsAcMusicTownIn(Town, AcMusicGharundimTowns) ? EAcMusicRegion::Gharundim : EAcMusicRegion::Biome;
}

bool LoadAcMusicTownCatalog(FAcMusicTownCatalog& OutCatalog, const FAcMusicNamedRegionTable& Regions, FString& OutError)
{
	OutCatalog = FAcMusicTownCatalog{};
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	TArray<uint8> Bytes;
	TArray<FAcMapPoiOverlayEntry> Entries;
	TSet<FString> RetiredIds;
	if (!Plugin || !FAcMapPoiStore::ReadBoundedDocument(
		Plugin->GetBaseDir() / TEXT("Resources/Map/canonical_pois_v1.json"), Bytes, OutError)
		|| !FAcMapPoiStore::ParseDocumentBytes(Bytes, false, Entries, RetiredIds, OutError))
	{
		return false;
	}
	for (const FAcMapPoiOverlayEntry& Entry : Entries)
	{
		if (Entry.Record.Category != TEXT("city") || Entry.bDeleted)
		{
			continue;
		}
		// A town inside a named region defers to it: no town activity and no culture, so the
		// region's score plays undisturbed.
		if (Regions.Find(GetAcMusicTownLandblock(Entry.Record.EastWest, Entry.Record.NorthSouth)) != EAcMusicNamedRegion::None)
		{
			continue;
		}
		const FString Prefix = TEXT("ac:city:");
		const FString Town = Entry.Record.Id.StartsWith(Prefix) ? Entry.Record.Id.RightChop(Prefix.Len()) : FString{};
		if (IsAcMusicTownIn(Town, AcMusicDestroyedTowns))
		{
			continue;
		}
		OutCatalog.Towns.Add(Entry.Record.Normalized);
		switch (GetAcMusicTownCulture(Town))
		{
		case EAcMusicRegion::Sho: OutCatalog.Sho.Add(Entry.Record.Normalized); break;
		case EAcMusicRegion::Aluvian: OutCatalog.Aluvian.Add(Entry.Record.Normalized); break;
		case EAcMusicRegion::Gharundim: OutCatalog.Gharundim.Add(Entry.Record.Normalized); break;
		default: break;
		}
	}
	if (OutCatalog.Towns.IsEmpty())
	{
		OutError = TEXT("the catalog lists no cities");
		return false;
	}
	return true;
}

static double FindAcMusicTownDistance(const TArray<FVector2D>& Centers, uint32 Landblock,
	const FVector& LocalOrigin)
{
	FVector2D Position = FVector2D::ZeroVector;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	if (LocalOrigin.ContainsNaN() || !AcMapCoordinates::FromLandblockLocal(
		Landblock, LocalOrigin.X, LocalOrigin.Y, Position, EastWest, NorthSouth))
	{
		return TNumericLimits<double>::Max();
	}
	double ClosestMeters = TNumericLimits<double>::Max();
	for (const FVector2D& Center : Centers)
	{
		ClosestMeters = FMath::Min(ClosestMeters, FVector2D::Distance(Position, Center) * 256.0 * 192.0);
	}
	return ClosestMeters;
}

float ResolveAcMusicTownActivity(const TArray<FVector2D>& Centers, uint32 Landblock,
	const FVector& LocalOrigin)
{
	const double ClosestMeters = FindAcMusicTownDistance(Centers, Landblock, LocalOrigin);
	// Approximate settlement influence, not a gameplay safe-zone boundary.
	// Full activity within 150 m, smoothly tapering to wilderness at 420 m.
	const double Blend = FMath::Clamp((420.0 - ClosestMeters) / 270.0, 0.0, 1.0);
	return static_cast<float>(Blend * Blend * (3.0 - 2.0 * Blend));
}

namespace
{
	// An open-air venue's centre: a landblock (0xXXYY) and local meters within it.
	struct FAcMusicOpenAirVenue
	{
		uint32 Landblock = 0;
		double X = 0.0;
		double Y = 0.0;
	};
}

// The officiants' placements in the ACE world database (ACE-World-16PY, LandBlockExtendedData
// 49B8.sql and F518.sql): Grand Sentinel Tretia (14922) at the Plateau wedding and Grand Sentinel
// Ehcac (14923) at the Ithaenc Cathedral. The third officiant stands in the Wedding Hall, an
// interior the interior table classifies.
static constexpr FAcMusicOpenAirVenue AcMusicOpenAirWeddings[] =
{
	{0x49B8, 55.5021, 96.0124},
	{0xF518, 172.33, 179.718}
};

bool IsAcMusicAtOpenAirWedding(uint32 Landblock, const FVector& LocalOrigin, bool bWasThere)
{
	if (LocalOrigin.ContainsNaN())
	{
		return false;
	}
	// The listener asked for a generous radius: each venue has a reception tent beside it.
	const double Radius = bWasThere ? 70.0 : 60.0;
	constexpr double LandblockMeters = 192.0;
	const double East = static_cast<double>(Landblock >> 8 & 0xFF) * LandblockMeters + LocalOrigin.X;
	const double North = static_cast<double>(Landblock & 0xFF) * LandblockMeters + LocalOrigin.Y;
	for (const FAcMusicOpenAirVenue& Venue : AcMusicOpenAirWeddings)
	{
		const double VenueEast = static_cast<double>(Venue.Landblock >> 8 & 0xFF) * LandblockMeters + Venue.X;
		const double VenueNorth = static_cast<double>(Venue.Landblock & 0xFF) * LandblockMeters + Venue.Y;
		if (FMath::Square(East - VenueEast) + FMath::Square(North - VenueNorth) <= FMath::Square(Radius))
		{
			return true;
		}
	}
	return false;
}

EAcMusicRegion ResolveAcMusicRegion(const FAcMusicTownCatalog& Catalog, uint32 Landblock,
	const FVector& LocalOrigin, EAcMusicRegion PreviousRegion)
{
	// Retain the regional theme into the countryside. Different entry/exit
	// distances prevent walking along the boundary from swapping arrangements.
	const TPair<EAcMusicRegion, double> Regions[] =
	{
		{EAcMusicRegion::Sho, FindAcMusicTownDistance(Catalog.Sho, Landblock, LocalOrigin)},
		{EAcMusicRegion::Aluvian, FindAcMusicTownDistance(Catalog.Aluvian, Landblock, LocalOrigin)},
		{EAcMusicRegion::Gharundim, FindAcMusicTownDistance(Catalog.Gharundim, Landblock, LocalOrigin)}
	};
	EAcMusicRegion Nearest = EAcMusicRegion::Biome;
	double NearestDistance = 1000.0;
	for (const TPair<EAcMusicRegion, double>& Region : Regions)
	{
		if (Region.Key == PreviousRegion && Region.Value < 1200.0)
		{
			return PreviousRegion;
		}
		if (Region.Value < NearestDistance)
		{
			Nearest = Region.Key;
			NearestDistance = Region.Value;
		}
	}
	return Nearest;
}
