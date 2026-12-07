#pragma once

#include "AcUiEscape.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Layout/SlateRect.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FJsonObject;
class UAcHudPanel;
class UObject;
class UUserWidget;
class UWorld;

/**
 * ADR 0046 P1 tooling: the native panel registry seed. It names every first-party surface
 * by its stable panel id and reads its live state (open, visible, rect, z-order, Escape
 * order, keyboard focus) for agents and harnesses. It is read-only discovery over the
 * panels the domains already create; the P2 window manager absorbs the descriptor table
 * and becomes the owner.
 */

/** ADR 0046 section 1's four tiers. */
enum class EAcUiTier : uint8
{
	Hud,
	Window,
	Contextual,
	Shell,
};

/**
 * ADR 0046 section 4: where a panel sits by default, on the shared margin grid at 16:9. The
 * window manager places a window with no saved placement in WindowBand (default placement).
 */
enum class EAcUiZone : uint8
{
	/** Not placed on the HUD grid (the shells). */
	None,
	/** Top-left: vitals and the player's own state. */
	PlayerColumn,
	/** Top-right: the radar, and the target frame directly beneath it. */
	AwarenessColumn,
	/** The centre band between the two columns: windows cascade here when they first open. */
	WindowBand,
	/**
	 * Contextual windows (vendor, container, salvage, housing): docking places them beside the
	 * Inventory (ADR 0046 P3), not the cascade; one that cannot dock opens where it was authored.
	 */
	BesideInventory,
	/** Sized from the viewport and centred on it by the panel itself (the Map). */
	ViewportCentre,
	/** Bottom-left: chat. */
	ChatCorner,
	/** Bottom-centre: the action bar and jump meter. */
	CombatCluster,
	/** Top-centre: the game's messages (F6b; ADR 0046 s4), above windows; never placed. */
	Notifications,
	/**
	 * Bottom-right, above the menu bar: the world tooltip (#2209). It places itself there (or beside
	 * the pointer) every frame and takes no HUD layout.
	 */
	WorldTooltip,
	/**
	 * Bottom-right: the menu bar (ADR 0046 P4-7, #2225), and the item shortcuts over it (the user's call of 2026-11-16),
	 * under the world tooltip's zone.
	 */
	MenuBar,
};

/** ADR 0046 P3: the edge of its host (the Inventory) a contextual window docks on. */
enum class EAcUiDockEdge : uint8
{
	None,
	/** Left of the host, tops aligned. */
	Left,
	/** Under the host, right edges aligned. */
	Below,
};

/**
 * ADR 0046 P3 docking: the rung of the docking ladder a guest docked on (ComputeDockedLayout). Each
 * edge tries its rungs in this order; every shrink lasts this session only.
 */
enum class EAcUiDockRung : uint8
{
	/** Not docked. */
	None,
	/** The pair at their own sizes, in the window zone. */
	Defaults,
	/** The guest shrunk to fit the window zone: narrower on the left, shorter below. */
	GuestShrunk,
	/** Left: the pair spills over the player column. */
	OverPlayerColumn,
	/** Left: the pair spills over both HUD columns (never the loot tray, never a saved host). */
	OverBothColumns,
	/**
	 * Below: the host shrinks in height, toward 480, to make room under it. Only a host the player
	 * has not placed: a saved host is never moved or resized, not even for the session.
	 */
	HostShrunk,
};

/** Why a guest opens undocked. */
enum class EAcUiUndockReason : uint8
{
	None,
	/** No rung of any of its edges fits. */
	NoRoom,
	/** Another guest holds an edge it docks on (one guest per edge). */
	EdgeHeld,
	/** The player closed the host: the guest stays open where it was until the host opens again. */
	HostClosed,
	/** The player placed the guest (a saved place, or a drag this session): docking never moves it. */
	PlayerPlaced,
};

/** What an agent may ask of a panel. */
enum class EAcUiPanelControl : uint8
{
	OpenClose,
	ToggleOnly,
	CloseOnly,
	ReadOnly,
};

/** Where keyboard focus sits, as the ADR 0046 focus policy sees it. */
enum class EAcUiFocusKind : uint8
{
	None,
	GameViewport,
	Panel,
	TextEntry,
	Shell,
	OutsideGame,
};

