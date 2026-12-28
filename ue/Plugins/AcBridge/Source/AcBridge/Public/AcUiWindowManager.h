#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcLayoutProfileStore.h"
#include "AcUiHudZoneOptions.h"
#include "AcUiEscape.h"
#include "AcUiPanelRegistry.h"
#include "Components/SlateWrapperTypes.h"
#include "Templates/Function.h"
#include "AcUiWindowManager.generated.h"

class SWidget;
class UAcBridgeSubsystem;
class UAcConfirmationFocusScope;
class UAcHudPanel;
class UAcUiWindowFrame;
class UWorld;
class FWeakWidgetPath;
class FWidgetPath;
struct FAcGamepadQuestion;
struct FFocusEvent;

/** A layout-profile generation was pushed to the presented panels (UAcUiWindowManager). */
DECLARE_MULTICAST_DELEGATE(FAcOnLayoutProfilePushed);

/**
 * ADR 0046 tooling (ac_ui click and drag; AcUiPointer::Inject holds one): while one is alive, what
 * the op's events do to the layout lasts this session only. A panel's drag or resize commit and
 * Chat's Combat tab tear-off and reattach still move the windows, but nothing is recorded in the
 * layout profile (UAcUiWindowManager::RecordPanelPlacement and RecordPanelDetached do nothing), so
 * no profile file is ever written for them. Nests; game thread.
 */
class ACBRIDGE_API FAcUiToolingLayoutScope
{
public:
	FAcUiToolingLayoutScope();
	~FAcUiToolingLayoutScope();
	FAcUiToolingLayoutScope(const FAcUiToolingLayoutScope&) = delete;
	FAcUiToolingLayoutScope& operator=(const FAcUiToolingLayoutScope&) = delete;

	/** A tooling op is sending its events now: layout changes are not recorded. */
	static bool IsActive();
};

/** Who asks for a panel to be presented. */
enum class EAcUiPresentSource : uint8
{
	/** A first-party domain's panel, or a replacement skin through that domain's seam. */
	FirstParty,
	/** A UI mod's extension widget (UAcUiModDomain). The mod id rule applies. */
	ModExtension,
};

/** The requested (UMG) z-orders of a presented panel; see AcUiZBands.h. */
struct FAcUiPanelZ
{
	int32 Normal = INDEX_NONE;
	/** While the HUD layout is unlocked (ac.HudLayoutUnlocked). */
	int32 LayoutEdit = INDEX_NONE;

	bool IsValid() const { return Normal != INDEX_NONE && LayoutEdit != INDEX_NONE; }
};

/** What ac_ui focus (UAcUiWindowManager::Activate) did. */
enum class EAcUiActivateResult : uint8
{
	Activated,
	/** No open window has the id. */
	NotOpen,
	/** The window is open but ShowHUD hides it; it is not raised. */
	NotShown,
};

/** Why UAcUiWindowManager::ClaimKeyboard refused a claim (None: it was granted). */
enum class EAcUiKeyboardClaimRefusal : uint8
{
	None,
	/** No scope, or a scope outside the claiming window. */
	NoScope,
	/** The window is not open (not on the viewport, or collapsed). */
	NotOpen,
	/** The window is open but ShowHUD hides it. */
	NotShown,
	NotInWorld,
	/** The System Menu or Settings is open and owns the keyboard. */
	ShellOpen,
	/**
	 * Keyboard focus is in editable text (chat, a search box): the player is typing, so the
	 * prompt must not take the keys, and Enter must commit the text rather than confirm.
	 */
	TextEntryActive,
};

/** What a keyboard claim is decided from (UAcUiWindowManager::EvaluateKeyboardClaim). */
struct FAcUiKeyboardClaimFacts
{
	/** The scope is inside the claiming window's own widget tree. */
	bool bScopeInWindow = false;
	bool bWindowOpen = false;
	bool bEffectivelyShown = false;
	bool bInWorld = false;
	bool bShellOpen = false;
	/** Keyboard focus is in editable text anywhere (chat, a window's search field). */
	bool bTextEntryFocused = false;
};

/** One open window as the ui.window_search action sees it (ResolveSearchWindow). */
struct FAcUiSearchCandidate
{
	FName Id = NAME_None;
	bool bEffectivelyShown = false;
	bool bHasSearchField = false;
};

/** The player-facing layout-profile actions (ADR 0046 section 5; Settings > Interface since P5-4). */
enum class EAcLayoutProfileAction : uint8
{
	/** The character's layout becomes the game default (every panel at its authored place). */
	ResetToGameDefault,
	/** The character follows the account default again. */
	RevertToAccountDefault,
	/** The account default becomes the character's layout. */
	SaveAsAccountDefault,
	/** The character's layout becomes a copy of another character's (#8052: on this account or another). */
	CopyFromCharacter,
	/** #8052: new accounts on this machine start from the character's layout. */
	SaveAsNewAccountDefault,
	/** #8052: new accounts start from the game default again. */
	ClearNewAccountDefault,
};

/**
 * ADR 0046 P2: how a window's owning domain opens, closes and toggles it. The domain registers
 * them in its Initialize (a backward call: the window manager is registered first), and the
 * window manager and the ac_ui facade reach the window only through them. Each hook returns
 * false when the owner could not act (no widget yet), and names the owner function it called
 * in Outcome.Via; a close that only submits a server request sets Outcome.bHasSubmitted.
 */
struct FAcUiWindowHooks
{
	/** Open; with a Tab other than INDEX_NONE, show that tab too (even when already open). */
	TFunction<bool(int32 Tab, FAcUiControlOutcome& Outcome)> Open;
	TFunction<bool(FAcUiControlOutcome& Outcome)> Close;
	TFunction<bool(FAcUiControlOutcome& Outcome)> Toggle;
	/** Tabs Open accepts (0 = the window has no tabs). */
	int32 TabCount = 0;
};

/** One guest of a docked layout, as ComputeDockedLayout takes it. */
struct FAcUiDockGuestInput
{
	FName Id = NAME_None;
	/** Its outer frame size and the smallest it allows, in layout units. */
	FVector2D Size = FVector2D::ZeroVector;
	FVector2D MinSize = FVector2D::ZeroVector;
	/** The host's edges it docks on, first choice first. */
	TArray<EAcUiDockEdge, TInlineAllocator<2>> Edges;
	/** Never spills over the awareness column (the loot tray). */
	bool bCombatContext = false;
};

/** What ComputeDockedLayout lays out: a host and its guests. Layout units. */
struct FAcUiDockInputs
{
	FVector2D ViewportUnits = FVector2D::ZeroVector;
	FName HostId = NAME_None;
	/** The host's size now, and its minimum (a shrink for a guest below stops at 480 or this height). */
	FVector2D HostSize = FVector2D::ZeroVector;
	FVector2D HostMinSize = FVector2D::ZeroVector;
	/** The host's top-left: its saved place, or its default placement. */
	FVector2D HostTopLeft = FVector2D::ZeroVector;
	/** The player placed the host (a saved place, or a drag this session): docking never moves or resizes it. */
	bool bHostFixed = false;
	/** The open guests, in the order they opened. */
	TArray<FAcUiDockGuestInput> Guests;
	/**
	 * Log nothing: the layout check's projection, and the window manager's per-frame resolve (which
	 * logs an undocked guest itself, once per change).
	 */
	bool bQuiet = false;

