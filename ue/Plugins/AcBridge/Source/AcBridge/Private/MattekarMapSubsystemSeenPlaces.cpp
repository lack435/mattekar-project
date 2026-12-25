#include "MattekarMapSubsystem.h"

#include "AcBridgeLog.h"
#include "AcMapCoordinates.h"
#include "AcMapLabels.h"
#include "AcMapSeenPlaces.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"

// ADR 0026: the portals, lifestones and vendors the character has seen, remembered per character and drawn with the
// Map's locations (EnsurePoiFeatures).

void UMattekarMapSubsystem::ObserveSeenPlaces(uint32 PlayerIid, TConstArrayView<FAcSeenPlace> Sightings, double Seconds)
{
	if (PlayerIid == 0u)
	{
		return;
	}
	if (SeenPlaces.GetPlayerIid() != PlayerIid)
	{
		SetAsideSeenPlaces(Seconds);
		FString Diagnostic;
		if (FAcSeenPlaceStore* Unsaved = UnsavedSeenPlaces.Find(PlayerIid))
		{
			// What did not save when this character was last set aside: kept, and saved again from here.
			SeenPlaces = MoveTemp(*Unsaved);
			UnsavedSeenPlaces.Remove(PlayerIid);
		}
		else if (SeenPlacesDirectoryForTesting.IsEmpty())
		{
			SeenPlaces.Load(PlayerIid, Diagnostic);
		}
		else
		{
			SeenPlaces.LoadFromPath(PlayerIid,
				FPaths::Combine(SeenPlacesDirectoryForTesting, FString::Printf(TEXT("%08X.json"), PlayerIid)), Diagnostic);
		}
		LastSeenPlacesSaveSeconds = Seconds;
		if (!Diagnostic.IsEmpty())
		{
			UE_LOG(LogAcUi, Warning, TEXT("AC_MAP_SEEN_PLACES %s"), *Diagnostic);
		}
		// Another character's places: a pinned or focused one of the last character's is not this one's (ids are indices).
		RebuildPoiFeatures();
	}
	bool bChanged = false;
	for (const FAcSeenPlace& Sighting : Sightings)
	{
		bChanged |= SeenPlaces.Observe(Sighting, Sightings);
	}
	if (bChanged)
	{
		RebuildPoiFeatures(/*bClearSelection*/ false);
	}
	if (SeenPlaces.IsDirty() && Seconds - LastSeenPlacesSaveSeconds >= SeenPlacesSaveSeconds)
	{
		SaveSeenPlaces(Seconds, /*bInBackground*/ true);
	}
}

void UMattekarMapSubsystem::SaveSeenPlaces(double Seconds, bool bInBackground)
{
	if (!SeenPlaces.IsDirty() || !SeenPlaces.IsWritable())
	{
		return;
	}
	LastSeenPlacesSaveSeconds = Seconds;
	FString Diagnostic;
	if (bInBackground)
	{
		SeenPlaces.SaveInBackground(Diagnostic);
	}
	else
	{
		SeenPlaces.SaveIfDirty(Diagnostic);
	}
	if (!Diagnostic.IsEmpty())
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_MAP_SEEN_PLACES not saved: %s"), *Diagnostic);
	}
}

