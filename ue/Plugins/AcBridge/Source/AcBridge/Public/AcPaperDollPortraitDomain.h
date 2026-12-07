#pragma once

#include "AcDomain.h"
#include "AcCore/AcCreateObject.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"
#include "ac_bridge_protocol.h"
#include "AcPaperDollPortraitDomain.generated.h"

class UAcBridgeSubsystem;
namespace AcOriginalView { class FPaperDoll; }
class UAcCharacterPreviewStage;
class UAcInventoryWidget;
struct FAcUiInventoryItem;

/**
 * The Inventory paper doll's figure (#1944, #2914): retail's doll stands a copy of the player in its own viewport,
 * dressed from the player's ObjDesc (gmPaperDollUI RedressCreature), between the doll's places. This domain stands
 * the player's own character on a character preview stage (UAcCharacterPreviewStage: its lights, its own setup
 * particles such as an Umbraen's crown or an Undead's flame, the figure set straight onto the page), dressed from the
 * player's entries in the live frame, facing retail's way and filling the doll's figure column. The Inventory shows
 * it (UAcInventoryWidget::SetPortraitFigure) while its band is open in portrait mode.
 *
 * It also answers the figure's pointer as retail's doll does: the worn item on the body region under it
 * (GetPaperDollItemUnderMouse), lighting that region while it is hovered, and flashing the regions an item covers
 * when the Inventory selects it, the whole figure for the player (BeginPartSelectionLighting).
 *
 * The stage captures only on a change (the dress, a highlight, the column's size), a moment longer while textures
 * settle, and at a modest rate while the figure's emitters run. A hidden figure parks the stage with its last capture
 * (#2417); leaving the world, losing the bridge or the Inventory widget tears it down.
 *
 * Registered after the Inventory (it reads the Inventory widget and CharacterPresentation's rigs).
 */
UCLASS()
class ACBRIDGE_API UAcPaperDollPortraitDomain final : public UAcDomain
{
	GENERATED_BODY()
public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;
	FString DescribeRetailFigure() const;

	/**
	 * The worn item on the figure's body region under Uv (0..1 across and down the figure as shown), and that region
	 * in OutRegion (AcPaperDollPortrait's masks; 0 over no part). 0 with a region: nothing is worn there, and the
	 * player answers (retail's doll).
	 */
	int64 PickWornItem(const FVector2D& Uv, uint32& OutRegion) const;
	/** The outermost item worn over a region of the retail click map. */
	int64 PickRetailWornItem(const UAcInventoryWidget& Widget, uint32 Region) const;
	/** Lights Region on the figure while the pointer is on it (0: none). */
	void SetHoveredRegion(uint32 Region);
	/** Flashes what selecting Iid lights: its regions, or the whole figure for the player (retail's selection). */
	void FlashSelection(int64 Iid);
	/** Selects the player, as a click on the figure where nothing is worn does; and examines it for a double-click. */
	void SelectPlayer(bool bExamine) const;
	/** A click on an uncovered region of the retail figure selects the player. */
	void SelectRetailPlayer(UAcInventoryWidget& Widget, bool bExamine) const;

	/** Tooling (ac_inventory equipment_open): a capture followed the character's complete dress. */
	bool IsPortraitReadyForTooling() const { return bReady; }
	/** Tooling: the figure stands and shows (it is parked while the band is hidden). */
	bool IsPortraitAliveForTooling() const;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FAcInventoryRetailSurfaceTestAccess;
#endif

	void Teardown();
	/** The figure is hidden: keep the stage for the next showing, and take the figure off the page (#2417). */
	void Park();
	/** The worn items now (the Inventory's model), for the regions' answers. */
	TArray<FAcUiInventoryItem> GetWornItems() const;
	/** Steps the selection's flash and sets the stage's highlight from it and the hovered region. */
	void UpdateHighlight(float Dt);
	/** Original View's retail Inventory draws retail's own figure (gmPaperDollUI) over its viewport. */
	void TickRetailDoll(const FAcFrameContextV2& Ctx, UAcInventoryWidget& Widget);
	void SelectPlayerOn(const UAcInventoryWidget& Widget, bool bExamine) const;
	void ClearRetailDoll();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterPreviewStage> Stage = nullptr;
	/** The Inventory widget the figure was handed to (it lets go of it at teardown). */
	TWeakObjectPtr<UAcInventoryWidget> ShownOn;
	uint32 SpawnedPlayerGuid = 0;
	/** The last complete dress collected (the stage dresses the figure in it), and its signature. */
	TArray<AcPartSwap> PartSwaps;
	TArray<AcTextureOverride> TextureOverrides;
	TArray<AcCore::FTextureMapChange> PartTextureChanges;
	TArray<AcPalShift> PaletteShifts;
	TArray<AcPalette> Palettes;
	uint32 DressSignature = 0;
	/** The equipped item each part shows (AcPaperDollPortrait::CollectPartSources) in that dress. */
	TMap<int32, int64> PartSources;
	/** The region under the pointer (0: none). */
	uint32 HoveredRegion = 0;
	/** The selection's flash: the regions (AllRegions for the player), and how long it has run (< 0: none). */
	uint32 FlashRegions = 0;
	float FlashSeconds = -1.0f;
	/** The Inventory's selection last seen (a new one flashes). */
	int64 SeenSelectedIid = 0;
	bool bReady = false;
	bool bParked = false;
	/** The retail window's figure: kept while that window shows, so its meshes stay loaded over a Slots toggle. */
	TSharedPtr<AcOriginalView::FPaperDoll> RetailDoll;
	TWeakObjectPtr<UAcInventoryWidget> RetailShownOn;
	TMap<int32, int64> RetailPartSources;
	uint32 RetailPlayerGuid = 0;
	uint32 RetailFlashRegions = 0;
	int64 RetailSelectedIid = 0;
	double RetailFlashStartedSeconds = 0.0;
};
