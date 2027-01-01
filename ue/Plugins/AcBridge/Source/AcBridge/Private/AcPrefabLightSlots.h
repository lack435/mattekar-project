#pragma once

#include "AcChandelierChain.h"
#include "AcTorchLight.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

class FJsonObject;
class FJsonValue;
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "Math/Vector.h"

// Priority light slots for authored building prefabs (ADR 0041 "Priority light slots", #2927).
// An authored room takes no retail cell fill, so it is lit by its own light sources -- and the
// retail furniture that carries most of them differs between copies of the same prefab. Each
// prefab room lists ordered slots; every copy keeps the room at its minimum light count by
// lighting the slots its own furniture and server objects leave dark.

/** What a lit slot puts in the room. */
enum class EAcLightSlotKind : uint8
{
	/** The authored wall torch kit (wood, iron, twine, flame) and its flame light. */
	WallTorch,
	/** A retail light setup placed as if it were furniture: authored replacement plus native light. */
	Fixture,
	RoomOilLamp,
	PassageOilLamp,
	GratedRoomOilLamp,
	MineLantern,
	MineBracketLantern,
	MineHoistLantern,
	QuartzPocket,
	MineBankLantern,
};

inline bool IsMineLantern(EAcLightSlotKind Kind)
{
	return Kind == EAcLightSlotKind::MineLantern || Kind == EAcLightSlotKind::MineBracketLantern ||
		Kind == EAcLightSlotKind::MineHoistLantern || Kind == EAcLightSlotKind::MineBankLantern;
}

/** Only Full counts toward room coverage. Low casts a local pool. Out leaves a dark cage. */
enum class EAcLanternWick : uint8 { Full, Low, Out };
/** What holds a house's wall lantern up; None hangs it by its ring in the air, as retail does. */
enum class EAcLanternFixing : uint8
{
	None,
	/** A forged arm on the wall behind the lantern. */
	Bracket,
	/** Two chain links, the upper one driven into the beam above. */
	Chain,
	/** Two chain links from an iron plate on the ceiling above (#10209). */
	CeilingChain,
};

inline const FVector AcMineWickOffset(0., 0., -36.);

/** The flame light of the wall torch kit, in the torch's own frame (cm). */
inline const FVector AcWallTorchFlameOffset(0.0, 28.0, 58.0);
inline const FVector AcQuartzGlowOffset(0., 34., -15.);

struct FAcLightSlot
{
	FString Id;
	EAcLightSlotKind Kind = EAcLightSlotKind::WallTorch;
	EAcLanternWick Wick = EAcLanternWick::Full;
	int32 Priority = 0;
	/** Prefab-local mount: the room cells' shared frame, centimetres. */
	FTransform Mount = FTransform::Identity;
	/** The pocket is mounted on the roof of an EarthTunnel junction. */
	bool bCeilingQuartz = false;
	/** The large gray chamber has distinct entrance, bank and vault lighting. */
	bool bChamberQuartz = false;
	/** The mineral is drawn by the dark wall itself, without a projecting cluster. */
	bool bRecessedQuartz = false;
	/** In Moody, blend from a local glint (0) to the full light pool (1). */
	float MoodyQuartzSpill = 1.f;
	/** Fixture kind only: the retail setup it places. */
	uint32 FixtureSetup = 0;
	/** Space the slot needs free, in the slot's own frame (cm). */
	FBox Clearance = FBox(ForceInit);
	/** A light source this close (cm) to the slot's light already lights the spot. */
	float CoversCm = 0.0f;
	/** A table room's lit chandelier this close (cm, across the floor: chandeliers hang at very different heights) already
	 *  lights the bay: a hall's own chandelier gives way to one a finish room hangs there. 0: none does. */
	float CoversChandelierCm = 0.0f;
	/** Lights whatever the count, but still defers to props. */
	bool bRequired = false;
	/** One of the slots a gloomy copy lights (#3091); see FAcLightRoom::GloomyMinimum. */
	bool bGloomy = false;
	/** Wall torch only: held from bare rock, its arm driven into the stone with no backplate (#3259). */
	bool bRock = false;
	/** Wall torch only: gated behind ac.SanctuaryTrial and tuned to the approved bunker torch look (#9978). */
	bool bSanctuaryTrial = false;
	/** The surveyed Tomb's grazing light on its tall river-stone courses. */
	bool bStoryTorch = false;
	/** A chandelier whose warm pool spans a broad dungeon hall. */
	bool bBroadChandelier = false;
	/** Fixture only: how far a chandelier hangs from its ceiling plate (#4281); short is retail's. */
	EAcChandelierChain Chain = EAcChandelierChain::Short;
	/** Wall lantern fixture only: the ironwork that holds it (#10175). */
	EAcLanternFixing Fixing = EAcLanternFixing::None;
	/** Wall lantern fixture only: burns the general store's warmer light (#10175) in place of the setup's own. */
	bool bWarm = false;

