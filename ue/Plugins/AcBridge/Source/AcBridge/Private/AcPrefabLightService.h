#pragma once

#include "AcDarkChamber.h"
#include "AcPrefabLightSlots.h"
#include "AcWorldStreamerTypes.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcPrefabLightService.generated.h"

class AActor;
class FOutputDevice;
class UAcAssetLibrary;
class UAcEffectsDomain;
class UAcPrefabLightSlotComponent;
class UPrimitiveComponent;
class UStaticMeshComponent;
struct FAcCoherentPresentationFrameV1;
struct FAcEnvCell;
struct FAcPlacedContentCount;
namespace AcDungeonLightRules { struct FRuleSet; }

/** One streamed copy of a slot room, as the in-PIE slot editor reads it (#2928). */
struct FAcPrefabLightRoomView
{
	int32 RoomIndex = INDEX_NONE;
	uint32 Landblock = 0;
	/** A shell of the room: prefab-local space is its component frame. */
	TWeakObjectPtr<UStaticMeshComponent> Anchor;
	TArray<uint32> Cells;
	/** The light sources the copy already has and its furniture bounds, prefab-local. */
	TArray<FVector> Lights;
	TArray<FBox> Props;
	FAcLightSlotResolution Resolution;
	bool bResolved = false;
};

/** How one built cell is lit now (ac.DungeonCoverage). */
struct FAcCellLightingView
{
	/** The retail light sources the cell's statics carry, and those that show something. */
	int32 RetailLights = 0;
	int32 RetailVisibleLights = 0;
	/** The rooms placing lights for the cell: "rule:<prefab>/<name>" anchored at it, or "table:<prefab>/<name>" holding it. */
	TArray<FString> Rooms;
	/** Those rooms' slots: lit, stood down because a light already lights the spot, blocked by a prop, and left
	 *  dark because the room had reached its minimum (a hand-placed table room counts every light, a bare marker
	 *  too). RoomLitSlots: the not-needed slots of rooms that count only lights that show something (a recipe finish
	 *  room, a rule room that says so) with a minimum above zero, which visible lights elsewhere in the room met. */
	int32 LitSlots = 0;
	int32 SuppressedSlots = 0;
	int32 BlockedSlots = 0;
	int32 NotNeededSlots = 0;
	int32 RoomLitSlots = 0;
	int32 Slots = 0;
	/** Rule rooms anchored at another cell that weigh this one. */
	int32 ReachedBy = 0;
	/** Every room touching the cell has resolved its current inputs. */
	bool bSettled = true;
};

/**
 * Resolves the priority light slots (#2927) of every streamed copy of an authored prefab room.
 * Owned by UAcWorldStreamer: the streamer reports each surface building cell once its statics are
 * built, and ticks the service after the object mirror, so it can count the lit server objects in
 * the room's cells. Every built surface cell is kept, in or out of a room, so a table edit (the
 * slot editor's live preview) regroups them without a restream. A room resolves once its cells
 * stop arriving, and again when the lamps standing in it (lit, settled, uncarried server objects)
 * settle on a new set; shortly after its first resolve a lit slot stays lit, so a later lamp only
 * keeps an unlit slot dark and a lost one lets more slots light. Lit slots live on a
 * room shell, so they stream out with the room. While the slot editor is open, every slot that does
 * not light shows as a ghost, so it can be seen where it is placed.
 *
 * A dungeon is lit by its set's rules as well (docs/dungeon-lighting-rules.md): each match of a recipe's light
 * rule is a rule room, anchored at its cell and weighing the cells it opens onto, resolved by the same rule.
 */
UCLASS()
class UAcPrefabLightService final : public UObject
{
	GENERATED_BODY()

public:
	/** Mirror gives the settled server objects' actors, whose bounds block slots as furniture does; none without it. */
	void Initialize(UAcAssetLibrary* InAssets, UAcEffectsDomain* InEffects, class UAcObjectMirror* InMirror = nullptr);

