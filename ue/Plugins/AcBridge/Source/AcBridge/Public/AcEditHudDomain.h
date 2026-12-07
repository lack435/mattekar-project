#pragma once

#include "AcDomain.h"
#include "AcEscapeDismissable.h"
#include "AcLayoutProfileStore.h"
#include "Delegates/Delegate.h"
#include "Templates/Function.h"
#include "AcEditHudDomain.generated.h"

class FConfigFile;
class UAcBridgeSubsystem;
class UAcEditHudWidget;
class UAcHudPanel;
class UAcUiWindowManager;
class UMattekarSettingsSubsystem;
class UWorld;
struct FAcFrameContextV2;

/** A world entered or left Edit HUD mode (UAcEditHudDomain): hidden HUD elements show or drop their placeholders. */
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcOnEditHudChanged, const UWorld* /*World*/, bool /*bEditing*/);

/** How an Edit HUD session ended. */
enum class EAcEditHudEnd : uint8
{
	/** Done (the toolbar, the key again, the menu bar again): the session's changes are written once. */
	Done,
	/** Cancel (the toolbar, Escape): the layout is put back exactly as the session found it. */
	Cancel,
	/** Leaving the world, a GID change or bridge loss mid-session: kept, as Done (the user's Q7(a) on #2304). */
	Interrupted,
};

/**
 * ADR 0046 P5-1 (#2304): Edit HUD mode. A session over the active layout profile in which every HUD element
 * is unlocked (UAcHudPanel::IsHudLayoutUnlocked), lifted into the Edit HUD band over the windows (which stay
 * visible under it, the user's Q11(a)), outlined and named, and shown even when its state hides it (a
 * placeholder: the target frame with no target, the effects before the spellbook arrives). The toolbar
 * (panel EditHud, UAcEditHudWidget) offers Done, Reset and Cancel; it is non-modal and Escape is Cancel (this
 * domain is the Escape surface while editing, so it is first in the Escape stack). Entered by the
 * `ui.edit_hud` key (Ctrl+H; again is Done), the menu bar's eighth button or the System Menu's Edit HUD
 * (the user's Q1(a)). The session is the store's (FAcLayoutProfileStore::BeginEditSession): drags are held,
 * Done writes them once, Cancel restores the document exactly, and leaving the world, a GID change or bridge
 * loss commits (Q7(a)). While editing, a HUD element's drag snaps (AcUiHudSnap, P5-2; Alt bypasses it) and every
 * element over another shown one is outlined in the warning role (UpdateOverlapWarnings). P5-3: an element's settings
 * button (#2316; a right-click on its handle too) opens its element menu (the toolbar's), which shows or hides it, scales it and fades it within
 * the session, or resets it to the default it follows (AcEditHudDomainElements.cpp). Registered right after
 * UAcUiWindowManager, whose profile store it edits.
 */
