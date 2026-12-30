#include "AcMapDomain.h"

#include "AcDungeonMapService.h"
#include "AcMapDerethTime.h"
#include "AcCore/AcDatOverlay.h"
#include "AcInventoryDomain.h"
#include "AcUiInventoryModel.h"
#include "AcWorldNameQuery.h"
#include "AcWorldTooltipDomain.h"
#include "AcWorldStreamer.h"
#include "AcHousingDomain.h"
#include "AcMapRecall.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeReader.h"
#include "AcBridgeInput.h"
#include "AcFrameContext.h"
#include "AcMapCoordinates.h"
#include "AcMapSeenPlaces.h"
#include "HAL/PlatformTime.h"
#include "Engine/GameInstance.h"
#include "AcMapModel.h"
#include "AcMapSessionPolicy.h"
#include "AcUiWindowManager.h"
#include "AcLegacyViewDomain.h"
#include "AcRegionCalendarSource.h"
#include "AcRetailMapDomain.h"
#include "AcRetailUiDomain.h"
#include "MattekarMapSubsystem.h"

namespace
{
	constexpr float PlayerPositionRetentionSeconds = 1.0f;
}

void UAcMapDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Bridge = &Owner;
	Reader = Owner.GetReader();
	Input = Owner.GetInputSource();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	Inventory = Owner.GetDomain<UAcInventoryDomain>();
	WorldTooltip = Owner.GetDomain<UAcWorldTooltipDomain>();
	WorldStreamer = Owner.GetDomain<UAcWorldStreamer>();
	if (UWorld* World = Owner.GetWorld())
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			MapSubsystem = GameInstance->GetSubsystem<UMattekarMapSubsystem>();
		}
	}
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

// #5403: while Original View hosts retail's UI, the Map window is retail's World page; each view keeps its own open
// state.
static UAcRetailMapDomain* FindHostedRetailMap(const UAcBridgeSubsystem* Bridge)
{
	const UAcRetailUiDomain* Host = Bridge ? Bridge->GetDomain<UAcRetailUiDomain>() : nullptr;
	return Host && Host->IsHosting() ? Bridge->GetDomain<UAcRetailMapDomain>() : nullptr;
}

void UAcMapDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// The map window belongs to the game-instance map subsystem; this domain is its bridge.
	const TWeakObjectPtr<UAcMapDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Open = [Weak](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		(void)Tab;
		if (UAcRetailMapDomain* RetailMap = Weak.IsValid() ? FindHostedRetailMap(Weak->Bridge) : nullptr)
		{
			RetailMap->SetOpen(true);
			Outcome.Via = TEXT("UAcRetailMapDomain::SetOpen");
			return true;
		}
		UMattekarMapSubsystem* Map = Weak.IsValid() ? Weak->MapSubsystem.Get() : nullptr;
		Outcome.Via = TEXT("UMattekarMapSubsystem::OpenMap");
		return Map != nullptr && Map->OpenMap();
	};
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		if (UAcRetailMapDomain* RetailMap = Weak.IsValid() ? FindHostedRetailMap(Weak->Bridge) : nullptr)
		{
			RetailMap->SetOpen(false);
			Outcome.Via = TEXT("UAcRetailMapDomain::SetOpen");
			return true;
		}
		UMattekarMapSubsystem* Map = Weak.IsValid() ? Weak->MapSubsystem.Get() : nullptr;
		if (Map == nullptr)
		{
			return false;
		}
		Map->CloseMap();
		Outcome.Via = TEXT("UMattekarMapSubsystem::CloseMap");
		return true;
	};
	Hooks.Toggle = [Weak](FAcUiControlOutcome& Outcome)
	{
		if (UAcRetailMapDomain* RetailMap = Weak.IsValid() ? FindHostedRetailMap(Weak->Bridge) : nullptr)
		{
			RetailMap->SetOpen(!RetailMap->IsOpen());
			Outcome.Via = TEXT("UAcRetailMapDomain::SetOpen");
			return true;
		}
		UMattekarMapSubsystem* Map = Weak.IsValid() ? Weak->MapSubsystem.Get() : nullptr;
		if (Map == nullptr)
		{
			return false;
		}
		Map->ToggleMap();
		Outcome.Via = TEXT("UMattekarMapSubsystem::ToggleMap");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("Map"), MoveTemp(Hooks));
}