enum class EAcUiPresentation : uint8
{
	None,
	InWorld,
	PreWorld,
};

struct FAcUiPanelDescriptor
{
	FName Id = NAME_None;
	EAcUiTier Tier = EAcUiTier::Hud;
	EAcUiZone DefaultZone = EAcUiZone::None;
	EAcUiPanelControl Control = EAcUiPanelControl::ReadOnly;
	/** AcInputActionCatalog id of the key that toggles the panel, or none. */
	FName ToggleAction = NAME_None;
	/** The panel shows text the server authored (chat), so a leaked-id check skips it. */
	bool bServerAuthoredText = false;
	/**
	 * The panel exists only after the player drags it out of another window (the Combat chat
	 * tab); no tool can create it, so a missing one is not something an agent can open.
	 */
	bool bRequiresPlayerDetach = false;
	/**
	 * ADR 0046 P3: the window's outer frame size in layout units as it first opens, and the
	 * smallest its resize grip allows (zero: the row gives none). A window on the kit reads
	 * both from here (Magic); the others' rows record today's sizes until their own UX pass.
	 */
	FVector2D DefaultSize = FVector2D::ZeroVector;
	FVector2D MinSize = FVector2D::ZeroVector;
	/** ADR 0046 P3 docking: the window this one docks beside (the Inventory), or none. */
	FName DockHost = NAME_None;
	/** The host's edges it docks on, first choice first (UAcUiWindowManager::ComputeDockedLayout). */
	TArray<EAcUiDockEdge, TInlineAllocator<2>> DockEdges;
	/**
	 * Opened in the middle of a fight (the loot tray): docked, it never spills over the awareness
	 * column, where the target frame is.
	 */
	bool bCombatContext = false;
};

struct FAcUiFocusReport
{
	EAcUiFocusKind Kind = EAcUiFocusKind::None;
	/** The surface that holds focus (Panel, TextEntry, Shell), or none. */
	FName PanelId = NAME_None;
	bool bApplicationInactive = false;
	bool bGameplaySuppressed = false;
};

struct FAcUiPanelState
{
	FName Id = NAME_None;
	FString ClassName;
	/** False for a live panel that has no descriptor (a UI mod); it then has no tier. */
	bool bRegistered = false;
	EAcUiTier Tier = EAcUiTier::Hud;
	EAcUiZone DefaultZone = EAcUiZone::None;
	EAcUiPanelControl Control = EAcUiPanelControl::ReadOnly;
	FName ToggleAction = NAME_None;
	FString KeyHint;
	bool bPresent = false;
	bool bOpen = false;
	bool bVisible = false;
	bool bHasRect = false;
	/** Slate absolute (desktop, physical pixels). Internal; used by capture, never serialized. */
	FSlateRect AbsoluteRect = FSlateRect();
	/** Integer pixels relative to the game viewport's top-left. */
	FIntRect RectPx = FIntRect();
	/** Layout units: the space the panels' canvas slots are authored in. */
	FBox2D RectUnits = FBox2D(ForceInit);
	int32 ZOrder = INDEX_NONE;
	/** Position in the Escape stack (0 = consumed first), or INDEX_NONE. */
	int32 EscapeIndex = INDEX_NONE;
	/** An open window's place in the window stack (0 = bottom), or INDEX_NONE. */
	int32 StackIndex = INDEX_NONE;
	/** Where the panel's placement comes from: character, account or game; none without a profile. */
	FName LayoutSource = NAME_None;
	bool bKeyboardFocus = false;
	/** A shell, or the window holding the Confirmation keyboard claim. */
	bool bKeepsKeyboardFocus = false;
	bool bMovableAlways = false;
	bool bResizable = false;
	/** A resizable panel's authored size (layout units), which ac.HudLayoutReset restores. */
	bool bHasDefaultSize = false;
	FVector2D DefaultSizeUnits = FVector2D::ZeroVector;
	bool bInteractionActive = false;
	/** Edit HUD (ADR 0046 P5-2): the HUD element overlaps another shown one and draws the warning outline. */
	bool bEditHudOverlap = false;
	/**
	 * A HUD element's look (ADR 0046 P5-3): the profile hides it (collapsed outside Edit HUD, a faint placeholder
	 * in it), and the scale and opacity it paints at. Null in JSON for a panel that takes none.
	 */
	bool bTakesElementAppearance = false;
	bool bElementHidden = false;
	double ElementScale = 1.0;
	double ElementOpacity = 1.0;
	/** #2402: each option the element offers, by key, and the value of its applied choice (`element_options`). */
	TArray<TPair<FString, FString>> ElementOptions;
	/**
	 * ADR 0046 P3 docking, from the window manager (UAcUiWindowManager::DescribeDock): a guest's host
	 * (whether or not it is docked), and whether it is docked, on which edge and rung, or why not
	 * while it is open; a host's open guests, and whether a guest opened it (it closes with them).
	 */
	bool bDocked = false;
	FName DockHost = NAME_None;
	EAcUiDockEdge DockEdge = EAcUiDockEdge::None;
	EAcUiDockRung DockRung = EAcUiDockRung::None;
	EAcUiUndockReason UndockReason = EAcUiUndockReason::None;
	TArray<FName> DockGuests;
	bool bOpenedByDocking = false;
	/** A host: the edge a guest being dragged would re-dock to if released now (highlighted), or None. */
	EAcUiDockEdge DockTarget = EAcUiDockEdge::None;
	TWeakObjectPtr<UUserWidget> Surface;
};

