#pragma once

#include "AcDomain.h"
#include "AcWorldNameQuery.h"
#include "AcWorldTooltipModel.h"
#include "Kit/AcUiRichTooltip.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "AcWorldTooltipDomain.generated.h"

class FAcBridgeInputWriter;
class UAcBridgeSubsystem;
class UAcCursorDomain;
class UAcLegacyViewDomain;
class UAcNameplateDomain;
class UAcPreWorldModel;
class UAcTeleportGate;
class UAcUiModel;
class UAcWorldTooltipWidget;
struct AcBridgeFrame;

/**
 * #2209: a tooling pose (ac_ui world_tooltip op=pose): the tooltip names Iid as if the pointer rested
 * on it, for a deterministic capture. Name and Kind replace what the live state says when set; a
 * Health from 0 to 100 shows it as the selection at that health. Held until cleared; nothing is saved.
 */
struct FAcWorldTooltipPose
{
	uint32 Iid = 0u;
	/** Where it shows; unset follows the player's setting (Off included: nothing shows). */
	TOptional<EAcWorldTooltipAnchor> Anchor;
	/** At Cursor: where the pointer is, in layout units (else the real pointer). */
	TOptional<FVector2D> CursorUnits;
	FString Name;
	TOptional<EAcWorldTooltipKind> Kind;
	TOptional<int32> HealthPercent;
	/** The level the framed box shows (wins over a live one). */
	TOptional<int32> Level;
};

/**
 * #2209 (ADR 0046 P4, WT-1): the world tooltip, retail's name-on-hover (RecvNotice_SmartBoxObjectFound)
 * as a WoW-style glance: the name in its radar pip's accent, what it is, "Selected" and its health
 * when it is the selection, and the vitals a matching appraisal gives. It reads the free pointer's
 * hover pick (UAcCursorDomain::GetWorldHoverIid; no new trace), decides what shows through
 * FAcWorldTooltipHover, builds the lines (AcWorldTooltipContent) when the object or its facts change (at
 * most 4 times a second) and presents UAcWorldTooltipWidget where interface.world_tooltip_anchor says.
 * It hides over the HUD, during an item drag or mouse-look, in Original View and out of world, and
 * shows nothing when no name resolves. A name comes from the local sources first (the player's own
 * remembered name, the Inventory, the selection, the radar, an appraisal), then from the WT-2 bridge
 * name query (#2199, FAcWorldNameQuery): its cache, else one request for the object shown. For an
 * object the frame does not call a creature, the player or a door (an item, possibly a stack), the
 * query's NAME_APPROPRIATE name wins over a local one (#2214: "Pyreals" for a stack of 25, whether or
 * not the radar, which names the singular, also has it); the local name stands in until it answers.
 * The player's inventory generation is the stack signal that re-asks a cached name. It stays up in
 * combat.
 *
 * #2290: the query also keeps the selection's count when it is an item on the ground, which the target
 * frame's Take reads (FindGroundStackCount); the ack carries the weenie's stack beside its name.
 *
 * Registered after the cursor, the UI model, the Inventory, the radar and the window manager it reads, and after
 * UAcNameplateDomain (#2345: its estimated effects and their icon rows); no domain reads it (the target frame's widget does).
 */