void UAcMapDomain::Deinitialize()
{
	OnBridgeLost();
	MapSubsystem = nullptr;
	Reader = nullptr;
	Input = nullptr;
	LegacyView = nullptr;
	WorldStreamer = nullptr;
	LastBridgeEpoch = 0;
	LastPlayerEpoch = 0;
	LastPlayerIid = 0;
	PlayerPositionMissSeconds = 0.0f;
}

void UAcMapDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (MapSubsystem == nullptr || MapSubsystem->GetMapModel() == nullptr)
	{
		return;
	}
	UAcMapModel* Model = MapSubsystem->GetMapModel();
	MapSubsystem->SetPresentationAllowed(!LegacyView ||
		LegacyView->GetNativePresentationMode() == EAcLegacyViewMode::Remastered);
	if (!Ctx.bInWorld)
	{
		const bool bConfirmedExit = AcMapSessionPolicy::IsConfirmedExit(false,
			Ctx.Frame != nullptr, Ctx.Frame != nullptr &&
			(Ctx.Frame->header.flags & AC_FRAME_IN_WORLD) != 0u);
		if (bConfirmedExit)
		{
			Model->SetPlayerPosition(false);
			LastBridgeEpoch = 0;
			LastPlayerEpoch = 0;
			LastPlayerIid = 0;
			PlayerPositionMissSeconds = 0.0f;
		}
		else
		{
			PlayerPositionMissSeconds += FMath::Max(Dt, 0.0f);
			if (PlayerPositionMissSeconds >= PlayerPositionRetentionSeconds)
			{
				Model->SetPlayerPosition(false);
			}
		}
		MapSubsystem->SetSessionInWorld(!bConfirmedExit && MapSubsystem->IsSessionInWorld());
		if (UAcDungeonMapService* DungeonMaps = MapSubsystem->GetDungeonMaps())
		{
			DungeonMaps->ClearPosition();
			if (DungeonMaps->IsPreviewing())
			{
				FeedDungeonMap(Ctx); // the UI gallery's pose builds its area out of world too
			}
		}
		MapSubsystem->SetTeleportAllowed(false);
		MapSubsystem->SetRecalls({});
		FeedDerethTime(Ctx);
		if (bConfirmedExit && !bSeenPlacesFlushedAtExit)
		{
			// Once per exit: a write that keeps failing is not tried again every tick (the game's end tries once more).
			MapSubsystem->FlushSeenPlaces();
			bSeenPlacesFlushedAtExit = true;
		}
		return;
	}

	bSeenPlacesFlushedAtExit = false;
	MapSubsystem->SetSessionInWorld(true);
	FeedDungeonMap(Ctx);
	FeedSeenPlaces(Ctx);
	FeedTeleport(Ctx);
	FeedRecall();
	if (Input != nullptr && Input->ConsumeActionPressed(TEXT("ui.map")))
	{
		// Retail's ToggleWorldPanel while Original View hosts retail's UI; else Mattekar's map, where it may show.
		if (UAcRetailMapDomain* RetailMap = FindHostedRetailMap(Bridge))
		{
			RetailMap->SetOpen(!RetailMap->IsOpen());
		}
		else if (MapSubsystem->IsPresentationAllowed())
		{
			MapSubsystem->ToggleMap();
		}
	}
	FeedDerethTime(Ctx);
	FAcMapPlayerState State;
	if (Reader == nullptr || !Reader->ReadMapPlayer(State) || Ctx.Frame == nullptr)
	{
		PlayerPositionMissSeconds += FMath::Max(Dt, 0.0f);
		if (PlayerPositionMissSeconds >= PlayerPositionRetentionSeconds)
		{
			Model->SetPlayerPosition(false);
		}
		return;
	}
	const bool bCurrentIdentity = State.bSnapshotValid &&
		State.BridgeEpoch == Ctx.BridgeEpoch && State.PlayerIid == Ctx.PlayerGuid &&
		State.ObservedFrame == Ctx.Frame->header.frame_index;
	if (bCurrentIdentity && !State.bMarkerValid)
	{
		PlayerPositionMissSeconds = 0.0f;
		// Never retain across a player/bridge generation change (character swap or teleport):
		// clear first so the SeenOutside retention below cannot surface the previous player's
		// position. The main path performs the same reset later for the valid-marker case.
		if (AcMapSessionPolicy::IsPlayerGenerationChanged(State, LastBridgeEpoch,
			LastPlayerEpoch, LastPlayerIid))
		{
			Model->SetPlayerPosition(false);
			LastBridgeEpoch = State.BridgeEpoch;
			LastPlayerEpoch = State.PlayerEpoch;
			LastPlayerIid = State.PlayerIid;
		}
		const FWorldPresentationContextV1& WorldPresentation = Ctx.WorldPresentation();
		// ADR 0026 section 4: a SeenOutside surface building sits at a real world location, but
		// retail invalidates its own map coordinate in any EnvCell. Rather than hide the marker,
		// retain the last authoritative position (the doorway) as an approximate, dimmed marker.
		// bInEnvCell && !bSuppressOverworld is true only for a classification-known SeenOutside
		// cell -- dungeons and unknown cells both suppress the overworld -- so this never fires
		// for an enclosed interior or an ambiguous cell. Require a coherent presentation context:
		// an incoherent frame copies the previous classification, which could otherwise leak a
		// SeenOutside verdict into a dungeon transition.
		const bool bKnownSurfaceBuilding = WorldPresentation.bCoherent &&
			WorldPresentation.bInEnvCell && !WorldPresentation.bSuppressOverworld;
		if (bKnownSurfaceBuilding && Model->HasPlayerPosition())
		{
			// The retained position is frozen at the doorway, but facing still tracks live from
			// the radar (its heading stays valid inside a SeenOutside building).
			const bool bHeadingValid = (Ctx.Frame->radar.flags & AC_RADAR_VALID) != 0u &&
				Ctx.Frame->radar.player_object_id == State.PlayerIid &&
				FMath::IsFinite(Ctx.Frame->radar.heading_degrees);
			Model->RetainPlayerPositionApproximate(bHeadingValid,
				Ctx.Frame->radar.heading_degrees);
		}
		else
		{
			// Only claim the enclosed-interior reason from a coherent classification; an incoherent
			// frame carries the previous cell's verdict, which could show "inside" just after
			// leaving a dungeon.
			Model->SetPlayerPositionUnavailable(
				AcMapSessionPolicy::ResolveUnavailablePositionState(
					WorldPresentation.bCoherent && WorldPresentation.bEnclosedInteriorKnown));
		}
		return;
	}
	if (!AcMapSessionPolicy::AcceptMarker(State, Ctx.BridgeEpoch,
		Ctx.PlayerGuid, Ctx.Frame->header.frame_index))
	{
		PlayerPositionMissSeconds += FMath::Max(Dt, 0.0f);
		if (PlayerPositionMissSeconds >= PlayerPositionRetentionSeconds)
		{
			Model->SetPlayerPosition(false);
		}
		return;
	}
	if (AcMapSessionPolicy::IsPlayerGenerationChanged(State, LastBridgeEpoch,
		LastPlayerEpoch, LastPlayerIid))
	{
		PlayerPositionMissSeconds = 0.0f;
		Model->SetPlayerPosition(false);
		LastBridgeEpoch = State.BridgeEpoch;
		LastPlayerEpoch = State.PlayerEpoch;
		LastPlayerIid = State.PlayerIid;
	}

	// Prefer the authoritative sub-cell pose over retail's cell-quantized map readout so the
	// marker moves smoothly within a cell. Outdoor landcells only, and only from a coherent
	// presentation context (an incoherent frame carries a stale pose); retail's coordinate is the
	// fallback and still drives EnvCells, which the branch above already handles. The derived
	// values position the marker (OutNormalized); the displayed coordinate stays retail's own
	// readout, so smoothing the marker never rewrites the reported coordinate.
	const FWorldPresentationContextV1& WorldPresentation = Ctx.WorldPresentation();
	FVector2D Normalized = FVector2D::ZeroVector;
	double DerivedEastWest = 0.0;
	double DerivedNorthSouth = 0.0;
	const bool bDerivedFromPose =
		WorldPresentation.bCoherent && WorldPresentation.bHavePlayerLandblock &&
		!WorldPresentation.bInEnvCell &&
		AcMapCoordinates::FromLandblockLocal(WorldPresentation.PlayerLandblock,
			WorldPresentation.PlayerAcLocalOrigin.X, WorldPresentation.PlayerAcLocalOrigin.Y,
			Normalized, DerivedEastWest, DerivedNorthSouth);
	if (!bDerivedFromPose && !AcMapCoordinates::ToNormalized(State.CoordinateEastWest,
		State.CoordinateNorthSouth, Normalized))
	{
		PlayerPositionMissSeconds += FMath::Max(Dt, 0.0f);
		if (PlayerPositionMissSeconds >= PlayerPositionRetentionSeconds)
		{
			Model->SetPlayerPosition(false);
		}
		return;
	}
	PlayerPositionMissSeconds = 0.0f;
	const bool bHeadingValid = (Ctx.Frame->radar.flags & AC_RADAR_VALID) != 0u &&
		Ctx.Frame->radar.player_object_id == State.PlayerIid &&
		FMath::IsFinite(Ctx.Frame->radar.heading_degrees);
	Model->SetPlayerPosition(true, Normalized, State.CoordinateEastWest,
		State.CoordinateNorthSouth, State.bCoordinateQueryValid, State.PlayerIid,
		bHeadingValid, Ctx.Frame->radar.heading_degrees);
}

