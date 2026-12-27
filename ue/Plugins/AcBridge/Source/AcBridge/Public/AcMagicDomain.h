#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcLayoutProfileStore.h"
#include "AcMagicModel.h"
#include "ac_spellbook_transport.h"
#include "AcMagicDomain.generated.h"

struct FAcMagicSnapshotState;
struct FAcNativeComponentDefinition;

/** ADR 0035 authoritative learned-spell/effect state and presentation owner. */
class UAcUiWindowManager;

UCLASS()
class ACBRIDGE_API UAcMagicDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	/**
	 * ADR 0046 P2: register this domain's window hooks with the window manager (Initialize
	 * calls it; public so a test can register them without a bridge).
	 */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	UAcMagicModel* GetModel() const { return Model; }
	bool UsesNativeCasting() const;
	void CastLearnedSpell(int64 SpellId);
	/** #9506: the spell bar, which a gamepad's player puts a spell on from the spellbook; null without a bridge. */
	class UAcActionBarDomain* GetSpellBar() const;
	/** What puts it there. */
	class UAcGamepadSpellsDomain* GetGamepadSpells() const;
	bool ForgetNativeSpell(int64 SpellId);
	bool CopyNativeComponents(TArray<FAcNativeComponentDefinition>& Out) const;
	int32 GetNativeComponentLevel(uint32 Id) const;
	bool SetNativeComponentLevel(uint32 Id, int32 Level);
	/** #7798: the Inventory's model, which counts the components the player carries; null without one. */
	class UAcUiInventoryModel* GetInventoryModel() const;
	/** #7798: a Components tab option saved in the character's layout profile (`panels.Magic.options.<Key>`). */
	FString GetSavedComponentOption(const TCHAR* Key) const;
	/** #7798: the player's Components tab filter or sort; an empty Value removes the option. */
	void SaveComponentOption(const TCHAR* Key, const FString& Value);
	void ToggleMagicWindow();
	/** Whether the Magic window is open: retail's spellbook page while Original View hosts retail's UI. */
	bool IsMagicWindowOpen() const;
	/**
	 * Retail's spellbook filter word. Prefer live settings for the current player over the login description.
	 */
	uint32 GetSpellbookFilterMask() const;
	bool CanEditSpellbook() const;
	uint32 GetRetailSpellbookPlayerEpoch() const { return RetailSpellbook.player_epoch; }
	bool ToggleSpellbookFilter(uint32 Bit);
	bool ForgetSpellbookSpell(int64 SpellId);
	/** Resolve a displayed component row and correct an invalid live level once. */
	int32 RefreshSpellbookComponentLevel(uint32 WeenieClass);
	bool SetSpellbookComponentLevel(uint32 WeenieClass, int32 Level);
	void ShowMagicTab(int32 Index);
	/** ADR 0046 P4-6: open Magic on its Effects tab with Filter (0 All, 1 Beneficial, 2 Harmful). */
	void ShowEffects(int32 Filter);
	/**
	 * A click on the HUD's effects indicator for Filter: close Magic when it already shows that filter
	 * on its Effects tab, else ShowEffects(Filter).
	 */
	void ToggleEffects(int32 Filter);
	/** The HUD's effects indicator, while in world. */
	class UAcEffectsIndicatorWidget* GetEffectsIndicator() const { return EffectsIndicator; }
	/** The Magic window, once it has been created. */
	class UAcMagicWidget* GetMagicWidget() const { return MagicWidget; }
	/**
	 * A spell's icon at the player's rendition (UAcActionBarDomain::ResolveSpellIcon). For a Reversed spell
	 * (bReversed) whose icon has no red fill, OutReversedRim gets the red rim to draw under it (#7821).
	 */
	class UTexture2D* ResolveSpellIcon(uint32 IconId, bool bReversed = false,
		class UMaterialInterface** OutReversedRim = nullptr) const;
	/** A spell's icon composed as retail's: its level bubble, filled icon and corner mark (AcSpellIconArt, #2334). */
	struct FAcUiItemArt SpellArt(int64 IconId, int32 ScarabLevel, int32 Bitfield) const;
	uint64 GetSpellIconResidencyGeneration() const;
	/** The Spellbook's saved filters, per character: the schools and levels hidden. False (both empty): none saved. */
	bool GetSavedSpellFilters(TArray<int32>& OutHiddenSchools, TArray<int32>& OutHiddenLevels) const;
	/** Save the Spellbook's filters (a player's check box change) in the character's layout profile. */
	void SaveSpellFilters(TConstArrayView<int32> HiddenSchools, TConstArrayView<int32> HiddenLevels);
	/** #9857: the Spellbook's saved target filter, always from the character's layout profile (never the server). */
	EAcSpellTargetFilter GetSavedSpellTargetFilter() const;
	/** #9857: save the Spellbook's target filter in the character's layout profile (never sent to the server). */
	void SaveSpellTargetFilter(EAcSpellTargetFilter Filter);

	//~ #2190: effects pinned to the HUD (AcMagicDomainPins.cpp)
	/** The pinned effects, in pin order: the layout profile's, followed on every profile push. */
	const TArray<FAcLayoutEffectPin>& GetEffectPins() const { return EffectPins; }
	/** Effect is pinned (a pin of its category, or of its spell when it has none). */
	bool IsEffectPinned(const FAcMagicEffectValue& Effect) const;
	/** Another pin fits (AcLayoutProfileFormat::MaxEffectPins). */
	bool HasRoomForEffectPin() const;
	/** Pin Effect, or unpin it when it is pinned, and record the pins; false when nothing changed (no room). */
	bool ToggleEffectPin(const FAcMagicEffectValue& Effect);
	/** Unpin the pin at PinIndex and record the pins; false for no such pin. */
	bool UnpinEffect(int32 PinIndex);
	/**
	 * A left click on the pin at PinIndex: Magic on its Effects tab with the pin's effect selected; an inactive pin
	 * opens the Spellbook on its spell when it is learned. False when there is nothing to show.
	 */
	bool OpenEffectPin(int32 PinIndex);
	/** Seconds since the client took the model's countdowns (#2370), which its effects' time left is measured from. */
	float GetEffectElapsedSeconds() const;
	/** Broadcast whenever the pins change (a pin, an unpin, a profile push, a tooling pose). */
	FSimpleMulticastDelegate& OnEffectPinsChanged() { return EffectPinsChanged; }
	/**
	 * Tooling (ac.Magic.EffectPins pose, the UI gallery): pin these spells for the session only, never recorded;
	 * each takes its active effect's category, else 0. An empty list follows the profile again.
	 */
	void PoseEffectPinsForTooling(TConstArrayView<int64> SpellIds);
	/** The HUD's pinned-effects row, while in world. */
	class UAcEffectPinsWidget* GetEffectPinsWidget() const { return EffectPinsWidget; }
	/** Tests: follow WindowManager's layout profile without a bridge. */
	void BindWindowManagerForTesting(UAcUiWindowManager* WindowManager);