	/** The slot's light position, prefab-local. */
	FVector LightLocation() const;
	/** The clearance as a prefab-local axis-aligned box. */
	FBox PrefabClearance() const;
};

/**
 * One cell of a finish room (#3356): a dungeon cell of this shape whose surfaces include every one
 * of Surfaces and none of Without. Dungeon shapes are reused with other finishes (a cave tileset on
 * the Academy's plaster rooms), so a dungeon room is keyed by shape and finish, never shape alone.
 * Surfaces are a set: tileset variants of one shape list them in different orders.
 */
struct FAcLightRoomFinishCell
{
	uint32 ShapeKey = 0;
	/** Sorted, no repeats. */
	TArray<uint32> Surfaces;
	TArray<uint32> Without;

	bool Matches(uint32 InShapeKey, TConstArrayView<uint32> CellSurfaces) const;
};

/** A room's auto-exposure profile (#3356): an unset value inherits the dungeon's. */
struct FAcRoomExposure
{
	/** Stops the meter may move around the manual reference (ac.DungeonAutoExposureRangeEV's role). */
	TOptional<float> RangeEV;
	/** Compensation in stops (ac.DungeonAutoExposureBias's role). */
	TOptional<float> BiasEV;

	bool IsSet() const { return RangeEV.IsSet() || BiasEV.IsSet(); }
};

struct FAcLightRoom
{
	FString Prefab;
	FString Name;
	/** EnvCell shape keys whose cells make up the room: a surface building room. */
	TArray<uint32> CellShapes;
	/**
	 * Or a dungeon room (#3356): the shape and finish of each of its cells. A copy is a set of
	 * portal-joined dungeon cells, each matching one of these, holding a match for every one; the
	 * first is its anchor, whose frame the slots are placed in.
	 */
	TArray<FAcLightRoomFinishCell> FinishCells;
	/** Finish rooms only. */
	FAcRoomExposure Exposure;
	int32 Minimum = 0;
	/**
	 * A gloomy copy (FAcInteriorLightMoods: taken over, abandoned) counts to this instead of Minimum
	 * and lights only the slots marked gloomy; a room that marks none lights any. Negative: Minimum.
	 */
	int32 GloomyMinimum = -1;
	/**
	 * Only a light source that shows something (a mesh or a flame) counts toward Minimum: a recipe finish room
	 * (visible_lights_only, default on), as a dungeon rule room. A hand-placed table room counts every light.
	 */
	bool bVisibleLightsOnly = false;
	/** Any counted room light replaces all optional mounts, even after the room settles. */
	bool bRetailLightsFirst = false;
	TArray<FAcLightSlot> Slots;

	/** Split only the fort cells with different wall seats, leaving the shared slot table intact. */
	TSharedPtr<const FAcLightRoom> SanctuaryVariant(uint32 ShapeKey) const;
	/** Fit the copy before testing light coverage and prop clearance. */
	void FitPassageQuartz(uint32 AnchorCell, TConstArrayView<FBox> Props = {}, bool bHasWestElbow = false);
	void FitMineLanterns(uint32 AnchorCell, TConstArrayView<FVector> Lights, TConstArrayView<FBox> Props);
};

enum class EAcLightSlotState : uint8
{
	/** Lights in this copy. */
	Lit,
	/** A light source already lights its spot. */
	Suppressed,
	/** A prop stands in its clearance. */
	Blocked,
	/** The room reached its minimum before this slot's turn. */
	NotNeeded,
};