	bool operator==(const FAcUiDockInputs& Other) const;
};

/** One guest's result. */
struct FAcUiDockedWindow
{
	FName Id = NAME_None;
	/** The edge it docked on; None when it opens undocked. */
	EAcUiDockEdge Edge = EAcUiDockEdge::None;
	EAcUiDockRung Rung = EAcUiDockRung::None;
	/** Its docked rect; empty when undocked. */
	FBox2D Rect = FBox2D(ForceInit);
	/** Docked smaller than its size, for this session only. */
	bool bSessionShrunk = false;
	EAcUiUndockReason UndockReason = EAcUiUndockReason::None;
	/** Undocked: each edge's result ("Below: no room; Left: held by Vendor"), as the log names it. */
	FString UndockNote;

	bool IsDocked() const { return Edge != EAcUiDockEdge::None; }
};

/** A docked layout: where the host goes, and each guest in the order it opened. */
struct FAcUiDockedLayout
{
	FBox2D HostRect = FBox2D(ForceInit);
	/** The host is shorter than its size this session, for a guest below it. */
	bool bHostShrunk = false;
	/** The host is not at the top-left it was given (a movable host, centred with its guests). */
	bool bHostMoved = false;
	TArray<FAcUiDockedWindow> Guests;
};

/** What the window manager does to a dock host after a FAcUiDockHostState transition. */
enum class EAcUiDockHostAction : uint8
{
	/** Nothing (the player's own open or close already happened). */
	None,
	/** Open it: a guest opened while it was closed. */
	Open,
	/** Close it: the last guest that opened it left. */
	Close,
};

/** One FAcUiDockHostState transition's consequences. */
struct FAcUiDockTransition
{
	EAcUiDockHostAction Host = EAcUiDockHostAction::None;
	/** Guests that dock now: a guest that joined an open host, or every guest once the host opens. */
	TArray<FName> Dock;
	/** Guests that stay open where they are, undocked (the player closed the host). */
	TArray<FName> UndockInPlace;
};

/**
 * ADR 0046 P3 docking: one host's bookkeeping, pure. A guest opening while the host is closed
 * opens it and counts as one of its openers; a host opened that way closes when its last opener
 * leaves, while one the player opened never closes on its own. When the player closes the host,
 * its guests stay open, undocked in place, and re-dock when the host opens again (by the player,
 * or for a new guest).
 */
struct ACBRIDGE_API FAcUiDockHostState
{
	bool bHostOpen = false;
	/** The guests that opened the host; empty while the player owns it, or while it is closed. */
	TArray<FName> OpenedBy;
	/** The open guests, in the order they opened. */
	TArray<FName> Guests;
	/** The player closed the host with guests open: they stay undocked until it opens again. */
	bool bGuestsHeldUndocked = false;

	/** A guest opened. Joining twice changes nothing. */
	FAcUiDockTransition GuestJoined(FName Guest);
	/** A guest closed. Leaving without having joined changes nothing. */
	FAcUiDockTransition GuestLeft(FName Guest);
	/** The player closed the host (its key, close control or Escape). */
	FAcUiDockTransition HostClosedByPlayer();
	/** The player opened the host. */
	FAcUiDockTransition HostOpenedByPlayer();
};

/** A window's open or close as docking records it (SyncWindow), applied by the next Slate pre-tick. */
enum class EAcUiDockEvent : uint8
{
	GuestJoined,
	GuestLeft,
	HostOpenedByPlayer,
	HostClosedByPlayer,
};

/**
 * ADR 0046 P3 docking: what places a dock group, as the window manager and the layout check both read
 * it. UAcUiWindowManager::MakeDockInputs turns it into ComputeDockedLayout's inputs for a viewport.
 */
struct FAcUiDockGroupFacts
{
	FName HostId = NAME_None;
	/** The host's own size: its size before any session shrink. */
	FVector2D HostSize = FVector2D::ZeroVector;
	/** #8710: the host's live effective minimum size (zero falls back to the registry descriptor's MinSize). */
	FVector2D HostMinSize = FVector2D::ZeroVector;
	/** The player placed the host: it stays at HostAnchor, never moved or resized. */
	bool bHostFixed = false;
	/**
	 * The host's place as a centre anchor (normalized, as a drag records it): a fixed host's saved
	 * place. Otherwise a movable host's home is HomeStep of the window cascade.
	 */
	bool bHostAnchored = false;
	FVector2D HostAnchor = FVector2D::ZeroVector;
	int32 HomeStep = 0;
	/** The guests that dock (open, not placed by the player), in the order they opened, at their own sizes. */
	TArray<TPair<FName, FVector2D>> Guests;
};

/** A window's part in docking, as ac_ui state and the layout check report it (UAcUiWindowManager::DescribeDock). */
struct FAcUiDockReport
{
	/** An open dock host with guests grouped with it (they stack and raise together). */
	bool bHost = false;
	/** An open guest of a dock host (docked or not). */
	bool bGuest = false;
	/** A guest's host. */
	FName Host = NAME_None;
	bool bDocked = false;
	EAcUiDockEdge Edge = EAcUiDockEdge::None;
	EAcUiDockRung Rung = EAcUiDockRung::None;
	/** An open guest that is not docked: why. */
	EAcUiUndockReason UndockReason = EAcUiUndockReason::None;
	/** A host: its open guests, in the order they opened. */
	TArray<FName> Guests;
	/** A host a guest opened: it closes with the last of them. */
	bool bOpenedByDocking = false;
	/** A host: the edge a guest being dragged would re-dock to if released now (highlighted), or None. */
	EAcUiDockEdge SnapTarget = EAcUiDockEdge::None;
	/** A host with guests grouped: what places the group (the layout check projects it). */
	FAcUiDockGroupFacts Group;
};

/** Where docking puts a window this frame (UAcUiWindowManager::ResolveDockedPlacement). Layout units. */
struct FAcUiDockPlacement
{
	FBox2D Rect = FBox2D(ForceInit);
	/**
	 * A guest: anchored at its rect's top-right, the corner it shares with its host's edge, so a
	 * guest below stays right-aligned and flush, and one on the left stays flush and top-aligned.
	 * A movable host is anchored at its top-left.
	 */
	bool bGuest = false;
	/**
	 * Not placed (ResolveDockedPlacement returned false): a docked placement that ends stays where it
	 * is (a host its group left, a guest whose host the player closed) rather than going back to its
	 * authored place (a guest with no room to dock).
	 */
	bool bEndInPlace = false;
};

/** Where a contextual window being dragged would re-dock if released now (UAcUiWindowManager::FindDockSnap). */
struct FAcUiDockSnap
{
	FName Host = NAME_None;
	EAcUiDockEdge Edge = EAcUiDockEdge::None;
	/** Its docked rect, and the span of the host's edge it would share (from the edge's top or left end). */
	FBox2D GuestRect = FBox2D(ForceInit);
	float SeamFrom = 0.0f;
	float SeamTo = 0.0f;
};

