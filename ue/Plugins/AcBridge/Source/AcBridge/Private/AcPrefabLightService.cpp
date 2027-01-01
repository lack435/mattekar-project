#include "AcPrefabLightService.h"
#include "AcPlacedContent.h"

#include "Components/PointLightComponent.h"
#include "Engine/World.h"
#include "AcAncientSanctuary.h"
#if WITH_EDITOR
#include "AcHoltburgPresentationComponent.h"
#include "AcVissidalTrial.h"
#endif
#include "AcAssetLibrary.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCastleFortifications.h"
#include "AcCragstoneStructures.h"
#include "AcDungeonDressing.h"
#include "AcDungeonLightRules.h"
#include "AcObjectMirror.h"
#include "AcInteriorLightMoods.h"
#include "AcPrefabLightSlotComponent.h"
#include "AcPresentationFrame.h"
#include "AcRetiredMarkers.h"
#include "AcTownWallTorches.h"
#include "AcWorldStreamer.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Util/AcFrameMath.h"

// A room resolves once its inputs have been quiet this long: its cells build over several frames,
// and a lit server object can flicker in and out of the table as it spawns.
static constexpr double AcPrefabLightSettleSeconds = 0.75;
static constexpr double AcPrefabLightServerScanSeconds = 0.5;
// Cells of one building share its frame; a copy is keyed by that frame to this precision (cm).
static constexpr double AcPrefabLightFrameKeyCm = 10.0;
// A room waits for all its cells before it lights anything (a part-built room would light slots its
// other cells' lamps cover), unless a cell never builds: then it resolves on what it has.
static constexpr double AcPrefabLightIncompleteTimeoutSeconds = 20.0;
// A room's lamps can arrive from the server after its cells are built and it first lights. For this
// long after it first resolves with its cells they still take over a slot's role; after it a lit slot
// stays lit (Held), so a lamp that turns up in front of the player never takes a fixture away.
static constexpr double AcPrefabLightServerLightGraceSeconds = 5.0;

static FTransform AcZeroOriginPlacement(uint32 Landblock, const FVector& AcPos, const FQuat& AcRot)
{
	FAcScenePlacement Placement;
	Placement.AcPos = AcPos;
	Placement.AcRot = AcRot;
	return AcUtil::PlacementWorldTransform(Landblock, Placement, FIntVector::ZeroValue);
}

/** A copy of one room: the building's frame (to AcPrefabLightFrameKeyCm) and the room's name. */
static FString AcPrefabRoomKey(uint32 Landblock, const FTransform& Frame, const FAcLightRoom& Room)
{
	const FVector Location = Frame.GetLocation() / AcPrefabLightFrameKeyCm;
	return FString::Printf(TEXT("%04X:%lld:%lld:%lld:%s/%s"), Landblock, FMath::RoundToInt64(Location.X),
		FMath::RoundToInt64(Location.Y), FMath::RoundToInt64(Location.Z), *Room.Prefab, *Room.Name);
}

void UAcPrefabLightService::Initialize(UAcAssetLibrary* InAssets, UAcEffectsDomain* InEffects, UAcObjectMirror* InMirror)
{
	Assets = InAssets;
	Effects = InEffects;
	Mirror = InMirror;
}

bool UAcPrefabLightService::IsLightSource(uint32 ModelId) const
{
	// A hearth's glow lights too little of a room to count toward its minimum (#3091). A fixture lit as its lit
	// twin (a bare part, the hanging lantern: EffectsSetup) counts as that twin's light.
	return (Assets && Assets->SetupLightDefs.Contains(AcAuthoredProp::EffectsSetup(ModelId))) ||
		AcAuthoredProp::HasForgeHeat(AcAuthoredProp::Role(ModelId)) ||
		AcAuthoredProp::Role(ModelId) == AcAuthoredProp::ERole::GharundimHangingLantern;
}

bool UAcPrefabLightService::IsVisibleFixture(uint32 ModelId) const
{
	if (!Assets || !Assets->IsSetupMeshEmptyByDesign(ModelId)) { return true; }
	return Assets->FindSetupParticleSpecs(AcAuthoredProp::EffectsSetup(ModelId)) != nullptr;
}

void UAcPrefabLightService::SetSanctuarySpireKey(UPointLightComponent& Light, bool bPresent, double NowSeconds)
{
	const TWeakObjectPtr<UPointLightComponent> Source(&Light);
	SanctuarySpireKeys.RemoveAll([&Source](const TWeakObjectPtr<UPointLightComponent>& Known)
	{
		return !Known.IsValid() || Known.HasSameIndexAndSerialNumber(Source);
	});
	if (bPresent)
	{
		SanctuarySpireKeys.Add(Source);
	}
	// The fixture changed, so let it take over from (or hand back to) an already settled fallback torch in every
	// room it lights, by the test Gather counts it with (a room in a neighbouring landblock included). A room whose
	// cells build later counts it when it first resolves.
	for (TPair<FString, FRoomState>& Pair : Rooms)
	{
		if (IsUnderLight(Pair.Value, Light))
		{
			Pair.Value.bResolved = false;
			Pair.Value.DirtySince = NowSeconds;
		}
	}
}

bool UAcPrefabLightService::IsUnderLight(const FRoomState& State, const UPointLightComponent& Light) const
{
	const FVector WorldLocation = Light.GetComponentLocation();
	for (const uint32 CellId : State.Cells)
	{
		const FCellState* Cell = Cells.Find(CellId);
		const UStaticMeshComponent* Shell = Cell ? Cell->Shell.Get() : nullptr;
		if (!Shell)
		{
			continue;
		}
		// Within the cell's footprint, and close enough above its floor that the light reaches it.
		const FBox Bounds = Shell->Bounds.GetBox();
		const double Drop = WorldLocation.Z - Bounds.Min.Z;
		if (WorldLocation.X >= Bounds.Min.X && WorldLocation.X <= Bounds.Max.X &&
			WorldLocation.Y >= Bounds.Min.Y && WorldLocation.Y <= Bounds.Max.Y && Drop >= 0.0 &&
			Drop <= Light.AttenuationRadius)
		{
			return true;
		}
	}
	return false;
}

void UAcPrefabLightService::OnEnvCellRealized(uint32 FullCellId, const FAcEnvCell& Cell,
	TConstArrayView<FAcScenePlacement> ContainedStatics, AActor* Shell, double NowSeconds)
{
	UStaticMeshComponent* ShellMesh = Shell ? Shell->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	if (!ShellMesh) { return; }
	FCellState State;
	State.Shell = ShellMesh;
	State.ShapeKey = Cell.ShapeKey;
	State.Landblock = FullCellId >> 16;
	// A dungeon cell is kept too, so the slot editor can pick it; only a finish room takes it.
	Cell.TryGetSeenOutside(State.bSurface);
	State.Surfaces = Cell.Surfaces;
	State.Surfaces.Sort();
	State.Frame = AcZeroOriginPlacement(State.Landblock, Cell.AcPos, Cell.AcRot);
	// An authored kit's own wall torches light the room as a lamp does (#3640): their flames, mounted on
	// the cell itself (in its frame) or on one of its statics. A kit missing its content shows none.
	for (const FTransform& Mount : AcCragstoneStructures::ShownTorchMounts(Cell.ShapeKey))
	{
		State.Lights.Add(FCellLight{Mount.TransformPosition(AcWallTorchFlameOffset)});
	}
	TArray<FAcScenePlacement, TInlineAllocator<32>> Statics(Cell.Statics);
	Statics.Append(ContainedStatics.GetData(), ContainedStatics.Num());
	for (const FAcScenePlacement& Static : Statics)
	{
		const FTransform Local = AcUtil::PlacementWorldTransform(State.Landblock, Static, FIntVector::ZeroValue)
			.GetRelativeTransform(State.Frame);
		if (IsLightSource(Static.ModelId) && !AcRetiredMarkers::IsOwned(Cell, FullCellId, Static, [this, FullCellId](uint16 Index)
				{ return FindDungeonCell((FullCellId & 0xFFFF0000u) | Index); }))
		{
			State.Lights.Add(FCellLight{Local.GetLocation(), IsVisibleFixture(Static.ModelId) ? 0u : Static.ModelId});
		}
		for (const FTransform& Mount : AcCastleFortifications::ShownTorchMounts(Static.ModelId))
		{
			State.Lights.Add(FCellLight{Local.TransformPosition(Mount.TransformPosition(AcWallTorchFlameOffset))});
		}
		// The furniture is built by now, so its mesh is resident; a mesh-less marker blocks nothing.
		if (const UStaticMesh* Mesh = Assets ? Assets->ResolveStreamedMesh(Static.ModelId) : nullptr)
		{
			State.Props.Add(Mesh->GetBoundingBox().TransformBy(Local));
		}
	}
	// A rebuilt cell (a setup refresh) replaces its earlier record.
	if (const FString* Key = RoomKeyByCell.Find(FullCellId))
	{
		if (FRoomState* Room = Rooms.Find(*Key)) { Room->Cells.Remove(FullCellId); }
		RoomKeyByCell.Remove(FullCellId);
	}
	const bool bSurface = State.bSurface;
	Cells.Add(FullCellId, MoveTemp(State));
	Assign(FullCellId, NowSeconds);
	// A dungeon is lit by its set's rules (its recipe's light rules): no table room could name every cell of it.
	if (!bSurface) { AssignRules(FullCellId, Cell, NowSeconds); }
}

