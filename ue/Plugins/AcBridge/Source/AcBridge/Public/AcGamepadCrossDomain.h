#pragma once

#include "AcDomain.h"
#include "AcGamepadCross.h"
#include "AcGamepadItemAsk.h"
#include "AcGamepadCrossDomain.generated.h"

class UAcActionBarDomain;
struct FAcGamepadCrossHeading;
class UAcBridgeSubsystem;
class UAcGamepadCrossWidget;
class UAcHudPanel;
class UAcItemShortcutDomain;
class UAcUiItemSlot;
struct FAcUiActionBarSpell;

/**
 * #9506: runs what is pressed under a held trigger (FAcGamepadCrosses) and shows the set on screen while it is held. It
 * owns no shortcut: a slot uses and shows the item shortcut bar's own, so it ticks after that.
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

	/** Asks the player which button an item of theirs goes on (FAcGamepadItemAsk), while Asker, its window, stays open. */
	void AskForItemButton(const UAcHudPanel& Asker, int64 Iid, const FString& Name);
	/** A pad is in use, stepping through windows, and has a trigger set to put an item on. */
	bool CanAskForItemButton() const;
	static bool CanAskForItemButton(const class UAcBridgeInput& Input, bool bShortcutsValid);
	/** Spell is cast on others and helps them, so the target buttons step to players too. */
	static bool HelpsOthers(const FAcUiActionBarSpell& Spell);
	/** The same for the spell the cast button casts now; never outside the magic stance. */
	bool IsHelpingOthers() const;

private:
	void RunPress(const FAcGamepadCrosses::FPress& Press);
	/** The bar's own tile for a slot, null where it has none. */
	const UAcUiItemSlot* FindTile(EAcGamepadCrossSet Set, int32 Slot) const;
	void Show(const FAcGamepadCrosses& Crosses);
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

	FAcGamepadItemAsk ItemAsk;
	TWeakObjectPtr<const UAcHudPanel> AskedBy;
};