/** One dock host's runtime (AcUiWindowManagerDockingRuntime.cpp). */
struct FAcUiDockRuntime
{
	FAcUiDockHostState State;
	/** SyncWindow's transitions since the last pre-tick, in order. */
	TArray<TPair<EAcUiDockEvent, FName>> Pending;
	/** The host is open with guests grouped with it (the last pre-tick's decision). */
	bool bGrouped = false;
	/** The grouped windows: the host, then its guests (not the ones the player placed). */
	TArray<FName> Members;
	/** The host was brought over its guests (BringForward). */
	bool bHostInFront = false;
	/**
	 * A movable host's home: the cascade step its group is centred on. Kept while only docking
	 * places the host (so a group that re-forms goes back to the same place), and taken again once
	 * anything else has placed it.
	 */
	bool bHomeCaptured = false;
	int32 HomeStep = 0;
	/** The last layout, and the inputs it was computed from. */
	bool bHasLayout = false;
	FAcUiDockInputs Inputs;
	FAcUiDockedLayout Layout;
	/** The undocked guests last logged, so a change is logged once. */
	FString LastLogged;
	/** The windows whose frames carry this group's seams now. */
	TArray<FName> SeamPanels;
};

/**
 * ADR 0046 P2 window manager. Registered directly after UAcUiModel; the domains that own
 * panels call it (a backward dependency) and it never calls a domain except through the
 * hooks the domains register.
 *
 * Present puts every HUD panel, window and mod panel on the game viewport in its z band.
 * Windows (the Window and Contextual tiers) also stack: the open ones are kept in order and
 * sit at 100 + their index, so opening, clicking or ac_ui focus brings one to the front.
 */
UCLASS()
class ACBRIDGE_API UAcUiWindowManager : public UAcDomain
{
	GENERATED_BODY()

public:
	/** The window manager of World's bridge, or null (a world without one, like a preview world). */
	static UAcUiWindowManager* Get(const UWorld* World);

	/**
	 * Present through Bridge's window manager. Logs an error and returns false when there is
	 * none; the panel is then not on the viewport.
	 */
	static bool PresentIn(const UAcBridgeSubsystem* Bridge, UAcHudPanel* Panel,
		EAcUiPresentSource Source = EAcUiPresentSource::FirstParty);

	/**
	 * The mod id rule: a mod extension whose id is a registered panel id is keyed
	 * "Mod.<id>", so it never takes a first-party panel's layout or registry entry. Pure.
	 */
	static FName ResolvePresentedId(FName Id, EAcUiPresentSource Source);

	/**
	 * The z-orders Present gives a panel (Id after the mod id rule). HUD elements take their
	 * row, a window 100 + its registry row among the windows until it opens and joins the
	 * stack, mod extensions the shared mod band. An unregistered first-party id joins the mod
	 * band (and is logged by Present). Shell ids are not panels: invalid. Pure. (A panel with
	 * no descriptor that turns out to carry a window frame moves to the window band in Present,
	 * once it is built.)
	 */
	static FAcUiPanelZ ResolvePanelZ(FName Id, EAcUiPresentSource Source);

	/**
	 * Put Panel on the game viewport in its band: apply the mod id rule (which assigns its
	 * persistence and registry key), configure its z-orders, and add it to the viewport once
	 * in its lifetime. A window also joins the stack whenever it is shown. A panel with no
	 * descriptor that carries a window frame (UAcUiWindowFrame; a mod window) is tier Window:
	 * it stacks, raises, is always movable, and Escape and its close control collapse it. Presenting it
	 * again changes nothing; presenting it after it was removed from the viewport is refused
	 * (its owner creates a new panel instead). False without a panel or a game viewport
	 * subsystem, or for an id that cannot be presented.
	 */
	bool Present(UAcHudPanel* Panel, EAcUiPresentSource Source = EAcUiPresentSource::FirstParty);

	/** Present was called for this panel (and it has not been garbage collected). */
	bool IsPresented(const UAcHudPanel* Panel) const;
	/**
	 * #8721: what Panel's Edit HUD chrome (its name bar row and grip) must keep clear of, on the canvas: every other
	 * shown HUD element's frame (but its host's or guest's, the link status dot in the radar's corner), the Edit HUD
	 * toolbar, and the rows and grips of the HUD elements presented before Panel. Only earlier rows count, so each row
	 * settles on rows that do not move for it.
	 */
	void GatherEditHudChromeObstacles(const UAcHudPanel& Panel, TArray<FBox2D>& OutObstacles) const;

	/**
	 * A HUD element that follows a drag (a chat tab's window while its tab is dragged) paints in the
	 * dragged band (AcUiZBands::DraggedPanel), over every window; unlifted, it goes back to its own
	 * HUD row (ResolvePanelZ).
	 */
	static void LiftPanel(UAcHudPanel& Panel, bool bLifted);
	/** #10037: draw a HUD panel over the other HUD rows for now (AcUiZBands::HudRaised), or back in its own. */
	static void RaiseHudPanel(UAcHudPanel& Panel, bool bRaised);
	/**
	 * #10037: the frames of the HUD panels shown now but Panel, in layout units: Chat and its popped-out windows, the
	 * bars, the vitals. Neither windows nor the world tooltip, which comes and goes with the pointer (its zone is
	 * AcUiHudZones').
	 */
	void GatherOtherHudFrames(const UAcHudPanel& Panel, TArray<FBox2D>& OutFrames) const;

	//~ Stacking
	/** The open windows, bottom first; the last one paints on top. */
	TArray<UAcHudPanel*> GetStack() const;
	/** #9506: the question a shown HUD panel asks now, the panel presented last first; false with none. */
	bool FindGamepadQuestion(FAcGamepadQuestion& Out) const;
	/** Panel's index in the stack (0 = bottom), or INDEX_NONE when it is not an open window. */
	int32 GetStackIndex(const UAcHudPanel* Panel) const;
	/**
	 * Bring the open, effectively shown window with this id to the front (ac_ui focus). It
	 * never takes keyboard focus. The z change lands on the next Slate tick.
	 */
	EAcUiActivateResult Activate(FName Id);
	/**
	 * #9506: Activate, for a gamepad's mark gone into the window: a dock host whose guest had no room beside it, and so
	 * lies over it, comes up over that guest too, until another window is brought up. Escape still closes the guest first.
	 */
	EAcUiActivateResult BringForward(FName Id);
	/**
	 * The raise hook's gate: a press raises a window that is stacked but not on top, is
	 * effectively shown, and was pressed on its frame or drag grip (bOnWindow). Pure.
	 */
	static bool ShouldRaiseOnPress(int32 StackIndex, int32 StackCount, bool bEffectivelyShown, bool bOnWindow);
	/**
	 * The raise hook, called first by UAcHudPanel::NativeOnPreviewMouseButtonDown: a press on
	 * an effectively shown window's frame or drag handle brings it to the front at once, so
	 * the press itself already lands on the raised window. It never consumes the press.
	 */
	void NotifyPointerDown(UAcHudPanel& Panel, const FVector2D& ScreenPosition);
	/**
	 * Restack the windows whose index changed since they were last placed (and only those),
	 * in place through their viewport host. Runs from FSlateApplication::OnPreTick, or at
	 * once inside a pointer-down; never from a widget's tick or paint. Returns how many
	 * windows moved.
	 */
	int32 ApplyStack();

	/**
	 * Close a window the way its close control and Escape do: its Close hook, or for a framed
	 * panel with no descriptor (a mod window) collapse it. Not gated (closing never is). False
	 * when the window has neither, or its owner could not act.
	 */
	bool CloseWindow(UAcHudPanel& Panel, FAcUiControlOutcome& OutOutcome);

