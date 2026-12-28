#pragma once

#include "AcDrudgeHall.h"
#include "AcPrefabLightSlots.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

struct FAcEnvCell;
struct FAcDungeonFrameBay;
namespace AcDarkChamber { class FChamberSurvey; }

/**
 * Dungeon light rules (docs/dungeon-lighting-rules.md): how a dungeon set lights the rooms it is built from, as data on
 * its recipe (UAcDungeonRecipe::Lighting), so no room has to be lit by hand. A rule names a selector -- construction
 * code that knows which cells of the set it lights and where its lights can go -- and the numbers and slots the
 * selector reads. Each rule room it makes resolves through the prefab light slot resolver like a table room: a visible
 * light already near a slot stands it down, a prop in its clearance blocks it, and a settled room keeps what it lit.
 */
namespace AcDungeonLightRules
{
/** Which cells a rule lights and how it places its lights there. */
enum class ESelector : uint8
{
	/**
	 * Every floor cell of a stone-and-timber hall (AcDrudgeHall): a hanging fixture where four cells of the hall meet
	 * or over a diagonal hall's open bay, else a wall torch where the hall's grid puts one. One light per cell at most.
	 */
	StoneTimberHall,
	/** A measured bank of an earth passage or a blind alcove. */
	NarrowPassage,
	/** One bank pocket beside a measured two-by-two chamber exit. */
	SmallEarthChamber,
	/** A recessed mineral seam in a solid side of the three-by-three dark chamber. */
	DarkEarthChamber,
	/** The two cells of an L-passage the stone-and-timber kit lines (AcDrudgeCitadel), its slots in the long arm's frame. */
	StoneTimberCornerPassage,
	/**
	 * The lower room of a reinforced (oculus) room the stone-and-timber kit lines, whatever its doorways: its slots in the
	 * room's frame, lit to its minimum from the lights of the room's own cells (its roof and doorway mouths too).
	 */
	StoneTimberRoom,
	/**
	 * A hall floor cell a lined room's doorway opens onto: its slots stand on the room's outer face round that doorway,
	 * each in the doorway's frame (centimetres: X along the face, to the left looking out; Y out of it; Z up from the floor), turned
	 * to look out. Every slot lights unless stood down, and none stands where the cell's own hall torch does.
	 */
	StoneTimberRoomDoorways,
	/**
	 * A room of the slot table's own kind, keyed by the shape and finish of its cells (finish_cells) and lit to its minimum:
	 * for a room no construction rule fits yet. It joins the slot table (FAcPrefabLightTable::SetRecipeRooms), whose room
	 * of the same cells, if any, wins.
	 */
	FinishRoom,
	/** Brackets at the foot and open adits, a lowering chain under the cap. */
	MineShaft,
	/** A single raised lid shared by the earthen one-bay room and its doorway returns. */
	VaultedEarthChamber,
};

struct FRule
{
	FString Id;
	ESelector Selector = ESelector::StoneTimberHall;
	/** Only a light source that shows something (a mesh or particles) stands a slot down: a bare light marker does not. */
	bool bVisibleLightsOnly = true;

	// StoneTimberHall. An unset slot leaves that half of the rule out.
	TOptional<FAcLightSlot> Fixture;
	AcDrudgeHall::FHangingRule Hanging;
	/** A fixture over a hall floor open several storeys up, hung with the fixture's clearances; unset leaves it out. */
	TOptional<FAcLightSlot> TallBay;
	AcDrudgeHall::FTallBayRule TallBayRule;
	TOptional<FAcLightSlot> Torch;
	AcDrudgeHall::FTorchRule TorchRule;
	/** Retail can light the upper half of the same open wall bay: then the torch below stays dark. */
	bool bSkipLitAbove = true;

	// StoneTimberCornerPassage and StoneTimberRoom: a room of slots, lit up to its minimum. StoneTimberRoomDoorways: the
	// slots round each doorway, in the doorway's frame.
	int32 Minimum = 1;
	TArray<FAcLightSlot> Slots;
	/** Corner passage only: on the elbow that carries the flags across a double turn, this slot moves by the offset (the long
	 *  arm's frame, cm). */
	FString InnerCornerSlot;
	FVector InnerCornerOffset{FVector::ZeroVector};

	// FinishRoom: the room, its prefab the set's name and its name the rule's id.
	FAcLightRoom Room;
};

struct FRuleSet
{
	/** The recipe's name, without its DA_ prefix. */
	FString Name;
	bool bRetailLightsFirst = false;
	TArray<FRule> Rules;
	TSharedPtr<const TArray<FAcDungeonFrameBay>> ShaftBays;
};

/** A recipe's Lighting text, into OutRules (whose Name, the set's, names its finish rooms' prefab). Empty text is no
 *  rules; anything malformed is an error naming the field. */
bool Parse(const FString& Json, FRuleSet& OutRules, FString& OutError);
/** The set's finish rooms, for the slot table. */
TArray<FAcLightRoom> FinishRooms(const FRuleSet& Rules);

/** One room a rule lights, anchored at a cell: its slots stand in the anchor's frame. */
struct FRuleRoom
{
	/** "<set>/<rule>", unique per anchor cell. */
	FString Key;
	FAcLightRoom Room;
	/** The other cells (by index) whose props the room weighs, and that it waits for: its copy's cells and every cell the
	 *  anchor opens onto, so a crate stored in the next cell still blocks a torch it stands in front of. */
	TArray<uint16> Reach;
	/** The cells of Reach whose lights also count. A room lit to a minimum counts only its own copy's (a lamp in the
	 *  next room meets no passage's minimum); a room whose every slot lights unless stood down counts every light it
	 *  reaches, by distance. */
	TArray<uint16> LightReach;
	bool bVisibleLightsOnly = true;
};

/**
 * Game thread: the rooms Rules light with Cell as their anchor. IsLit says whether a cell holds a light source of its
 * own (for the hall torch's lit-above test). FindCell gives another cell of the landblock by index, built or not.
 */
void Generate(const FRuleSet& Rules, const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TFunctionRef<bool(const FAcEnvCell&)> IsLit, TArray<FRuleRoom>& OutRooms, AcDarkChamber::FChamberSurvey* ChamberSurvey = nullptr);
}