/** ADR 0046 section 5: the active layout profile, as ac_ui state reports it. */
struct FAcUiProfileReport
{
	bool bActive = false;
	/** character (its own file), account (the account default only) or game. */
	FName Source = NAME_None;
	uint32 Gid = 0u;
	int32 Generation = 0;
	bool bWritable = false;
	/** The account scope token; empty for a read-only scope. */
	FString Account;
};

struct FAcUiSnapshot
{
	EAcUiPresentation Presentation = EAcUiPresentation::None;
	FIntPoint ViewportPx = FIntPoint::ZeroValue;
	FVector2D ViewportUnits = FVector2D::ZeroVector;
	/**
	 * The game viewport has a size and a laid-out widget host. False while the editor is
	 * minimized: nothing is laid out or drawn, so rects are null and captures cannot run.
	 */
	bool bViewportDrawing = false;
	bool bLayoutUnlocked = false;
	FAcUiFocusReport KeyboardFocus;
	/** Panel ids in the order Escape tries them, first consumer at [0]. */
	TArray<FName> EscapeStack;
	/**
	 * What the last Escape did: a panel id, SystemMenu(handled), SystemMenu(opened), or
	 * none (no Escape yet, or the System Menu could not open).
	 */
	FName LastEscapeConsumer = NAME_None;
	/** The window holding the Confirmation keyboard claim (ADR 0046 section 6), or none. */
	FName KeyboardClaim = NAME_None;
	FAcUiProfileReport Profile;
	/** One record per descriptor, then any unregistered live panels. */
	TArray<FAcUiPanelState> Panels;
};

/** What an agent asks of a panel. */
enum class EAcUiPanelOp : uint8
{
	Open,
	Close,
	Toggle,
};

/** Which owner function a control request resolves to. */
enum class EAcUiControlDecision : uint8
{
	/** Nothing to call: the panel is already in the requested state, or the request is refused. */
	None,
	CallOpen,
	CallClose,
	CallToggle,
	/** Open on a tab (the owner's show-tab function), whether or not the window is open. */
	CallShowTab,
};

enum class EAcUiControlResult : uint8
{
	Opened,
	Closed,
	AlreadyOpen,
	AlreadyClosed,
	/** A server operation was submitted; the open state follows the server. */
	Requested,
	Refused,
};

enum class EAcUiControlRefusal : uint8
{
	None,
	NotInWorld,
	ShellOpen,
	PresentationNotAllowed,
	RequiresContext,
	ReadOnly,
	Unavailable,
};

struct FAcUiControlResolution
{
	EAcUiControlDecision Decision = EAcUiControlDecision::None;
	EAcUiControlResult Result = EAcUiControlResult::Refused;
	EAcUiControlRefusal Refusal = EAcUiControlRefusal::None;
};