	//~ Default placement (AcUiWindowManagerPlacement.cpp; ADR 0046 section 4)
	/**
	 * #2402: the HUD options the zones follow now (AcUiHudZones): the vitals' layout as the live Vitals panel applied
	 * it, so a session-only change (a tooling op) moves the column under it too, and (#2660) the experience bar's width
	 * share as the live bar applied it. Zoned panels, Edit HUD's home zones
	 * and the layout check read it; the default with no Vitals panel.
	 */
	const FAcUiHudZoneOptions& GetHudZoneOptions() const { return HudZoneOptions; }
	void SetHudZoneOptions(const FAcUiHudZoneOptions& Options) { HudZoneOptions = Options; }
	/** World's window manager's GetHudZoneOptions, or the default with none. */
	static FAcUiHudZoneOptions FindHudZoneOptions(const UWorld* World);
	/**
	 * The window zone: the centre band between the HUD columns (the player column top-left,
	 * the awareness column top-right), above the combat cluster, on the 24-unit margin grid,
	 * derived from the HUD zones (AcUiHudZones::ComputeWindowZone). Layout units. Pure.
	 */
	static FBox2D GetDefaultWindowZone(const FVector2D& ViewportUnits);
	/**
	 * The cascade step alone (ComputeCascadeTopLeft with no earlier windows): a window with no
	 * saved placement opens with its top edge on the window zone's top and centred across the
	 * zone, then 48 units down and right per cascade step (eight steps, then round again), clamped
	 * so the frame stays in the zone when it fits there, else inside the viewport's margins; one
	 * taller than the viewport has its top on the viewport's top, one wider is centred across it
	 * (#1921). The layout check projects a step with it. The frame's top-left in layout units. Pure.
	 */
	static FVector2D ComputeDefaultWindowTopLeft(const FVector2D& ViewportUnits, const FVector2D& FrameSize,
		int32 CascadeIndex);
	/**
	 * The cascade step placed against Earlier, the rects of the open windows at their default
	 * placement on earlier steps of the same round: the top edge at least a step (48 units) below
	 * every earlier top where the zone allows, so a window opened later never covers an earlier
	 * title bar whatever the sizes. Where the viewport has no room for that (a frame taller than the
	 * zone, as at UI Scale 1.25 and up on 16:9), the window goes right instead, at least a step past
	 * the left end of each earlier title bar its top would cover, leaving the zone for the
	 * viewport's margins if it must. Layout units. Pure.
	 */
	static FVector2D ComputeCascadeTopLeft(const FVector2D& ViewportUnits, const FVector2D& FrameSize,
		int32 CascadeIndex, TConstArrayView<FBox2D> Earlier);
	/**
	 * Where Panel's default placement on CascadeIndex lands in a viewport of ViewportUnits:
	 * ComputeCascadeTopLeft against the open default-placed windows on earlier steps, each placed
	 * the same way in step order. UAcHudPanel resolves a default placement with it.
	 */
	FVector2D ComputeWindowCascadeTopLeft(const UAcHudPanel& Panel, const FVector2D& ViewportUnits,
		const FVector2D& FrameSize, int32 CascadeIndex) const;
	/**
	 * #1856: the cascade's rule that a later window never covers an earlier one's title bar, for a dock
	 * guest that did not dock (no room) and opens over its host: when Guest covers the start of Host's title
	 * bar (its first cascade step across and down), Guest goes one step below Host's top, or with no room
	 * below, one step right of the title bar's left end. False when the title bar is clear, or when neither
	 * fits the viewport (overlap is accepted at a high UI Scale). Layout units. Pure.
	 */
	static bool ComputeHostTitleBarClearTopLeft(const FVector2D& ViewportUnits, const FBox2D& Host, const FBox2D& Guest,
		FVector2D& OutTopLeft);

	//~ Docking (AcUiWindowManagerDocking.cpp; ADR 0046 P3)
	/** A registered window that docks (a DockHost row), as ComputeDockedLayout takes it; false for any other id. */
	static bool DescribeDockGuest(FName Id, FAcUiDockGuestInput& OutGuest);
	/**
	 * Lay a host and its guests out: one guest per edge. Round by round, each guest not yet docked
	 * tries its next edge, in the order the guests opened, and takes the first rung that fits with
	 * the guests already docked:
	 * - Left, tops aligned (the guest no taller than the host, or its own minimum): both at their sizes in the window
	 *   zone; the guest narrower, down to its minimum; the pair over the player column; the pair
	 *   over both HUD columns (never the loot tray, never a saved host). A guest over a column takes
	 *   its own width when it fits, else fills the band down to its minimum.
	 * - Below, right edges aligned (a wider guest extends left, under a left guest): both at their
	 *   sizes; the guest shorter, down to its minimum; the host shorter, down to 480, with the guest
	 *   at its minimum. Never over the combat cluster, and never over the awareness column.
	 * A movable host is laid out with its guests as one group, centred where the host was and kept
	 * in the rung's band; a host the player placed (bHostFixed) is never moved or resized, and its
	 * guests take the room beside and under it (below it, the host-shrink rung is not tried). A guest
	 * with no rung left opens undocked, and is logged unless bQuiet. Pure otherwise.
	 */
	static FAcUiDockedLayout ComputeDockedLayout(const FAcUiDockInputs& Inputs);
	/** Id is a dock host: a registered window docks beside it (the Inventory). Pure over the registry. */
	static bool IsDockHost(FName Id);
	/** Id is a dock guest: a contextual window that docks beside its host. Pure over the registry. */
	static bool IsDockGuest(FName Id);
	/**
	 * ComputeDockedLayout's inputs for a group in a viewport of ViewportUnits: a fixed or anchored
	 * host's top-left is its anchor's place (AcUiLayoutCheck::ArrangeSavedAnchor), a movable one's
	 * its home step's default placement; the minimum sizes and edges come from the registry. Pure
	 * over the registry.
	 */
	static FAcUiDockInputs MakeDockInputs(const FAcUiDockGroupFacts& Facts, const FVector2D& ViewportUnits);

	//~ Docking at runtime (AcUiWindowManagerDockingRuntime.cpp; ADR 0046 P3-17a)
	/**
	 * Apply the dock transitions SyncWindow recorded since the last call: FAcUiDockHostState decides,
	 * and here the host's Open or Close hook runs (never inside a visibility delegate), guests the
	 * player's close left open are undocked where they are, and each group (the host, then its guests)
	 * is ordered together in the stack. The Slate pre-tick calls it before the restack; tests call it.
	 * Returns how many transitions it applied.
	 */
	int32 ApplyDocking();
#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: present Original View, where docking leaves the host as the player has it (#6481). */
	void SetOriginalViewPresentedForTesting(bool bPresented) { bOriginalViewPresentedForTesting = bPresented; }
#endif
	/**
	 * Where docking puts Panel this frame, on a canvas of Canvas layout units (UAcHudPanel::NativeTick
	 * asks before its own placement): a movable host or a docked guest of a group. False for any other
	 * window, a host the player placed (never moved or resized), and a guest that is not docked. The
	 * group is laid out once per change of its inputs (the viewport, the host's place and size, the
	 * guests and their sizes), which is also when the frames' seams are set.
	 */
	bool ResolveDockedPlacement(const UAcHudPanel& Panel, const FVector2D& Canvas, FAcUiDockPlacement& OutPlacement);
	/** Id's part in docking (ac_ui state, the layout check); false for a window that does not dock. */
	bool DescribeDock(FName Id, FAcUiDockReport& OutReport) const;
	/**
	 * The player placed Panel, so docking never moves or resizes it: a drag this session (a dock host's
	 * resize too), or a saved place in the profile. A contextual window's (a dock guest's) saved place
	 * counts only with `detached` (the player dragged it away from its host): an anchor without it, as
	 * in every entry written before docking, is kept but is not a placement. A window docking placed
	 * this session is not the player's, whatever its entry says (a re-dock), until the next profile push.
	 */
	bool IsPlacedByPlayer(const UAcHudPanel& Panel) const;

