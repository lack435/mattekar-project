#pragma once

#include "CoreMinimal.h"

/**
 * ADR 0046 section 1: every viewport z-order in one place. A UMG widget (AddToViewport) is
 * hosted at its requested z + UmgHostOffset (UGameViewportSubsystem::AddWidget); a raw Slate
 * widget (AddViewportWidgetContent) is hosted as requested. The static_assert chain at the
 * end runs on hosted values, so a band that would paint over the next one fails to compile.
 * Nothing outside this header passes a literal z-order to the viewport.
 */
namespace AcUiZBands
{
	constexpr int32 UmgHostOffset = 10;

	/** Where the viewport overlay hosts a UMG widget added at Requested. */
	constexpr int32 HostedUmg(int32 Requested)
	{
		return Requested + UmgHostOffset;
	}

	// World overlays (raw Slate): under every panel. The low-health warning (#2400) first: a screen-edge
	// tint over the world and under everything drawn on it, so a plate, marker or number at the edge
	// reads over the red. Nameplates (#2340) under the selection
	// markers, so the markers frame a named target; floating combat text (#2341) over both, so a number
	// is never hidden by the markers it rises past. The portal-space composite (UAcTeleportGate) covers
	// them all, since it replaces the world they mark, and stays under every player UI surface, from the
	// Decal overlay composite up, so the player can chat while a load holds the tunnel on screen.
	constexpr int32 LowHealthWarning = 4;
	/** #7898: Decal plugins' world text (UtilityBelt's Nametags), under Mattekar's own nameplates. */
	constexpr int32 DecalWorldText = 5;
	constexpr int32 Nameplates = 6;
	constexpr int32 SelectionIndicator = 7;
	constexpr int32 FloatingCombatText = 8;
	constexpr int32 TeleportPortal = 9;
	constexpr int32 OverlayComposite = 10;
	/** Resting Rynth panels (raw Slate, UAcRynthPanelsDomain): below Mattekar HUD and kit windows. */
	constexpr int32 RynthPanelsResting = OverlayComposite;

	// The inventory's world drop target (UMG): strictly above the composite it drops through.
	constexpr int32 WorldDropTarget = 1;

	// HUD elements (UMG), one row each; UAcUiWindowManager::Present assigns them.
	constexpr int32 HudFirst = 20;
	constexpr int32 HudLast = 49;
	// Unframed mod panels share one z; later-loaded mods paint above earlier ones.
	constexpr int32 ModHud = 50;
	/** Shipping-safe FPS text (raw Slate), above the HUD's UMG host and below windows. */
	constexpr int32 FrameRate = 60;
	// Windows, contextual windows and (from S12) framed mod panels: 100 + index.
	constexpr int32 WindowFirst = 100;
	constexpr int32 WindowLast = 398;

	// A panel following a drag (a chat tab's window while its tab is dragged,
	// UAcUiWindowManager::LiftPanel): over every window, under the notifications.
	constexpr int32 DraggedPanel = 399;
	/** Raised native Decal composite (raw Slate), over even a lifted Mattekar window. */
	constexpr int32 DecalRaised = 410;
	/** Raised Rynth panels (raw Slate, UAcRynthPanelsDomain): over Mattekar HUD and windows, below notifications, Edit HUD, menus and shells. */
	constexpr int32 RynthPanels = DecalRaised;

	// The HUD panels of the notifications zone (invites, the server's dialogs), above every window.
	constexpr int32 Notifications = 401;

	// ADR 0046 P5 Edit HUD mode (UAcEditHudDomain): while the HUD is being edited its elements leave
	// their rows for this band, over every window (the user's Q11(a) on #2304: windows stay visible
	// under the editing HUD) and the notifications, under an open kit menu. The edited HUD rows, the
	// edited unframed mod panels, then the Edit HUD toolbar on top.
	constexpr int32 EditHudFirst = 402;
	constexpr int32 HudEditFirst = EditHudFirst;
	constexpr int32 HudEditLast = 459;
	constexpr int32 ModHudEdit = 460;
	constexpr int32 EditHudToolbar = 469;
	constexpr int32 EditHudLast = 469;

	// An open kit context menu (raw Slate, UAcUiContextMenu): over every window, under the raw tools.
	constexpr int32 KitMenu = 480;
	/**
	 * F6b: the game's messages at the top of the screen (UAcNotificationsWidget, UMG): over every window, HUD panel,
	 * dialog and open menu there (#10470), so they are always read in the same place. They pass every pointer through.
	 */
	constexpr int32 GameMessages = 471;
	/** #9506: the gamepad's window cursor and its button hints (raw Slate), over every window and menu it presses. */
	constexpr int32 GamepadCursor = 485;
	/** The ac.PickDebug readout (raw Slate): a dev overlay over every window and menu. */
	constexpr int32 PickDebug = 490;

