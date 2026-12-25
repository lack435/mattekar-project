#pragma once

#include "Components/Button.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiItemSlot.generated.h"

class SAcUiItemSlot;
class STextBlock;
class UAcUiItemSlot;
class UDragDropOperation;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMattekarCursorSubsystem;
class UTexture2D;

/** The selection-mode mark in an item slot's corner (UAcUiItemSlot). */
UENUM(BlueprintType)
enum class EAcUiItemSlotCheck : uint8
{
	/** No mark: the window is not choosing several items. */
	None,
	/** Selection mode, not chosen: a hollow mark. */
	Hollow,
	/** Selection mode, chosen: a filled mark with a tick. */
	Checked,
};

/**
 * What a drag over an item slot would do there, which the slot shows (UAcUiItemSlot). Accept, Into and
 * Reject show the verdict art the window hands SetDropFeedback (retail's green ring, drop-in arrow and red
 * slash) over the item; without art they show the kit's own marks below.
 */
UENUM(BlueprintType)
enum class EAcUiItemSlotDrop : uint8
{
	None,
	/** It lands here, or combines with what is here: a gold ring and a gold wash. */
	Accept,
	/** It goes into the container this slot shows: as Accept, with an arrow into it. */
	Into,
	/** It cannot go here: a dark scrim and a red ring. */
	Reject,
	/** It goes before or after what is here: a bar on the slot's leading or trailing edge (a row's top or bottom). */
	InsertBefore,
	InsertAfter,
	/** While a drag is under way, a place it could go: a thin gold ring. */
	Legal,
};

/** The edge a cooldown's scrim grows from over an item slot's art (UAcUiItemSlot::SetCooldownEdge). */
UENUM(BlueprintType)
enum class EAcUiItemSlotCooldownEdge : uint8
{
	/** From the bottom up: the scrim rises as its share grows (the action bar's and the shortcuts' cooldowns). */
	Bottom,
	/** From the top down: the scrim comes down as its share grows (a pinned effect draining). */
	Top,
};

/**
 * #8221: an item's best cantrip tier as its slot marks it (UAcUiItemSlot::SetLootTier; Interface > Experimental's
 * Color Items by Cantrip). C++ only while the option is experimental.
 */
enum class EAcUiLootTier : uint8
{
	/** Not marked (the option is off, or the window marks nothing). */
	None,
	/** Magical, but its spells are not known until it is appraised. */
	Unexamined,
	/** Known to carry no cantrip: no mark. */
	Plain,
	Minor,
	/** Retail's old tier between Minor and Major. */
	Moderate,
	Major,
	Epic,
	Legendary,
};

/**
 * An item's art, in retail's layer order: the item type's backdrop tile, then the magical effect
 * (a rim traced around the base art when EffectMaterial is set, else the flat Effect texture), then
 * the underlay, the base and the overlay. A missing layer is null. bMissingBase marks art that should
 * be there and is not: a diagnostic mark in its place, or a throbber while bLoadingBase says it is still
 * on its way (a load or a runtime icon build in flight).
 */
USTRUCT(BlueprintType)
struct FAcUiItemArt
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UTexture2D> Backdrop = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UTexture2D> Effect = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UMaterialInterface> EffectMaterial = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UTexture2D> Underlay = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UTexture2D> Base = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UTexture2D> Overlay = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	bool bMissingBase = false;

	/** With bMissingBase: the base art is still loading, so the slot shows a throbber, not the diagnostic mark. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	bool bLoadingBase = false;

	/**
	 * A flat fill under the art where it has no Backdrop texture (a spell's level colour); a clear
	 * colour, the default, draws none. A Backdrop texture always wins.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FLinearColor BackdropColor = FLinearColor::Transparent;

	/**
	 * How many times the art's size the effect layer draws, centred on it (1: the art's own square). A rim
	 * round art that reaches its tile's edge needs room past that edge (a Reversed spell's, #7821); its
	 * material's Expand matches.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	float EffectScale = 1.0f;
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiItemSlotEvent, UAcUiItemSlot&, const FAcUiPayload&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FAcUiItemSlotPointerEvent, UAcUiItemSlot&, const FAcUiPayload&,
	const FVector2D& /*ScreenPosition*/);