	//~ Detach and re-dock (AcUiWindowManagerDockingSnap.cpp; ADR 0046 P3-17b)
	/**
	 * Window Docking (Settings > Interface; off by default, as it confused players): on, a drag docks as below.
	 * Off, a drag never docks: a docked contextual window's title drag detaches it at once (no hold), no host
	 * edge is highlighted and a release never re-docks (FindDockSnap is false), and a dock host's drag or resize
	 * leaves its docked guests where they are as free windows (FreeDockGuestsInPlace). Opening is unchanged: a
	 * contextual window still opens docked beside the Inventory, and a saved layout loads as it would with docking on.
	 */
	bool IsDockingEnabled() const;
#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: Window Docking as given rather than the player's setting. */
	void SetDockingEnabledForTesting(bool bEnabled) { DockingEnabledForTesting = bEnabled; }
	/** Tests: Open Inventory When Looting as given rather than the player's setting (#8672). */
	void SetOpenInventoryWhenLootingForTesting(bool bOpen) { OpenInventoryWhenLootingForTesting = bOpen; }
#endif
	/**
	 * Docking off: HostId's player drag or resize began, so each guest docking places now stays where it is, at its
	 * own size, as a free window for the session (placed by the player, never saved), and the group breaks up.
	 */
	void FreeDockGuestsInPlace(FName HostId);
	/**
	 * Layout units: a contextual window is in reach of its host's edge while its near edge is within this
	 * of it (above or below, either side). One reach for all three: a docked window's title drag holds
	 * while in reach, detaches once pulled out of it, and a dragged one released in reach re-docks.
	 */
	static constexpr double DockReach = 40.0;
	/** In reach also needs the two to overlap along the edge by at least this share of the narrower one. */
	static constexpr double DockMinOverlap = 1.0 / 3.0;
	/**
	 * Guest (a contextual window being dragged by its title) at Frame on a canvas of Canvas units: where
	 * it would re-dock if released now. Its host is open, the ladder docks it (with the host's other
	 * guests) on an edge, and it is in reach of that edge on the host's frame as it is now: below, its top
	 * within DockReach of the host's bottom and the two overlapping across by DockMinOverlap of the
	 * narrower; on the left, its right edge within DockReach of the host's left and the two overlapping
	 * down by DockMinOverlap of the shorter. It then docks at its docked place, however it was lined up.
	 * False otherwise.
	 */
	bool FindDockSnap(const UAcHudPanel& Guest, const FBox2D& Frame, const FVector2D& Canvas, FAcUiDockSnap& OutSnap) const;
	/** Guest's drag moved: highlight the host edge a release would re-dock it to (FindDockSnap), else none. */
	bool UpdateDockSnapTarget(const UAcHudPanel& Guest, const FBox2D& Frame, const FVector2D& Canvas);
	/** No host edge is highlighted (the drag ended or was given up). */
	void ClearDockSnapTarget();
	/**
	 * Guest's drag was released at Frame: true when it re-docks (FindDockSnap). Its profile entry then
	 * keeps only its size, its anchor and `detached` dropped (the player's own re-dock; not recorded
	 * under a tooling scope), and the panel leaves its placement to docking.
	 */
	bool SnapDockGuest(const UAcHudPanel& Guest, const FBox2D& Frame, const FVector2D& Canvas);
	/** A contextual window's resize while docking places it (or while it is not the player's): its size only. */
	void RecordPanelSize(FName Id, const FVector2D& Size);

	//~ Window hooks
	/** Register (or replace) the hooks of the window with this id. */
	void RegisterWindowHooks(FName Id, FAcUiWindowHooks Hooks);
	const FAcUiWindowHooks* FindWindowHooks(FName Id) const;
	/**
	 * Call the hook a control decision names: CallOpen -> Open(INDEX_NONE), CallShowTab ->
	 * Open(Tab), CallClose -> Close, CallToggle -> Toggle. A successful open brings the window
	 * to the front even when it was already open. False when the window has no such hook or
	 * its owner could not act. Not gated: AcUiPanels::Control gates before calling.
	 */
	bool RunWindowHook(FName Id, EAcUiControlDecision Decision, int32 Tab, FAcUiControlOutcome& Outcome);

	//~ Escape (AcUiWindowManagerEscape.cpp)
	/** The window stack as Escape sees it, bottom first. */
	void DescribeEscapeWindows(TArray<FAcUiEscapeWindow>& OutWindowsBottomFirst) const;
	/**
	 * Run one window step (DismissMenus, ClaimDismiss, TextEntry, WindowDismiss or WindowClose); true
	 * when it consumed Escape. DismissMenus closes the open kit menu and every Slate menu. WindowDismiss dismisses the window's pending kit confirmations first, else
	 * asks its DismissForEscape. WindowClose on a window whose close an operation blocks
	 * (UAcHudPanel::GetCloseBlockingOperation) consumes the first Escape and has the window say
	 * why (UAcHudPanel::ShowCloseBlocked); the second on the same operation is consumed too, and
	 * sets bOutOpenSystemMenu: the caller opens the System Menu, so a stuck operation never leaves
	 * Escape dead (ADR 0046 section 7).
	 */
	bool RunEscapeWindowStep(const FAcUiEscapeStep& Step, UObject*& OutConsumer, bool* bOutOpenSystemMenu = nullptr);

	/**
	 * Escape steps 4a and 4b: the window holding the keyboard claim, and the window whose
	 * editable text holds keyboard focus (each only while it is stacked and effectively shown).
	 * An open kit menu (UAcUiContextMenu) also sets bMenusVisible: it closes before any window.
	 */
	void DescribeEscapeFocus(FAcUiEscapeInputs& Inputs) const;

	/** Close the open kit menu and every Slate menu (Escape's DismissMenus); false when none was open. */
	static bool DismissAllMenus();

	/**
	 * #3514: cancel the drag in flight when its operation belongs to World, which is ending. Its picture
	 * paints textures the world's teardown frees, and Slate keeps painting a drag's decorator past PIE;
	 * the cancel reaches the drag's owners while they are still up. False when no such drag was in flight.
	 */
	static bool CancelDragInWorld(const UWorld& World);