UCLASS()
class ACBRIDGE_API UAcWorldTooltipDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	/** The fastest the lines are rebuilt for the same object (a new object rebuilds at once). */
	static constexpr double RebuildIntervalSeconds = 0.25;

	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }

	/** Tooling: hold Pose until ClearPose (or the world is left). */
	void SetPose(const FAcWorldTooltipPose& Pose);
	void ClearPose();
	bool IsPosed() const { return ActivePose.IsSet(); }
	/** The object named now (0: none) and the widget, for tooling and tests. */
	uint32 GetShownIid() const { return ShownIid; }

	struct FRetailHover
	{
		uint32 ObjectId = 0;
		FString Name;
		FVector2D PointerScreen{FVector2D::ZeroVector};
		bool bPosed = false;
		bool bItemDrag = false;
	};
	const TOptional<FRetailHover>& GetRetailHover() const { return RetailHover; }
	/**
	 * The creature or other player whose level the player would see framed but no appraisal has given, or (v163) a
	 * portal no appraisal has described: the one the tooltip names, else the selection (0 for none, the player, or
	 * anything Frame does not call a creature and the name query has not called a portal).
	 * The Inventory's background appraisal asks about it; CanAsk filters out what its queue will not ask about (one it
	 * gave up on), so a given-up hover falls through to the selection.
	 */
	uint32 FindLevelWantedIid(uint32 PlayerIid, const AcBridgeFrame* Frame, TFunctionRef<bool(uint32)> CanAsk) const;
	/** The selection is a creature or a player (it has a level), per this tick's frame. */
	bool IsSelectionCreature(uint32 Iid) const { return Iid != 0u && Iid == SelectionCreatureIid; }
	/** Iid's level as far as anything has said: the character sheet's for the player, else an appraisal's (0: none). */
	int32 FindKnownLevel(uint32 Iid) const;
	UAcWorldTooltipWidget* GetWidget() const { return Widget; }

	/**
	 * What the world tooltip knows about Iid now (its name, kind, selection and vitals). The name falls
	 * back to the bridge name query's cache, and the kind to the cached item type when no flag says.
	 */
	FAcWorldTooltipFacts GatherFacts(uint32 Iid, uint32 PlayerIid, const AcBridgeFrame* Frame) const;
	/**
	 * #2214: whether the client's NAME_APPROPRIATE name (the bridge query's) wins over a local one for an
	 * object of Kind: anything the frame does not call the player, a creature or a door, since only an
	 * item can be a stack whose name is plural.
	 */
	static bool PrefersClientName(EAcWorldTooltipKind Kind)
	{
		return Kind == EAcWorldTooltipKind::Unknown || Kind == EAcWorldTooltipKind::Item;
	}
	/**
	 * The name query's cached Entry (null: none) on the facts: its name when nothing local named the
	 * object, or over a local name when bClientNameWins (PrefersClientName of the frame's kind), and its
	 * item type when no flag gave a kind.
	 */
	static void ApplyQueriedName(const FAcWorldNameEntry* Entry, bool bClientNameWins, FAcWorldTooltipFacts& InOutFacts);
	/**
	 * #2290: the count of the ground stack Iid as the name query last heard it (0: not a stack of more
	 * than one, not on the ground, or not asked yet). It may lag a change by one answer; the bridge
	 * checks the live count before it takes any.
	 */
	int32 FindGroundStackCount(uint32 Iid) const;
	/**
	 * #2290: the object the name query asks about when the hover needs nothing: the selection, when it
	 * is an item on the ground the frame lists, or (#2299) a stack of more than one in the player's
	 * inventory or the open container, whose plural name the target frame's title shows (0: none). Its
	 * cached name is kept while it is the selection, though the frame does not list it.
	 */
	uint32 FindSelectionNeedingCount(uint32 PlayerIid, const AcBridgeFrame* Frame) const;
	/**
	 * The last known stack counts plus the client's NAME_APPROPRIATE plural for a stack of more than one.
	 */
	FAcWorldStackName FindStackName(uint32 Iid) const;
	/**
	 * #2301: a quantity prompt names the stack Iid (0: none now): the name query asks about it ahead of the
	 * selection's stack, and keeps its name though the frame does not list it.
	 */
	void WantStackName(uint32 Iid) { WantedStackIid = Iid; }
	/**
	 * #5403: the stack a retail item slot's pointer rests on (0: none now), whose plural its tooltip shows: asked about
	 * after a quantity prompt's stack and before the selection's, and its name kept the same way.
	 */
	void WantHoveredStackName(uint32 Iid) { HoveredStackIid = Iid; }
	/**
	 * The object the name query asks about at Now when the hover needs nothing: a quantity prompt's stack
	 * (WantStackName) while it is still to be asked, else a hovered item slot's stack (WantHoveredStackName), else the
	 * selection's (FindSelectionNeedingCount), else the player's own while nothing has named the player (P5-4:
	 * FindOwnName).
	 */
	uint32 FindBackgroundNameIid(double Now) const;
	/** The bridge name query, for tooling and tests. */
	const FAcWorldNameQuery& GetNameQuery() const { return NameQuery; }
#if WITH_DEV_AUTOMATION_TESTS
	FAcWorldNameQuery& GetNameQueryForTesting() { return NameQuery; }
	/** The tooltip names Iid, as the tick does once the pointer has rested on it. */
	void SetShownIidForTesting(uint32 Iid) { ShownIid = Iid; }
#endif
	/**
	 * One hover observation (the tick's, and the tests'): the object to name at Now for the hover pick's
	 * CandidateIid, hidden at once while the pointer at PointerScreen is over the HUD (a window, a bar),
	 * an item drag is in progress or the rest of the domain's suppression (bSuppressed) holds.
	 */
	uint32 UpdateShownForPointer(double Now, uint32 CandidateIid, const FVector2D& PointerScreen, bool bDragDropping,
		bool bSuppressed);
	/**
	 * One step of the name query on Now: follow the bridge epoch and the stack signal (the player's
	 * InventoryGeneration, #2214), take the writer's ack, time out a request, forget objects gone from
	 * Frame (at most every PruneIntervalSeconds), then ask for NeededIid when it needs the client's name
	 * (0: nothing needed). The tick calls it; tests drive it.
	 */
	void TickNameQuery(uint32 BridgeEpoch, uint64 InventoryGeneration, const AcBridgeFrame* Frame,
		FAcBridgeInputWriter* Writer, uint32 NeededIid, double Now);
	/** The fastest cached names are pruned against the object table. */
	static constexpr double PruneIntervalSeconds = 0.5;
	/** A pose's overrides on the live facts: its name and kind, and its health as the selection's (winning). */
	static void ApplyPose(const FAcWorldTooltipPose& Pose, FAcWorldTooltipFacts& InOutFacts);
	/**
	 * Keep the names PreWorld's roster shows (it is cleared in world) and the player's when selected, for
	 * the player's own tooltip. The tick feeds it every frame.
	 */
	void RememberPlayerNames(const UAcPreWorldModel* PreWorld, uint32 PlayerIid);
	/**
	 * ADR 0046 P5-4: the player's own name, for the layout profile's `character` field: the character list's or
	 * a selection's (RememberPlayerNames), else the bridge name query's answer for the player, which the tick
	 * asks for in the background while no other source has named the player. Empty while none has.
	 */
	FString FindOwnName(uint32 PlayerIid) const { return FindPlayerName(PlayerIid); }