void UAcPrefabLightService::SetDungeonSourceForTesting(TFunction<const FAcEnvCell*(uint32)> InFindCell,
	TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>> InRules)
{
	TestFindCell = MoveTemp(InFindCell);
	TestRules = MoveTemp(InRules);
}

const FAcEnvCell* UAcPrefabLightService::FindDungeonCell(uint32 FullCellId) const
{
	if (TestFindCell) { return TestFindCell(FullCellId); }
	const UAcWorldStreamer* Streamer = Cast<UAcWorldStreamer>(GetOuter());
	return Streamer ? Streamer->FindEnvCellData(FullCellId) : nullptr;
}

const FAcLightRoom* UAcPrefabLightService::RoomOf(const FRoomState& State) const
{
	if (State.TrialRoom) { return State.TrialRoom.Get(); }
	return State.RuleRoom ? State.RuleRoom.Get() : FAcPrefabLightTable::Shipped().GetRoom(State.RoomIndex);
}

/** A rule room's key: its anchor cell and its rule ("<set>/<rule>"). */
static FString AcRuleRoomKey(uint32 Anchor, const FString& Rule)
{
	return FString::Printf(TEXT("rule:%08X:%s"), Anchor, *Rule);
}

void UAcPrefabLightService::RemoveRuleRoom(const FString& Key)
{
	FRoomState* State = Rooms.Find(Key);
	if (!State || !State->RuleRoom) { return; }
	for (TPair<FString, TWeakObjectPtr<UAcPrefabLightSlotComponent>>& Placed : State->Placed)
	{
		if (Placed.Value.IsValid()) { Placed.Value->DestroyComponent(); }
	}
	for (const uint32 Cell : State->ExpectedCells) { RuleRoomsByCell.RemoveSingle(Cell, Key); }
	Rooms.Remove(Key);
}

void UAcPrefabLightService::AssignRules(uint32 FullCellId, const FAcEnvCell& Cell, double NowSeconds)
{
	// A rebuilt cell (a recipe reload, a setup refresh) takes the rules as they are now.
	const FString Prefix = FString::Printf(TEXT("rule:%08X:"), FullCellId);
	TArray<FString> Stale;
	for (const TPair<FString, FRoomState>& Pair : Rooms)
	{
		if (Pair.Value.RuleRoom && Pair.Key.StartsWith(Prefix)) { Stale.Add(Pair.Key); }
	}
	for (const FString& Key : Stale) { RemoveRuleRoom(Key); }
	// The rooms that reach this cell weigh its lights and props now.
	TArray<FString> Reaching;
	RuleRoomsByCell.MultiFind(FullCellId, Reaching);
	for (const FString& Key : Reaching)
	{
		if (FRoomState* Room = Rooms.Find(Key))
		{
			Room->Cells.Add(FullCellId);
			Room->DirtySince = NowSeconds;
		}
	}
	const UAcWorldStreamer* Streamer = Cast<UAcWorldStreamer>(GetOuter());
	const UAcDungeonDressing* Dressing = Streamer ? Streamer->GetDungeonDressing() : nullptr;
	if (!Dressing && !TestFindCell) { return; }
	auto FindFull = [this](uint32 Id) { return FindDungeonCell(Id); };
	const uint32 Landblock = FullCellId >> 16;
	auto FindCell = [&FindFull, Landblock](uint16 Index) { return FindFull((Landblock << 16) | Index); };
	auto IsLit = [this](const FAcEnvCell& Other)
	{
		return Other.Statics.ContainsByPredicate([this](const FAcScenePlacement& Static)
		{
			return IsLightSource(Static.ModelId) && IsVisibleFixture(Static.ModelId);
		});
	};
	TArray<AcDungeonLightRules::FRuleRoom> Generated;
	const uint64 GeometryRevision = Streamer ? Streamer->GetDatRoomGeometryRevision() : 0;
	if (Landblock != ChamberLandblock || GeometryRevision != ChamberGeometryRevision)
	{
		ActiveChamberSurvey = {};
		ChamberLandblock = Landblock;
		ChamberGeometryRevision = GeometryRevision;
	}
	for (const TSharedPtr<const AcDungeonLightRules::FRuleSet>& Rules : TestFindCell ? TestRules : Dressing->GetLightRules())
	{
		AcDungeonLightRules::Generate(*Rules, Cell, FindCell, IsLit, Generated, TestFindCell ? nullptr : &ActiveChamberSurvey);
	}
	if (!Generated.IsEmpty() && UAcDungeonDressing::RoomUsesGreyMasonry(Cell, FindCell))
	{
		return;
	}
	const FCellState& Anchor = Cells.FindChecked(FullCellId);
	for (AcDungeonLightRules::FRuleRoom& Rule : Generated)
	{
		const FString Key = AcRuleRoomKey(FullCellId, Rule.Key);
		FRoomState& State = Rooms.Add(Key);
		State.RuleRoom = MakeShared<const FAcLightRoom>(MoveTemp(Rule.Room));
		State.bVisibleLightsOnly = Rule.bVisibleLightsOnly;
		State.Landblock = Landblock;
		State.Frame = Anchor.Frame;
		State.AnchorCell = FullCellId;
		State.FirstSeen = NowSeconds;
		State.DirtySince = NowSeconds;
		State.ExpectedCells.Add(FullCellId);
		State.LightCells.Add(FullCellId);
		for (const uint16 Index : Rule.Reach)
		{
			const uint32 Other = (Landblock << 16) | Index;
			if (FindFull(Other)) { State.ExpectedCells.Add(Other); }
		}
		for (const uint16 Index : Rule.LightReach) { State.LightCells.Add((Landblock << 16) | Index); }
		for (const uint32 Other : State.ExpectedCells)
		{
			RuleRoomsByCell.Add(Other, Key);
			if (Cells.Contains(Other)) { State.Cells.Add(Other); }
		}
	}
}

void UAcPrefabLightService::DirtyRuleRoomsNear(const FRoomState& Table, double NowSeconds)
{
	TArray<FString> Keys;
	for (const uint32 Cell : Table.Cells)
	{
		TArray<FString> Reaching;
		RuleRoomsByCell.MultiFind(Cell, Reaching);
		Keys.Append(Reaching);
	}
	for (const FString& Key : Keys)
	{
		if (FRoomState* Room = Rooms.Find(Key)) { Room->DirtySince = NowSeconds; }
	}
}

