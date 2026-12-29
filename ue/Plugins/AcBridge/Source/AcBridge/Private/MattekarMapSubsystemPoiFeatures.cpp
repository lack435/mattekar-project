#include "MattekarMapSubsystem.h"

#include "AcMapInteraction.h"
#include "AcMapLabels.h"
#include "AcMapModel.h"
#include "AcMapSymbolGrid.h"

// ADR 0026: the Map's locations at a level, grouped where their symbols would overlap (EnsurePoiFeatures), from the
// catalog, the player's overlay and markers, and the places the character has seen.

void UMattekarMapSubsystem::EnsurePoiFeatures(int32 Level) const
{
	Level = AcMapInteraction::TileLevelForZoom(Level);
	if (bPoiFeaturesBuilt[Level]) return;
	bPoiFeaturesBuilt[Level] = true;
	struct FAggregate
	{
		FMattekarMapPoiFeature Feature;
		FVector2D Sum = FVector2D::ZeroVector;
		bool bMixedCategory = false;
		bool bMixedOrigin = false;
		bool bMixedColor = false;
		/** The group's towns, the one it shows as when it has only one, and whether a player's marker is in it. */
		int32 Cities = 0;
		FMattekarMapPoiFeature City;
		bool bPersonal = false;
	};
	const double WorldPixels = static_cast<double>(1 << (8 - Level)) *
		AcMapInteraction::TileDisplayPixels;
	// Cluster separation shares the P7B effective-size curve so symbols that would
	// visually overlap merge, but never drops below the accepted P4 grid so overview
	// density cannot regress. In practice only the closest level widens slightly.
	const double SeparationPixels = FMath::Max(Level >= 4 ? 48.0 : 24.0,
		AcMapInteraction::EffectivePoiPixelSize(Level, /*bCluster*/ true));
	const int32 GridCount = FMath::Max(1, FMath::CeilToInt(WorldPixels / SeparationPixels));
	TMap<int32, FAggregate> Aggregates;
	int32 NextDetailedKey = -1;
	// The search matches a name or the words the Map shows for its category, never the stored key
	// (#2100); a category's answer is the same for every record, so it is worked out once.
	TMap<FString, bool> CategorySearchMatches;
	auto MatchesSearch = [&](const FString& Category, const FString& Name)
	{
		if (PoiSearchText.IsEmpty() || Name.Contains(PoiSearchText, ESearchCase::IgnoreCase))
		{
			return true;
		}
		if (const bool* Known = CategorySearchMatches.Find(Category))
		{
			return *Known;
		}
		return CategorySearchMatches.Add(Category, AcMapLabels::CategoryMatchesSearch(Category, PoiSearchText));
	};
	auto AddRecord = [&](const FString& Id, const FString& Category, const FString& Name,
		const FString& Description, const FString& IconKey, const FString& ColorKey,
		EAcMapPoiOrigin Origin, FVector2D Normalized, int32 MaximumVisibleLevel,
		int32 MinimumVisibleLevel)
	{
		if (Level > MaximumVisibleLevel || Level < MinimumVisibleLevel ||
			(Origin != EAcMapPoiOrigin::Personal && !VisiblePoiCategories.Contains(Category)) ||
			(Origin == EAcMapPoiOrigin::Canonical && !bCanonicalPoisVisible) ||
			(Origin == EAcMapPoiOrigin::User && !bUserPoisVisible) ||
			(Origin == EAcMapPoiOrigin::Personal && !bPersonalMarkersVisible) ||
			!MatchesSearch(Category, Name))
		{
			return;
		}
		const int32 X = FMath::Clamp(FMath::FloorToInt(Normalized.X * GridCount),
			0, GridCount - 1);
		const int32 Y = FMath::Clamp(FMath::FloorToInt(Normalized.Y * GridCount),
			0, GridCount - 1);
		// A region is a name painted over an area, never a pin: it is never grouped with the
		// locations inside it (#2569). The game's main locations (towns, outposts, portal hubs,
		// landmarks) and the player's markers group only among themselves: a town is never lost in
		// a group of the dungeons, settlements and seen places around it.
		const bool bMajor = Origin == EAcMapPoiOrigin::Personal || (Origin != EAcMapPoiOrigin::Seen &&
			(Category == TEXT("city") || Category == TEXT("outpost") || Category == TEXT("portal_hub") ||
				Category == TEXT("landmark")));
		const int32 AggregateKey = Level == 0 || Category == TEXT("region")
			? NextDetailedKey-- : (Y * GridCount + X) * 2 + (bMajor ? 0 : 1);
		FAggregate& Aggregate = Aggregates.FindOrAdd(AggregateKey);
		if (Aggregate.Feature.Count == 0)
		{
			Aggregate.Feature.Id = Id;
			Aggregate.Feature.Category = Category;
			Aggregate.Feature.Name = Name;
			Aggregate.Feature.Description = Description;
			Aggregate.Feature.IconKey = IconKey;
			Aggregate.Feature.ColorKey = ColorKey;
			Aggregate.Feature.Origin = Origin;
		}
		else
		{
			Aggregate.bMixedCategory |= Aggregate.Feature.Category != Category;
			Aggregate.bMixedOrigin |= Aggregate.Feature.Origin != Origin;
			Aggregate.bMixedColor |= Aggregate.Feature.ColorKey != ColorKey;
		}
		++Aggregate.Feature.Count;
		Aggregate.Sum += Normalized;
		Aggregate.bPersonal |= Origin == EAcMapPoiOrigin::Personal;
		if (Category == TEXT("city"))
		{
			++Aggregate.Cities;
			Aggregate.City = {Id, Category, Name, Description, IconKey, ColorKey, Normalized, 1, Origin};
		}
	};
	for (const FAcMapPoiRecord& Record : PoiStore.GetEffectiveRecords())
	{
		AddRecord(Record.Id, Record.Category, Record.Name, Record.Description,
			Record.IconKey, FString(), Record.Origin, Record.Normalized,
			Record.MaximumVisibleLevel, Record.MinimumVisibleLevel);
	}
	for (const FAcMapMarkerRecord& Record : MarkerStore.GetRecords())
	{
		if (Record.IsInDungeon())
		{
			continue; // drawn by the dungeon tab (ADR 0058)
		}
		AddRecord(Record.Id, TEXT("personal_marker"), Record.Name, Record.Note,
			Record.IconKey, Record.ColorKey, EAcMapPoiOrigin::Personal,
			Record.Normalized, 8, 0);
	}
	// What the character has seen (MattekarMapSubsystemSeenPlaces.cpp).
	ForEachSeenPlaceRecord([&AddRecord](const FMattekarMapPoiFeature& Record, int32 MaximumVisibleLevel)
	{
		AddRecord(Record.Id, Record.Category, Record.Name, Record.Description, Record.IconKey, FString(),
			EAcMapPoiOrigin::Seen, Record.Normalized, MaximumVisibleLevel, 0);
	});
	TArray<FMattekarMapPoiFeature>& Features = PoiFeaturesByLevel[Level];
	Features.Reserve(Aggregates.Num());
	for (TPair<int32, FAggregate>& Pair : Aggregates)
	{
		FAggregate& Aggregate = Pair.Value;
		Aggregate.Feature.Normalized = Aggregate.Sum / Aggregate.Feature.Count;
		if (Aggregate.Feature.Count > 1 && Aggregate.Cities == 1 && !Aggregate.bPersonal)
		{
			// One town and what stands round it (its portal hub, an outpost): the town stands for them out here, named.
			Aggregate.Feature = MoveTemp(Aggregate.City);
		}
		else if (Aggregate.Feature.Count > 1)
		{
			Aggregate.Feature.Id = FString::Printf(TEXT("cluster:%d:%d"), Level, Pair.Key);
			if (Aggregate.bMixedCategory) Aggregate.Feature.Category = TEXT("cluster");
			Aggregate.Feature.Name = AcMapLabels::ClusterLabel(Aggregate.Feature.Count,
				Aggregate.Feature.Category).ToString();
			Aggregate.Feature.Description = NSLOCTEXT("MattekarMap", "ClusterHint", "Click to zoom in.").ToString();
			if (Aggregate.bMixedOrigin) Aggregate.Feature.Origin = EAcMapPoiOrigin::Canonical;
			if (Aggregate.bMixedColor) Aggregate.Feature.ColorKey.Reset();
		}
		Features.Add(MoveTemp(Aggregate.Feature));
	}
	Features.Sort([](const FMattekarMapPoiFeature& A,
		const FMattekarMapPoiFeature& B) { return A.Id < B.Id; });
	// Crowded symbols spread onto a grid of symbol-sized cells (AcMapSymbolGrid).
	LargestGridOffsetByLevel[Level] =
		AcMapSymbolGrid::Place(Features, WorldPixels, AcMapSymbolGrid::CellPixels(Level));
	const int32 TileCount = 1 << (8 - Level);
	TMap<int32, TArray<int32>>& Buckets = PoiFeatureBucketsByLevel[Level];
	for (int32 Index = 0; Index < Features.Num(); ++Index)
	{
		const int32 X = FMath::Clamp(FMath::FloorToInt(
			Features[Index].Normalized.X * TileCount), 0, TileCount - 1);
		const int32 Y = FMath::Clamp(FMath::FloorToInt(
			Features[Index].Normalized.Y * TileCount), 0, TileCount - 1);
		Buckets.FindOrAdd(Y * TileCount + X).Add(Index);
	}
}