struct FAcLightSlotResolution
{
	/** One state per slot, in the room's slot order. */
	TArray<EAcLightSlotState> States;
	/** Light sources already present plus the lit slots. */
	int32 LightCount = 0;
};

namespace AcPrefabLightSlots
{
	/** Reads a slot's "fixing" ("bracket", "chain" or "ceiling_chain") for the fixture SetupId; false when it is not a wall lantern's. */
	bool ReadFixing(const FJsonValue& Value, uint32 SetupId, EAcLanternFixing& OutFixing);
	/** Keep the fitted spread and the rendered mineral on the same colour choice. */
	uint32 MineralSeed(uint32 CellId, const FString& SlotId);

	/** Props shorter than this (rugs, floor decals) never block a slot. */
	constexpr float MinBlockingPropHeightCm = 10.0f;
	/** Nor does architecture placed as a static (a stair tower's 8 x 8 m shell): its bounds span the
	 *  room, not furniture. Square centimetres of footprint; the largest stair is about 11 m2. */
	constexpr double MaxBlockingPropFootprintCm2 = 30.0 * 10000.0;
	/** Open-bay hoists also yield to oversized seasonal scenery. */
	bool IsBlockingProp(const FBox& Prop, EAcLightSlotKind Kind);

	/**
	 * The resolution rule. Lights are the light sources the copy already has (retail lit statics,
	 * authored hearths and forges, lit server objects) and Props the furniture's bounds, both
	 * prefab-local. Required slots light unless blocked; then, in (priority, id) order, a slot that
	 * is neither suppressed nor blocked lights until the room reaches its minimum. A gloomy copy
	 * uses the room's gloomy minimum and slots; the rest stay not needed. Deterministic.
	 * Held (one flag per slot, or empty) marks slots that are already lit and must stay lit: they
	 * light ahead of the others, past any light that covers them and past the minimum, unless a
	 * prop now blocks them or a chandelier now stands within their covers_chandelier_cm. Held is a runtime input only; the offline inventory resolves a room
	 * for the first time and passes none. Chandeliers are the lit chandeliers around the copy, prefab-local:
	 * a slot with CoversChandelierCm stands down for one that close across the floor.
	 */
	FAcLightSlotResolution Resolve(const FAcLightRoom& Room, TConstArrayView<FVector> Lights,
		TConstArrayView<FBox> Props, bool bGloomy = false, TConstArrayView<bool> Held = {},
		TConstArrayView<FVector> Chandeliers = {});

	const TCHAR* StateName(EAcLightSlotState State);

	/** What GroupFinishCopy reads of a landblock's cell: its shape, surfaces and portal neighbours. */
	struct FFinishCellData
	{
		uint32 ShapeKey = 0;
		TConstArrayView<uint32> Surfaces;
		/** Full cell ids of the cells its portals open into (the outside excluded). */
		TArray<uint32, TInlineAllocator<8>> Neighbours;
	};

	/**
	 * The copy of finish room Room anchored at Anchor (a cell matching its first finish cell): the
	 * cells joined to it through portals that each match one of the room's finish cells, never
	 * through another cell matching the anchor's (that one anchors its own copy). False, with no
	 * cells, unless the copy holds a match for every finish cell: the Academy's stair room shares the
	 * greeter room's shape and finish but opens to a loft, not a ceiling cap, so it is no copy of it.
	 * FindCell returns false for a cell it does not know.
	 */
	bool GroupFinishCopy(const FAcLightRoom& Room, uint32 Anchor,
		TFunctionRef<bool(uint32 FullCellId, FFinishCellData& OutCell)> FindCell, TSet<uint32>& OutCells);

	/** Whether some cell could match both finish cells: the same shape, and neither excludes a surface
	 *  the other needs. Two room anchors (or an anchor and another of its room's cells) never may. */
	bool CanMatchOneCell(const FAcLightRoomFinishCell& A, const FAcLightRoomFinishCell& B);