void UAcMapDomain::FeedDungeonMap(const FAcFrameContextV2& Ctx)
{
	UAcDungeonMapService* DungeonMaps = MapSubsystem->GetDungeonMaps();
	const FWorldPresentationContextV1& World = Ctx.WorldPresentation();
	if (!DungeonMaps)
	{
		return;
	}
	if (DungeonMaps->IsPreviewing())
	{
		DungeonMaps->InterruptSightings();
		ServeDungeonMapBuild(*DungeonMaps); // the pose stands in for the world's cell
		return;
	}
	if (!World.bCoherent)
	{
		// An incoherent frame carries the previous cell's verdict: keep what is shown, but what it would have shown of
		// the world's objects was not seen, so a wait to forget one starts over.
		DungeonMaps->InterruptSightings();
		return;
	}
	FAcDungeonMapObservation Observation;
	Observation.bInEnclosedCell = World.bHavePlayerLandblock && World.bInEnvCell && World.bEnclosedInteriorKnown;
	Observation.PlayerIid = Ctx.PlayerGuid;
	if (Ctx.Frame && (Ctx.Frame->radar.flags & AC_RADAR_VALID) != 0u && Ctx.Frame->radar.player_object_id == Ctx.PlayerGuid &&
		FMath::IsFinite(Ctx.Frame->radar.heading_degrees))
	{
		Observation.bHeadingValid = true;
		Observation.HeadingDegrees = Ctx.Frame->radar.heading_degrees;
	}
	Observation.Landblock = World.PlayerLandblock;
	Observation.Cell = static_cast<uint16>(World.PlayerCellId & 0xFFFFu);
	Observation.Position = World.PlayerAcLocalOrigin;
	// When the client observed this frame, not when it was read: a source frame read again keeps its time, so it does
	// not age a wait to forget.
	Observation.Seconds = Ctx.PresentationFrame().SourceObservationTimeSeconds;
	// The doors and landmarks below are all the client knows only when its object list was not cut short.
	Observation.bSightingsComplete = Ctx.Frame && (Ctx.Frame->header.flags & AC_FRAME_TRUNCATED) == 0u;
	if (Observation.bInEnclosedCell && Ctx.Frame)
	{
		// The doors the client publishes now (ADR 0058 section 6); the service keeps those in the player's area.
		const uint32 Count = FMath::Min<uint32>(Ctx.Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcObject& Object = Ctx.Frame->objects[Index];
			if ((Object.cell_id >> 16) != World.PlayerLandblock)
			{
				continue;
			}
			if ((Object.flags & (AC_OBJ_IS_PORTAL | AC_OBJ_IS_LIFESTONE | AC_OBJ_IS_SWITCH)) != 0u)
			{
				// A portal, lifestone or switch (ADR 0058 section 6's landmarks), its origin landblock-local as a door's.
				FAcDungeonLandmarkSighting& Landmark = Observation.Landmarks.AddDefaulted_GetRef();
				Landmark.Kind = (Object.flags & AC_OBJ_IS_PORTAL) != 0u ? EAcDungeonLandmarkKind::Portal :
					(Object.flags & AC_OBJ_IS_LIFESTONE) != 0u ? EAcDungeonLandmarkKind::Lifestone :
					EAcDungeonLandmarkKind::Switch;
				Landmark.CellId = Object.cell_id;
				Landmark.Position = FVector(Object.origin.x, Object.origin.y, Object.origin.z);
				DescribeLandmark(Ctx, Object.object_id, Landmark);
				continue;
			}
			if ((Object.flags & AC_OBJ_IS_DOOR) == 0u)
			{
				continue;
			}
			// AC frames are relative to the cell's landblock (as an EnvCell's own position is), the space the area's
			// geometry is in: a door's origin is landblock-local as it stands (seen live: Glenden Wood's at
			// 0x01E3021E in its opening's footprint, Drudge Hideout's gate at 0x019E0113 on its cell's floor middle).
			FAcDungeonDoorSighting& Door = Observation.Doors.AddDefaulted_GetRef();
			Door.CellId = Object.cell_id;
			Door.Position = FVector(Object.origin.x, Object.origin.y, Object.origin.z);
			Door.Rotation = FQuat(Object.rotation.x, Object.rotation.y, Object.rotation.z, Object.rotation.w);
		}
	}
	if (WorldStreamer)
	{
		DungeonMaps->SetGeometryRevision(WorldStreamer->GetDatRoomGeometryRevision());
	}
	DungeonMaps->Observe(Observation);
	ServeDungeonMapBuild(*DungeonMaps);
}