	//~ Keyboard claims (AcUiWindowManagerKeyboard.cpp; ADR 0046 section 6)
	/**
	 * The claim rule: a window may claim the keyboard only for a scope inside itself, while it
	 * is open and effectively shown, in-world, with no shell open, and while the player is not
	 * typing in editable text. Pure.
	 */
	static EAcUiKeyboardClaimRefusal EvaluateKeyboardClaim(const FAcUiKeyboardClaimFacts& Facts);
	/**
	 * A Confirmation claim: Panel's pending confirmation holds the keyboard through Scope, a
	 * focusable container around its prompt, which takes keyboard focus now, and Panel comes to
	 * the front. Enter reaches the scope, Escape reaches it before anything else (Escape step
	 * 4a), and every other key bubbles to the game. The claim lasts while keyboard focus is the
	 * scope or inside it (or in a shell opened over it). At most one claim is held; a new one
	 * replaces it. Refused (and no claim changes) unless EvaluateKeyboardClaim allows it for the
	 * live world and the live keyboard focus. A refusal for a passing reason
	 * (IsRetriedKeyboardClaimRefusal) keeps the request pending: the Slate pre-tick grants it
	 * once the reason clears (the player stops typing, the shell closes, ShowHUD comes back),
	 * unless the prompt ended first (ReleaseKeyboard), its window closed, its scope is gone, the
	 * player pressed another window, or a newer kept request replaced it (an outright refusal
	 * leaves it alone). At most one request is pending.
	 */
	EAcUiKeyboardClaimRefusal ClaimKeyboard(UAcHudPanel* Panel, UAcConfirmationFocusScope* Scope);
	/**
	 * ClaimKeyboard with the in-world and shell state given rather than read from the world
	 * (keyboard focus is still read from Slate).
	 */
	EAcUiKeyboardClaimRefusal ClaimKeyboardInState(UAcHudPanel* Panel, UAcConfirmationFocusScope* Scope,
		bool bInWorld, bool bShellOpen);
	/** TextEntryActive, ShellOpen and NotShown: a request refused for them stays pending. Pure. */
	static bool IsRetriedKeyboardClaimRefusal(EAcUiKeyboardClaimRefusal Refusal);
	/**
	 * The pending request's retry with the in-world and shell state given (HandleSlatePreTick
	 * calls it every frame through RetryKeyboardClaimRequest, reading them live): granted when
	 * the claim rule now allows it, dropped when the window closed (NotOpen) or the scope left it
	 * (NoScope), and otherwise left waiting. True when granted.
	 */
	bool RetryKeyboardClaimRequestInState(bool bInWorld, bool bShellOpen);
	/** The scope of Panel's pending (refused, not yet granted) request, or null. */
	UAcConfirmationFocusScope* GetKeyboardClaimRequestScope(const UAcHudPanel* Panel) const;
	/**
	 * The explicit release (the prompt was confirmed, cancelled, dismissed by Escape, or its
	 * window closed): drops Panel's pending request, clears Panel's claim and, when keyboard
	 * focus is inside Panel, returns it to the game viewport. True when there was a request or
	 * a claim to end. A claim that ended automatically is never requested again. The automatic
	 * releases (hidden, ShowHUD off, a press on another panel, focus moved outside the owner)
	 * clear the record only and never set focus: a nested focus change inside the user's own
	 * would abort theirs.
	 */
	bool ReleaseKeyboard(UAcHudPanel* Panel);
	/**
	 * ReleaseKeyboard for one prompt: Panel's pending request only when it is for Scope, and
	 * Panel's claim only when it is held for Scope, so a prompt ending never ends another
	 * prompt's claim or request in the same window. True when it released either.
	 */
	bool ReleaseKeyboardScope(UAcHudPanel* Panel, const UAcConfirmationFocusScope* Scope);
	/**
	 * Automation tests: decide claims (ClaimKeyboard and the pending retry) with this in-world and
	 * shell state rather than the live world's, which a test world never is.
	 */
	void SetKeyboardClaimStateOverride(bool bInWorld, bool bShellOpen);
	void ClearKeyboardClaimStateOverride();
	/** The window holding a live claim (open and effectively shown), or null. */
	UAcHudPanel* GetKeyboardClaimOwner() const;
	UAcConfirmationFocusScope* GetKeyboardClaimScope() const;
	/**
	 * Focused is the live claim's scope or inside it: the P0 focus policy keeps the keyboard
	 * there. Focus elsewhere in the owner window (a button pressed beside the prompt) is not.
	 */
	bool IsInsideKeyboardClaimScope(const TSharedPtr<SWidget>& Focused) const;

	//~ The ui.window_search action (Ctrl+F by default)
	/** The topmost effectively shown window that has a search field; INDEX_NONE without one. Pure. */
	static int32 ResolveSearchWindow(TConstArrayView<FAcUiSearchCandidate> WindowsBottomFirst);
	/** Focus the search field of the topmost open window that has one; its id, or none. */
	FName FocusTopmostSearchField();

