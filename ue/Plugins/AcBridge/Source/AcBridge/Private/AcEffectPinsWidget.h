#pragma once

#include "AcHudPanel.h"
#include "AcMagicEffectPins.h"
#include "AcEffectPinsWidget.generated.h"

class UAcMagicDomain;
class UAcUiContextMenu;
class UAcUiItemSlot;
struct FAcUiPayload;
struct FAcUiRichTooltipContent;

/**
 * #2190: the HUD's pinned effects, a row under the effects indicator (panel EffectPins, "Pinned effects"; its own
 * Edit HUD element). Up to eight kit item slots (EffectPin0..7), one per pin in pin order, each the spell's art as
 * the spellbook composes it. An active pin is filled by its time left over that cast's duration (the kit's
 * cooldown scrim covers the spent share, coming down from the top: #2408), and an untimed one is always full; an
 * inactive pin stays as a reminder, in greys and lightly darkened (the kit's desaturated slot), with no scrim. Its tooltip gives the effect's details. A left click opens Magic on the effect (or
 * an inactive, learned pin's spell in the Spellbook); a right click opens its menu, Unpin (EffectPinMenu).
 *
 * Collapsed with nothing pinned or while the Magic model is not valid, except in Edit HUD, where an empty row of
 * wells stands in so the player can place it. UAcMagicDomain owns it in world.
 */
UCLASS()
class ACBRIDGE_API UAcEffectPinsWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcEffectPinsWidget(const FObjectInitializer& ObjectInitializer);

	/** Show the domain's pins and model and send clicks to it (null detaches). */
	void SetMagicDomain(UAcMagicDomain* InDomain);

	/** The slot for pin Index (0-7), once built. */
	UAcUiItemSlot* GetPinSlot(int32 Index) const;
	/** The pins as last painted. */
	const TArray<AcMagicEffectPins::FResolvedPin>& GetResolvedPins() const { return Resolved; }
	/** What pin Index's tooltip shows now; empty for no such pin. */
	FAcUiRichTooltipContent GetPinTooltip(int32 Index) const;
	/** Pin Index's menu (EffectPinMenu), as a right click on its slot opens it. */
	void OpenPinMenu(int32 Index, const FVector2D& ScreenPosition);

protected:
	virtual bool PaintsFromCache() const override { return true; }
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	void HandleSlotClicked(UAcUiItemSlot& PinSlot, const FAcUiPayload& Payload);
	void HandleSlotRightPressed(UAcUiItemSlot& PinSlot, const FAcUiPayload& Payload, const FVector2D& ScreenPosition);
	void HandleMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	UFUNCTION()
	void HandleModelChanged();
	/** Resolve the pins, show or hide the row, and repaint the slots. */
	void Refresh();
	/** Each slot's art, fill and tooltip from Resolved. */
	void Paint();

	UPROPERTY(Transient)
	TObjectPtr<UAcMagicDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiItemSlot>> Slots;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiContextMenu> PinMenu = nullptr;

	TArray<AcMagicEffectPins::FResolvedPin> Resolved;
	/** The pin the open menu acts on. */
	int32 MenuPinIndex = INDEX_NONE;
	/** The whole second of elapsed time the fills were painted for. */
	int32 PaintedSecond = INDEX_NONE;
	uint64 PaintedIconGeneration = 0u;
	FDelegateHandle PinsChangedHandle;
	FDelegateHandle PresentationRefreshHandle;
	FDelegateHandle EditHudChangedHandle;
};
