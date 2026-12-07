#pragma once

#include "AcDomain.h"
#include "Templates/SharedPointer.h"
#include "AcRetailToolbarDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcInventoryDomain;
class UAcRetailWindowSurface;
class UDragDropOperation;
class UWorld;
struct FAcOriginalViewItemSlot;
struct FKeyEvent;

/**
 * #5387: retail's floating toolbar on Original View's retail UI host (re/wire/ui-toolbar.md). While the host shows, it
 * draws retail's own toolbar from the player's DATs: the combat-mode button and its ammo count, the panel strip with
 * each button's on image following its panel, the selected object's name, meters and stack field (whose slider and
 * entry box set the split a drag of the stack carries, kept by the inventory domain), and the 18 item shortcuts with
 * their numbers. Its buttons and shortcuts act through Mattekar's domains as retail's do, and items drag
 * onto, off and between the shortcuts and onto the Inventory button as retail's (AcRetailToolbarDomainDrag.cpp). Registered
 * after the domains it reads, the world tooltip's name query among them; the host places the window as it is handed
 * over (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailToolbarDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether the toolbar stands on the host now. */
	bool IsShown() const { return Window.IsValid(); }

private:
	friend class FAcRetailToolbarSplitEntryTest;
	friend class FAcRetailToolbarInventoryDropTest;
	void Release();
	/** The toolbar's surface in World, made once and wired to this domain. */
	UAcRetailWindowSurface* EnsureSurface(UWorld& World);
	void SyncCombat();
	void SyncPanels();
	void SyncSelection();
	void SyncShortcuts();
	void HandleButton(uint32 ElementId);
	void HandleShortcut(uint32 ListId);
	void SelectShortcut(uint32 ListId);
	/** The pointer rests on the shortcut ListId (0: none): a stack's plural is asked for its tooltip. */
	void NoteShortcutHovered(uint32 ListId);
	/**
	 * A press on the shortcut ListId with a target mode pending (UseShortcut): its item completes the mode. True when the
	 * press was the mode's (or its pick's trailing second click), so it neither selects, uses nor drags.
	 */
	bool PickShortcutTarget(uint32 ListId);
	/** A press on the stack slider: the toolbar holds it, and it and the pointer's moves set the split (#5403). */
	bool HandleHold(const FIntPoint& Pixel);
	void HandleHeldMove(const FIntPoint& Pixel);
	/** Restore the selected stack's default split and cancel any edit. */
	void ResetSplit(int32 Stack);
	int32 GetSplitQuantity(const UAcInventoryDomain& Inventory) const;
	/**
	 * A press on the window, before it acts (re/wire/ui-toolbar.md, "The split box"): on the shown entry box it gives the
	 * box focus, its text selected; anywhere else it takes the box's focus away, reading its text. True when the box
	 * took the press.
	 */
	bool HandleEditPress(const FIntPoint& Pixel);
	/** The shown selected stack's split field takes keyboard focus and selects its quantity. */
	bool BeginSplitEdit();
	/** Typing in the focused box: digits replace the selected text or follow the typed ones; nothing else types. */
	bool EditSplitCharacter(TCHAR Character);
	/** A key while the box has focus: Enter reads it, Escape restores it, Backspace deletes; no key goes on. */
	bool EditSplitKey(const FKeyEvent& Event);
	/**
	 * The box loses focus: bCommit reads its text into the split within [1, stack] (the slider following a change),
	 * else the box shows the split again unchanged.
	 */
	void FinishSplitEdit(bool bCommit);
	/** The box's edit is over without a reading: the surface lets the keyboard go. */
	void EndSplitEdit();
	/**
	 * A drop on the Inventory button (HandleDropRelease -> PlaceInBackpack): an owned item to the main pack, the selected
	 * stack's split to its end when it has one; an open container's item picked up into the player, its split taken
	 * when it has one.
	 */
	static bool PlaceInBackpack(UAcInventoryDomain& Inventory, uint32 Iid);
	bool MakeShortcutSlot(int32 SlotIndex, FAcOriginalViewItemSlot& OutSlot) const;
	static bool IsUseGhosted(const struct FAcUiSelection& Selection, const struct FAcUiInventoryItem* Owned);
	/** The shortcut slot (0 to 17) whose list is ListId, or INDEX_NONE. */
	static int32 FindShortcutSlot(uint32 ListId);
	/** Where a drag at Pixel would land: a shortcut slot, the Inventory button, or nowhere the toolbar takes it. */
	int32 FindDropSlot(const FIntPoint& Pixel) const;
	bool IsOverInventoryButton(const FIntPoint& Pixel) const;
	UDragDropOperation* BeginShortcutDrag(uint32 ListId);
	bool HandleDragOver(UDragDropOperation& Operation, const FIntPoint& Pixel);
	bool HandleDrop(UDragDropOperation& Operation, const FIntPoint& Pixel);
	/** The slot and backpack marks back to normal. */
	void ClearDragMarks();
	/**
	 * A real item dropped on a slot replaces its shortcut; a displaced other item goes to the first empty slot right.
	 * False when the edit cannot go now.
	 */
	bool DropItemOnSlot(int32 SlotIndex, uint32 Iid);
	/**
	 * A shortcut dragged off the toolbar and let go where nothing took it is gone (RecvNotice_ItemListBeginDrag); a true
	 * cancellation keeps it.
	 */
	void HandleDragCancelled(UDragDropOperation& Operation, bool bReleased);
	/** The carried item a drag holds alone (a one-item drag of the player's own), or 0. */
	uint32 FindDraggedOwnedItem(const UDragDropOperation& Operation) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	/** The appearance the window was drawn from; a new one draws it again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	/**
	 * The selection the field last showed, so a new one starts from the field's embedded state; unset for a window just
	 * built, whose meters, entry box and slider PostInit hides.
	 */
	TOptional<int64> ShownSelection;
	/** The stack size of the selected stack the split was reset for (0: no stack), so a new size resets it again. */
	int32 SplitStack = 0;
	/** Where the player left the slider's thumb (it stays there, as retail's does); unset puts it at split / stack. */
	TOptional<float> DraggedSliderPosition;
	/**
	 * The entry box has focus: the text typed so far, whether it is still selected (the first digit replaces it), and
	 * when the caret's blink last restarted.
	 */
	bool bEditingSplit = false;
	FString SplitEditText;
	bool bReplaceSplitText = false;
	double SplitCaretPhaseStart = 0.0;
	/** The shortcut list a drag marks Accept (0 for none), and whether the backpack shows DropIn. */
	uint32 MarkedSlotList = 0;
	bool bBackpackMarked = false;
	/** The shortcut list whose press picked a target (0 for none): its click and drag do nothing more. */
	uint32 TargetPickList = 0;
};