/** Builds the drag a press on the slot starts (null: none); the slot hands it to Slate. */
DECLARE_DELEGATE_RetVal_TwoParams(UDragDropOperation*, FAcUiItemSlotDragProvider, UAcUiItemSlot&,
	const FPointerEvent&);
/** Takes a drop on the slot at a screen point; false leaves it to the slot's parents. */
DECLARE_DELEGATE_RetVal_ThreeParams(bool, FAcUiItemSlotDropHandler, UAcUiItemSlot&, UDragDropOperation*,
	const FVector2D&);

/**
 * ADR 0046 P3 kit: an item slot. One square tile shows an item's art (or nothing: an empty slot) and
 * paints every state inside the tile, never around it, so tiles abut in a zero-gap grid as retail's
 * item art was drawn to (a filled slot at rest is its art alone: no plate, frame or padding).
 *
 * States: selected (a 2 px color.selectionEdge ring inside the tile's edge with a 1 px slot.keyline
 * inside it), open (a container's: the ring alone, in the art's inset margin), the pointer over it (a
 * slot.hoverWash), a selection-mode corner mark (SetCheckMark), pending (its art faded while its
 * request runs, no hover), a drag over it (SetDropFeedback: accept or into, reject -- retail's verdict
 * art when the window hands it over --, an insertion bar, legal), locked (SetLocked: a place not open to items), and
 * staged for a trade (SetStagedMark: on the vendor's sell list). An empty slot is a color.panelInset well
 * with a 1 px slot.emptyEdge, or its empty art where it has one (SetEmptyArt: a paper doll place's slot-type underlay). Over the art: a
 * stack's count as outlined text (SetCount), a favourite star and a protected padlock on dark discs
 * (SetMarks), a container's fullness bar (SetFullness), a cooldown's scrim and seconds (SetCooldown, from the
 * bottom or the top: SetCooldownEdge; or its share greyed: SetCooldownGreyed), its art in greys (SetDesaturated),
 * and the key that uses it in the top-left corner (SetKeyLabel). Art still loading shows a turning throbber in
 * the base art's place (FAcUiItemArt::bLoadingBase). SetLabel makes it a list row: the tile at
 * its leading end and the label beside it, the states over the whole row.
 *
 * Input: a click, a double-click and a right-button press reach its window with the payload it
 * carries (OnSlotClicked, OnSlotDoubleClicked, OnSlotRightPressed); an empty slot takes no press. A
 * drag starts through SetDragProvider and a drop arrives through SetDropHandler. It never takes
 * keyboard focus. Under the pointer a filled slot takes the action cursor (ADR 0023).
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. A window pools its slots and names
 * them by place (`InventoryEmpty0`); inside a composite a slot is that composite's control
 * (`InventoryItem3/Slot`).
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Item Slot (Mattekar)"))
class ACBRIDGE_API UAcUiItemSlot : public UButton
{
	GENERATED_BODY()

public:
	UAcUiItemSlot(const FObjectInitializer& ObjectInitializer);

	/** The tile's side in layout units (32, 48 or 64 on a grid; 36 in a container column). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetTileSize(int32 InTileSize);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	int32 GetTileSize() const { return TileSize; }

	/** A margin between the tile's edge and its art (0 on a grid; 2 in a 36 cell holding 32 px art). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetArtInset(int32 InArtInset);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	int32 GetArtInset() const { return ArtInset; }

	/** Show an item's art: the slot is filled. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetArt(const FAcUiItemArt& InArt);

	/**
	 * Show what Source shows of its item: art, count, cooldown, fades, lock, marks and tier. The slot keeps its own size,
	 * key label, selection, payload and tooltip. For a second view of a slot another widget owns; C++ only (#9506).
	 */
	void ShowItemOf(const UAcUiItemSlot& Source);

	/** Show no item: the slot is empty (its count, marks and fullness go too). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void ClearArt();

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsEmpty() const { return bEmpty; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	FAcUiItemArt GetArt() const { return Art; }

	/** A stack's count, outlined in the tile's corner (shortened to fit: "25k"); below 0 shows none. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetCount(int32 InCount);

	/** The count as the slot shows it (empty when it shows none). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	FText GetCountText() const { return CountText; }

	/** The favourite star and the protected padlock in the tile's top corner. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetMarks(bool bInFavorite, bool bInProtected);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsFavoriteMarked() const { return bFavorite; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsProtectedMarked() const { return bProtected; }

	/** A container's fullness bar over the art's trailing edge (0 to 1) in a tone's colour; below 0 hides it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetFullness(float InRatio, EAcUiTone InTone);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	float GetFullness() const { return Fullness; }

	/**
	 * The key that uses the slot ("1", "Ctrl+1"), in the tile's top-left corner in color.accent outlined
	 * in slot.keyline, shrunk to fit the tile on one line; empty shows none. ClearArt keeps it (an empty
	 * slot still has its key).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetKeyLabel(const FText& InKeyLabel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	FText GetKeyLabel() const { return KeyLabel; }

	/**
	 * A cooldown over the art: a color.panelInset scrim over Ratio (0 to 1) of it, from the bottom (or the
	 * edge SetCooldownEdge names), and the whole seconds left (RemainingSeconds, rounded up; none at 0) in its
	 * centre. A Ratio of 0 or less hides it. ClearArt hides it too.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetCooldown(float Ratio, float RemainingSeconds);

	/** The cooldown's share the slot shows (0: none). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	float GetCooldownRatio() const { return CooldownRatio; }

	/** The cooldown's whole seconds left as the slot shows them (empty: none). */
	FText GetCooldownText() const { return CooldownText; }

	/** The edge the cooldown's scrim grows from: Bottom (the default) or Top. ClearArt keeps it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetCooldownEdge(EAcUiItemSlotCooldownEdge InEdge);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	EAcUiItemSlotCooldownEdge GetCooldownEdge() const { return CooldownEdge; }

	/**
	 * Grey the cooldown's share of the art instead of covering it with the scrim: that band is drawn as
	 * SetDesaturated draws the whole art (in greys, lightly darkened, opaque) and the rest stays in colour,
	 * so a full share looks exactly like SetDesaturated (an effect pin's drain, #2486). Where the kit's
	 * desaturate material is missing the scrim shows instead. Off by default; ClearArt keeps it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetCooldownGreyed(bool bInGreyed);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsCooldownGreyed() const { return bCooldownGreyed; }

	/** A list row's label beside the tile; empty makes it a plain tile again. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetLabel(const FText& InLabel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	FText GetLabel() const { return Label; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetSelected(bool bInSelected);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsSelected() const { return bSelected; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetCheckMark(EAcUiItemSlotCheck InCheck);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	EAcUiItemSlotCheck GetCheckMark() const { return Check; }

	/** A container slot whose contents the window shows. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetOpen(bool bInOpen);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsOpen() const { return bOpen; }

	/** A request for this item is under way: its art fades and the pointer does not lift it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetPending(bool bInPending);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsPending() const { return bPending; }

	/**
	 * Set the item apart by the window's own rule (salvage: another material, or one that can't be
	 * salvaged): its art fades as a pending item's does, but it keeps its hover, clicks and drag.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetDimmed(bool bInDimmed);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsDimmed() const { return bDimmed; }

	/**
	 * The item is set aside for a trade: on the open vendor's sell list (retail's UIItem sell state,
	 * #2682). InArt (retail's sell-state overlay, a corner mark) is drawn over the item's art, full
	 * strength even when the art is dimmed or pending; without it the kit's own mark, a color.positive
	 * wedge in the art's leading top corner. An empty slot shows neither; ClearArt clears it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetStagedMark(bool bInStaged, UTexture2D* InArt = nullptr);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsStagedMarked() const { return bStagedMark; }

	/** The art the staged mark shows now (null: none, or the kit's own wedge). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	UTexture2D* GetStagedMarkArt() const { return StagedMarkArt; }

	/**
	 * Show the item as not in effect now (an inactive effect pin): its art in greys
	 * (ItemSlotDesaturation) and only lightly darkened (ItemSlotDesaturatedShade), so it stays readable on
	 * a dark ground; it keeps its hover, clicks and drag. Where the kit's desaturate material is missing
	 * the art fades as a dimmed item's does instead. ClearArt keeps it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetDesaturated(bool bInDesaturated);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsDesaturated() const { return bDesaturated; }

	/**
	 * #8221: mark the item by its best cantrip tier (EAcUiLootTier): a glow in the tier's loot.* colour rising from
	 * the art's foot, over the backdrop and under the item; Unexamined is a dashed color.textMuted edge; None and Plain
	 * mark nothing. ClearArt clears it.
	 */
	void SetLootTier(EAcUiLootTier InTier);
	EAcUiLootTier GetLootTier() const { return LootTier; }

	/**
	 * A place that is not open to items (a locked aetheria sigil slot): empty, a dimmed well with a
	 * padlock; filled, its art in a color.warning ring (the item is there, the place is not open to it).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetLocked(bool bInLocked);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsLocked() const { return bLocked; }

	/**
	 * The art an empty slot shows in the item's place: retail's slot-type underlay (a paper doll place).
	 * Null: the kit's well. A filled or locked slot ignores it; ClearArt keeps it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetEmptyArt(UTexture2D* InEmptyArt);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	UTexture2D* GetEmptyArt() const { return EmptyArt; }

	/**
	 * A drag's verdict over the slot. InDropArt, for Accept, Into or Reject, is drawn over the item's
	 * art in place of the kit's wash, ring and arrow (High Contrast keeps the ring under it); null, or
	 * any other verdict, shows the kit's own marks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetDropFeedback(EAcUiItemSlotDrop InDrop, UTexture2D* InDropArt = nullptr);

	/**
	 * #4010: a change to this slot repaints Target (an ancestor panel) rather than the slot alone. Inside a cached
	 * window (an invalidation box) a slot its scroll box culls keeps the clip it last painted with; repainted alone (its
	 * icon landing, a cooldown, a mark) it would paint over whatever now covers that place, a prompt or the toolbar.
	 * The panel's own paint culls it instead. Null repaints the slot alone (the default).
	 */
	void SetRepaintThrough(UWidget* Target) { RepaintThrough = Target; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	EAcUiItemSlotDrop GetDropFeedback() const { return Drop; }

	/** The verdict art the slot shows now (null: none, or the kit's own marks). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	UTexture2D* GetDropArt() const { return DropArt; }

	/** The pointer is over the slot (as the slot paints it). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	bool IsPointerOver() const { return bHovered; }

	/** A filled slot under the pointer asks for the action cursor (ADR 0023); an empty one never does. */
	bool WantsActionCursor() const { return bHovered && !bEmpty; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Item Slot")
	void SetPayload(const FAcUiPayload& InPayload) { Payload = InPayload; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Item Slot")
	FAcUiPayload GetPayload() const { return Payload; }

	/** A left click on a filled slot (OnClicked fires too). */
	FAcUiItemSlotEvent& OnSlotClicked() { return SlotClicked; }
	/** A left double-click on a filled slot. */
	FAcUiItemSlotEvent& OnSlotDoubleClicked() { return SlotDoubleClicked; }
	/** A right-button press on a filled slot, at a screen point. */
	FAcUiItemSlotPointerEvent& OnSlotRightPressed() { return SlotRightPressed; }
	/** The pointer entered or left the slot. */
	FAcUiItemSlotEvent& OnSlotHovered() { return SlotHovered; }
	FAcUiItemSlotEvent& OnSlotUnhovered() { return SlotUnhovered; }

	/** What a press and drag on the slot starts (unbound: the slot starts no drag). */
	void SetDragProvider(FAcUiItemSlotDragProvider InProvider);
	/** What takes a drop on the slot (unbound, or false: its parents do). */
	void SetDropHandler(FAcUiItemSlotDropHandler InHandler) { DropHandler = MoveTemp(InHandler); }

	/**
	 * A stack's count as it fits a tile of TileSize at the current Text Scale: the whole grouped number
	 * ("25,000"), else shortened and rounded down ("1.2k", "25k", "3.4M"). Pure but for the font measure.
	 */
	static FText CountTextFor(int32 Count, int32 TileSize);
	/**
	 * Pure: Count shortened until Fits takes it: the whole grouped number, else one decimal below ten
	 * of the unit ("1.2k"), none from there ("25k"), then none at all; when nothing fits, the shortest.
	 */
	static FText ShortCountText(int32 Count, TFunctionRef<bool(const FText&)> Fits);

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual void BeginDestroy() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	friend struct FAcUiItemSlotTestAccess;
	friend struct FAcUiItemSlotLootTestAccess;

	/** Resolve the paint for the slot's state and hand it to the Slate slot (a repaint). */
	void Repaint();
	/** The Slate slot's content: the tile's box, and a row's label beside it. */
	void RebuildContent();
	void RefreshCountText();
	void TakeCursorLease();
	void ReleaseCursorLease();

	UFUNCTION()
	void HandleClicked();
	UFUNCTION()
	void HandlePressed();
	UFUNCTION()
	void HandleReleased();
	void HandleSlateHovered();
	void HandleSlateUnhovered();
	FReply HandleSlateDoubleClicked(const FGeometry& Geometry, const FPointerEvent& Event);
	FReply HandleSlateRightPressed(const FGeometry& Geometry, const FPointerEvent& Event);
	FReply HandleDragDetected(const FGeometry& Geometry, const FPointerEvent& Event);
	FReply HandleDrop(const FGeometry& Geometry, const FDragDropEvent& Event);
	/** Hand a drop at ScreenPosition to the window (SetDropHandler); false leaves it to the parents. */
	bool DeliverDrop(UDragDropOperation* Operation, const FVector2D& ScreenPosition);

	UPROPERTY(EditAnywhere, Category = "Item Slot", meta = (AllowPrivateAccess = "true"))
	int32 TileSize = 48;

	UPROPERTY(EditAnywhere, Category = "Item Slot", meta = (AllowPrivateAccess = "true"))
	int32 ArtInset = 0;

	UPROPERTY(EditAnywhere, Category = "Item Slot", meta = (AllowPrivateAccess = "true"))
	FAcUiPayload Payload;

	UPROPERTY(EditAnywhere, Category = "Item Slot", meta = (AllowPrivateAccess = "true"))
	FText Label;

	/** Held here so the Slate slot's brushes keep their textures alive. */
	UPROPERTY(Transient)
	FAcUiItemArt Art;

	/** What an empty slot shows (SetEmptyArt); held here for the Slate slot's brush. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> EmptyArt = nullptr;

	/** The drag verdict's art (SetDropFeedback); held here for the Slate slot's brush. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> DropArt = nullptr;

	/** The staged mark's art (SetStagedMark); held here for the Slate slot's brush. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> StagedMarkArt = nullptr;

	/**
	 * The desaturate material's instances, one per art layer (SetDesaturated, or a greyed cooldown's band),
	 * kept for the Slate brushes.
	 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> DesaturatedLayers;

	UPROPERTY(Transient)
	TWeakObjectPtr<UMattekarCursorSubsystem> CursorLeaseSubsystem;

	TSharedPtr<SAcUiItemSlot> MySlot;
	/** SetRepaintThrough's ancestor, or null. */
	TWeakObjectPtr<UWidget> RepaintThrough;
	/** A row's label, once built. */
	TSharedPtr<STextBlock> LabelBlock;
	FText CountText;
	FText KeyLabel;
	/** The cooldown's seconds as the slot shows them (empty: none). */
	FText CooldownText;
	FAcUiItemSlotEvent SlotClicked;
	FAcUiItemSlotEvent SlotDoubleClicked;
	FAcUiItemSlotPointerEvent SlotRightPressed;
	FAcUiItemSlotEvent SlotHovered;
	FAcUiItemSlotEvent SlotUnhovered;
	FAcUiItemSlotDragProvider DragProvider;
	FAcUiItemSlotDropHandler DropHandler;
	FDelegateHandle PresentationRefreshHandle;
	FName CursorLeaseOwner;
	int32 Count = -1;
	float Fullness = -1.0f;
	float CooldownRatio = 0.0f;
	EAcUiItemSlotCooldownEdge CooldownEdge = EAcUiItemSlotCooldownEdge::Bottom;
	EAcUiTone FullnessTone = EAcUiTone::Positive;
	EAcUiItemSlotCheck Check = EAcUiItemSlotCheck::None;
	EAcUiItemSlotDrop Drop = EAcUiItemSlotDrop::None;
	EAcUiLootTier LootTier = EAcUiLootTier::None;
	bool bEmpty = true;
	bool bFavorite = false;
	bool bProtected = false;
	bool bSelected = false;
	bool bOpen = false;
	bool bPending = false;
	bool bDimmed = false;
	bool bStagedMark = false;
	bool bDesaturated = false;
	bool bCooldownGreyed = false;
	bool bLocked = false;
	bool bHovered = false;
	/** The button is held down on the slot; its cursor lease outlasts the hover until release. */
	bool bPressed = false;
};