UCLASS()
class ACBRIDGE_API UAcEditHudDomain final : public UAcDomain, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	/** World is in Edit HUD mode now (false for null). Cheap: every HUD panel asks it each frame. */
	static bool IsEditingIn(const UWorld* World);
	/** Broadcast on entering and leaving Edit HUD, after the state changed. */
	static FAcOnEditHudChanged& OnEditHudChanged();

	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	/**
	 * Escape while editing is Cancel (#2316): a question the toolbar is asking is answered no first; with changes
	 * since Begin it asks Cancel's question (a second Escape answers no, Enter or the button yes); with none it
	 * cancels at once. False (not consumed) when not editing.
	 */
	virtual bool DismissForEscape() override;

	/**
	 * Enter Edit HUD: in world, with an active layout profile and the System Menu closed. False (nothing
	 * changes) otherwise, or when already editing.
	 */
	bool Begin();
	/** Done: leave Edit HUD keeping its changes, written once. False when not editing. */
	bool Done();
	/** Cancel: leave Edit HUD with the layout exactly as Begin found it. False when not editing. */
	bool Cancel();
	/** Reset: every HUD element back at its default place, within the session (Cancel undoes it). */
	bool Reset();
	/**
	 * #2316: the session has changed something Cancel would undo (FAcLayoutProfileStore::HasEditSessionChanges).
	 * The toolbar's Cancel and Escape ask first only then.
	 */
	bool HasSessionChanges() const;
	/** The `ui.edit_hud` key and the menu bar: Begin, or Done while editing. */
	bool Toggle();

	/**
	 * #2316: the snap grid's size in layout units (AcUiHudSnap::GGridSizes: 0 is Off), 8 by default. A machine
	 * setting in MattekarUser.ini ([Mattekar.EditHud] GridSize), never the layout profile's: it applies at once and
	 * outlives the session (Cancel keeps it). Off still snaps to the margins, neighbours and home; Alt bypasses all.
	 */
	int32 GetGridSize() const { return GridSize; }
	/**
	 * Use Size (one of AcUiHudSnap::GGridSizes; false and nothing changes otherwise), saved unless a tooling op is
	 * acting or the layout session is read-only, in which case it applies for this run only.
	 */
	bool SetGridSize(int32 Size);
	/** Tests: read and write the grid's setting in File (null: none) instead of MattekarUser.ini; reads it now. */
	void SetGridConfigForTesting(FConfigFile* File);
	bool IsEditing() const { return bEditing; }
	UAcEditHudWidget* GetWidget() const { return Widget; }

	/** The domain editing World's HUD now, or null (a HUD panel's handle opens the element menu through it). */
	static UAcEditHudDomain* FindEditing(const UWorld* World);
	/**
	 * ADR 0046 P5-3 (AcHudPanelAppearance.cpp): the player may hide the element with this id: every HUD element
	 * but Chat and its tab windows (the user's Q8(a) on #2304). Notifications, the world tooltip and the Edit HUD
	 * toolbar never: they take no HUD layout and keep their own settings.
	 */
	static bool CanHideElementId(FName Id);
	/**
	 * P5-3: open the element menu for Panel (its settings button, #2316, or a right-click on its handle) under its frame, so
	 * the element stays in view (at ScreenPosition, the press, before the frame is laid out). False when not editing
	 * or Panel takes no element look.
	 */
	bool OpenElementMenu(const UAcHudPanel& Panel, const FVector2D& ScreenPosition);
	/** The element the menu is for, or none. */
	FName GetMenuElement() const { return MenuElementId; }
	/**
	 * P5-3, within the session (held like a drag, written by Done, undone by Cancel): Id's look. Refused (false,
	 * nothing changes) when not editing, for an element that may not be hidden or scaled, or with no live panel.
	 * The value is clamped and stepped by the store; the element's live panels take it at once.
	 */
	bool SetElementVisible(FName Id, bool bVisible);
	bool SetElementScale(FName Id, double Scale);
	bool SetElementOpacity(FName Id, double Opacity);
	/**
	 * #2402, within the session like the look: Id's option Key (one it offers, UAcHudPanel::GetElementOptions) to its
	 * Choice'th value; the default (choice 0) drops the profile's member. Refused (false) like the look, and for an
	 * option or choice the element does not offer.
	 */
	bool SetElementOption(FName Id, const FString& Key, int32 Choice);
	/** Reset element: the character's entry for Id goes (FAcLayoutProfileStore::ResetPanelElement). */
	bool ResetElement(FName Id);
	/** The element menu's controls: the same, for the element the menu is for, one 5% step per Direction. */
	bool SetMenuElementVisible(bool bVisible);
	bool StepMenuElementScale(int32 Direction);
	bool StepMenuElementOpacity(int32 Direction);
	/** #2402: the menu's OptionIndex'th option (in GetElementOptions order) one choice along Direction, not wrapping. */
	bool StepMenuElementOption(int32 OptionIndex, int32 Direction);
	bool ResetMenuElement();

	/**
	 * Tests: run against this window manager and world, with this settings subsystem as the Escape registry
	 * (or none), in world for GID Gid, and with KeyPressed standing in for the `ui.edit_hud` key.
	 */
	void ConnectForTesting(UAcUiWindowManager& InWindowManager, UWorld* InWorld, UMattekarSettingsSubsystem* InSettings,
		uint32 Gid, TFunction<bool()> KeyPressed);

private:
	/** The world and GID the session was opened in, and whether the System Menu is open now. */
	UWorld* GetEditWorld() const;
	bool IsSystemMenuOpen() const;
	/** Original View hosts retail's UI (#5387): Mattekar's HUD is collapsed, so there is nothing to edit. */
	bool IsRetailUiHosted() const;
	void End(EAcEditHudEnd How);
	void SetEditing(bool bInEditing);
	void EnsureWidget();
	void TeardownWidget();
	void RegisterWindowHooks();
	/** The HUD elements Reset puts back: every presented HUD-tier panel the profile could place. */
	TArray<FName> CollectHudIds() const;
	/**
	 * ADR 0046 section 5 (P5-2, the user's Q5(a) and Q12(a)): mark every shown HUD element that overlaps another
	 * (AcUiHudSnap::FindOverlapping) so it draws a warning outline, or clear every mark (bClear, leaving Edit HUD).
	 * A flag only: nothing moves, Done stays allowed and a saved overlap (#2245) is never rewritten.
	 */
	void UpdateOverlapWarnings(bool bClear);
	/** A live panel with Id in the edited world, or null. */
	UAcHudPanel* FindLivePanel(FName Id) const;
	/**
	 * Id's live panels take its resolved entry's look (bPlacement: the whole entry, a reset), and the open menu
	 * shows it.
	 */
	void ApplyElementChange(FName Id, bool bPlacement = false);
	/** Show the menu's element as it is now, or close the menu when its element is gone. */
	void RefreshElementMenu();
	/** MattekarUser.ini, or the test's file, or none (not Initialized). */
	FConfigFile* GetGridConfig() const;
	void LoadGridSize();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiWindowManager> WindowManager = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMattekarSettingsSubsystem> SettingsSubsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEditHudWidget> Widget = nullptr;
	TWeakObjectPtr<UWorld> TestWorld;
	TFunction<bool()> KeyPressedOverride;
	bool bEditing = false;
	/** The last frame was in world, for GID LastGid. */
	bool bInWorld = false;
	uint32 LastGid = 0u;
	/** The GID the session edits; a different one mid-session commits. */
	uint32 SessionGid = 0u;
	/** The element the element menu is for (P5-3), or none. */
	FName MenuElementId = NAME_None;
	/** #2401: each element's look as this session's tooling ops (never recorded) left it; cleared when the session ends. */
	TMap<FName, FAcLayoutEntry> UnrecordedLooks;
	/** #2316: the snap grid's size (GetGridSize). */
	int32 GridSize = 8;
	/** Initialize bound the grid to MattekarUser.ini; a test's file stands in for it (SetGridConfigForTesting). */
	bool bGridConfigBound = false;
	bool bUseTestGridConfig = false;
	FConfigFile* TestGridConfig = nullptr;
};