void UAcMapDomain::DescribeLandmark(const FAcFrameContextV2& Ctx, uint32 Iid, FAcDungeonLandmarkSighting& OutLandmark) const
{
	DescribeObject(Ctx, Iid, OutLandmark.Kind == EAcDungeonLandmarkKind::Portal, OutLandmark.Name, OutLandmark.Destination);
}

void UAcMapDomain::DescribeObject(const FAcFrameContextV2& Ctx, uint32 Iid, bool bPortal, FString& OutName,
	FString& OutDestination) const
{
	// Its name: the radar's (portals, lifestones and people show on it), else the world tooltip's, once it has asked.
	const AcRadarFrame& Radar = Ctx.Frame->radar;
	const uint32 Contacts = (Radar.flags & AC_RADAR_VALID) != 0u ? FMath::Min<uint32>(Radar.contact_count, AC_BRIDGE_MAX_RADAR_CONTACTS) : 0u;
	// A zoomed-out Compass (#8743) has the native session add contacts past the game's range: keep to it.
	const float VisibleSquared = FMath::Square(FMath::Max(0.0f, Radar.range - 1.0f));
	for (uint32 Index = 0; Index < Contacts; ++Index)
	{
		const AcVec3& Relative = Radar.contacts[Index].relative;
		if (Radar.contacts[Index].object_id == Iid && FMath::Square(Relative.x) + FMath::Square(Relative.y) < VisibleSquared)
		{
			OutName = UTF8_TO_TCHAR(Radar.contacts[Index].name);
			break;
		}
	}
	if (OutName.IsEmpty() && WorldTooltip)
	{
		if (const FAcWorldNameEntry* Entry = WorldTooltip->GetNameQuery().Find(Iid); Entry && Entry->IsNamed())
		{
			OutName = Entry->Name;
		}
	}
	// A portal's destination: its examine detail's, once the player has examined it.
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryDetail Detail;
	if (bPortal && Model && Model->GetItemDetail(static_cast<int64>(Iid), Detail) &&
		Detail.State == EAcUiInventoryDetailState::Known && Detail.Extras.Use.Has(AC_ITEM_USE_DESTINATION))
	{
		OutDestination = Detail.Extras.Use.Destination;
	}
}