	//~ Layout profiles (AcUiWindowManagerProfiles.cpp; ADR 0046 section 5)
	FAcLayoutProfileStore& GetLayoutProfiles() { return LayoutProfiles; }
	const FAcLayoutProfileStore& GetLayoutProfiles() const { return LayoutProfiles; }
	/**
	 * Activate Gid's profile (flushing the previous one) and, when the generation moved, push
	 * every presented panel's placement (PushLayoutProfile). TickDomain calls it on the first
	 * in-world frame with a nonzero GID and on every GID change.
	 */
	void ActivateLayoutProfile(const FAcLocalAccountScope& Scope, uint32 Gid);
	/**
	 * Geometry-free ApplyLayoutEntry on every presented panel, open or closed, so a window closed
	 * across a character switch never shows a frame at the old place. Returns how many.
	 */
	int32 PushLayoutProfile();
	/**
	 * Broadcast at the end of every PushLayoutProfile, synchronously: a push from a profile
	 * action runs during Slate input, after the domains ticked, so Chat follows Chat.Combat's
	 * detached flag here rather than a frame late.
	 */
	FAcOnLayoutProfilePushed& OnLayoutProfilePushed() { return LayoutProfilePushed; }
	/** The layout-profile generation: bumped by activation, reset, revert and copy. */
	int32 GetLayoutGeneration() const { return LayoutProfiles.GetGeneration(); }
	/**
	 * A drag or resize commit of the panel with this id (UAcHudPanel::PersistLayout); bDetached also
	 * saves it `detached` (a contextual window dragged away from its host, ADR 0046 P3). Not recorded
	 * while a tooling op runs (FAcUiToolingLayoutScope).
	 */
	void RecordPanelPlacement(FName Id, const FVector2D& Anchor, const FVector2D* Size, bool bDetached = false);
	/**
	 * ADR 0046 P5-2: a HUD element dropped on its home zone in Edit HUD follows its zone again (its saved
	 * `anchor` dropped, its size kept; FAcLayoutProfileStore::ReturnPanelHome). Not recorded while a tooling
	 * op runs (FAcUiToolingLayoutScope).
	 */
	void RecordPanelHome(FName Id);
	/** A chat tab's (`Chat.<tab id>`) detached state in the active profile. */
	bool IsPanelDetached(FName Id) const;
	/** A chat tab's tear-off or reattach; not recorded while a tooling op runs (FAcUiToolingLayoutScope). */
	void RecordPanelDetached(FName Id, bool bDetached);
	/** The active profile's chat tabs, in strip order. False (OutTabs empty): the default tabs. */
	bool GetChatTabs(TArray<FAcLayoutChatTab>& OutTabs) const;
	/** The player's edit of the chat tabs; not recorded while a tooling op runs (FAcUiToolingLayoutScope). */
	void RecordChatTabs(TConstArrayView<FAcLayoutChatTab> Tabs);
	/** #2190: the active profile's pinned effects, in pin order. False (OutPins empty): none recorded. */
	bool GetEffectPins(TArray<FAcLayoutEffectPin>& OutPins) const;
	/** #2190: the player's pin or unpin; not recorded while a tooling op runs (FAcUiToolingLayoutScope). */
	void RecordEffectPins(TConstArrayView<FAcLayoutEffectPin> Pins);
	/** The active profile's Spellbook filters: the schools and levels the player hid. False (both empty): none. */
	bool GetSpellFilters(TArray<int32>& OutHiddenSchools, TArray<int32>& OutHiddenLevels) const;
	/** The player's Spellbook filter change; not recorded while a tooling op runs (FAcUiToolingLayoutScope). */
	void RecordSpellFilters(TConstArrayView<int32> HiddenSchools, TConstArrayView<int32> HiddenLevels);
	/** #9857: the active profile's Spellbook target filter (All when absent, inactive, or unreadable). */
	EAcSpellTargetFilter GetSpellTargetFilter() const;
	/** #9857: the player's Spellbook target filter change; not recorded while a tooling op runs. */
	void RecordSpellTargetFilter(EAcSpellTargetFilter Filter);
	/** #7752: a panel entry's option string (`panels.<Id>.options.<Key>`). False when absent or not a string. */
	bool GetPanelOption(FName Id, const FString& Key, FString& OutValue) const;
	/** #7752: record a panel option (empty Value removes it); not recorded while a tooling op runs. */
	void RecordPanelOption(FName Id, const FString& Key, const FString& Value);
	/** #2590: the active character's spell bar mode (the `ActionBar` entry's `spellBarMode`); Single when inactive. */
	EAcSpellBarMode GetSpellBarMode() const;
	/**
	 * #2590: the player's choice of spell bar mode, recorded at once in the character's profile (Settings asks first for
	 * Split), as a layout profile action is. False when there is no profile in the world.
	 */
	bool RecordSpellBarMode(EAcSpellBarMode Mode);
	/**
	 * #2590: the split spell bar windows' panel ids (`ActionBar.<n>`) in Split mode, in strip order: each tab with no
	 * `window` whose `ActionBar.<tab>` entry is `detached` is a window's main tab, as Chat's tabs are. Empty in Single.
	 */
	TArray<FName> GetSpellBarWindowIds() const;
	/**
	 * #2590: the player's arrangement of the spell tabs into split windows (the `ActionBar` entry's `spellTabs`); not
	 * recorded while a tooling op runs (FAcUiToolingLayoutScope), as a chat tab edit is not.
	 */
	void RecordSpellTabs(TConstArrayView<FAcLayoutSpellTab> Tabs);
	/**
	 * A removed chat tab's `Chat.<id>` entry leaves the character file; not recorded while a tooling
	 * op runs (FAcUiToolingLayoutScope).
	 */
	void RecordPanelRemoved(FName Id);
	/**
	 * Run a profile action on the character in the world and push the result. False, with a
	 * player-facing OutMessage, out of world ("Enter the world to reset this character's
	 * layout.") or when the store refused. A copy's SourceAccountToken names another account on this machine (#8052;
	 * empty: this one).
	 */
	bool RunLayoutProfileAction(EAcLayoutProfileAction Action, uint32 SourceGid, FString& OutMessage,
		const FString& SourceAccountToken = FString());
	/** A profile action can run now: a character's profile is active and the bridge is in the world. */
	bool CanRunLayoutProfileAction() const;
	/**
	 * ADR 0046 tooling (ac_ui profile op=readonly): the layout profile writes nothing until this is
	 * turned off or play ends (Deinitialize), in or out of world (FAcLayoutProfileStore::
	 * SetSessionReadOnly). Turning it off reads the profile files again and pushes them, so the
	 * panels go back to the player's saved layout.
	 */
	/** False when the store refuses to go read-only (FAcLayoutProfileStore::SetSessionReadOnly). */
	bool SetLayoutSessionReadOnly(bool bReadOnly);

	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float DeltaSeconds) override;
	virtual void OnBridgeLost() override;