void UAcPrefabLightService::Assign(uint32 FullCellId, double NowSeconds)
{
	const FCellState* Cell = Cells.Find(FullCellId);
	if (Cell && !Cell->bSurface)
	{
		AssignFinish(FullCellId, NowSeconds);
		return;
	}
	const FAcPrefabLightTable& Table = FAcPrefabLightTable::Shipped();
	const FAcLightRoom* Room = Cell ? Table.FindRoom(Cell->ShapeKey) : nullptr;
	if (!Room) { return; }
	const int32 TableIndex = Table.IndexOf(*Room);
	TSharedPtr<const FAcLightRoom> TrialRoom;
	if ((Cell->ShapeKey >> 16) == 0x03E2 && AcAncientSanctuary::IsTrialEnabled())
	{
		TrialRoom = Room->SanctuaryVariant(Cell->ShapeKey);
	}
#if WITH_EDITOR
	else if ((Cell->ShapeKey == 0x06160001u || Cell->ShapeKey == 0x06160004u) &&
		AcVissidalTrial::IsEnabled() && Cell->Shell.IsValid() &&
		UAcHoltburgPresentationComponent::ReplacesSource(*Cell->Shell.Get()))
	{
		// Use both authored wall fixtures in the carved lofts. The usual
		// clearance and existing-light checks still govern each slot.
		TSharedPtr<FAcLightRoom> Loft = MakeShared<FAcLightRoom>(*Room);
		Loft->Minimum = 2;
		Loft->GloomyMinimum = 2;
		TrialRoom = MoveTemp(Loft);
	}
#endif
	if (TrialRoom)
	{
		Room = TrialRoom.Get();
	}
	const FString Key = AcPrefabRoomKey(Cell->Landblock, Cell->Frame, *Room);
	FRoomState& State = Rooms.FindOrAdd(Key);
	if (State.ExpectedCells.IsEmpty())
	{
		State.FirstSeen = NowSeconds;
		TArray<uint32> Siblings;
		if (const UAcWorldStreamer* Streamer = Cast<UAcWorldStreamer>(GetOuter()))
		{
			Streamer->GetLandblockEnvCellIds(Cell->Landblock, Siblings);
			for (const uint32 Sibling : Siblings)
			{
				const FAcEnvCell* Data = Streamer->FindEnvCellData(Sibling);
				bool bSiblingOutside = false;
				if (Data && Room->CellShapes.Contains(Data->ShapeKey) && Data->TryGetSeenOutside(bSiblingOutside) &&
					bSiblingOutside && AcPrefabRoomKey(Cell->Landblock,
						AcZeroOriginPlacement(Cell->Landblock, Data->AcPos, Data->AcRot), *Room) == Key)
				{
					State.ExpectedCells.Add(Sibling);
				}
			}
		}
		State.ExpectedCells.Add(FullCellId);
	}
	State.RoomIndex = TableIndex;
	State.TrialRoom = MoveTemp(TrialRoom);
	State.bVisibleLightsOnly = Room->bVisibleLightsOnly;
	State.Landblock = Cell->Landblock;
	State.Frame = Cell->Frame;
	State.Cells.Add(FullCellId);
	State.DirtySince = NowSeconds;
	RoomKeyByCell.Add(FullCellId, Key);
}

// Read the complete portal run, including cells that have not streamed yet. Pair ten-metre
// straights from the same end regardless of their local rotation or arrival order.
static uint32 StraightPassagePartner(const UAcWorldStreamer& Streamer, uint32 FullCellId,
	const FAcLightRoomFinishCell& Finish, bool& bOutMember)
{
	bOutMember = false;
	const FAcEnvCell* Cell = Streamer.FindEnvCellData(FullCellId);
	if (!Cell) { return 0; }
	FVector Axis = Cell->AcRot.GetAxisY();
	if ((FMath::Abs(Axis.X) >= FMath::Abs(Axis.Y) ? Axis.X : Axis.Y) < 0) { Axis = -Axis; }
	const uint32 Block = FullCellId & 0xFFFF0000;
	auto Neighbour = [&](const FAcEnvCell& From, double Distance)
	{
		for (const FAcEnvCellPortal& Portal : From.Portals)
		{
			if (Portal.OtherCell == 0xFFFF) { continue; }
			const uint32 Id = Block | Portal.OtherCell;
			const FAcEnvCell* Other = Streamer.FindEnvCellData(Id);
			if (Other && Other->AcPos.Equals(From.AcPos + Axis * Distance, .01) &&
				FMath::Abs(FVector::DotProduct(Other->AcRot.GetAxisY(), Axis)) > .9999 &&
				Finish.Matches(Other->ShapeKey, Other->Surfaces))
			{
				return Id;
			}
		}
		return 0u;
	};
	const uint32 Previous = Neighbour(*Cell, -10.);
	for (uint32 Id = Previous; Id; Id = Neighbour(*Streamer.FindEnvCellData(Id), -10.))
	{
		bOutMember = !bOutMember;
	}
	return bOutMember ? Previous : Neighbour(*Cell, 10.);
}

static constexpr const TCHAR* StraightTorchRoom = TEXT("reinforced-straight-passage");

void UAcPrefabLightService::AssignFinish(uint32 FullCellId, double NowSeconds)
{
	const FCellState& Cell = Cells.FindChecked(FullCellId);
	const FAcPrefabLightTable& Table = FAcPrefabLightTable::Shipped();
	const FAcLightRoom* Room = Table.FindFinishAnchor(Cell.ShapeKey, Cell.Surfaces);
	const UAcWorldStreamer* Streamer = Cast<UAcWorldStreamer>(GetOuter());
	bool bPairMember = false;
	const uint32 Partner = Room && Room->Name == StraightTorchRoom && Streamer ?
		StraightPassagePartner(*Streamer, FullCellId, Room->FinishCells[0], bPairMember) : 0;
	if (!Room || bPairMember)
	{
		// Another finish cell of a copy whose anchor is already here (a ceiling cap, an upper storey).
		ClaimFinishMember(FullCellId, NowSeconds);
		return;
	}
	const FString Key = AcPrefabRoomKey(Cell.Landblock, Cell.Frame, *Room);
	if (!Rooms.Contains(Key))
	{
		const uint32 Landblock = Cell.Landblock;
		TSet<uint32> Expected;
		const bool bCopy = Streamer && AcPrefabLightSlots::GroupFinishCopy(*Room, FullCellId,
			[Streamer, Landblock](uint32 CellId, AcPrefabLightSlots::FFinishCellData& OutCell)
			{
				const FAcEnvCell* Data = (CellId >> 16) == Landblock ? Streamer->FindEnvCellData(CellId) : nullptr;
				if (!Data) { return false; }
				OutCell.ShapeKey = Data->ShapeKey;
				OutCell.Surfaces = Data->Surfaces;
				for (const FAcEnvCellPortal& Portal : Data->Portals)
				{
					if (Portal.OtherCell != 0xFFFF) { OutCell.Neighbours.Add((Landblock << 16) | Portal.OtherCell); }
				}
				return true;
			}, Expected);
		// The shape and finish of the anchor alone, without the room's other cells around it, is not
		// this room (the Academy's stair room is the greeter room's shape and finish under a loft).
		if (!bCopy) { return; }
		if (Partner) { Expected.Add(Partner); }
		FRoomState& State = Rooms.Add(Key);
		State.FirstSeen = NowSeconds;
		State.ExpectedCells = MoveTemp(Expected);
		State.RoomIndex = Table.IndexOf(*Room);
		State.bVisibleLightsOnly = Room->bVisibleLightsOnly;
		State.Landblock = Cell.Landblock;
		State.Frame = Cell.Frame;
		State.AnchorCell = FullCellId;
	}
	FRoomState& State = Rooms.FindChecked(Key);
	State.Cells.Add(FullCellId);
	State.DirtySince = NowSeconds;
	RoomKeyByCell.Add(FullCellId, Key);
	// Its other cells may already be built; and an anchor never stays another copy's member.
	TArray<uint32> Members = State.ExpectedCells.Array();
	Members.Add(FullCellId);
	for (const uint32 Member : Members)
	{
		if (Cells.Contains(Member)) { ClaimFinishMember(Member, NowSeconds); }
	}
}

void UAcPrefabLightService::ClaimFinishMember(uint32 FullCellId, double NowSeconds)
{
	// A cell two copies expect (a shared corridor, a cap above two rooms) belongs to one, the same
	// whatever arrived first: its own copy when it anchors one, else the copy with the lowest anchor.
	FString OwnerKey;
	uint32 OwnerAnchor = MAX_uint32;
	for (const TPair<FString, FRoomState>& Pair : Rooms)
	{
		// A rule room reaches cells without owning them; only table copies claim.
		const uint32 Anchor = Pair.Value.RuleRoom ? 0 : Pair.Value.AnchorCell;
		if (!Anchor || OwnerAnchor == FullCellId) { continue; }
		// Only a copy whose anchor is built can hold a member: its slots stand in the anchor's frame.
		const bool bExpects = Pair.Value.ExpectedCells.Contains(FullCellId) && Pair.Value.Cells.Contains(Anchor);
		if (Anchor == FullCellId || (bExpects && Anchor < OwnerAnchor))
		{
			OwnerKey = Pair.Key;
			OwnerAnchor = Anchor;
		}
	}
	if (OwnerKey.IsEmpty()) { return; }
	for (TPair<FString, FRoomState>& Pair : Rooms)
	{
		// A copy that lost it keeps expecting it (IsComplete counts it as another's), so it can take it
		// back if the owner streams out.
		if (!Pair.Value.RuleRoom && Pair.Value.AnchorCell && Pair.Key != OwnerKey && Pair.Value.Cells.Remove(FullCellId) > 0)
		{
			Pair.Value.DirtySince = NowSeconds;
		}
	}
	FRoomState& Owner = Rooms.FindChecked(OwnerKey);
	if (!Owner.Cells.Contains(FullCellId))
	{
		Owner.Cells.Add(FullCellId);
		Owner.DirtySince = NowSeconds;
	}
	RoomKeyByCell.Add(FullCellId, OwnerKey);
}