	// Raw tools (raw Slate). The Map sits under creature review, a dev tool that turns
	// ShowHUD off.
	constexpr int32 CreatureReview = 500;
	/** The in-PIE light slot editor (#2928): a raw dev tool like creature review, never open with it. */
	constexpr int32 LightSlotEdit = 500;
	/** Original View is the client's whole frame, its own portal space included. */
	constexpr int32 OriginalView = 1100;
	/** #5387: retail's own UI, hosted natively over Original View's frame (UMG). */
	constexpr int32 RetailUi = 1110;
	/** #7437: the emulated Original View's "press G to return" line (raw Slate), over retail's UI. */
	constexpr int32 OriginalViewHint = 1125;
	/** Decal's own overlay over Original View on the native backend, drawn as over retail (its UI included). */
	constexpr int32 DecalOverOriginalView = 1130;
	/** Screen Brightness maps the composed Original View inside the game viewport. */
	constexpr int32 OriginalViewBrightness = 1140;
	/** #8437: Status-only unfocused hibernation panel (raw Slate), covering the disabled 3D viewport and HUD under shells. */
	constexpr int32 StatusOnlyPanel = 5000;

	// Shells (UMG).
	constexpr int32 PreWorld = 10000;
	/**
	 * ADR 0054: the built-in server lobby, over the pre-world (whose screen it covers while the client is closed
	 * or a new login starts) and under the System Menu and Settings it can open.
	 */
	constexpr int32 Lobby = 10100;
	/** A notice posted for outside the world (#9030): over the character list and the lobby, which fill the screen. */
	constexpr int32 NotificationsOverShells = 10200;
	constexpr int32 SystemMenu = 20000;
	/** #9506: what a gamepad's buttons do on the shell shown, and the pad's on-screen keyboard over it (raw Slate). */
	constexpr int32 GamepadHints = 29000;
	/** #9506: the controls picture, over the play or the menu it was opened from. */
	constexpr int32 GamepadControls = 29200;
	constexpr int32 OnScreenKeyboard = 29500;
	constexpr int32 Tooltip = 30000;
	/** #9506: the gamepad's wheel of windows (raw Slate), over the tooltip of what the pad was on. */
	constexpr int32 GamepadWheel = 30050;

	/** The runtime-content rendition proof (raw Slate): the end of the chain. */
	constexpr int32 RenditionProof = MAX_int32;

	/**
	 * The HUD rows, bottom first. They keep the pre-P2 order: the z-6 group (vitals, radar,
	 * target, chat, the detached combat chat) under the z-7 combat cluster, and inside each
	 * group the order the domains are registered (and so add their panels) in.
	 */
	enum class EHudRow : int32
	{
		Vitals,
		/** P4-6 (#2220): the effects indicator, under the vitals. */
		Effects,
		/** #2190: the pinned effects, under the effects indicator. */
		EffectPins,
		/** #2401: the fellowship, under the pinned effects. */
		Fellowship,
		Radar,
		/** P4-5 (#2219): the link status dot, in the radar's corner (over it). */
		LinkStatus,
		/** #8743: the Remote Arrow, free-standing (first top centre); over the world, behind every window. */
		RemoteArrow,
		Target,
		Chat,
		ChatCombat,
		JumpBar,
		ItemShortcuts,
		ActionBar,
		/** P4-7 (#2225): the menu bar, bottom-right, under the world tooltip's row. */
		MenuBar,
		/**
		 * #2624: the experience bar, at the very bottom (under the cluster, overlapping nothing). #2660: over the chat,
		 * the cluster and the menu bar, so in Edit HUD its name bar and width grip, in the row just above it, are never
		 * under theirs (at 1080p its grip reaches the menu bar's bottom-left corner).
		 */
		Experience,
		/** #2209: the world tooltip, the top HUD row (a window over the bottom-right still hides it). */
		WorldTooltip,
		Count,
	};

	/**
	 * #10037: a HUD panel lying over the others for now (the target frame while its details have no room beside Chat):
	 * over every row but the world tooltip's, which leaves this one free (UAcUiWindowManager::RaiseHudPanel).
	 */
	constexpr int32 HudRaised = HudFirst + static_cast<int32>(EHudRow::WorldTooltip);

	constexpr int32 HudZ(EHudRow Row)
	{
		return HudFirst + static_cast<int32>(Row) + (Row == EHudRow::WorldTooltip ? 1 : 0);
	}

	/**
	 * While editing (in the Edit HUD band), Vitals takes the top HUD row, as it did before P2 (its handle must not
	 * sit under the later panels' viewport-sized hosts); the others keep their order.
	 */
	constexpr int32 HudEditZ(EHudRow Row)
	{
		return HudEditFirst + (Row == EHudRow::Vitals
			? static_cast<int32>(EHudRow::Count) - 1 : static_cast<int32>(Row) - 1);
	}