	/**
	 * A surface building cell finished building, furniture included; Shell is its geometry actor.
	 * ContainedStatics are the landblock statics standing inside it (#3088): retail lists some of a
	 * room's lamps there, and they light and furnish the room like its own statics.
	 */
	void OnEnvCellRealized(uint32 FullCellId, const FAcEnvCell& Cell,
		TConstArrayView<FAcScenePlacement> ContainedStatics, AActor* Shell, double NowSeconds);
	/** A shrine crown's authored key (#3281): it lights each room whose cells lie under it, across the cell
	 *  boundary; those rooms resolve again. */
	void SetSanctuarySpireKey(class UPointLightComponent& Light, bool bPresent, double NowSeconds);
	/** Recounts lit server objects, then resolves every room whose inputs have settled. */
	void Tick(const FAcCoherentPresentationFrameV1& Presentation, double NowSeconds);
	/** Regroups every kept cell by the current table and resolves on the next tick. */
	void OnTableChanged(double NowSeconds);
	/** Show (or stop showing) a ghost of every slot that does not light, in every built copy. */
	void SetShowUnlitSlots(bool bEnabled, double NowSeconds);
	/** Forget every tracked cell and room (bridge loss / teardown); the lit slots go with their shells. */
	void Reset();
	/** One line per tracked room: its copy, light count against the minimum, and each slot's state. */
	FString Describe() const;
	/** Adds the slots Landblock's rooms light to OutCount (#9563). */
	void CountPlaced(uint32 Landblock, FAcPlacedContentCount& OutCount) const;
	/** How a kept cell is lit now; false when the service does not keep it. */
	bool DescribeCellLighting(uint32 FullCellId, FAcCellLightingView& OutView) const;
	/**
	 * ac.DungeonLightRuleSurvey: every light the dungeon light rules would place in every cell of the Local export,
	 * with the slot-table room the cell also belongs to, as a CSV under Saved/DungeonLightRules. Props and server
	 * lights are not weighed (only streamed cells have them). Editor only.
	 */
	void SurveyRuleLights(FOutputDevice& Output) const;
	/**
	 * ac.DungeonCellMap <landblock>: one dungeon's cells for a top-down light map, as JSON under Saved/DungeonLightRules:
	 * each cell's floors, walls, retail light statics and rule candidates, and every light component the world now draws
	 * there (retail, rule or authored), all in landblock-local AC metres. Needs the landblock streamed. Editor only.
	 */
	void MapDungeonCells(uint32 Landblock, FOutputDevice& Output) const;

	/** The kept cell whose shell is Component, else the smallest whose shell bounds hold WorldPoint; 0 if none. */
	uint32 FindCell(const UPrimitiveComponent* Component, const FVector& WorldPoint) const;
	uint32 GetCellShape(uint32 FullCellId) const;
	UStaticMeshComponent* GetCellShell(uint32 FullCellId) const;
	/** Every kept cell of the building copy that holds FullCellId, in a room or not; for a dungeon
	 *  cell, the cells of its room's copy, or the cell alone. */
	void GetBuildingCells(uint32 FullCellId, TArray<uint32>& OutCells) const;
	/** The room holding the cell, or false when its shape belongs to no room. */
	bool GetRoomView(uint32 FullCellId, FAcPrefabLightRoomView& OutView) const;
	/** Whether the kept cell is a surface building's (SeenOutside), not a dungeon's. */
	bool IsSurfaceCell(uint32 FullCellId) const;
	/** Tests: read dungeon cells (by full id) and the light rules from here, not from the streamer that owns the service. */
	void SetDungeonSourceForTesting(TFunction<const FAcEnvCell*(uint32)> InFindCell,
		TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>> InRules);
	/** The kept cell's surfaces, sorted: its finish (#3356). */
	TConstArrayView<uint32> GetCellSurfaces(uint32 FullCellId) const;
	/** The exposure profile of the dungeon room copy holding the cell (#3356); false when it is in none
	 *  or its room sets none. */
	bool FindRoomExposure(uint32 FullCellId, FAcRoomExposure& OutExposure) const;