void UAcPrefabLightService::OnTableChanged(double NowSeconds)
{
	TMap<FString, FRoomState> Previous = MoveTemp(Rooms);
	Rooms.Reset();
	RoomKeyByCell.Reset();
	// The rule rooms are the recipes', not the table's: they stay, and weigh the table's lights afresh.
	for (auto It = Previous.CreateIterator(); It; ++It)
	{
		if (!It.Value().RuleRoom) { continue; }
		It.Value().DirtySince = NowSeconds;
		Rooms.Add(It.Key(), MoveTemp(It.Value()));
		It.RemoveCurrent();
	}
	TArray<uint32> CellIds;
	Cells.GetKeys(CellIds);
	for (const uint32 CellId : CellIds) { Assign(CellId, NowSeconds); }
	for (TPair<FString, FRoomState>& Pair : Rooms)
	{
		// A copy that was already lit keeps its slots; Resolve rebuilds only the slots that changed.
		if (FRoomState* Old = Previous.Find(Pair.Key))
		{
			Pair.Value.Placed = MoveTemp(Old->Placed);
			Pair.Value.ServerLights = MoveTemp(Old->ServerLights);
			Previous.Remove(Pair.Key);
		}
		// A room still building resolves as usual once its cells arrive.
		Pair.Value.DirtySince = NowSeconds;
	}
	for (TPair<FString, FRoomState>& Pair : Previous)
	{
		for (TPair<FString, TWeakObjectPtr<UAcPrefabLightSlotComponent>>& Placed : Pair.Value.Placed)
		{
			if (Placed.Value.IsValid()) { Placed.Value->DestroyComponent(); }
		}
	}
	// A room moved onto slots loses its legacy wall torch, and one moved off them gets it back.
	for (TPair<uint32, FCellState>& Pair : Cells)
	{
		UStaticMeshComponent* Shell = Pair.Value.Shell.Get();
		if (Shell && Pair.Value.bSurface) { AcTownWallTorches::Refresh(*Shell, Pair.Value.ShapeKey); }
	}
	// A built room takes the edit now, so the editor's reply already reads the new resolution.
	for (TPair<FString, FRoomState>& Pair : Rooms)
	{
		if (IsComplete(Pair.Value, NowSeconds)) { Resolve(Pair.Value, NowSeconds); }
	}
}

void UAcPrefabLightService::SetShowUnlitSlots(bool bEnabled, double NowSeconds)
{
	if (bShowUnlitSlots == bEnabled) { return; }
	bShowUnlitSlots = bEnabled;
	for (TPair<FString, FRoomState>& Pair : Rooms)
	{
		if (bEnabled)
		{
			// A room still building shows its ghosts when it resolves.
			if (Pair.Value.bResolved && IsComplete(Pair.Value, NowSeconds)) { Resolve(Pair.Value, NowSeconds); }
			else if (Pair.Value.DirtySince < 0.0) { Pair.Value.DirtySince = NowSeconds; }
			continue;
		}
		// Every ghost goes with the editor, whether or not its room would resolve now.
		for (auto It = Pair.Value.Placed.CreateIterator(); It; ++It)
		{
			if (It.Value().IsValid() && !It.Value()->IsGhost()) { continue; }
			if (It.Value().IsValid()) { It.Value()->DestroyComponent(); }
			It.RemoveCurrent();
		}
	}
}

bool UAcPrefabLightService::IsComplete(const FRoomState& State, double NowSeconds) const
{
	// A rule room waits for its whole reach (a cell that never builds times out like any other).
	const FString* Own = State.AnchorCell && !State.RuleRoom ? RoomKeyByCell.Find(State.AnchorCell) : nullptr;
	for (const uint32 Cell : State.ExpectedCells)
	{
		if (State.Cells.Contains(Cell)) { continue; }
		// A cell two dungeon copies expect that the other owns (ClaimFinishMember) is not awaited.
		const FString* Owner = Own ? RoomKeyByCell.Find(Cell) : nullptr;
		if (Owner && *Owner != *Own) { continue; }
		return NowSeconds - State.FirstSeen >= AcPrefabLightIncompleteTimeoutSeconds;
	}
	return true;
}

/** A position snapped to the frame key's precision, so a settled object's jitter does not read as a change. */
static FVector AcSnapped(const FVector& Point)
{
	return Point.GridSnap(AcPrefabLightFrameKeyCm);
}

static void AcSortPoints(TArray<FVector>& Points)
{
	for (FVector& Point : Points) { Point = AcSnapped(Point); }
	Points.Sort([](const FVector& A, const FVector& B)
	{
		return A.X != B.X ? A.X < B.X : A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z;
	});
}

void UAcPrefabLightService::ScanServerLights(const FAcCoherentPresentationFrameV1& Presentation, double NowSeconds)
{
	struct FFound
	{
		TArray<FVector> Lights;
		TArray<FVector> VisibleLights;
		TArray<FBox> Props;
	};
	TMap<FRoomState*, FFound> Found;
	for (TPair<FString, FRoomState>& Pair : Rooms) { Found.Add(&Pair.Value); }
	// A lit item a creature wields or holds reports its carrier's cell, so it would read as a lamp
	// at the carrier's feet (#4181). It is the carrier's light, like the creature's own. An incomplete
	// attachment set drops carriers, not carrying (#4184): keep the last scan's carried items until a
	// complete set replaces them, as UAcObjectMirror::RebuildHeldObjects keeps its holders.
	if (Presentation.bAttachmentsComplete) { Carried.Reset(); }
	for (const FAcObjectAttachmentV1& Attachment : Presentation.Attachments)
	{
		const FAcAnimatedObjectPresentationFrameV1* Parent = Presentation.FindObject(Attachment.ParentId);
		if (Parent && (Parent->Object.flags & (AC_OBJ_IS_CREATURE | AC_OBJ_IS_PLAYER)) != 0)
		{
			Carried.Add(Attachment.ObjectId);
		}
	}
	const UWorld* World = GetWorld();
	const FVector Origin = World ? FVector(World->OriginLocation) : FVector::ZeroVector;
	for (const FAcAnimatedObjectPresentationFrameV1& Entry : Presentation.Objects)
	{
		const AcObject& Object = Entry.Object;
		// Only an object that stands in the room counts: placed and settled (the bridge's static placement
		// excludes movers -- creatures, players, a lit spell in flight -- doors, and an item still
		// falling), drawn (a hidden seasonal lantern lights nothing anyone sees), and not carried.
		if ((Object.flags & AC_OBJ_STATIC_PLACEMENT) == 0 ||
			(Object.flags & (AC_OBJ_IS_CREATURE | AC_OBJ_IS_PLAYER | AC_OBJ_NODRAW)) != 0 ||
			Carried.Contains(Object.object_id))
		{
			continue;
		}
		// The table room that owns its cell, and every rule room that reaches it.
		TArray<FRoomState*, TInlineAllocator<8>> Holders;
		if (const FString* Key = RoomKeyByCell.Find(Object.cell_id))
		{
			if (FRoomState* State = Rooms.Find(*Key)) { Holders.Add(State); }
		}
		TArray<FString> Reaching;
		RuleRoomsByCell.MultiFind(Object.cell_id, Reaching);
		for (const FString& Key : Reaching)
		{
			if (FRoomState* State = Rooms.Find(Key)) { Holders.AddUnique(State); }
		}
		if (Holders.IsEmpty()) { continue; }
		const bool bLit = (Object.flags & AC_OBJ_LIGHTS_ACTIVE) != 0 && Assets && Assets->SetupLightDefs.Contains(Object.setup_id);
		const bool bVisible = bLit && IsVisibleFixture(Object.setup_id);
		const FTransform Placement = AcZeroOriginPlacement(Object.cell_id >> 16,
			FVector(Object.origin.x, Object.origin.y, Object.origin.z),
			FQuat(Object.rotation.x, Object.rotation.y, Object.rotation.z, Object.rotation.w));
		// What the server set down stands in a slot's way as furniture does: a chest, a crate, a lamp on the floor.
		const AActor* Actor = Mirror ? Mirror->FindMirroredActor(Object.object_id) : nullptr;
		const FBox Bounds = Actor ? Actor->GetComponentsBoundingBox(/*bNonColliding*/ true).ShiftBy(Origin) : FBox(ForceInit);
		for (FRoomState* State : Holders)
		{
			FFound& Into = Found.FindChecked(State);
			const FVector Local = Placement.GetRelativeTransform(State->Frame).GetLocation();
			// A rule room counts the lights of its light cells only; the rest of its reach gives it props.
			const bool bCounts = !State->RuleRoom || State->LightCells.Contains(Object.cell_id);
			if (bLit && bCounts) { Into.Lights.Add(Local); }
			if (bVisible && bCounts) { Into.VisibleLights.Add(Local); }
			if (Bounds.IsValid)
			{
				const FBox Box = Bounds.InverseTransformBy(State->Frame);
				Into.Props.Add(FBox(AcSnapped(Box.Min), AcSnapped(Box.Max)));
			}
		}
	}
	for (TPair<FRoomState*, FFound>& Pair : Found)
	{
		FFound& Scan = Pair.Value;
		FRoomState& State = *Pair.Key;
		AcSortPoints(Scan.Lights);
		AcSortPoints(Scan.VisibleLights);
		Scan.Props.Sort([](const FBox& A, const FBox& B)
		{
			return A.Min.X != B.Min.X ? A.Min.X < B.Min.X : A.Min.Y != B.Min.Y ? A.Min.Y < B.Min.Y : A.Min.Z < B.Min.Z;
		});
		if (Scan.Lights != State.ServerLights || Scan.VisibleLights != State.ServerVisibleLights || Scan.Props != State.ServerProps)
		{
			State.ServerLights = MoveTemp(Scan.Lights);
			State.ServerVisibleLights = MoveTemp(Scan.VisibleLights);
			State.ServerProps = MoveTemp(Scan.Props);
			State.DirtySince = NowSeconds;
		}
	}
}