void UAcMapDomain::FeedTeleport(const FAcFrameContextV2& Ctx)
{
	// The server names an admin character "+Name" (its own name as the client has it), and only an admin's @tele runs.
	const bool bAdmin = WorldTooltip && Ctx.PlayerGuid != 0u && WorldTooltip->FindOwnName(Ctx.PlayerGuid).StartsWith(TEXT("+"));
	MapSubsystem->SetTeleportAllowed(bAdmin);
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	if (MapSubsystem->ConsumeTeleportRequest(EastWest, NorthSouth) &&
		!(Bridge && Bridge->RequestChatCommand(UMattekarMapSubsystem::MakeTeleportCommand(EastWest, NorthSouth))))
	{
		// Not retried: the player sees it was not sent and clicks again, rather than a teleport landing later.
		MapSubsystem->ReportTeleportNotSent();
	}
}

void UAcMapDomain::FeedRecall()
{
	const UAcHousingDomain* Housing = Bridge ? Bridge->GetDomain<UAcHousingDomain>() : nullptr;
	MapSubsystem->SetRecalls(AcMapRecall::Find(Housing ? Housing->GetModel() : nullptr,
		Bridge ? Bridge->GetSocialModel() : nullptr));
	if (const TOptional<EAcMapRecall> Recall = MapSubsystem->ConsumeRecallRequest())
	{
		MapSubsystem->FinishRecall(Bridge && Bridge->RequestChatCommand(AcMapRecall::MakeCommand(*Recall)));
	}
}