/** The state an opening request is gated on. */
struct FAcUiGateInputs
{
	EAcUiTier Tier = EAcUiTier::Hud;
	bool bInWorld = false;
	/** The System Menu (or its Settings page) is open. */
	bool bShellOpen = false;
	/** UMattekarMapSubsystem::IsPresentationAllowed (false in Original View exclusive). */
	bool bPresentationAllowed = true;
	/** Original View hosts retail's UI (#5387): only a panel whose retail window it hosts may open. */
	bool bRetailUiHosted = false;
	/** The panel's retail window stands on the retail UI host (UAcRetailUiDomain::HostsPanel). */
	bool bHasRetailWindow = false;
};

struct FAcUiControlOutcome
{
	FAcUiControlResolution Resolution;
	/** The owner function that was called, or empty when none was. */
	FString Via;
	/** For a request that only submits a server operation: whether the submit was accepted. */
	bool bHasSubmitted = false;
	bool bSubmitted = false;
	/**
	 * Not submitted because an earlier request of the same owner is still waiting for the
	 * server (a second ExternalContainer close before the first is answered).
	 */
	bool bRequestPending = false;
};

struct FAcUiEscapeOutcome
{
	/** HandleEscape's return: something consumed the key. */
	bool bHandled = false;
	/** A panel id, SystemMenu(handled), SystemMenu(opened), or none. */
	FName Consumer = NAME_None;
	TArray<FName> StackBefore;
	TArray<FName> StackAfter;
};

namespace AcUiPanels
{
	/** ADR 0046 P5: the Edit HUD toolbar's stable panel id (UAcEditHudDomain). */
	inline const FName EditHudPanelId(TEXT("EditHud"));

	ACBRIDGE_API TConstArrayView<FAcUiPanelDescriptor> GetDescriptors();
	/**
	 * ADR 0046 section 9: the name a player reads for a HUD element (Edit HUD's handle on it), never its
	 * panel id: "Vitals", "Item shortcuts", "Chat window" for a chat tab's window, "Interface mod" for a
	 * panel no descriptor names.
	 */
	ACBRIDGE_API FText GetDisplayName(FName Id);
	/**
	 * The descriptor of Id: a listed row, or for a chat tab dragged out of the strip (`Chat.<tab id>`,
	 * IsChatTabPanelId) the shared chat-tab row (a read-only HUD element of server-authored text in
	 * the chat corner that only a player's drag creates), or for a split spell bar window (`ActionBar.<n>`,
	 * IsSpellBarWindowPanelId) the shared spell bar window row (a read-only HUD element in the combat cluster that
	 * only a player's drag creates, #2590). Null for anything else.
	 */
	ACBRIDGE_API const FAcUiPanelDescriptor* FindDescriptor(FName Id);
	/** Id is one of GetDescriptors' rows (a player's chat tab window, Chat.t..., is not). */
	ACBRIDGE_API bool IsListedPanelId(FName Id);
	/** `Chat.` and a valid chat tab id (ADR 0046 P3): a chat tab's own window, Chat.Combat included. */
	ACBRIDGE_API bool IsChatTabPanelId(FName Id);
	/**
	 * `ActionBar.<n>`, n in 1-8 (#2590): a split spell bar window, whose main tab is retail's tab n. It exists only in
	 * Split mode, once the player drags a spell tab off the bar.
	 */
	ACBRIDGE_API bool IsSpellBarWindowPanelId(FName Id);

	/**
	 * Every UAcHudPanel of this world that is added to the game viewport, shown or hidden.
	 * The first instance per id wins, so a removed window awaiting GC is never reported.
	 */
	ACBRIDGE_API void ForEachLivePanel(UWorld& World, TFunctionRef<void(UAcHudPanel&)> Visitor);
	/** The live widget for a panel id (HUD panel or shell), or null. */
	ACBRIDGE_API UUserWidget* FindLiveSurface(UWorld& World, FName Id);
	/** The panel id of a surface (HUD panel, System Menu, pre-world screen), or none. */
	ACBRIDGE_API FName IdForSurface(const UObject* Surface);