void UAcPrefabLightService::Gather(const FRoomState& State, TArray<FVector>& OutLights, TArray<FBox>& OutProps,
	UStaticMeshComponent*& OutAnchor, uint32& OutAnchorCell, TArray<FVector>* OutChandeliers) const
{
	const bool bVisibleOnly = State.bVisibleLightsOnly;
	const FAcLightRoom* Room = RoomOf(State);
	const bool bQuartz = Room && Room->bRetailLightsFirst && Room->Prefab == TEXT("EarthTunnel");
	const bool bDarkChamber = bQuartz && Room->Name == TEXT("dark-chamber");
	OutLights = bVisibleOnly ? State.ServerVisibleLights : State.ServerLights;
	OutProps.Append(State.ServerProps);
	OutAnchor = nullptr;
	OutAnchorCell = 0;
	// A finish room's slots stand in its anchor cell's frame, so only that shell anchors them.
	if (const FCellState* Anchor = State.AnchorCell && State.Cells.Contains(State.AnchorCell) ? Cells.Find(State.AnchorCell) : nullptr)
	{
		OutAnchor = Anchor->Shell.Get();
		OutAnchorCell = OutAnchor ? State.AnchorCell : 0;
	}
	for (const uint32 CellId : State.Cells)
	{
		const FCellState* Cell = Cells.Find(CellId);
		if (!Cell) { continue; }
		if (!State.AnchorCell && !OutAnchor && Cell->Shell.IsValid())
		{
			OutAnchor = Cell->Shell.Get();
			OutAnchorCell = CellId;
		}
		const bool bLocal = !State.AnchorCell || CellId == State.AnchorCell;
		const FTransform CellToAnchor = bLocal ? FTransform::Identity : Cell->Frame.GetRelativeTransform(State.Frame);
		if (!State.RuleRoom || State.LightCells.Contains(CellId))
		{
			const UStaticMeshComponent* Shell = bQuartz ? Cell->Shell.Get() : nullptr;
			for (const FCellLight& Light : Cell->Lights)
			{
				// The dim red floor bounce cannot light the wall or cap above it.
				// Resolve gates the vein on the fitted anchor, which may stream
				// independently of the cell holding the marker.
				if (Light.MarkerSetup && (bVisibleOnly ||
					(bDarkChamber && AcRetiredMarkers::IsRedChamberFill(Light.MarkerSetup, Light.Location.Z)) ||
					(Shell && AcRetiredMarkers::CanReplaceWithQuartz(*Shell, Light.MarkerSetup, Light.Location))))
				{
					continue;
				}
				OutLights.Add(CellToAnchor.TransformPosition(Light.Location));
			}
		}
		if (bLocal)
		{
			OutProps.Append(Cell->Props);
			continue;
		}
		for (const FBox& Prop : Cell->Props)
		{
			OutProps.Add(Prop.TransformBy(CellToAnchor));
		}
	}
	// A rule room stands down for what the table rooms it reaches have lit: they are authored by hand, and win.
	if (State.RuleRoom)
	{
		TSet<const FRoomState*> Tables;
		for (const uint32 CellId : State.LightCells)
		{
			const FString* Key = RoomKeyByCell.Find(CellId);
			const FRoomState* Table = Key ? Rooms.Find(*Key) : nullptr;
			if (Table && !Table->RuleRoom) { Tables.Add(Table); }
		}
		for (const FRoomState* Table : Tables)
		{
			const FTransform TableToAnchor = Table->Frame.GetRelativeTransform(State.Frame);
			for (const FVector& Light : Table->LitLights) { OutLights.Add(TableToAnchor.TransformPosition(Light)); }
			// Only a table room's own lit chandeliers: a retail one a rule slot stands over is the one the slot replaces
			// (AcDungeonChandelierFit), so standing the slot down for it would bring back the dimmer retail chandelier.
			if (OutChandeliers)
			{
				for (const FVector& Chandelier : Table->LitChandeliers) { OutChandeliers->Add(TableToAnchor.TransformPosition(Chandelier)); }
			}
		}
	}
	// A crown's key lights the rooms below it, across the cell boundary (#3281).
	for (const TWeakObjectPtr<UPointLightComponent>& Key : SanctuarySpireKeys)
	{
		const UPointLightComponent* Light = Key.Get();
		if (Light && IsUnderLight(State, *Light))
		{
			const FVector Absolute = Light->GetComponentLocation() + FVector(Light->GetWorld()->OriginLocation);
			OutLights.Add(State.Frame.InverseTransformPosition(Absolute));
		}
	}
}

static bool HasExcavatedVault(const UStaticMeshComponent& Shell)
{
	static const FName PieceTag(TEXT("MattekarEarthTunnelJunction"));
	for (const USceneComponent* Piece : Shell.GetAttachChildren())
	{
		if (IsValid(Piece) && Piece->ComponentHasTag(PieceTag) && Piece->IsVisible())
		{
			return true;
		}
	}
	return false;
}

// A three-way can own the west arm right up to the bend. Only use
// that roof if the elbow actually built the mouth there.
bool UAcPrefabLightService::HasWestElbow(const FRoomState& State) const
{
	for (const uint32 Id : State.Cells)
	{
		if (GetCellShape(Id) != 0x01250001) { continue; }
		if (const UStaticMeshComponent* Mouth = GetCellShell(Id))
		{
			return Mouth->GetAttachChildren().ContainsByPredicate([](const USceneComponent* Piece)
			{
				return IsValid(Piece) && Piece->IsVisible() &&
					(Piece->ComponentHasTag(TEXT("gray_elbow")) || Piece->ComponentHasTag(TEXT("warm_elbow")));
			});
		}
	}
	return false;
}

