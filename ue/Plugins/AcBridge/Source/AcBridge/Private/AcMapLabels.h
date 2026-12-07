#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Kit/AcUiDropdown.h"

// The player-facing words for the Map's stored keys (ADR 0046 section 9): a marker's icon and
// colour (the keys FAcMapMarkerStore allows, in the order the Map offers them) and a location's
// category. The keys stay in the marker file; only these labels are shown.
namespace AcMapLabels
{
	inline TArray<FAcUiDropdownOption> IconOptions()
	{
		return {
			{FName(TEXT("pin")), NSLOCTEXT("MattekarMap", "IconPin", "Pin")},
			{FName(TEXT("star")), NSLOCTEXT("MattekarMap", "IconStar", "Star")},
			{FName(TEXT("waypoint")), NSLOCTEXT("MattekarMap", "IconWaypoint", "Waypoint")}};
	}

	inline TArray<FAcUiDropdownOption> ColorOptions()
	{
		return {
			{FName(TEXT("gold")), NSLOCTEXT("MattekarMap", "ColorGold", "Gold")},
			{FName(TEXT("blue")), NSLOCTEXT("MattekarMap", "ColorBlue", "Blue")},
			{FName(TEXT("green")), NSLOCTEXT("MattekarMap", "ColorGreen", "Green")},
			{FName(TEXT("violet")), NSLOCTEXT("MattekarMap", "ColorViolet", "Violet")},
			{FName(TEXT("red")), NSLOCTEXT("MattekarMap", "ColorRed", "Red")},
			{FName(TEXT("white")), NSLOCTEXT("MattekarMap", "ColorWhite", "White")}};
	}

	/** A location category's name ("Portal" for portal_hub); "Location" for one the Map does not name. */
	inline FText CategoryLabel(const FString& Key)
	{
		if (Key == TEXT("city"))
		{
			return NSLOCTEXT("MattekarMap", "CategoryCity", "City");
		}
		if (Key == TEXT("outpost"))
		{
			return NSLOCTEXT("MattekarMap", "CategoryOutpost", "Outpost");
		}
		if (Key == TEXT("portal_hub"))
		{
			return NSLOCTEXT("MattekarMap", "CategoryPortal", "Portal");
		}
		if (Key == TEXT("landmark"))
		{
			return NSLOCTEXT("MattekarMap", "CategoryLandmark", "Landmark");
		}
		if (Key == TEXT("region"))
		{
			return NSLOCTEXT("MattekarMap", "CategoryRegion", "Region");
		}
		if (Key == TEXT("lifestone"))
		{
			return NSLOCTEXT("MattekarMap", "CategoryLifestone", "Lifestone");
		}
		if (Key == TEXT("dungeon"))
		{
			return NSLOCTEXT("MattekarMap", "CategoryDungeon", "Dungeon");
		}
		if (Key == TEXT("settlement"))
		{
			return NSLOCTEXT("MattekarMap", "CategorySettlement", "Settlement");
		}
		if (Key == TEXT("vendor"))
		{
			return NSLOCTEXT("MattekarMap", "CategoryVendor", "Vendor");
		}
		return NSLOCTEXT("MattekarMap", "CategoryUnknown", "Location");
	}

	/**
	 * The words the Map shows for a category, which its location search matches (#2100): the
	 * category's label and the plural the filters and groups use ("Portal", "portals"); for the
	 * player's markers "Your marker", "your markers" and the filter's "My markers". Never the key.
	 */
	inline TArray<FText> CategorySearchWords(const FString& Key)
	{
		if (Key == TEXT("city"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchCities", "cities")};
		}
		if (Key == TEXT("outpost"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchOutposts", "outposts")};
		}
		if (Key == TEXT("portal_hub"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchPortals", "portals")};
		}
		if (Key == TEXT("landmark"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchLandmarks", "landmarks")};
		}
		if (Key == TEXT("region"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchRegions", "regions")};
		}
		if (Key == TEXT("lifestone"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchLifestones", "lifestones")};
		}
		if (Key == TEXT("dungeon"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchDungeons", "dungeons")};
		}
		if (Key == TEXT("settlement"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchSettlements", "settlements")};
		}
		if (Key == TEXT("vendor"))
		{
			return {CategoryLabel(Key), NSLOCTEXT("MattekarMap", "SearchVendors", "vendors")};
		}
		if (Key == TEXT("personal_marker"))
		{
			return {NSLOCTEXT("MattekarMap", "YourMarker", "Your marker"),
				NSLOCTEXT("MattekarMap", "SearchYourMarkers", "your markers"),
				NSLOCTEXT("MattekarMap", "SearchMyMarkers", "My markers")};
		}
		return {};
	}

	/** Whether Search (case-insensitive) is part of a word the Map shows for the category. */
	inline bool CategoryMatchesSearch(const FString& Key, const FString& Search)
	{
		for (const FText& Word : CategorySearchWords(Key))
		{
			if (Word.ToString().Contains(Search, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * A group of Count locations the Map draws as one ("5 cities", "3 of your markers"), named for its
	 * category when every member shares one (CategoryKey), else "12 locations". Count is grouped
	 * ("1,234"); a group always holds more than one, so there is no singular.
	 */
	inline FText ClusterLabel(int32 Count, const FString& CategoryKey)
	{
		const FText Number = FText::AsNumber(Count);
		if (CategoryKey == TEXT("city"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterCities", "{0} cities"), Number);
		}
		if (CategoryKey == TEXT("outpost"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterOutposts", "{0} outposts"), Number);
		}
		if (CategoryKey == TEXT("portal_hub"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterPortals", "{0} portals"), Number);
		}
		if (CategoryKey == TEXT("landmark"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterLandmarks", "{0} landmarks"), Number);
		}
		if (CategoryKey == TEXT("lifestone"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterLifestones", "{0} lifestones"), Number);
		}
		if (CategoryKey == TEXT("dungeon"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterDungeons", "{0} dungeons"), Number);
		}
		if (CategoryKey == TEXT("settlement"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterSettlements", "{0} settlements"), Number);
		}
		if (CategoryKey == TEXT("vendor"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterVendors", "{0} vendors"), Number);
		}
		if (CategoryKey == TEXT("personal_marker"))
		{
			return FText::Format(NSLOCTEXT("MattekarMap", "ClusterMarkers", "{0} of your markers"), Number);
		}
		return FText::Format(NSLOCTEXT("MattekarMap", "ClusterLocations", "{0} locations"), Number);
	}
}
