#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcActionBarSpellDrop.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/PimplPtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/ObjectKey.h"
#include "AcActionBarDomain.generated.h"

class UAcActionBarWidget;
struct FStreamableHandle;
struct FStreamableManager;
class UAcBridgeSubsystem;
class UAcNotificationsDomain;
class UAcSpellBarWindows;
class UTexture2D;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UMattekarRenditionSubsystem;
struct FAcUiActionBarState;
struct FAcSpellFavoriteAckState;
struct FAcNativeFavoriteEdit;
class IMattekarRenditionParticipant;
class FAcActionBarRenditionParticipant;
class FAcActionBarRenditionParticipantStateTest;

struct FAcActionBarPendingIconLoad
{
	FString CandidateIdentity;
	TSharedPtr<FStreamableHandle> Handle;
	uint64 CatalogEpoch = 0;
	int32 AttemptIndex = 0;
};

/** Lifecycle and real-icon asset domain for the mutually exclusive action bar. */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcActionBarDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/**
	 * A spell's icon at the player's Interface Art rendition, for every surface that shows one (the spell
	 * bar, the Magic window, effect pins, examine, nameplates): the authored Remastered texture once it has
	 * loaded, the runtime Restored or Classic texture while it loads and when there is none. A Reversed
	 * spell (bReversed) takes the same gates (#7821); bOutReversedFill says whether the texture carries
	 * retail's red fill (the Classic one does), and where it does not the surface draws ResolveSpellIconRim
	 * under it.
	 */
	UTexture2D* ResolveSpellIcon(uint32 IconId, bool bReversed = false, bool* bOutReversedFill = nullptr);
	/**
	 * #7821: a Reversed spell's red rim for Icon, drawn under it: retail's red fill traced round the icon's
	 * outline (M_ItemEffectRim), as the Classic icon's red-filled contour marks a harmful spell. Mark is the
	 * corner mark drawn over the icon, if any: the rim leaves out the art under it, so the mark sits on top
	 * with no red round it. One instance per icon and mark, shared by every surface; null while the fill or
	 * the material is not there.
	 */
	UMaterialInterface* ResolveSpellIconRim(UTexture2D& Icon, UTexture2D* Mark = nullptr);
	/**
	 * A spell's level bubble or corner mark (#2334): its authored Remastered texture where one is promoted for the
	 * spell usage (the Classic one while it loads), else the Classic corpus record under every rendition.
	 */
	UTexture2D* ResolveSpellChrome(uint32 Did);
	/** Moves each time a loaded authored spell icon is committed, so a surface showing its stand-in redraws. */
	uint64 GetSpellIconLoadGeneration() const { return SpellIconLoadGeneration; }
	/**
	 * A spell's icon composed as retail's (AcSpellIconArt, #2334): the bubble of its scarab level, its
	 * icon by the rendition plan (a Reversed spell's red fill, or its red rim), its corner mark.
	 */
	struct FAcUiItemArt SpellArt(int64 IconId, int32 ScarabLevel, int32 Bitfield);
	bool RequestAttackPower(float Power);
	/**
	 * #7443: the combat bar's ticks (retail's Repeat Attacks and Auto Target) are player options. Read one
	 * as the options screen does (false while it is not known), and change one through the same serialized writer.
	 */
	bool ReadCombatOption(uint32 OptionId, bool& bOutEnabled) const;
	bool RequestCombatOption(uint32 OptionId, bool bEnabled);
	void SetCombatAttackHeld(int32 Height, bool bHeld);
	bool IsActionBarPresent() const { return ActionBarWidget != nullptr; }
	UAcActionBarWidget* GetActionBarWidget() const { return ActionBarWidget; }
	bool IsActionBarVisible() const;
	FString GetResolvedActionBarClassPath() const;

	/**
	 * ADR 0035 P1 (#2191): ask the client to insert SpellId before Position of the open spell tab (the
	 * tab's count appends; a spell the tab holds moves there), or to take it off the tab. One edit is in
	 * flight at a time and the bar is never edited here: the next AcActionBar snapshot shows the result,
	 * and a refusal or no answer is a centre-screen line (P4-4: UAcNotificationsDomain::Post). False when
	 * nothing was sent (an edit pending, not the spell bar, a truncated tab, or no bridge).
	 */
	bool RequestPlaceFavorite(int64 SpellId, int32 Position);
	bool RequestRemoveFavorite(int64 SpellId);
	bool IsFavoriteEditPending() const { return FavoriteEdit.IsPending(); }
	/**
	 * #2227 (v116): ask the client to open spell tab Tab (0..7), as a click on retail's tab number does.
	 * It shares the favorite edit's one request in flight, and the bar never switches here: the next
	 * AcActionBar snapshot shows the tab, and a refusal or no answer is one centre-screen Warning. False
	 * when nothing was sent now (not the spell bar, Tab out of range or already open, or no bridge). #2272:
	 * while a request is pending, Tab is queued one deep (the newest wins) and sent once it settles.
	 */
	bool RequestSelectSpellTab(int32 Tab);
	/**
	 * #2196 (v119): ask the client to append SpellId to tab Tab (0..7, not the open one), as retail's drop
	 * on a tab's number does; the open tab stays open. bMoveFromOpenTab (a spell dragged off the open tab):
	 * once it lands there it is taken off the open tab, as retail's drag lifts it off the list. It shares
	 * the one request in flight; nothing changes here (the next snapshot shows it), and a refusal or no
	 * answer is one centre-screen Warning. False when nothing was sent (a request pending, not the spell
	 * bar, Tab out of range, open or truncated, or no bridge).
	 */
	bool RequestAppendToTab(int64 SpellId, int32 Tab, bool bMoveFromOpenTab);
	/**
	 * #2590 (v133): ask the client to insert SpellId before Position of tab Tab (0..7, open or not; INDEX_NONE or past
	 * the end appends; a spell the tab holds moves there), without opening it. SourceTab (INDEX_NONE: none) is the tab
	 * the spell moves out of: the bridge takes it off there and places it here in one client frame, refusing before
	 * either when it cannot do both, so a move between split windows is one request. It shares the one request in
	 * flight; nothing changes here (the next snapshot shows it), and a refusal or no answer is one centre-screen
	 * Warning. False when nothing was sent (a request pending, not the spell bar, a bad or truncated tab, the source
	 * the target, or no bridge).
	 */
	bool RequestPlaceInTab(int64 SpellId, int32 Tab, int32 Position, int32 SourceTab);
	/** Post what an answer (or none) to an append to another tab means (AcActionBarSpellTabDropFeedback). */
	FText PostTabDropOutcome(uint32 Result, bool bTimedOut) const;
	/**
	 * A spell-tab key's request: the tab Step opens from the open one (AcActionBarSpellTabTarget). #2590: in Split mode
	 * it steps the spell bar's own shown tab among its tabs instead (UAcSpellBarWindows::StepShownTab).
	 */
	bool StepSpellTab(EAcSpellTabStep Step);
	/**
	 * #2590: the split spell bar's windows and dispatch (a sub-service: the favorite channel keeps this one owner).
	 * Null until Initialize (or EnsureSpellBarWindows) makes it.
	 */
	UAcSpellBarWindows* GetSpellBarWindows() const { return SpellBarWindows; }
	UAcSpellBarWindows& EnsureSpellBarWindows();
	/** The bridge subsystem this domain was initialized with (null in tests). */
	UAcBridgeSubsystem* GetBridgeSubsystem() const { return Subsystem; }
	/** #2590: select SpellId on the open tab, or cast it as a favorite (v34), through the bridge or a test sender. */
	bool SendSpellSelection(int64 SpellId);
	bool SendFavoriteSpellCast(int64 SpellId);
	/**
	 * v146 (#3209): the spell bar's endowment, a wielded caster's built-in spell (retail's endowment icon).
	 * SendEndowmentSelection makes it Tab's selection (Tab must be the open tab; the split dispatch opens it first),
	 * as retail's click on the icon does; SendEndowmentCast casts it as retail's Cast does (the caster's Use: a
	 * targeted spell goes at the selected object and the caster stays wielded). False when nothing was sent (no
	 * endowment, no bridge, or the bridge has not taken the last request yet).
	 */
	bool SendEndowmentSelection(int32 Tab);
	bool SendEndowmentCast();
	/** The endowment's slot art, as retail draws it: its spell's composed icon with the caster's icon over it. */
	struct FAcUiItemArt EndowmentArt(const struct FAcUiSpellEndowment& Endowment);
	/** The caster's name, from the inventory (empty while it is not known). */
	FString GetEndowmentItemName(int64 ItemIid) const;
	/** #2590: the sequence of the request in flight (0: none), and the last one that settled with its answer. */
	uint32 GetPendingRequestSeq() const { return FavoriteEdit.IsPending() ? FavoriteEdit.GetPendingSeq() : 0u; }
	uint32 GetLastSettledSeq() const { return LastSettledSeq; }
	/** AC_SPELL_FAVORITE_RESULT_NONE for a request that timed out. */
	uint32 GetLastSettledResult() const { return LastSettledResult; }
	/**
	 * #2536: a spell arrow's request: select the spell PickTarget names on the open tab, as a click on its slot does.
	 * PickTarget gets the selected spell's index on the tab (INDEX_NONE with none selected) and the tab's spell count
	 * and returns the index to select; the bar steps in its grid's reading order (#2588). The index asked for, or
	 * INDEX_NONE when nothing was sent.
	 */
	int32 StepSpellSelection(TFunctionRef<int32(int32 SelectedIndex, int32 Count)> PickTarget);
	/**
	 * #2590 PR6: a slot key's press (`spell_bar.<Tab+1>.<Slot+1>`): cast the spell in that slot of Tab
	 * (UAcSpellBarWindows::CastSlotKey). False when nothing was cast or queued.
	 */
	bool CastSpellBarSlotKey(int32 Tab, int32 Slot);
	/**
	 * #2590 PR6 (the user's decision): the spell-selection keys and the cast-selected key act on the window last used
	 * (UAcSpellBarWindows::GetLastUsedWindow; the spell bar in Single mode or when that window is gone).
	 */
	UAcActionBarWidget* GetLastUsedSpellBarWindow() const;
	void StepSpellSelectionByKey(bool bNext);
	/** #3698: retail's first / last spell keys, on the window last used. */
	void SelectEndSpellByKey(bool bLast);
	bool CastSelectedSpellByKey();
	/** #2590 PR6: give Widget the keys bound now: its slots' (action bar and slot keys) and its arrows'. */
	void ApplyKeyLabels(UAcActionBarWidget& Widget) const;
	/** Whether the request in flight is a tab switch (false while none is pending). */
	bool IsSpellTabSwitchPending() const;
	//~ #9506: the spell bar for a gamepad in the magic stance (AcActionBarDomainGamepad.cpp)
	/** What the cast button casts, and where on the bar it is. */
	struct FSpellInUse
	{
		int32 Tab = INDEX_NONE;
		/** The tab's spells in the order the bar is read. */
		TArray<int64> Spells;
		/** The selected one's place in Spells; INDEX_NONE for the wielded caster's own spell and with none selected. */
		int32 Place = INDEX_NONE;
		/** Null with none selected; the bar's, so good until it changes. */
		const struct FAcUiActionBarSpell* Spell = nullptr;
		/** The wielded caster's own spell is on this bar, before the first of Spells, and is the one selected. */
		bool bHasEndowment = false;
		bool bEndowment = false;
	};
	/** The tab the spell keys act on: the one shown by the spell bar window used last (INDEX_NONE: none yet). */
	int32 GetTabInUse() const;
	FSpellInUse FindSpellInUse() const;
	/** #10024: the selected spell of the tab in use when it is one to attack with, in any stance; else 0. */
	int64 FindOpeningSpell() const;
	/**
	 * Select the spell after or before the selected one. Past the tab's end, with bMayCross, the first or last spell of
	 * the next tab that way that has any. False when nothing was selected.
	 */
	bool StepSpellForGamepad(bool bNext, bool bMayCross);
	/** Open Tab, empty or not. Its selected spell is as the player left it; its first when it never had one. */
	bool ChooseTabForGamepad(int32 Tab);
	/**
	 * Whether the bar shows what the two above last selected, so that the next step starts from it. Retail's client answers
	 * some frames later, and a spell on another tab is selected only once that tab is open. Asked every frame.
	 */
	bool SettleSpellForGamepad();
	/** The pad is no longer on the bar: what it still waits to select is not wanted. */
	void ForgetSpellForGamepad() { SpellAhead.Reset(); }
	//~ #9506: spells put on the bar by a gamepad (UAcGamepadSpellsDomain)
	/** Open Tab, as a click on its number does; no spell of it is selected. */
	bool OpenTabForGamepad(int32 Tab);
	/** Show the spell bar in every combat stance, as the magic stance does, while the player puts spells on it. */
	void SetShownForPlacing(bool bShown);
	bool IsShownForPlacing() const { return bShownForPlacing; }
	/** Tooling (ac.ActionBar.Preview empty): the spell bar with no spell on any tab, for this session; never sent. */
	void PreviewEmptyForTooling(bool bEmpty);
	/** Bar as it is shown then. */
	const FAcUiActionBarState& AsShown(const FAcUiActionBarState& Bar) const;
	/** A change asked for is not on the bar yet. */
	bool AwaitsSpellBar() const;
	/**
	 * What letting go of Drag over the open tab, before its spell at Place (its count: after the last), does with a mouse.
	 * One dragged off another tab leaves that one, as between a split bar's windows.
	 */
	EAcUiItemSlotDrop PutSpellForGamepad(class UAcSpellDragOperation& Drag, int32 Place);
	/** 1 when the Magic snapshot lists SpellId as learned, 0 when it does not, -1 without a snapshot. */
	int32 GetSpellLearnedState(int64 SpellId) const;
	/** The bar the UI model shows now, or null without one. */
	const FAcUiActionBarState* GetActionBarState() const;
	/** Post a refusal the bar made itself (nothing was sent) centre-screen, as a Warning; empty posts nothing. */
	void PostFavoriteRefusal(const FText& Text) const;
	/**
	 * Post what an answer (or no answer) to an edit means, as the tick does when one settles: a Warning
	 * for a refusal or a timeout, nothing for an edit that landed (the bar shows it). The line posted.
	 */
	FText PostFavoriteOutcome(uint32 Result, bool bTimedOut) const;
	/** The same for a tab switch (AcActionBarSpellTabFeedback): nothing when the tab opened. */
	FText PostSpellTabOutcome(uint32 Result, bool bTimedOut) const;
	void SetNotificationsForTesting(UAcNotificationsDomain* InNotifications) { Notifications = InNotifications; }
	/** Tests (#2590): the spell bar Widget (presented by the test) and the bar to decide from, with no bridge. */
	void BindForTesting(UAcActionBarWidget* Widget, const FAcUiActionBarState* Bar)
	{
		ActionBarWidget = Widget;
		TestActionBar = Bar;
	}
	/** Tests (#2590 PR6): the bindings the key labels are read from, with no bridge. */
	void SetInputForTesting(const class UAcBridgeInput* Input);