void UAcPrefabLightService::Resolve(FRoomState& State, double NowSeconds)
{
	State.DirtySince = -1.0;
	const FAcLightRoom* Room = RoomOf(State);
	if (!Room) { return; }
	FAcLightRoom FittedRoom;
	if (!State.RuleRoom && Room->Name == StraightTorchRoom && State.ExpectedCells.Num() == 2)
	{
		// Set the torch 70 cm inside the anchor's end, near the middle of the pair.
		// Gathering both cells below lets a real lamp in either take its place.
		for (const uint32 Id : State.ExpectedCells)
		{
			const FCellState* Other = Cells.Find(Id);
			if (!Other || Id == State.AnchorCell) { continue; }
			const double Along = State.Frame.InverseTransformPosition(Other->Frame.GetLocation()).Y;
			FittedRoom = *Room;
			for (FAcLightSlot& Slot : FittedRoom.Slots)
			{
				Slot.Mount.AddToTranslation(FVector(0, FMath::Sign(Along) * 430., 0));
			}
			Room = &FittedRoom;
		}
	}
	TArray<FVector> Lights;
	TArray<FBox> Props;
	TArray<FVector> Chandeliers;
	UStaticMeshComponent* Anchor = nullptr;
	uint32 AnchorCell = 0;
	Gather(State, Lights, Props, Anchor, AnchorCell, &Chandeliers);
	if (!Anchor) { return; }
	if (Room->Prefab == TEXT("Mines"))
	{
		FittedRoom = *Room;
		FittedRoom.FitMineLanterns(AnchorCell, Lights, Props);
		Room = &FittedRoom;
	}
	if (Room->Prefab == TEXT("EarthTunnel") && !Room->Name.StartsWith(TEXT("gray-chamber-")))
	{
		if (Room != &FittedRoom) { FittedRoom = *Room; }
		if (Room->Name == TEXT("gray-elbow") || Room->Name == TEXT("warm-elbow"))
		{
			State.bHadWestElbow = HasWestElbow(State);
		}
		FittedRoom.FitPassageQuartz(State.AnchorCell, Props, State.bHadWestElbow.Get(false));
		Room = &FittedRoom;
	}
	// Additional passage slots only have seats where the generator drew the
	// matching kit. Keep the original standalone warm bend rule as authored.
	const bool bNeedsPassage = Room->Prefab == TEXT("EarthTunnel") &&
		(Room->Name == TEXT("narrow") || Room->Name == TEXT("narrow-end") || Room->Name == TEXT("gray-bend") ||
		 Room->Name == TEXT("gray-compact-three-way") ||
		 Room->Slots.ContainsByPredicate([](const FAcLightSlot& Slot) { return Slot.bRecessedQuartz; }) ||
		 (Room->Name.StartsWith(TEXT("warm-")) && Room->Name != TEXT("warm-bend")));
	const bool bNeedsBank = Room->Prefab == TEXT("Mines") && Room->Name == TEXT("mine-shoring");
	if (bNeedsBank || bNeedsPassage || Room->Slots.ContainsByPredicate([](const FAcLightSlot& Slot) { return Slot.bCeilingQuartz; }))
	{
		State.bHadExcavatedVault = HasExcavatedVault(*Anchor);
		if (!State.bHadExcavatedVault.GetValue() && (bNeedsPassage || bNeedsBank))
		{
			// A spent wick still draws the housing. Wait for the bank.
			if (bNeedsBank) { FittedRoom.Slots.Reset(); }
			FittedRoom.Minimum = 0;
			FittedRoom.GloomyMinimum = 0;
		}
		// Other rooms can draw their original flat roof while the raised vault is absent or still streaming.
		else if (!State.bHadExcavatedVault.GetValue() && Anchor->GetStaticMesh())
		{
			const double Roof = Anchor->GetStaticMesh()->GetBoundingBox().Max.Z;
			if (Room != &FittedRoom) { FittedRoom = *Room; }
			for (FAcLightSlot& Slot : FittedRoom.Slots)
			{
				if (Slot.bCeilingQuartz)
				{
					FVector Location = Slot.Mount.GetLocation();
					Location.Z = FMath::Min(Location.Z, Roof);
					Slot.Mount.SetLocation(Location);
				}
			}
			Room = &FittedRoom;
		}
	}
	const bool bGloomy = IsGloomy(State);
	// A room that gained a cell since it last resolved (its first resolve, or a cell arriving after the
	// incomplete timeout lit a part-built room) is still loading: its layout starts the grace afresh.
	bool bGainedCell = !State.bResolved;
	for (const uint32 CellId : State.Cells)
	{
		if (!State.ResolvedCells.Contains(CellId)) { bGainedCell = true; }
	}
	if (bGainedCell) { State.LayoutSince = NowSeconds; }
	State.ResolvedCells = State.Cells;
	// A settled room keeps what it lit. Only a new mood or a table edit (which starts the copy afresh)
	// plans it from scratch; a prop that now stands in a slot's clearance still blocks it.
	TArray<bool> Held;
	if (!bGainedCell && bGloomy == State.bGloomy && State.Resolution.States.Num() == Room->Slots.Num() &&
		NowSeconds - State.LayoutSince >= AcPrefabLightServerLightGraceSeconds)
	{
		for (const EAcLightSlotState SlotState : State.Resolution.States) { Held.Add(SlotState == EAcLightSlotState::Lit); }
	}
	State.bGloomy = bGloomy;
	State.Resolution = AcPrefabLightSlots::Resolve(*Room, Lights, Props, State.bGloomy, Held, Chandeliers);
	State.bResolved = true;
	TSet<FString> Wanted;
	FString Summary;
	for (int32 Index = 0; Index < Room->Slots.Num(); ++Index)
	{
		const FAcLightSlot& Slot = Room->Slots[Index];
		Summary += FString::Printf(TEXT(" %s=%s"), *Slot.Id, AcPrefabLightSlots::StateName(State.Resolution.States[Index]));
		// A low or spent wick dresses a retail-lit run without claiming room coverage.
		const bool bDressing = Slot.Wick != EAcLanternWick::Full && State.Resolution.States[Index] == EAcLightSlotState::Suppressed;
		const bool bGhost = State.Resolution.States[Index] != EAcLightSlotState::Lit && !bDressing;
		if (bGhost && !bShowUnlitSlots) { continue; }
		Wanted.Add(Slot.Id);
		TWeakObjectPtr<UAcPrefabLightSlotComponent>* Existing = State.Placed.Find(Slot.Id);
		// Kept only while unchanged and still on one of the room's cells: a cell removed from the room
		// by an edit keeps streaming, and a light left on it would hang outside the room.
		if (Existing && Existing->IsValid() && (*Existing)->Matches(Slot, bGhost) &&
			State.Cells.Contains((*Existing)->GetAnchorCell()))
		{
			continue;
		}
		if (Existing && Existing->IsValid()) { (*Existing)->DestroyComponent(); }
		// A rule room's lit fixture owns the matching placed chandelier it stands in for (AcDungeonChandelierFit).
		const FAcEnvCell* RuleAnchor = State.RuleRoom && !bGhost ? FindDungeonCell(AnchorCell) : nullptr;
		const uint32 Landblock = AnchorCell >> 16;
		State.Placed.Add(Slot.Id, RuleAnchor
			? UAcPrefabLightSlotComponent::CreateFitted(*Anchor, AnchorCell, Slot, Assets, Effects, *RuleAnchor,
				[this, Landblock](uint16 Index) { return FindDungeonCell((Landblock << 16) | Index); })
			: UAcPrefabLightSlotComponent::Create(*Anchor, AnchorCell, Slot, bGhost, Assets, Effects));
	}
	for (auto It = State.Placed.CreateIterator(); It; ++It)
	{
		if (Wanted.Contains(It.Key())) { continue; }
		if (It.Value().IsValid()) { It.Value()->DestroyComponent(); }
		It.RemoveCurrent();
	}
	TArray<FVector> LitLights;
	TArray<FVector> LitChandeliers;
	for (int32 Index = 0; Index < Room->Slots.Num(); ++Index)
	{
		const FAcLightSlot& Slot = Room->Slots[Index];
		if (State.Resolution.States[Index] != EAcLightSlotState::Lit) { continue; }
		LitLights.Add(Slot.LightLocation());
		if (Slot.Kind == EAcLightSlotKind::Fixture && AcAuthoredProp::Role(Slot.FixtureSetup) == AcAuthoredProp::ERole::Chandelier)
		{
			LitChandeliers.Add(Slot.LightLocation());
		}
	}
	const bool bLitChanged = LitLights != State.LitLights;
	State.LitLights = MoveTemp(LitLights);
	State.LitChandeliers = MoveTemp(LitChandeliers);
	if (State.RuleRoom)
	{
		// A dungeon has hundreds of these; ac.PrefabLights lists them on demand.
		UE_LOG(LogAcBridge, Verbose, TEXT("Rule lights %s/%s @%08X:%s"), *Room->Prefab, *Room->Name, State.AnchorCell, *Summary);
		return;
	}
	// The rule rooms beside it stand down for what it lit.
	if (bLitChanged) { DirtyRuleRoomsNear(State, NowSeconds); }
	UE_LOG(LogAcBridge, Verbose, TEXT("Prefab lights %s/%s @%04X%s: %d of %d lights;%s"), *Room->Prefab, *Room->Name,
		State.Landblock, State.bGloomy ? TEXT(" (gloomy)") : TEXT(""), State.Resolution.LightCount,
		State.bGloomy && Room->GloomyMinimum >= 0 ? Room->GloomyMinimum : Room->Minimum, *Summary);
}

