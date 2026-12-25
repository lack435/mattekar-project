#pragma once

#include "AcDomain.h"
#include "AcGamepadCross.h"
#include "AcGamepadSpellAsk.h"
#include "AcGamepadCrossDomain.generated.h"

class UAcActionBarDomain;
struct FAcGamepadCrossHeading;
class UAcBridgeSubsystem;
class UAcGamepadCrossWidget;
class UAcHudPanel;
class UAcItemShortcutDomain;
class UAcUiItemSlot;

/**
 * #9506: runs what is pressed under a held trigger (FAcGamepadCrosses) and shows the set on screen while it is held. It
 * owns no shortcut or spell: a slot uses and shows the item shortcut bar's or the spell bar's own, so it ticks after both.
 * Nothing exists while ac.Gamepad is off.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadCrossDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	const UAcGamepadCrossWidget* GetWidget() const { return Widget; }

	/** Asks the player which button SpellId goes on (FAcGamepadSpellAsk), while Asker, its window, stays open. */
	void AskForButton(const UAcHudPanel& Asker, int64 SpellId, const FString& Name);
	bool CanAskForButton() const;

private:
	void RunPress(const FAcGamepadCrosses::FPress& Press, bool bMagicStance);
	/** The bar's own tile for Place, null where it has none. */
	const UAcUiItemSlot* FindTile(const FAcGamepadCrossPlace& Place) const;
	void Show(const FAcGamepadCrosses& Crosses, bool bMagicStance);
	/** False once the asking is over. */
	bool TickAsk(FAcGamepadCrosses& Crosses);
	void ShowAsk(const FAcGamepadCrosses& Crosses);
	UAcGamepadCrossWidget* EnsureWidget();
	FAcGamepadCrossHeading MakeHeading(EAcGamepadCrossSet Set) const;
	void Close();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcItemShortcutDomain> Shortcuts = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcActionBarDomain> ActionBar = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcGamepadCrossWidget> Widget = nullptr;

	/** The slot pressed last stays lit this long, so a tap is seen. */
	FAcGamepadCrosses::FPress LastPress;
	double LitUntil = 0.0;

	FAcGamepadSpellAsk Ask;
	TWeakObjectPtr<const UAcHudPanel> AskedBy;
	/** The spell each shown slot's art is of (-1: none set yet), and the art's loads it was made after. */
	int64 AskSpells[FAcGamepadCrosses::SlotCount] = {};
	uint64 AskArtGeneration = 0;
};