private:
	/** Select SpellId on Tab, the tab in use; 0 for the wielded caster's own. */
	bool SelectSpellInUse(int32 Tab, int64 SpellId);
	/** The same once Tab is open, and SettleSpellForGamepad waits for it to show. */
	bool SelectSpellAhead(int32 Tab, int64 SpellId);
	/** Selected, or about to be, and not yet seen on the bar. */
	struct FSpellAhead
	{
		int32 Tab = INDEX_NONE;
		/** 0 for the wielded caster's own; INDEX_NONE for whatever Tab has selected already. */
		int64 SpellId = INDEX_NONE;
		bool bSent = false;
		double AskedSeconds = 0.0;
	};
	TOptional<FSpellAhead> SpellAhead;
	friend class FAcActionBarRenditionParticipant;
	friend class FAcActionBarRenditionParticipantStateTest;
	friend class FAcActionBarSpellTabsTest;
	friend class FAcActionBarEmptyTabTest;
	friend class FAcActionBarScrollTest;
	friend class FAcActionBarMeleeUnderJumpMeterTest;
	friend class FAcActionBarTabSwitchHeightTest;
	friend class FAcActionBarSlotPitchTest;
	friend class FAcActionBarSpellTabDropTest;
	friend class FAcActionBarTabQueueTest;
	friend class FAcActionBarTabArrowsTest;
	friend class FAcActionBarSpellArrowsTest;
	friend class FAcActionBarGridResizeTest;
	friend class FAcActionBarGridRoomTest;
	friend class FAcActionBarGripClearTest;
	friend class FAcActionBarVerticalScrollTest;
	friend class FAcUiPointerNestedSlotWidgetTest;
	friend class FAcWheelHudPanelTest;
	friend class FAcSpellBarDispatchTest;
	friend class FAcSpellBarSplitWindowsTest;
	friend class FAcSpellBarTabDragTest;
	friend class FAcSpellBarGapsTest;
	friend class FAcGamepadSpellWalkTest;
	friend class FAcSpellBarNativeSplitTest;
	friend class FAcGamepadPlacesSpellsTest;
	friend class FAcSpellBarSlotKeysTest;
	friend class FAcSpellBarEndowmentTest;
	friend class FAcSpellBarEndowmentSplitTest;
	friend class FAcActionBarCombatOptionsTest;
	friend class FAcActionBarSpellTipSourceTest;

	void EnsureActionBar();
	void TeardownActionBar();
	void BeginIconLoad(uint32 IconId, int32 AttemptIndex);
	void HandleIconLoaded(
		uint32 IconId,
		FString CandidateIdentity,
		uint64 CatalogEpoch,
		int32 AttemptIndex);
	bool BuildIconPlan(
		uint32 IconId,
		uint8 RequestedRendition,
		int32 AttemptIndex,
		FSoftObjectPath& OutPath,
		FString& OutCandidateIdentity,
		uint64& OutCatalogEpoch,
		bool& bOutCatalogCandidate);
	uint8 GetRequestedInterfaceArtRendition() const;
	void RecordFailedCatalogCandidate(
		uint32 IconId,
		const FString& CandidateIdentity,
		uint64 CatalogEpoch);
	void RepairIconCatalogEpoch(uint64 CatalogEpoch);
	void RegisterRenditionParticipant();
	void UnregisterRenditionParticipant();
	void RefreshActionBarIcons();
	void HandleShortcutKeys();
	/** Sends Edit to the native session; unset when another backend runs. */
	TOptional<bool> SendNativeFavorite(const FAcNativeFavoriteEdit& Edit) const;
	/** #3698: melee and missile's power keys, while the combat bar shows. */
	void HandleCombatKeys(const FAcUiActionBarState& Bar, float DeltaSeconds);
	/** Give the bar its slots' key labels when the committed bindings (or the bar) changed. */
	void RefreshHotkeyLabels();
	/** #10473: the empty bar's tip, for a character that knows a spell, with the spellbook's key; never in Original View. */
	void RefreshSpellTip(const class UAcMagicModel* Magic);
	bool PublishFavoriteEdit(uint32 Op, int64 SpellId, int32 Position);
	/** Publish one favorite request through the writer (or the test sender); its sequence or 0. */
	uint32 SendFavoriteRequest(uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
		uint32 SourceTabPlusOne);
	/** Settle the edit in flight against the bridge's ack. */
	void TickFavoriteEdit(double Now);
	/** Settle it against one read of the ack (bAck: a stable copy was read), posting what its answer means. */
	void SettleFavoriteEdit(bool bAck, const FAcSpellFavoriteAckState& Ack, double Now);
	/** Post what the settled request's answer means (and take a moved spell off the open tab). */
	void SettleFavoriteOutcome(const FAcSpellFavoriteAckState& Ack, uint32 Result, bool bTimedOut);
	/** Publish a SELECT_TAB request for Tab through the writer (or the test sender); its sequence or 0. */
	uint32 SendSpellTabRequest(uint32 Tab);
	TSubclassOf<UAcActionBarWidget> ResolveActionBarClass();

	bool bShownForPlacing = false;
	bool bShownEmpty = false;
	/** AsShown's copy, and the frame it was made in. */
	mutable TPimplPtr<FAcUiActionBarState> PlacingBar;
	mutable uint64 PlacingFrame = 0;

	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	// Native is the shipped action-bar layout so the combat power slider's width cannot be
	// bypassed by the legacy minimal widget tree. Projects may configure a derived class.
	TSoftClassPtr<UAcActionBarWidget> ActionBarWidgetClass;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	UPROPERTY(Transient)
	TObjectPtr<UAcActionBarWidget> ActionBarWidget;

	/** Where a refused or unanswered edit says so (registered before this domain). */
	UPROPERTY(Transient)
	TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;

	UPROPERTY(Transient)
	TSubclassOf<UAcActionBarWidget> ResolvedActionBarClass;

	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UTexture2D>> LoadedIcons;

	/** #7821: each icon and mark's Reversed rim (ResolveSpellIconRim), held for the collector by SpellIconRims. */
	TMap<TPair<FObjectKey, FObjectKey>, TObjectPtr<UMaterialInstanceDynamic>> SpellIconRimLookup;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> SpellIconRims;

	TMap<uint32, FString> LoadedIconCandidateIdentities;
	TMap<uint32, uint64> LoadedIconCatalogEpochs;
	TMap<uint32, FString> FailedIconCandidateIdentities;
	uint64 FailedIconCatalogEpoch = 0;
	uint64 ObservedIconCatalogEpoch = 0;
	TMap<uint32, FAcActionBarPendingIconLoad> PendingIconLoads;
	TPimplPtr<FStreamableManager> IconStreamableManager; // pimpl: the header only forward-declares it
	UPROPERTY(Transient)
	TObjectPtr<UMattekarRenditionSubsystem> RenditionSubsystem = nullptr;
	TSharedPtr<IMattekarRenditionParticipant> RenditionParticipant;
	bool bActionBarClassResolved = false;
	bool bIconRefreshPendingAfterTransition = false;
	/** ADR 0033 P3 Interface Art: last-observed runtime spell-icon residency generation; a change
	 *  means a runtime icon build committed, so pending slots are re-resolved to pick it up. */
	uint64 LastRuntimeSpellIconGeneration = 0;
	/** Counts committed authored spell icons (GetSpellIconLoadGeneration). */
	uint64 SpellIconLoadGeneration = 0;
	/** ADR 0035 P1: the one spell-favorite edit in flight (or, #2227, tab switch). */
	FAcSpellFavoriteEditTracker FavoriteEdit;
	/** The AcSpellFavoriteOp of the request in flight, for the line its answer posts. */
	uint32 PendingOp = 0u;
	/** #2196: the spell an append to another tab takes off the open tab once it lands (0: none). */
	int64 PendingMoveSpellId = 0;
	/** The tab a SELECT_TAB in flight asked for (INDEX_NONE: none). */
	int32 PendingSelectTab = INDEX_NONE;
	/** #2272: the tab asked for while a request was in flight, sent once it settles (INDEX_NONE: none). */
	int32 QueuedSpellTab = INDEX_NONE;
	/** Tests only (FAcActionBarSpellTabsTest): the bar to decide from and where a tab request goes. */
	const FAcUiActionBarState* TestActionBar = nullptr;
	TFunction<uint32(uint32)> TestSpellTabSender;
	/**
	 * Tests only (#2248): where a favorite edit goes (Op, SpellId, Tab, Position, Count, SourceTabPlusOne); its
	 * sequence or 0.
	 */
	TFunction<uint32(uint32, uint32, uint32, uint32, uint32, uint32)> TestFavoriteSender;
	/** Tests only (#9506): where a native favorite edit goes; whether it was sent. */
	TFunction<bool(const FAcNativeFavoriteEdit&)> TestNativeFavoriteSender;
	/** Tests only (#2536): where a spell selection goes; whether it was sent. */
	TFunction<bool(int64)> TestSpellSelectionSender;
	/** Tests only (#2590): where a favorite cast goes; whether it was sent. */
	TFunction<bool(int64)> TestSpellCastSender;
	/** Tests only (#3209): where an endowment request goes (AcSpellEndowmentOperation, Tab, ItemIid); whether it was sent. */
	TFunction<bool(uint32, int32, int64)> TestEndowmentSender;
	/** Tests only (#7443): the combat bar's option values (OptionId; whether known) and where a change goes. */
	TFunction<bool(uint32, bool&)> TestCombatOptionReader;
	TFunction<bool(uint32, bool)> TestCombatOptionSender;
	/** #3209: the caster icon the endowment's art is still waiting for (0: none); the bar is redrawn once it loads. */
	uint32 PendingEndowmentIconDid = 0;
	/**
	 * #3209: endowment requests not yet taken by the bridge, oldest first. It takes one per frame, so a double-click's
	 * selection and cast (one UE frame) go one after the other instead of the cast being refused.
	 */
	struct FAcEndowmentRequest
	{
		uint32 Operation = 0;
		int32 Tab = 0;
		int64 ItemIid = 0;
	};
	TArray<FAcEndowmentRequest> QueuedEndowmentRequests;
	bool QueueEndowmentRequest(uint32 Operation, int32 Tab, int64 ItemIid);
	/** Send the queued requests the bridge will take now (one per frame). */
	void FlushEndowmentRequests();
	/** #2590: the split spell bar's windows and dispatch. */
	UPROPERTY(Transient)
	TObjectPtr<UAcSpellBarWindows> SpellBarWindows = nullptr;
	/** #2590: the last request that settled (its sequence) and its answer (NONE: it timed out). */
	uint32 LastSettledSeq = 0u;
	uint32 LastSettledResult = 0u;
	/** PR6: the key labels read with them: action_bar.1-9, the 96 slot keys (Tab * 12 + Slot), and the arrows' keys. */
	TArray<FText> ActionBarKeyLabels;
	TArray<FText> SlotKeyLabels;
	FText PreviousTabKeyLabel;
	FText NextTabKeyLabel;
	FText PreviousSpellKeyLabel;
	FText NextSpellKeyLabel;
	/** #10473: the player's key for the spellbook, for an empty bar's tip. */
	FText SpellbookKeyLabel;
	/** #10638: the gamepad's way there: a button of its own, else the one held for the wheel of windows. */
	FText SpellbookPadLabel;
	bool bSpellbookOnPadWheel = false;
	/** The bindings the bar's key labels were read from (P4-3): relabel when either changes. */
	TWeakObjectPtr<const class UAcBridgeInput> LabelledInput;
	/** Tests only (PR6): the input to read the key labels from. */
	TWeakObjectPtr<const class UAcBridgeInput> TestInput;
	uint64 LabelledGeneration = 0;
};