	/** A window's z from its stack index (a window not yet opened: its registry row). */
	constexpr int32 WindowZ(int32 Index)
	{
		return Index < 0 ? WindowFirst : (Index > WindowLast - WindowFirst ? WindowLast : WindowFirst + Index);
	}

	static_assert(HudZ(EHudRow::Experience) < HudRaised && HudRaised < HudZ(EHudRow::WorldTooltip),
		"a raised HUD panel over the other rows and under the world tooltip");
	static_assert(HudZ(EHudRow::WorldTooltip) <= HudLast, "the HUD rows fit their band");
	static_assert(HudEditFirst + static_cast<int32>(EHudRow::Count) - 1 <= HudEditLast,
		"the edited HUD rows fit their band");

	// Hosted order, bottom to top.
	static_assert(LowHealthWarning < DecalWorldText, "the low-health tint under every world overlay");
	static_assert(DecalWorldText < Nameplates, "Decal's world text under the nameplates");
	static_assert(Nameplates < SelectionIndicator, "nameplates under the selection markers");
	static_assert(SelectionIndicator < FloatingCombatText, "combat numbers over the selection markers");
	static_assert(FloatingCombatText < TeleportPortal, "the portal over every world overlay");
	static_assert(TeleportPortal < OverlayComposite, "every player UI surface over the portal");
	static_assert(TeleportPortal < RynthPanelsResting && RynthPanelsResting < HostedUmg(WorldDropTarget),
		"resting Rynth panels over the portal and below the drop target, HUD and windows");
	static_assert(OverlayComposite < HostedUmg(WorldDropTarget), "drop target above the composite");
	static_assert(HostedUmg(WorldDropTarget) < HostedUmg(HudFirst), "HUD above the drop target");
	static_assert(HostedUmg(HudLast) < HostedUmg(ModHud), "unframed mods above the HUD");
	static_assert(HostedUmg(ModHud) < HostedUmg(WindowFirst), "windows above the mods");
	static_assert(HostedUmg(WindowLast) < HostedUmg(DraggedPanel), "a dragged panel above windows");
	static_assert(HostedUmg(DraggedPanel) < DecalRaised && DecalRaised < HostedUmg(Notifications),
		"raised Decal above Mattekar windows and below notifications");
	static_assert(HostedUmg(DraggedPanel) < RynthPanels && RynthPanels < HostedUmg(Notifications),
		"raised Rynth panels above Mattekar windows and below notifications");
	static_assert(HostedUmg(Notifications) < HostedUmg(HudEditFirst), "the edited HUD above notifications");
	static_assert(HostedUmg(HudEditLast) < HostedUmg(ModHudEdit), "edited mods above the edited HUD");
	static_assert(HostedUmg(ModHudEdit) < HostedUmg(EditHudToolbar), "the Edit HUD toolbar above the edited HUD");
	static_assert(EditHudToolbar <= EditHudLast, "the toolbar inside the Edit HUD band");
	static_assert(HostedUmg(EditHudLast) < KitMenu, "an open kit menu above Edit HUD");
	static_assert(KitMenu < HostedUmg(GameMessages) && HostedUmg(GameMessages) < GamepadCursor,
		"the game's messages above an open kit menu, under the gamepad's cursor");
	static_assert(KitMenu < CreatureReview, "raw tools above an open kit menu");
	static_assert(CreatureReview < OriginalView, "Original View above creature review");
	static_assert(OriginalView < HostedUmg(RetailUi), "retail's UI over Original View's frame");
	static_assert(HostedUmg(RetailUi) < OriginalViewHint && OriginalViewHint < DecalOverOriginalView,
		"the entry hint over retail's UI, under Decal");
	static_assert(HostedUmg(RetailUi) < DecalOverOriginalView &&DecalOverOriginalView < HostedUmg(PreWorld),
		"Decal over retail's UI, under the shells");
	static_assert(OriginalViewBrightness < StatusOnlyPanel && StatusOnlyPanel < HostedUmg(PreWorld),
		"status-only panel over HUD/windows/Original View and under shells");
	static_assert(HostedUmg(PreWorld) < HostedUmg(Lobby), "the lobby above the pre-world");
	static_assert(HostedUmg(Lobby) < HostedUmg(NotificationsOverShells) &&
		HostedUmg(NotificationsOverShells) < HostedUmg(SystemMenu), "System Menu above the lobby and its notices");
	static_assert(HostedUmg(SystemMenu) < HostedUmg(Tooltip), "tooltips above the System Menu");
	static_assert(HostedUmg(Tooltip) < GamepadWheel, "the gamepad's wheel above tooltips");
	static_assert(GamepadWheel < RenditionProof, "the rendition proof ends the chain");
}