private:
	/**
	 * The player's own name: the selection's when the player is selected, else the one remembered from the
	 * character list or an earlier selection (RememberPlayerNames); else none here (GatherFacts then asks
	 * the bridge name query, #2199, which answers the player's own iid too).
	 */
	FString FindPlayerName(uint32 PlayerIid) const;
	/** The player's inventory generation now (0 without a snapshot): the name query's stack signal. */
	uint64 GetInventoryGeneration() const;
	/**
	 * #2299: the name query's stack signal: the player's inventory generation joined with the open container's
	 * (0 without an inventory snapshot), so a selected stack in a chest or a corpse is asked again on a change.
	 */
	uint64 GetStackSignal() const;
	void EnsureWidget();
	void HideWidget();

	/** ITEM_TYPE's creature bit (TYPE_CREATURE) on the queried weenie's item type. */
	static constexpr uint32 ItemTypeCreature = 0x10u;
	/** ITEM_TYPE's portal bit (TYPE_PORTAL). */
	static constexpr uint32 ItemTypePortal = 0x10000u;
	/** v163: the name query has called Iid a portal. */
	bool IsQueriedPortal(uint32 Iid) const;
	/** v163: a portal's appraised detail (its restrictions) on the facts; nothing until an appraisal described it. */
	void ApplyPortalDetail(uint32 Iid, FAcWorldTooltipFacts& InOutFacts) const;
	void TeardownWidget();
	/**
	 * Out of world or the bridge lost, Original View, a portal-space hold, mouse-look, or no Slate (the pointer's
	 * checks are UpdateShownForPointer's).
	 */
	bool IsSuppressed(const FAcFrameContextV2& Ctx) const;
	void TickRetailHover(const FAcFrameContextV2& Ctx, FAcBridgeInputWriter* Writer, uint32 BackgroundIid, double Now);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCursorDomain> Cursor = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView = nullptr;
	/** #2345: the nameplates' estimated effects (their icon row is a hover target too, and the lines). */
	UPROPERTY(Transient)
	TObjectPtr<UAcNameplateDomain> Nameplates = nullptr;
	/** The tooltip is a HUD row, over the portal composite: the world it names is hidden during a hold. */
	UPROPERTY(Transient)
	TObjectPtr<UAcTeleportGate> TeleportGate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcWorldTooltipWidget> Widget = nullptr;

	FAcWorldTooltipHover Hover;
	FAcWorldNameQuery NameQuery;
	double LastPruneSeconds = 0.0;
	// The native session answers name requests itself (#5706); its requests take sequences from here.
	uint32 NativeNameSeq = 0u;
	/** #2299: this tick's FindSelectionNeedingCount, whose cached name the prune keeps. */
	uint32 KeptSelectionIid = 0u;
	/** This tick's player, and the selection when the frame calls it a creature (0 otherwise). */
	uint32 TickPlayerIid = 0u;
	uint32 SelectionCreatureIid = 0u;
	uint32 FindSelectionCreatureIid(const AcBridgeFrame* Frame) const;
	/** #2301: the stack a quantity prompt names (WantStackName), asked about and kept like the selection's. */
	uint32 WantedStackIid = 0u;
	/** #5403: the stack a retail item slot's pointer rests on (WantHoveredStackName), asked about and kept likewise. */
	uint32 HoveredStackIid = 0u;
	/** P5-4: the player, while nothing has named it yet: the background name query asks about it last. */
	uint32 UnnamedPlayerIid = 0u;
	/** Character id -> the name the character list (or a selection) gave it, for the player's own tooltip. */
	TMap<uint32, FString> KnownPlayerNames;
	TOptional<FAcWorldTooltipPose> ActivePose;
	TOptional<FRetailHover> RetailHover;
	FAcWorldTooltipFacts LastFacts;
	FAcUiRichTooltipContent LastContent;
	double LastBuildSeconds = 0.0;
	uint32 ShownIid = 0u;
};