	/** Whether the building copy holding a cell is gloomy (taken over, abandoned) by the shipped moods. */
	static bool IsGloomyCell(const class UAcWorldStreamer& Streamer, uint32 FullCellId);

private:
	struct FCellLight
	{
		FVector Location = FVector::ZeroVector;
		/** Zero for a visible fixture. Bare markers keep their setup for the replacement check. */
		uint32 MarkerSetup = 0;
	};

	struct FCellState
	{
		TWeakObjectPtr<UStaticMeshComponent> Shell;
		uint32 ShapeKey = 0;
		uint32 Landblock = 0;
		/** A surface building's cell; else a dungeon's, which only a finish room takes (#3356). */
		bool bSurface = false;
		/** Sorted. */
		TArray<uint32> Surfaces;
		/** The building's shared frame (a dungeon cell's own), in the zero-origin placement space. */
		FTransform Frame = FTransform::Identity;
		TArray<FCellLight> Lights;
		TArray<FBox> Props;
	};

	struct FRoomState
	{
		int32 RoomIndex = INDEX_NONE;
		uint32 Landblock = 0;
		FTransform Frame = FTransform::Identity;
		/** A finish room's anchor cell, whose frame (Frame) its slots and gathered inputs use; 0 for a building. */
		uint32 AnchorCell = 0;
		TSet<uint32> Cells;
		/** The copy's room cells in its landblock's data; it resolves once all of them are built. */
		TSet<uint32> ExpectedCells;
		double FirstSeen = 0.0;
		TArray<FVector> ServerLights;
		/** The lit server objects among ServerLights that show something, and every settled server object's bounds. */
		TArray<FVector> ServerVisibleLights;
		TArray<FBox> ServerProps;
		/**
		 * A dungeon light rule's room (AcDungeonLightRules), anchored at AnchorCell, keyed "rule:..." and kept out of
		 * RoomKeyByCell; null for a table room (RoomIndex). Its Cells and ExpectedCells are the anchor and its reach.
		 */
		TSharedPtr<const FAcLightRoom> RuleRoom;
		/** A local copy when a streamed trial uses a different set of fixtures. */
		TSharedPtr<const FAcLightRoom> TrialRoom;
		/** Only a light source that shows something stands a slot down: a rule room that says so, or a recipe finish
		 *  room (FAcLightRoom::bVisibleLightsOnly). */
		bool bVisibleLightsOnly = false;
		/** Rule rooms only: the cells whose lights count (the anchor's always do); the rest of Cells give props only. */
		TSet<uint32> LightCells;
		/** When the inputs last changed; negative when resolved and unchanged since. */
		double DirtySince = -1.0;
		bool bResolved = false;
		/** Set only for a room whose ceiling crystals follow its streamed vault. */
		TOptional<bool> bHadExcavatedVault;
		/** Only elbows can use a second roof on the west mouth, which streams separately. */
		TOptional<bool> bHadWestElbow;
		/** When the copy first resolved with its current cells; a grace later its lit slots stay lit
		 *  (AcPrefabLightServerLightGraceSeconds). */
		double LayoutSince = -1.0;
		/** The cells it last resolved with. */
		TSet<uint32> ResolvedCells;
		/** The copy's mood when it last resolved (FAcInteriorLightMoods). */
		bool bGloomy = false;
		FAcLightSlotResolution Resolution;
		/** Where its lit slots' lights stand, in its frame, as it last resolved (slots a copy moves included). */
		TArray<FVector> LitLights;
		/** The lit chandeliers among LitLights. */
		TArray<FVector> LitChandeliers;
		/** Each slot's built component: lit, or a ghost while unlit slots are shown. */
		TMap<FString, TWeakObjectPtr<UAcPrefabLightSlotComponent>> Placed;
	};