void UAcMapDomain::FeedDerethTime(const FAcFrameContextV2& Ctx)
{
	if (!MapSubsystem->IsMapOpen())
	{
		LastDerethTimeFeedSeconds = -1.0;
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (LastDerethTimeFeedSeconds >= 0.0 && Now - LastDerethTimeFeedSeconds < DerethTimeFeedSeconds)
	{
		return;
	}
	LastDerethTimeFeedSeconds = Now;
	const TOptional<double> GameTime = Ctx.bInWorld ? AcRegionCalendarSource::ReadGameTime(Ctx) : TOptional<double>();
	MapSubsystem->SetDerethTime(GameTime.IsSet()
		? AcMapDerethTime::Read(AcRegionCalendarSource::FindForSession(Ctx.Reader), *GameTime) : FAcMapDerethTime());
}

void UAcMapDomain::FeedSeenPlaces(const FAcFrameContextV2& Ctx)
{
	if (!Ctx.Frame || Ctx.PlayerGuid == 0u)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (LastSeenPlacesFeedSeconds >= 0.0 && Now - LastSeenPlacesFeedSeconds < SeenPlacesFeedSeconds)
	{
		return;
	}
	LastSeenPlacesFeedSeconds = Now;
	TArray<FAcSeenPlace, TInlineAllocator<16>> Sightings;
	// Seen outdoors, or in a building the outdoors shows through: a dungeon's objects stand in no part of Dereth's map
	// (its landblock is the dungeon's own), and a cell not yet classified may be one. Fed with none there all the same,
	// so the character's places load wherever it enters the world.
	const FWorldPresentationContextV1& World = Ctx.WorldPresentation();
	const bool bInDereth = World.bCoherent && World.bHavePlayerLandblock && !World.bSuppressOverworld;
	const uint32 Count = bInDereth ? FMath::Min<uint32>(Ctx.Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS) : 0u;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcObject& Object = Ctx.Frame->objects[Index];
		constexpr uint32 PlaceKinds = AC_OBJ_IS_PORTAL | AC_OBJ_IS_LIFESTONE | AC_OBJ_IS_VENDOR;
		// What the client draws: a hidden object is not seen, and one in no cell stands nowhere.
		if ((Object.flags & PlaceKinds) == 0u || (Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_NODRAW)) != 0u ||
			Object.cell_id == 0u)
		{
			continue;
		}
		FAcSeenPlace& Sighting = Sightings.AddDefaulted_GetRef();
		Sighting.Kind = (Object.flags & AC_OBJ_IS_PORTAL) != 0u ? EAcSeenPlaceKind::Portal :
			(Object.flags & AC_OBJ_IS_LIFESTONE) != 0u ? EAcSeenPlaceKind::Lifestone : EAcSeenPlaceKind::Vendor;
		// Landblock-local, in a building's cells as outdoors (an EnvCell's frame is its landblock's).
		Sighting.Landblock = Object.cell_id >> 16;
		Sighting.Local = FVector2D(Object.origin.x, Object.origin.y);
		DescribeObject(Ctx, Object.object_id, Sighting.Kind == EAcSeenPlaceKind::Portal, Sighting.Name, Sighting.Destination);
	}
	MapSubsystem->ObserveSeenPlaces(Ctx.PlayerGuid, Sightings, Now);
}