private:
	/** Automation tests give the domain a model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	friend class FAcRetailSpellbookComponentInputTest;
	friend class FAcRetailSpellbookLevelRepairTest;
	friend class FAcRetailSpellbookFilterBoxesTest;
	/**
	 * ClientNowSeconds: the client clock now (this frame's AcLighting.game_time), unset when unknown; with the
	 * snapshot's observed clock it ages the effects' countdowns (#2370). Unknown either side, they count from now.
	 */
	void UpdateNativePlayerState();
	void UpdateRetailSpellbook(const FAcFrameContextV2& Context);
	void ResetRetailSpellbook();
	bool QueueRetailSpellbook(uint32 Operation, uint32 Id, int32 Value);
	bool SetNativeSpellFilterWord(uint32 EnabledBits);
	void GetNativeSpellFilters(TArray<int32>& OutHiddenSchools, TArray<int32>& OutHiddenLevels) const;
	void SetNativeSpellFilters(TConstArrayView<int32> HiddenSchools, TConstArrayView<int32> HiddenLevels);
	bool FindSpellDefinition(int64 SpellId, struct FAcMagicSpellValue& Out) const;
	void ApplySnapshot(const FAcMagicSnapshotState& Snapshot, TOptional<double> ClientNowSeconds);
	/** A stamped snapshot applied with no client clock is aged once, by the first frame that brings one (#2387). */
	void AgeUnagedEffects(double ClientNowSeconds);
	void EnsureMagicWidget();
	void TeardownMagicWidget();
	void EnsureEffectsIndicator();
	void TeardownEffectsIndicator();
	void HandleToggleKey();
	void EnsureEffectPinsWidget();
	void TeardownEffectPinsWidget();
	UAcUiWindowManager* GetWindowManager() const;
	void HandleLayoutProfilePushed();
	/** Follow the active profile's pins (none recorded: none pinned). */
	void SyncEffectPinsFromProfile();
	/** Record the pins (a player's edit) and tell the listeners. */
	void CommitEffectPins();
	/**
	 * Keep each pin's spell and display cache on its winner in Effects (a recast at another level), in memory
	 * only: the refreshed cache is recorded with the player's next pin edit.
	 */
	void RefreshEffectPinCache(const TArray<FAcMagicEffectValue>& Effects);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcMagicModel> Model;
	UPROPERTY(Transient) TObjectPtr<class UAcMagicWidget> MagicWidget;
	UPROPERTY(Transient) TObjectPtr<class UAcEffectsIndicatorWidget> EffectsIndicator = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UAcEffectPinsWidget> EffectPinsWidget = nullptr;
	TWeakObjectPtr<UAcUiWindowManager> TestWindowManager;
	TArray<FAcLayoutEffectPin> EffectPins;
	FSimpleMulticastDelegate EffectPinsChanged;
	FDelegateHandle LayoutPushedHandle;
	int32 LastLayoutGeneration = INDEX_NONE;
	uint32 LastSnapshotSeq = 0u;
	uint32 NativePlayerStateRevision = 0u;
	uint32 NativeSpellFilters = 0x2fffu;
	TMap<uint32, int32> NativeDesiredComponents;
	AcSpellbookSnapshot RetailSpellbook{};
	TArray<AcSpellbookRequest> PendingSpellbookEdits;
	TMap<uint32, int32> AttemptedComponentLevelRepairs;
	uint32 SpellbookRequestSequence = 0u;
	uint32 LastPlayerIid = 0u;
	/** A snapshot applied with no client clock still to be aged (#2387): its observed stamp and generation. */
	bool bUnagedObserved = false;
	uint32 UnagedObservedClientMs = 0u;
	uint64 UnagedGeneration = 0u;
};