	/**
	 * One slot entry: {"id", "kind": "wall_torch"|"fixture", "location": [x, y, z], "yaw"?, "priority"?, "setup"
	 * (a fixture's), "clearance"?: {"min", "max"}, "covers_cm"?, "required"?, "gloomy"?, "rock"?, "broad_chandelier"?,
	 * "chain"?, "fixing"?, "warm"?}. The table and a dungeon recipe's light rules read it alike; a rule that places the slot itself
	 * reads it without a location (bNeedsLocation false).
	 */
	bool ReadSlot(const FJsonObject& Object, FAcLightSlot& OutSlot, FString& OutError, bool bNeedsLocation = true);
	/** A "0x020001BD"-style id: hex digits only (the 0x optional), at most eight; false for anything else. */
	bool ReadHexId(const FString& Text, uint32& OutId);
	/** A "finish_cells" entry: {"shape", "surfaces": [...], "without": [...]?}; the table and the
	 *  slot editor's document read it alike. */
	bool ReadFinishCell(const FJsonObject& Object, FAcLightRoomFinishCell& OutCell, FString& OutError);
	/** A room's optional "exposure": {"range_ev"?, "bias_ev"?}, range 0..4 and bias -4..4 stops. */
	bool ReadExposure(const FJsonObject& Room, FAcRoomExposure& OutExposure, FString& OutError);
	/**
	 * One room's fields: "cells" or "finish_cells" (not both), "minimum", "slots", "gloomy_minimum"?, "exposure"?. The
	 * table reads each of its rooms so, and a dungeon recipe's finish_room rule its own (named by the rule's id).
	 * Checks within the room only; FAcPrefabLightTable::AddRoom checks it against the others.
	 */
	bool ReadRoom(const FJsonObject& Object, const FString& Prefab, const FString& Name, FAcLightRoom& OutRoom, FString& OutError);
}

/** The shipped slot table (Resources/Lighting/prefab_light_slots_v1.json), with the dungeon recipes' rooms. */
class FAcPrefabLightTable
{
public:
	bool LoadFromString(const FString& Json, FString& OutError);
	bool LoadShipped(FString& OutError);
	/** Add one room, unless a cell shape is another room's, its anchor could match another room's anchor, or its
	 *  prefab already has a room of that name. */
	bool AddRoom(FAcLightRoom Room, FString& OutError);

	/** The room a cell shape belongs to, or null when no slot table owns that shape. */
	const FAcLightRoom* FindRoom(uint32 ShapeKey) const;
	/**
	 * The slot whose ironwork takes over a lantern retail itself places in a cell of this shape, at Location in the
	 * building's frame (cm), or null. Only the tavern's: its slots were fitted beside retail's lanterns, which hang
	 * loose in the air (#10209).
	 */
	const FAcLightSlot* FindLanternHold(uint32 ShapeKey, const FVector& Location) const;
	/** The finish room a dungeon cell anchors (it matches the room's first finish cell), or null. */
	const FAcLightRoom* FindFinishAnchor(uint32 ShapeKey, TConstArrayView<uint32> Surfaces) const;
	int32 IndexOf(const FAcLightRoom& Room) const;
	int32 NumRooms() const { return Rooms.Num(); }
	const FAcLightRoom* GetRoom(int32 Index) const { return Rooms.IsValidIndex(Index) ? &Rooms[Index] : nullptr; }

	/** The process-wide table, loaded once on first use (an empty table if the file is bad), with the recipe rooms
	 *  SetRecipeRooms gave it after its own. */
	static const FAcPrefabLightTable& Shipped();
	/** Swap the process-wide table's file rooms: the in-PIE slot editor's live preview (#2928). Game thread. The
	 *  recipe rooms stay. */
	static void ReplaceShipped(FAcPrefabLightTable Table);
	/** The dungeon recipes' finish rooms (docs/dungeon-lighting-rules.md), added after the file's rooms: a file room
	 *  that claims the same cells keeps them. Game thread; the caller regroups the streamed rooms. */
	static void SetRecipeRooms(TArray<FAcLightRoom> Rooms);
	/** Resources/Lighting/prefab_light_slots_v1.json in the AcBridge plugin; empty if not found. */
	static FString ShippedPath();

private:
	TArray<FAcLightRoom> Rooms;
	TMap<uint32, int32> RoomByShape;
	TArray<int32> FinishRoomIndices;
};