	/** False when the world has no game viewport. */
	ACBRIDGE_API bool Snapshot(UWorld& World, FAcUiSnapshot& OutSnapshot);
	/** False for an id that is neither a descriptor nor a live panel. */
	ACBRIDGE_API bool DescribePanel(UWorld& World, FName Id, FAcUiPanelState& OutState);

	/** The game viewport's (SViewport's) top-left in Slate absolute space; false without one. */
	ACBRIDGE_API bool GetViewportOriginAbsolute(UWorld& World, FVector2D& OutOrigin);
	/** A Slate absolute rect in rect_px: integer pixels from that origin, rounded. Pure. */
	ACBRIDGE_API FIntRect AbsoluteToViewportPx(const FVector2D& ViewportOrigin,
		const FVector2D& AbsolutePosition, const FVector2D& AbsoluteSize);

	ACBRIDGE_API TSharedRef<FJsonObject> SnapshotToJson(const FAcUiSnapshot& Snapshot);
	ACBRIDGE_API TSharedRef<FJsonObject> PanelStateToJson(const FAcUiPanelState& State);

	/**
	 * The ids Escape tries, first consumer first, from HandleEscape's own plan
	 * (AcUiEscape::BuildEscapePlan): the System Menu while it is open, the registered
	 * surfaces newest first, then the windows top first. A drag-drop or menu step and the
	 * final System Menu open are not surfaces, so they are left out. Pure.
	 */
	ACBRIDGE_API void BuildEscapeOrder(TConstArrayView<FAcUiEscapeStep> Plan, TArray<FName>& OutOrder);

	/**
	 * Map a request to an owner call from the panel's control kind and current state. It
	 * runs before the gate, so a request that closes is known to close before anything is
	 * gated. Pure.
	 */
	ACBRIDGE_API FAcUiControlResolution ResolveOp(EAcUiPanelOp Op, EAcUiPanelControl Control,
		bool bOpenNow, bool bHasTab);
	/** Why opening a panel of this tier is refused now, or None. Pure. */
	ACBRIDGE_API EAcUiControlRefusal EvaluateGate(const FAcUiGateInputs& Inputs);
	/**
	 * ResolveOp, then EvaluateGate only when the decision opens something: closing is never
	 * gated. The one rule Control applies. Pure.
	 */
	ACBRIDGE_API FAcUiControlResolution ResolveGatedOp(EAcUiPanelOp Op, EAcUiPanelControl Control,
		bool bOpenNow, bool bHasTab, const FAcUiGateInputs& Gate);
	/**
	 * The gate's inputs now (in world, the System Menu open, presentation allowed), as Control
	 * reads them; Tier is left for the caller (each panel's own).
	 */
	ACBRIDGE_API FAcUiGateInputs ReadGate(UWorld& World, const FAcUiSnapshot& Snapshot);

	/** Tabs a window's open-on-tab hook accepts (0 = no tabs, or no such window in World). */
	ACBRIDGE_API int32 GetTabCount(UWorld& World, FName Id);

	/**
	 * Open, close, or toggle a panel through the same owner functions its key calls (Tab =
	 * INDEX_NONE for none). Deliberately not gated on dropped gameplay input or the creature
	 * review block: those stop keys, not tooling. False for an id with no descriptor.
	 */
	ACBRIDGE_API bool Control(UWorld& World, FName Id, EAcUiPanelOp Op, int32 Tab,
		FAcUiControlOutcome& OutOutcome);
	/** Give every Slate user's keyboard focus to the game viewport. False without Slate. */
	ACBRIDGE_API bool FocusGame(UWorld& World);
	/** Press Escape through UMattekarSettingsSubsystem::HandleEscape. False without it. */
	ACBRIDGE_API bool Escape(UWorld& World, FAcUiEscapeOutcome& OutOutcome);

	ACBRIDGE_API const TCHAR* ControlResultJsonName(EAcUiControlResult Result);
	ACBRIDGE_API const TCHAR* ControlRefusalJsonName(EAcUiControlRefusal Refusal);
	ACBRIDGE_API TSharedRef<FJsonObject> FocusReportToJson(const FAcUiFocusReport& Report);
}