void UMattekarMapSubsystem::ForEachSeenPlaceRecord(TFunctionRef<void(const FMattekarMapPoiFeature&, int32)> Visit) const
{
	// A portal reads as the Map's portals do (its filter and colour), a lifestone or vendor as its own. They show from a
	// town's scale in (vendors closer), so the overview stays the game's locations. A portal the game's locations already
	// mark (a town's portal hub or a dungeon's entrance, within a quarter of a map coordinate: 60 m) is not drawn twice.
	TArray<FVector2D, TInlineAllocator<16>> PortalHubs;
	for (const FAcMapPoiRecord& Record : PoiStore.GetEffectiveRecords())
	{
		if (Record.Category == TEXT("portal_hub") || Record.Category == TEXT("dungeon"))
		{
			PortalHubs.Add(FVector2D(Record.EastWest, Record.NorthSouth));
		}
	}
	for (int32 Index = 0; Index < SeenPlaces.GetPlaces().Num(); ++Index)
	{
		const FAcSeenPlace& Place = SeenPlaces.GetPlaces()[Index];
		FMattekarMapPoiFeature Record;
		double EastWest = 0.0;
		double NorthSouth = 0.0;
		if (!AcMapCoordinates::FromLandblockLocal(Place.Landblock, Place.Local.X, Place.Local.Y, Record.Normalized, EastWest,
			NorthSouth))
		{
			continue;
		}
		if (Place.Kind == EAcSeenPlaceKind::Portal && PortalHubs.ContainsByPredicate([EastWest, NorthSouth](const FVector2D& Hub)
			{
				return FVector2D::Distance(Hub, FVector2D(EastWest, NorthSouth)) <= 0.25;
			}))
		{
			continue;
		}
		Record.Id = FString::Printf(TEXT("seen:%d"), Index);
		Record.Category = Place.Kind == EAcSeenPlaceKind::Portal ? FString(TEXT("portal_hub")) :
			FString(FAcSeenPlaceStore::KindKey(Place.Kind));
		Record.Name = !Place.Name.IsEmpty() ? Place.Name : AcMapLabels::CategoryLabel(Record.Category).ToString();
		Record.Description = Place.Destination.IsEmpty() ? FString() :
			FText::Format(NSLOCTEXT("MattekarMap", "SeenPortalDestination", "Destination: {0}"),
				FText::FromString(Place.Destination)).ToString();
		Record.IconKey = FAcSeenPlaceStore::KindKey(Place.Kind);
		Visit(Record, Place.Kind == EAcSeenPlaceKind::Vendor ? 2 : 4);
	}
}

void UMattekarMapSubsystem::SetAsideSeenPlaces(double Seconds)
{
	SaveSeenPlaces(Seconds);
	if (SeenPlaces.IsDirty() && SeenPlaces.IsWritable() && SeenPlaces.IsLoaded())
	{
		// The write failed: kept in memory, to be saved again when this character's places are next in use.
		UnsavedSeenPlaces.Add(SeenPlaces.GetPlayerIid(), MoveTemp(SeenPlaces));
	}
	SeenPlaces.Reset();
}

void UMattekarMapSubsystem::FlushSeenPlaces()
{
	SaveSeenPlaces(LastSeenPlacesSaveSeconds);
	for (auto It = UnsavedSeenPlaces.CreateIterator(); It; ++It)
	{
		FString Diagnostic;
		if (It.Value().SaveIfDirty(Diagnostic))
		{
			It.RemoveCurrent();
		}
	}
}

int32 UMattekarMapSubsystem::ForgetSeenPlaces()
{
	const int32 Count = SeenPlaces.GetPlaces().Num();
	if (SeenPlaces.ForgetAll())
	{
		SaveSeenPlaces(LastSeenPlacesSaveSeconds);
		RebuildPoiFeatures();
	}
	return Count;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GSeenPlacesCommand(
	TEXT("ac.Map.SeenPlaces"),
	TEXT("ADR 0026: list the portals, lifestones and vendors this character has seen (the world map draws them); "
		"'forget' forgets them all."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
	{
		UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		UMattekarMapSubsystem* Map = GameInstance ? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
		if (!Map)
		{
			Output.Logf(ELogVerbosity::Error, TEXT("AC_MAP_SEEN_PLACES unavailable (no play session)"));
			return;
		}
		if (Arguments.Num() == 1 && Arguments[0].Equals(TEXT("forget"), ESearchCase::IgnoreCase))
		{
			Output.Logf(TEXT("AC_MAP_SEEN_PLACES forgot %d"), Map->ForgetSeenPlaces());
			return;
		}
		if (!Arguments.IsEmpty())
		{
			Output.Logf(ELogVerbosity::Error, TEXT("AC_MAP_SEEN_PLACES: no argument (list), or forget"));
			return;
		}
		Map->DescribeSeenPlaces(Output);
	}));

void UMattekarMapSubsystem::DescribeSeenPlaces(FOutputDevice& Output) const
{
	Output.Logf(TEXT("AC_MAP_SEEN_PLACES player=0x%08X count=%d writable=%d"), SeenPlaces.GetPlayerIid(),
		SeenPlaces.GetPlaces().Num(), SeenPlaces.IsWritable() ? 1 : 0);
	for (const FAcSeenPlace& Place : SeenPlaces.GetPlaces())
	{
		Output.Logf(TEXT("  %s 0x%04X (%.1f, %.1f) \"%s\"%s%s"), FAcSeenPlaceStore::KindKey(Place.Kind), Place.Landblock,
			Place.Local.X, Place.Local.Y, *Place.Name, Place.Destination.IsEmpty() ? TEXT("") : TEXT(" -> "),
			*Place.Destination);
	}
}
