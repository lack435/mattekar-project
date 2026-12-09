#pragma once

#include "AcDomain.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "AcRetailCombatPanelDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcRetailWindowSurface;
class UAcSpellDragOperation;
class UDragDropOperation;
struct FAcUiActionBarState;
struct FAcUiActionBarTab;
struct FAcUiSpellEndowment;

/**
 * #5403: retail's floating combat panel (gmFloatyCombatPanelUI) and floating power bar (gmPowerbarUI) on Original
 * View's retail UI host (re/wire/ui-combat-panel.md), drawn from the player's DATs and the action bar the client
 * publishes. The panel shows one page by the combat mode: the spellcasting bar in magic (the open tab's favorites, the
 * selected spell's name, the Cast button ghosted while nothing can be cast) and the combat bar in melee and missile (the
 * power slider and meter, the attack buttons); in peace it hides. The power bar shows while the client builds a jump.
 * Their controls act as retail's do, through the UI model and the action bar. Registered after the action bar, the
 * character and the UI model it reads; the host places each window as it is handed over (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailCombatPanelDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether the panel and the power bar stand on the host now. */
	bool IsPanelShown() const { return bPanelShown; }
	bool IsPowerBarShown() const { return bPowerBarShown; }

private:
	friend class FAcOriginalViewFavoriteShortcutsTest;

	enum class EPage : uint8
	{
		None,
		Combat,
		Spell,
	};

	void Release();
	void HidePanel();
	void HidePowerBar();
	/** Builds both windows from Appearance when it is new; false while they do not build. */
	bool EnsureWindows(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance);
	UAcRetailWindowSurface* EnsurePanelSurface();
	void ObserveSpellShortcuts(const FAcUiActionBarState& Bar);
	void SyncPanel(const FAcUiActionBarState& Bar, bool bShowCombatBand);
	void SyncSpellPage(const FAcUiActionBarState& Bar);
	void SyncEndowment(const FAcUiActionBarState& Bar);
	void SyncCombatPage(const FAcUiActionBarState& Bar, bool bShowCombatBand);
	void SyncPowerBar(const FAcUiActionBarState& Bar, bool bShowCombatBand);
	bool ShouldShowCombatBand(uint32 PlayerId) const;
	void HandleButtonClicked(uint32 ElementId);
	void HandleButtonPressed(uint32 ElementId);
	void HandleButtonReleased(uint32 ElementId);
	void HandleSlotPressed(uint32 ListId, int32 Index);
	void HandleSlotDoubleClicked(uint32 ListId, int32 Index);
	UDragDropOperation* BeginFavoriteDrag(uint32 ListId, int32 Index);
	const FAcUiActionBarTab* FindFavoriteDragTab(const UAcSpellDragOperation& Drag) const;
	int32 FindFavoriteDropPosition(const UAcSpellDragOperation& Drag, const FIntPoint& Pixel) const;
	bool DropFavorite(UAcSpellDragOperation& Drag, const FIntPoint& Pixel);
	void FinishFavoriteDrag(const UAcSpellDragOperation& Drag, bool bReleased);
	/** Whether a tab or other control of the page took the press. */
	bool HandlePressed(const FIntPoint& Pixel);
	const FAcUiSpellEndowment* FindEndowmentAt(const FIntPoint& Pixel) const;
	bool HandleDoubleClicked(const FIntPoint& Pixel);
	/** Whether the right press examined something (a spell or an endowment). */
	bool HandleRightPressed(const FIntPoint& Pixel);
	/** A press on the combat bar's power slider: the slider follows the pointer while it is held. */
	bool HandleHold(const FIntPoint& Pixel);
	void HandleHeldMove(const FIntPoint& Pixel);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> PanelSurface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> PowerBarSurface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> PanelWindow;
	TSharedPtr<IAcOriginalViewRetailWindow> PowerBarWindow;
	/** The appearance the windows were drawn from; a new one draws them again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	TArray<int64> InitialFavoriteIds;
	int32 InitialFavoriteTab = INDEX_NONE;
	int32 LastSpellListTab = INDEX_NONE;
	int64 LastSpellListSelection = 0;
	EPage ShownPage = EPage::None;
	bool bNumberEmptyFavoritePlaces = false;
	bool bPanelShown = false;
	bool bPowerBarShown = false;
};