	bool IsLightSource(uint32 ModelId) const;
	/** Whether a light source shows something of its own: a mesh, or particles (a flame). A bare light marker does not. */
	bool IsVisibleFixture(uint32 ModelId) const;
	/** A dungeon cell's data, from the owning streamer (or the test source), built or not; null if unknown. */
	const FAcEnvCell* FindDungeonCell(uint32 FullCellId) const;
	/** The table room or rule room State resolves, or null. */
	const FAcLightRoom* RoomOf(const FRoomState& State) const;
	void Assign(uint32 FullCellId, double NowSeconds);
	/**
	 * Replace the rule rooms anchored at a realized dungeon cell with what the recipes' light rules place there now,
	 * and hand the cell to every rule room that reaches it.
	 */
	void AssignRules(uint32 FullCellId, const FAcEnvCell& Cell, double NowSeconds);
	void RemoveRuleRoom(const FString& Key);
	/** A table room's lit set changed: the rule rooms it reaches weigh its lights again. */
	void DirtyRuleRoomsNear(const FRoomState& Table, double NowSeconds);
	/** A dungeon cell: the copy it anchors, or the copy that expects it (#3356). */
	void AssignFinish(uint32 FullCellId, double NowSeconds);
	/** Give a built dungeon cell to the one copy that owns it (its own as an anchor, else the
	 *  lowest-anchored copy expecting it), taking it out of every other copy. */
	void ClaimFinishMember(uint32 FullCellId, double NowSeconds);
	bool IsComplete(const FRoomState& State, double NowSeconds) const;
	/** Whether Light stands over one of the room's cells: inside its shell's footprint, above its floor and within reach of it. */
	bool IsUnderLight(const FRoomState& State, const class UPointLightComponent& Light) const;
	void ScanServerLights(const FAcCoherentPresentationFrameV1& Presentation, double NowSeconds);
	bool HasWestElbow(const FRoomState& State) const;
	void Resolve(FRoomState& State, double NowSeconds);
	/** The room's building copy is gloomy (taken over, abandoned) by the shipped moods. */
	bool IsGloomy(const FRoomState& State) const;
	/** The room's inputs in its frame; with OutChandeliers, the table rooms' lit chandeliers its rule slots give way to. */
	void Gather(const FRoomState& State, TArray<FVector>& OutLights, TArray<FBox>& OutProps,
		UStaticMeshComponent*& OutAnchor, uint32& OutAnchorCell, TArray<FVector>* OutChandeliers = nullptr) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEffectsDomain> Effects = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UAcObjectMirror> Mirror = nullptr;

	TMap<uint32, FCellState> Cells;
	TMap<FString, FRoomState> Rooms;
	TMap<uint32, FString> RoomKeyByCell;
	/** Every cell a rule room holds or waits for (its anchor and reach), to that room's key. */
	TMultiMap<uint32, FString> RuleRoomsByCell;
	/** Reuse the active block's chamber layouts until its DAT geometry changes. */
	AcDarkChamber::FChamberSurvey ActiveChamberSurvey;
	uint32 ChamberLandblock = 0;
	uint64 ChamberGeometryRevision = 0;
	/** SetDungeonSourceForTesting's; unset reads the owning streamer. */
	TFunction<const FAcEnvCell*(uint32)> TestFindCell;
	TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>> TestRules;
	/** Every shrine crown's key now presenting (SetSanctuarySpireKey). */
	TArray<TWeakObjectPtr<class UPointLightComponent>> SanctuarySpireKeys;
	/** Objects a creature carries, as of the last scan; kept across an incomplete attachment set. */
	TSet<uint32> Carried;
	double LastServerScanSeconds = -1.0e9;
	bool bShowUnlitSlots = false;
	bool bLastSanctuaryTrial = false;
};