FString UMattekarMapSubsystem::FindTownName(double EastWest, double NorthSouth) const
{
	// The music's settlement reach (AcMusicTownContext.cpp): past 420 m from the middle it is countryside.
	constexpr double MetresPerCoordinate = 240.0;
	double Nearest = 420.0 / MetresPerCoordinate;
	FString Name;
	for (const FAcMapPoiRecord& Record : PoiStore.GetEffectiveRecords())
	{
		if (Record.Origin != EAcMapPoiOrigin::Canonical ||
			(Record.Category != TEXT("city") && Record.Category != TEXT("outpost")))
		{
			continue;
		}
		const double Distance = FVector2D::Distance(FVector2D(Record.EastWest, Record.NorthSouth),
			FVector2D(EastWest, NorthSouth));
		if (Distance <= Nearest)
		{
			Nearest = Distance;
			Name = Record.Name;
		}
	}
	return Name;
}

bool UMattekarMapSubsystem::FindTownPlace(const FString& Name, FVector2D& OutNormalized) const
{
	for (const FAcMapPoiRecord& Record : PoiStore.GetEffectiveRecords())
	{
		if (Record.Origin == EAcMapPoiOrigin::Canonical && Record.Name.Equals(Name, ESearchCase::IgnoreCase) &&
			(Record.Category == TEXT("city") || Record.Category == TEXT("outpost")))
		{
			OutNormalized = Record.Normalized;
			return true;
		}
	}
	return false;
}