void UAcMapDomain::ServeDungeonMapBuild(UAcDungeonMapService& DungeonMaps)
{
	uint32 Landblock = 0;
	uint16 Cell = 0;
	if (!DungeonMaps.TakeBuildRequest(Landblock, Cell))
	{
		return;
	}
	// One seek-read of the player's landblock, once per enclosed area; the build runs on a worker.
	TArray<TPair<uint32, FAcEnvCell>> Cells;
	bool bPending = false;
	const bool bLiveNative = !DungeonMaps.IsPreviewing() && AcCore::AreWorldDatRequestsEnabled();
	const bool bRead = WorldStreamer && (bLiveNative
		? WorldStreamer->SnapshotNativeDungeonMap(Landblock, Cell, Cells, bPending)
		: WorldStreamer->SnapshotEnvCellBlock(Landblock, Cells));
	if (bRead && !Cells.IsEmpty())
	{
		DungeonMaps.Build(Landblock, Cell, MoveTemp(Cells));
	}
	else if (bPending)
	{
		DungeonMaps.DeferBuild();
	}
	else
	{
		DungeonMaps.BuildFailed(Landblock, Cell);
	}
}

void UAcMapDomain::OnBridgeLost()
{
	PlayerPositionMissSeconds = 0.0f;
	if (MapSubsystem && MapSubsystem->GetDungeonMaps())
	{
		MapSubsystem->GetDungeonMaps()->ClearPosition();
	}
	if (MapSubsystem != nullptr && MapSubsystem->GetMapModel() != nullptr)
	{
		MapSubsystem->GetMapModel()->SetPlayerPosition(false);
	}
}