void UAcPrefabLightService::CountPlaced(uint32 Landblock, FAcPlacedContentCount& OutCount) const
{
	for (const TPair<FString, FRoomState>& Pair : Rooms)
	{
		const FRoomState& State = Pair.Value;
		const FAcLightRoom* Room = State.Landblock == Landblock ? RoomOf(State) : nullptr;
		if (!Room)
		{
			continue;
		}
		if (!State.bResolved || State.Resolution.States.Num() != Room->Slots.Num())
		{
			OutCount.AddLeftOut(TEXT("room not resolved yet"));
			continue;
		}
		for (int32 Index = 0; Index < Room->Slots.Num(); ++Index)
		{
			const FAcLightSlot& Slot = Room->Slots[Index];
			if (State.Resolution.States[Index] != EAcLightSlotState::Lit)
			{
				OutCount.AddLeftOut(AcPrefabLightSlots::StateName(State.Resolution.States[Index]));
				continue;
			}
			const TWeakObjectPtr<UAcPrefabLightSlotComponent>* Placed = State.Placed.Find(Slot.Id);
			if (const UAcPrefabLightSlotComponent* Component = Placed ? Placed->Get() : nullptr)
			{
				Component->CountPlaced(OutCount);
				continue;
			}
			OutCount.AddMissing([Room, &Slot]()
			{
				return FString::Printf(TEXT("light slot %s of %s/%s was not placed"), *Slot.Id, *Room->Prefab, *Room->Name);
			});
		}
	}
}

bool UAcPrefabLightService::IsGloomyCell(const UAcWorldStreamer& Streamer, uint32 FullCellId)
{
	const uint32 Landblock = FullCellId >> 16;
	const FAcEnvCell* Room = Streamer.FindEnvCellData(FullCellId);
	return FAcInteriorLightMoods::Shipped().Resolve(Landblock, [&Streamer, Room, FullCellId, Landblock](uint32 CellId)
	{
		if (CellId == FullCellId) { return true; }
		// Every room of a building copy shares its frame.
		const FAcEnvCell* Data = Room && (CellId >> 16) == Landblock ? Streamer.FindEnvCellData(CellId) : nullptr;
		return Data && AcZeroOriginPlacement(Landblock, Data->AcPos, Data->AcRot).GetLocation()
			.Equals(AcZeroOriginPlacement(Landblock, Room->AcPos, Room->AcRot).GetLocation(), AcPrefabLightFrameKeyCm);
	}) == EAcInteriorLightMood::Gloomy;
}

bool UAcPrefabLightService::IsGloomy(const FRoomState& State) const
{
	const UAcWorldStreamer* Streamer = Cast<UAcWorldStreamer>(GetOuter());
	return FAcInteriorLightMoods::Shipped().Resolve(State.Landblock, [&State, Streamer](uint32 CellId)
	{
		if (State.Cells.Contains(CellId)) { return true; }
		// Another cell of the same building copy: it shares the copy's frame, as Assign groups rooms.
		const FAcEnvCell* Data = Streamer && (CellId >> 16) == State.Landblock ? Streamer->FindEnvCellData(CellId) : nullptr;
		return Data && AcZeroOriginPlacement(State.Landblock, Data->AcPos, Data->AcRot).GetLocation()
			.Equals(State.Frame.GetLocation(), AcPrefabLightFrameKeyCm);
	}) == EAcInteriorLightMood::Gloomy;
}

void UAcPrefabLightService::Tick(const FAcCoherentPresentationFrameV1& Presentation, double NowSeconds)
{
	TArray<uint32> Orphans;
	TArray<FString> GoneRules;
	for (auto It = Cells.CreateIterator(); It; ++It)
	{
		if (It.Value().Shell.IsValid()) { continue; }
		// A rule room goes with its anchor; one that only reached the cell weighs the rest of its reach.
		TArray<FString> Reaching;
		RuleRoomsByCell.MultiFind(It.Key(), Reaching);
		for (const FString& Key : Reaching)
		{
			if (FRoomState* Room = Rooms.Find(Key))
			{
				Room->Cells.Remove(It.Key());
				Room->DirtySince = NowSeconds;
				if (Room->AnchorCell == It.Key()) { GoneRules.AddUnique(Key); }
			}
		}
		if (const FString* Key = RoomKeyByCell.Find(It.Key()))
		{
			if (FRoomState* Room = Rooms.Find(*Key))
			{
				Room->Cells.Remove(It.Key());
				// A dungeon copy losing its anchor offers its cells to any other copy expecting them.
				if (Room->AnchorCell == It.Key()) { Orphans.Append(Room->Cells.Array()); }
			}
			RoomKeyByCell.Remove(It.Key());
		}
		It.RemoveCurrent();
	}
	for (const uint32 Orphan : Orphans)
	{
		if (Cells.Contains(Orphan)) { ClaimFinishMember(Orphan, NowSeconds); }
	}
	for (const FString& Key : GoneRules) { RemoveRuleRoom(Key); }
	for (auto It = Rooms.CreateIterator(); It; ++It)
	{
		FRoomState& State = It.Value();
		if (State.Cells.IsEmpty() && !State.RuleRoom)
		{
			It.RemoveCurrent();
			continue;
		}
		// Geometry may arrive after the lights settled, or stream out while the room stays.
		if (State.DirtySince < 0.0 && NowSeconds - LastServerScanSeconds >= AcPrefabLightServerScanSeconds)
		{
			const UStaticMeshComponent* Shell = State.bHadExcavatedVault.IsSet() ? GetCellShell(State.AnchorCell) : nullptr;
			if ((Shell && HasExcavatedVault(*Shell) != State.bHadExcavatedVault.GetValue()) ||
				(State.bHadWestElbow.IsSet() && HasWestElbow(State) != State.bHadWestElbow.GetValue()))
			{
				State.DirtySince = NowSeconds;
			}
		}
		// A lit slot whose shell streamed out while the room stayed: light it again on a remaining shell.
		for (auto Placed = State.Placed.CreateIterator(); Placed; ++Placed)
		{
			if (!Placed.Value().IsValid())
			{
				Placed.RemoveCurrent();
				State.DirtySince = NowSeconds;
			}
		}
	}
	if (NowSeconds - LastServerScanSeconds >= AcPrefabLightServerScanSeconds)
	{
		LastServerScanSeconds = NowSeconds;
		ScanServerLights(Presentation, NowSeconds);
	}
	const bool bSanctuaryTrial = AcAncientSanctuary::IsTrialEnabled();
	if (bSanctuaryTrial != bLastSanctuaryTrial)
	{
		bLastSanctuaryTrial = bSanctuaryTrial;
		OnTableChanged(NowSeconds);
	}
	// The table rooms first: a rule room weighs what they lit.
	for (const bool bRules : {false, true})
	{
		for (TPair<FString, FRoomState>& Pair : Rooms)
		{
			if (Pair.Value.RuleRoom.IsValid() == bRules && Pair.Value.DirtySince >= 0.0 &&
				NowSeconds - Pair.Value.DirtySince >= AcPrefabLightSettleSeconds && IsComplete(Pair.Value, NowSeconds))
			{
				Resolve(Pair.Value, NowSeconds);
			}
		}
	}
}

void UAcPrefabLightService::Reset()
{
	Cells.Reset();
	Rooms.Reset();
	RoomKeyByCell.Reset();
	RuleRoomsByCell.Reset();
	ActiveChamberSurvey = {};
	SanctuarySpireKeys.Reset();
	Carried.Reset();
	LastServerScanSeconds = -1.0e9;
	bLastSanctuaryTrial = AcAncientSanctuary::IsTrialEnabled();
}

uint32 UAcPrefabLightService::FindCell(const UPrimitiveComponent* Component, const FVector& WorldPoint) const
{
	uint32 Best = 0;
	double BestVolume = TNumericLimits<double>::Max();
	for (const TPair<uint32, FCellState>& Pair : Cells)
	{
		const UStaticMeshComponent* Shell = Pair.Value.Shell.Get();
		if (!Shell) { continue; }
		if (Component && Shell == Component) { return Pair.Key; }
		const FBox Bounds = Shell->Bounds.GetBox().ExpandBy(1.0);
		const double Volume = Bounds.GetVolume();
		if (Bounds.IsInsideOrOn(WorldPoint) && Volume < BestVolume)
		{
			Best = Pair.Key;
			BestVolume = Volume;
		}
	}
	return Best;
}

