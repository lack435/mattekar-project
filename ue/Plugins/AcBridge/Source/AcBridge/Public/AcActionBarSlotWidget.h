#pragma once

#include "AcTargetHud.h"
#include "Blueprint/UserWidget.h"
#include "Kit/AcUiItemSlot.h"
#include "AcActionBarSlotWidget.generated.h"

class UTexture2D;
class UAcSpellDragOperation;

/**
 * One spell favorite on the action bar: a kit item slot (UAcUiItemSlot) built in this widget's own tree,
 * so a drag from it belongs to this widget and its cancellation reaches NativeOnDragCancelled (a drag off
 * the bar takes the spell off, #2194). The bar draws its insertion marker over its grid (#2528 S2).
 */
UCLASS()
class ACBRIDGE_API UAcActionBarSlotWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/**
	 * #3209: the slot index of the endowment's slot (a wielded caster's spell at the bar's left): a click selects it, a
	 * double-click casts it, and it never drags (retail's endowment icon).
	 */
	static constexpr int32 EndowmentSlotIndex = -2;

	void InitializeSlot(class UAcActionBarWidget* InOwner, int32 InSlotIndex);
	/** Art: the spell's composed icon (AcSpellIconArt, #2334). */
	void ApplySpell(const FAcUiActionBarSpell& Spell, bool bSelected, const FAcUiItemArt& Art);
	/** #3209: the endowment's spell, cast by the caster ItemName names (empty while unknown). */
	void ApplyEndowment(const FAcUiActionBarSpell& Spell, const FString& ItemName, bool bSelected, const FAcUiItemArt& Art);
	bool IsEndowmentSlot() const { return SlotIndex == EndowmentSlotIndex; }
	/** The key that casts this slot's spell ("1"; empty when unbound), in the tile's corner. */
	void SetHotkeyLabel(const FText& Label);
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	int32 GetSlotIndex() const { return SlotIndex; }
	const FAcUiActionBarSpell& GetDisplayedSpell() const { return DisplayedSpell; }
	/** The slot's tile (null until built). */
	const UAcUiItemSlot* GetTile() const { return Tile; }
	/** What dragging this slot carries: its spell, from this tab and slot; null for an empty slot. */
	UAcSpellDragOperation* MakeSpellDrag();
	/**
	 * A drag from this slot ended with nothing taking it. A release of the mouse (bReleased) takes the
	 * spell off the bar, as retail's drag off the bar does; Escape (not a release) leaves it. Only the
	 * slot's own spell on the tab it came from: true when a removal was sent.
	 */
	bool HandleSpellDragEnded(const UAcSpellDragOperation& Drag, bool bReleased);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;

private:
	void HandleTileClicked(UAcUiItemSlot& ClickedTile, const FAcUiPayload& Payload);
	void HandleTileDoubleClicked(UAcUiItemSlot& ClickedTile, const FAcUiPayload& Payload);
	UDragDropOperation* HandleTileDrag(UAcUiItemSlot& DraggedTile, const FPointerEvent& Event);
	void ApplyToTile();

	UPROPERTY(Transient) TObjectPtr<class UAcActionBarWidget> ActionBarOwner = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiItemSlot> Tile = nullptr;
	UPROPERTY(Transient) FAcUiItemArt DisplayedArt;
	FAcUiActionBarSpell DisplayedSpell;
	FText HotkeyLabel;
	/** #3209: the endowment's caster (its tooltip names it). */
	FString EndowmentItemName;
	bool bDisplayedSelected = false;
	int32 SlotIndex = INDEX_NONE;
};