private:
	/** Activation, debounced writes and flushes, from TickDomain. */
	void TickLayoutProfile(const FAcFrameContextV2& Ctx);
	/** #3698: the player's screenshot key: the game viewport with its UI, saved under Saved/Screenshots. */
	void TakePlayerScreenshot();
	/**
	 * Whether a focus change keeps the claim: the new focus is the scope or inside it, or a
	 * shell (System Menu, Settings) is open or takes the focus -- opening a shell does not
	 * release, and closing it restores focus to the scope.
	 */
	bool KeepsKeyboardClaimOnFocus(const FWidgetPath& NewFocusedWidgetPath,
		const TSharedPtr<SWidget>& NewFocusedWidget) const;
	/** The in-world and shell state a claim by Panel is decided with, read live. */
	void ReadKeyboardClaimState(const UAcHudPanel* Panel, bool& bOutInWorld, bool& bOutShellOpen) const;
	FAcUiKeyboardClaimFacts GatherKeyboardClaimFacts(const UAcHudPanel* Panel, const UAcConfirmationFocusScope* Scope,
		bool bInWorld, bool bShellOpen) const;
	/** Record the claim (dropping any pending request), raise Panel and focus Scope. */
	void GrantKeyboardClaim(UAcHudPanel& Panel, UAcConfirmationFocusScope& Scope, const TCHAR* How);
	/** Forget the pending request; logged with Reason unless it is null. */
	void DropKeyboardClaimRequest(const TCHAR* Reason);
	/**
	 * A press on Panel (NotifyPointerDown): ends another window's claim, and drops another
	 * window's pending request unless keyboard focus is already inside Panel.
	 */
	void NoteKeyboardClaimPress(const UAcHudPanel& Panel);
	/** The pre-tick retry of the pending request, with the live state. */
	void RetryKeyboardClaimRequest();
	/** The explicit end of Panel's held claim: clear the record, and focus goes back to the game if it was inside Panel. */
	void EndHeldKeyboardClaim(UAcHudPanel& Panel);
	/** The automatic release: clear the claim record, never touching keyboard focus. */
	void ClearKeyboardClaim(const TCHAR* Reason);
	/** Clear a claim whose owner closed, left the viewport, or is hidden by ShowHUD. */
	void ValidateKeyboardClaim();
	void HandleClaimFocusChanging(const FFocusEvent& FocusEvent, const FWeakWidgetPath& OldFocusedWidgetPath,
		const TSharedPtr<SWidget>& OldFocusedWidget, const FWidgetPath& NewFocusedWidgetPath,
		const TSharedPtr<SWidget>& NewFocusedWidget);
	/** The stacked, effectively shown window whose editable text holds keyboard focus. */
	UAcHudPanel* FindTextEntryWindow() const;
	/**
	 * The WindowClose step of a window whose close an operation blocks: the first Escape says why,
	 * the second on the same operation asks for the System Menu. False when nothing blocks it.
	 */
	bool RunBlockedCloseStep(UAcHudPanel& Panel, bool* bOutOpenSystemMenu);
	/** Join or leave the stack after Panel was shown or hidden. */
	void SyncWindow(UAcHudPanel* Panel);
	/**
	 * A window in the WindowBand zone with no saved placement (no profile entry, nothing this
	 * session) takes the default placement, cascaded by CascadeIndex; so does one still at its
	 * default placement on a step another open window now holds. The profile is not written.
	 */
	void PlaceWindowIfUnplaced(UAcHudPanel& Panel, int32 CascadeIndex);
	/**
	 * The cascade step for a window opening now: the one after the highest step a stacked
	 * window other than Except holds (its default placement, or one about to be resolved), so a
	 * window never opens on a step an open window uses nor over an open window's title bar;
	 * past the cascade's eight steps, the first one free.
	 */
	int32 FindFreeCascadeStep(const UAcHudPanel* Except) const;
	/** The steps the open stacked windows Skip does not name hold (their default placement's, or a docked group's home). */
	void CollectHeldCascadeSteps(TSet<int32>& OutHeld, TFunctionRef<bool(const UAcHudPanel&)> Skip) const;
	/** FindFreeCascadeStep's rule over the steps the open windows hold. */
	static int32 NextFreeCascadeStep(const TSet<int32>& Held);
	/**
	 * The one cascade step Panel holds: a dock host's home while docking places it (its default
	 * step may be stale until its tick), else its default placement's; INDEX_NONE for neither.
	 */
	int32 GetHeldCascadeStep(const UAcHudPanel& Panel) const;
	/** An open window other than Except is at (or about to take) its default placement on Step. */
	bool IsCascadeStepHeld(int32 Step, const UAcHudPanel* Except) const;
	void HandlePanelVisibilityChanged(ESlateVisibility Visibility, TWeakObjectPtr<UAcHudPanel> Panel);
	void HandleSlatePreTick(float DeltaTime);
	/** Drop stack entries that were destroyed or left the viewport; true when any did. */
	bool PruneStack();
	UAcHudPanel* FindStackedWindow(FName Id) const;
	/** Bring Panel to the front; a docked group comes with it, the host first and Panel last. */
	void MoveToTop(UAcHudPanel& Panel);

	//~ Docking at runtime (AcUiWindowManagerDockingRuntime.cpp)
	/**
	 * Record a dock host's or guest's open or close for the next ApplyDocking. True when a window
	 * that opened is docking's to place (a guest, or a host docking opens or that has guests to
	 * dock), so it takes no cascade step.
	 */
	bool QueueDockTransition(const UAcHudPanel& Panel, bool bOpened);
	/** The presented panel with this id, open or not, or null. */
	UAcHudPanel* FindPresentedPanel(FName Id) const;
	/** One host's pending transitions, its group and its stack order. */
	int32 ApplyDockHost(FName HostId, FAcUiDockRuntime& Dock);
	/**
	 * The group's facts from its live windows, with State's guests (the pending transitions applied, for
	 * a resolve); Joining, a guest being dragged back, counts as unplaced (FindDockSnap).
	 */
	FAcUiDockGroupFacts BuildDockGroupFacts(FName HostId, const FAcUiDockRuntime& Dock,
		const FAcUiDockHostState& State, const UAcHudPanel* Joining = nullptr) const;
	/** Lay the group out for Canvas unless its inputs are unchanged; set the seams on a change. */
	void UpdateDockLayout(FName HostId, FAcUiDockRuntime& Dock, const FAcUiDockHostState& State, const FVector2D& Canvas);
	/** The frames' seams and the pointer slack along them, from the group's layout (none when it breaks up). */
	void ApplyDockSeams(FAcUiDockRuntime& Dock, bool bClear);
	/** The host was brought forward, and a guest of its group is not docked beside it. */
	static bool IsHostInFront(const FAcUiDockRuntime& Dock);
	/** Panel's group: the host, then its grouped guests in stack order. False outside a group. */
	bool FindDockGroup(const UAcHudPanel& Panel, TArray<UAcHudPanel*>& OutGroup) const;
	/**
	 * The cascade step a movable dock host holds (its group's home) while its group lasts and after
	 * it while docking left it in place, or INDEX_NONE.
	 */
	int32 FindDockHomeStep(const UAcHudPanel& Panel) const;

	TMap<FName, FAcUiDockRuntime> Docks;
	/** A host's hook runs for docking now: its SyncWindow records no player transition. */
	bool bDockDrivingHost = false;
	/** Original View is presented: docking neither opens nor closes a host (#6481). */
	bool IsOriginalViewPresented() const;
	/**
	 * #8672: whether these openers may open their host. With Open Inventory When Looting off the loot window
	 * (ExternalContainer) opens no Inventory; another opener among them (a Vendor, a Trade) still does.
	 */
	bool DoGuestsOpenHost(const TArray<FName>& Openers) const;
#if WITH_DEV_AUTOMATION_TESTS
	bool bOriginalViewPresentedForTesting = false;
	TOptional<bool> DockingEnabledForTesting;
	TOptional<bool> OpenInventoryWhenLootingForTesting;
#endif
	/** The host frame showing the re-dock edge for a dragged guest (UpdateDockSnapTarget), and that guest. */
	TWeakObjectPtr<UAcUiWindowFrame> DockSnapFrame;
	TWeakObjectPtr<const UAcHudPanel> DockSnapGuest;
	FName DockSnapHost = NAME_None;
	EAcUiDockEdge DockSnapEdge = EAcUiDockEdge::None;

	TArray<TWeakObjectPtr<UAcHudPanel>> PresentedPanels;
	/** The open windows, bottom first. */
	TArray<TWeakObjectPtr<UAcHudPanel>> WindowStack;
	TMap<FName, FAcUiWindowHooks> WindowHooks;
	FDelegateHandle PreTickHandle;
	/** The stack changed and a restack is due on the next Slate pre-tick. */
	bool bStackDirty = false;
	/** Mod extensions presented so far into the shared mod band (for the one-time tie log). */
	int32 ModBandCount = 0;

	TWeakObjectPtr<UAcBridgeSubsystem> Bridge;
	/** The Confirmation claim record: its window and the scope that holds the keyboard. */
	TWeakObjectPtr<UAcHudPanel> ClaimOwner;
	TWeakObjectPtr<UAcConfirmationFocusScope> ClaimScope;
	bool bKeyboardClaimed = false;
	/** The pending request: a claim refused for a passing reason, retried by the pre-tick. */
	TWeakObjectPtr<UAcHudPanel> RequestPanel;
	TWeakObjectPtr<UAcConfirmationFocusScope> RequestScope;
	bool bClaimRequestPending = false;
	FDelegateHandle ClaimFocusChangingHandle;
	/** SetKeyboardClaimStateOverride: claims read this state, not the live world's. */
	bool bClaimStateOverridden = false;
	bool bOverrideInWorld = false;
	bool bOverrideShellOpen = false;

	/** The last Escape a blocked close consumed: its window and operation (a second opens the System Menu). */
	TWeakObjectPtr<UAcHudPanel> BlockedCloseWindow;
	uint64 BlockedCloseOperation = 0;

	FAcLayoutProfileStore LayoutProfiles;
	FAcUiHudZoneOptions HudZoneOptions;
	int32 PushedLayoutGeneration = INDEX_NONE;
	FAcOnLayoutProfilePushed LayoutProfilePushed;
};