uint32 UAcPrefabLightService::GetCellShape(uint32 FullCellId) const
{
	const FCellState* Cell = Cells.Find(FullCellId);
	return Cell ? Cell->ShapeKey : 0;
}

UStaticMeshComponent* UAcPrefabLightService::GetCellShell(uint32 FullCellId) const
{
	const FCellState* Cell = Cells.Find(FullCellId);
	return Cell ? Cell->Shell.Get() : nullptr;
}

void UAcPrefabLightService::GetBuildingCells(uint32 FullCellId, TArray<uint32>& OutCells) const
{
	OutCells.Reset();
	const FCellState* Cell = Cells.Find(FullCellId);
	if (!Cell) { return; }
	if (!Cell->bSurface)
	{
		const FString* Key = RoomKeyByCell.Find(FullCellId);
		const FRoomState* State = Key ? Rooms.Find(*Key) : nullptr;
		OutCells = State ? State->Cells.Array() : TArray<uint32>{ FullCellId };
		return;
	}
	// The cells of one building copy share its frame.
	for (const TPair<uint32, FCellState>& Pair : Cells)
	{
		if (Pair.Value.Landblock == Cell->Landblock && Pair.Value.Shell.IsValid() &&
			Pair.Value.Frame.GetLocation().Equals(Cell->Frame.GetLocation(), AcPrefabLightFrameKeyCm))
		{
			OutCells.Add(Pair.Key);
		}
	}
}

bool UAcPrefabLightService::GetRoomView(uint32 FullCellId, FAcPrefabLightRoomView& OutView) const
{
	const FString* Key = RoomKeyByCell.Find(FullCellId);
	const FRoomState* State = Key ? Rooms.Find(*Key) : nullptr;
	if (!State) { return false; }
	OutView = FAcPrefabLightRoomView();
	OutView.RoomIndex = State->RoomIndex;
	OutView.Landblock = State->Landblock;
	OutView.Cells = State->Cells.Array();
	OutView.Resolution = State->Resolution;
	OutView.bResolved = State->bResolved;
	UStaticMeshComponent* Anchor = nullptr;
	uint32 AnchorCell = 0;
	Gather(*State, OutView.Lights, OutView.Props, Anchor, AnchorCell);
	OutView.Anchor = Anchor;
	return true;
}

bool UAcPrefabLightService::IsSurfaceCell(uint32 FullCellId) const
{
	const FCellState* Cell = Cells.Find(FullCellId);
	return Cell && Cell->bSurface;
}

TConstArrayView<uint32> UAcPrefabLightService::GetCellSurfaces(uint32 FullCellId) const
{
	const FCellState* Cell = Cells.Find(FullCellId);
	return Cell ? TConstArrayView<uint32>(Cell->Surfaces) : TConstArrayView<uint32>();
}

bool UAcPrefabLightService::FindRoomExposure(uint32 FullCellId, FAcRoomExposure& OutExposure) const
{
	const FString* Key = RoomKeyByCell.Find(FullCellId);
	const FRoomState* State = Key ? Rooms.Find(*Key) : nullptr;
	const FAcLightRoom* Room = State && State->AnchorCell ? FAcPrefabLightTable::Shipped().GetRoom(State->RoomIndex) : nullptr;
	if (!Room || !Room->Exposure.IsSet()) { return false; }
	OutExposure = Room->Exposure;
	return true;
}

bool UAcPrefabLightService::DescribeCellLighting(uint32 FullCellId, FAcCellLightingView& OutView) const
{
	const FCellState* Cell = Cells.Find(FullCellId);
	if (!Cell)
	{
		return false;
	}
	OutView = FAcCellLightingView{};
	OutView.RetailLights = Cell->Lights.Num();
	for (const FCellLight& Light : Cell->Lights)
	{
		if (!Light.MarkerSetup) { ++OutView.RetailVisibleLights; }
	}
	const auto AddRoom = [&](const FRoomState& State, const TCHAR* Kind)
	{
		const FAcLightRoom* Room = RoomOf(State);
		if (!Room) { return; }
		OutView.Rooms.Add(FString::Printf(TEXT("%s:%s/%s"), Kind, *Room->Prefab, *Room->Name));
		OutView.bSettled &= State.bResolved && State.DirtySince < 0.0;
		OutView.Slots += Room->Slots.Num();
		// Not needed means lit by the room's own visible lights only when it had a minimum and its counted lights met
		// it: with none, an optional slot stays dark with no light at all, and a gloomy copy leaves its other slots
		// not needed whether or not its gloomy ones lit.
		const int32 Minimum = State.bGloomy && Room->GloomyMinimum >= 0 ? Room->GloomyMinimum : Room->Minimum;
		const bool bLitByRoom = State.bVisibleLightsOnly && Minimum > 0 && State.Resolution.LightCount >= Minimum;
		for (const EAcLightSlotState SlotState : State.Resolution.States)
		{
			OutView.LitSlots += SlotState == EAcLightSlotState::Lit ? 1 : 0;
			OutView.SuppressedSlots += SlotState == EAcLightSlotState::Suppressed ? 1 : 0;
			OutView.BlockedSlots += SlotState == EAcLightSlotState::Blocked ? 1 : 0;
			OutView.NotNeededSlots += SlotState == EAcLightSlotState::NotNeeded ? 1 : 0;
			OutView.RoomLitSlots += SlotState == EAcLightSlotState::NotNeeded && bLitByRoom ? 1 : 0;
		}
	};
	if (const FString* Key = RoomKeyByCell.Find(FullCellId))
	{
		if (const FRoomState* State = Rooms.Find(*Key)) { AddRoom(*State, TEXT("table")); }
	}
	TArray<FString> RuleKeys;
	RuleRoomsByCell.MultiFind(FullCellId, RuleKeys);
	for (const FString& Key : RuleKeys)
	{
		const FRoomState* State = Rooms.Find(Key);
		if (!State) { continue; }
		if (State->AnchorCell == FullCellId)
		{
			AddRoom(*State, TEXT("rule"));
		}
		else
		{
			// Not waited on: its own reach can run past the cells built around this one.
			++OutView.ReachedBy;
		}
	}
	OutView.Rooms.Sort();
	return true;
}

FString UAcPrefabLightService::Describe() const
{
	FString Text;
	for (const TPair<FString, FRoomState>& Pair : Rooms)
	{
		const FRoomState& State = Pair.Value;
		const FAcLightRoom* Room = RoomOf(State);
		if (!Room) { continue; }
		if (State.RuleRoom)
		{
			Text += FString::Printf(TEXT("rule %s/%s @%08X (%d of %d cells, %d server lights, %d server props)%s"), *Room->Prefab,
				*Room->Name, State.AnchorCell, State.Cells.Num(), State.ExpectedCells.Num(), State.ServerLights.Num(),
				State.ServerProps.Num(), State.DirtySince >= 0.0 ? TEXT(" [settling]") : TEXT(""));
		}
		else
		{
			Text += FString::Printf(TEXT("%s/%s @%04X%s (%d of %d cells, %d server lights): %d of %d lights%s"),
				*Room->Prefab, *Room->Name, State.Landblock, State.bGloomy ? TEXT(" gloomy") : TEXT(""), State.Cells.Num(),
				State.ExpectedCells.Num(), State.ServerLights.Num(), State.Resolution.LightCount,
				State.bGloomy && Room->GloomyMinimum >= 0 ? Room->GloomyMinimum : Room->Minimum,
				State.DirtySince >= 0.0 ? TEXT(" [settling]") : TEXT(""));
		}
		for (int32 Index = 0; Index < Room->Slots.Num() && Index < State.Resolution.States.Num(); ++Index)
		{
			Text += FString::Printf(TEXT(" %s=%s"), *Room->Slots[Index].Id,
				AcPrefabLightSlots::StateName(State.Resolution.States[Index]));
		}
		Text += TEXT("\n");
	}
	return Text.IsEmpty() ? FString(TEXT("no prefab light rooms tracked\n")) : Text;
}

static FAutoConsoleCommandWithWorld GAcPrefabLightsCommand(
	TEXT("ac.PrefabLights"),
	TEXT("List the streamed prefab light rooms (#2927): each copy's light count against its minimum and the state of every slot."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
		const UAcPrefabLightService* Service = Streamer ? Streamer->GetPrefabLightService() : nullptr;
		UE_LOG(LogAcBridge, Display, TEXT("%s"), Service ? *Service->Describe() : TEXT("no prefab light service"));
	}));
