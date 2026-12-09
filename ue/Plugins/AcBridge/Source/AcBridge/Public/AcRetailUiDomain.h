#pragma once

#include "AcDomain.h"
#include "AcOriginalViewWindowPlacement.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "AcRetailUiDomain.generated.h"

namespace AcCore
{
	struct FPlayerDescriptionGameplayOptions;
}

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcRetailUiHostWidget;
class UAcRetailWindowControls;
class UImage;
class UTexture2D;
class UWidget;
struct FSlateBrush;

/** The gameplay layout's element ids (re/wire/ui-layout-state.md) of the retail windows Original View hosts. */
namespace AcRetailUiWindow
{
	inline constexpr uint32 SmartBox = 0x1000049Au;
	inline constexpr uint32 MainChat = 0x10000601u;
	inline constexpr uint32 FloatingChat[] = {0x10000505u, 0x1000050Eu, 0x1000050Fu, 0x10000510u};
	/** The two vitals windows; player option 19 (SideBySideVitals) shows one of them (re/wire/ui-vitals.md). */
	inline constexpr uint32 StackedVitals = 0x100005FAu;
	inline constexpr uint32 SideBySideVitals = 0x100006D5u;
	/** The floating examination window: what the player examined. */
	inline constexpr uint32 Examination = 0x100005F7u;
	/** The environment panel: loot, vendor, trade, salvage and the slumlord, one page at a time. */
	inline constexpr uint32 EnvPanel = 0x100005FDu;
	inline constexpr uint32 Panels = 0x100005FFu;
	/** The floating combat panel (the spellcasting and combat bars, one by the combat mode) and the power bar. */
	inline constexpr uint32 CombatPanel = 0x100006B5u;
	inline constexpr uint32 PowerBar = 0x10000613u;
	inline constexpr uint32 Toolbar = 0x10000603u;
	inline constexpr uint32 Radar = 0x100006D2u;
	/** The floating indicators: link, effects, vitae, burden and mini-game, and the logoff button. */
	inline constexpr uint32 Indicators = 0x10000611u;
	/** The panels window's own layout, its root there (the key) and the container its pages stand in. */
	inline constexpr uint32 PanelsLayout = 0x2100006Eu;
	inline constexpr uint32 PanelsKey = 0x100005FEu;
	inline constexpr uint32 PanelsPageContainer = 0x10000180u;
}

USTRUCT()
struct FAcRetailDialogPlacement
{
	GENERATED_BODY()

	FIntPoint Size{0, 0};
	TOptional<FIntPoint> Origin;
};

struct FAcRetailPanelPageActions
{
	TFunction<void()> Close;
	TFunction<void()> Reopen;
	bool bRemembersPage = false;
};

/**
 * #5387: Original View's retail UI host. While Original View draws retail's UI natively (its emulated renderer or the
 * UI-only preview), Mattekar's HUD is hidden and each retail window's surface stands on one viewport canvas at the box
 * retail's gameplay layout gives it for the screen. The windows' own owners keep driving them; they hand their surface
 * here while hosting and take it back after. Registered after the window domains it places (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailUiDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	/** The owners tear their windows down without ticking; the host lets go of every surface it held. */
	void OnBridgeLost() override;

	/** Whether Original View hosts retail's UI now. */
	bool IsHosting() const;
#if WITH_EDITOR
	/** Live gameplay elements for comparing the host with the stock client's visibility. */
	TArray<uint32> GetVisibleWindowIdsForDiagnostics() const;
#endif
	/** Whether the panel PanelId opens as a retail window on the host; every other window stays shut while hosting. */
	static bool HostsPanel(FName PanelId);
	/**
	 * Shows Window as the gameplay window ElementId, at its retail box, until it is released. RetailWindow, the retail
	 * window Window presents, takes the box's size when retail's saved layout resized it.
	 */
	void HostWindow(uint32 ElementId, UWidget& Window,
		const TSharedPtr<IAcOriginalViewRetailWindow>& RetailWindow = nullptr);
	/**
	 * Shows a dialog over the other windows until it is released. The origin is in screen pixels.
	 * Without an origin the root is centred on the screen.
	 */
	void HostDialog(UWidget& Window, const FIntPoint& SizePixels, TOptional<FIntPoint> Origin = {});
	bool SetDragIcon(UTexture2D* Icon, const FVector2D& PointerScreen);
	/**
	 * Shows Page as the panels window's page (re/wire/ui-panels.md, "The panels window"): one page at a time, as
	 * gmPanelUI shows them. A page opened while another shows takes the window, and the other's owner is told to close
	 * it (Close). Its owner calls this while the page is open, and ReleasePanelPage when it closes; a page another one
	 * replaced is not shown again until its owner has released it.
	 */
	void HostPanelPage(UWidget& Page, const TSharedPtr<IAcOriginalViewRetailWindow>& RetailWindow,
		FAcRetailPanelPageActions Actions);
	void HostPanelPage(UWidget& Page, const TSharedPtr<IAcOriginalViewRetailWindow>& RetailWindow,
		TFunction<void()> Close)
	{
		HostPanelPage(Page, RetailWindow, FAcRetailPanelPageActions{MoveTemp(Close), {}, false});
	}
	/** The player closed a page. Character Information restores the ordinary page it covered, if any. */
	void ReleasePanelPage(UWidget& Page);
	void ReleaseWindow(UWidget& Window);
	bool IsHosted(const UWidget& Window) const;
	/** Where the window ElementId stands on the current screen, in screen pixels; false when it is unknown. */
	bool FindWindowBox(uint32 ElementId, FIntRect& OutBox) const;
	/** The viewport position used by Decal layout tools, including the SmartBox before clipping. */
	bool FindDecalWindowBox(uint32 ElementId, FIntRect& OutBox) const;
	/** The 3D view's box (the SmartBox) on a Viewport-sized screen, in pixels, as its resize bars leave it: the world
	 *  renders only there (#7145). False when the layout has not placed it for this screen. */
	bool FindSmartBoxViewBox(const FIntPoint& Viewport, FIntRect& OutBox) const;
	/** The shown window's current box, including an active drag or resize. */
	bool FindVisibleWindowBox(uint32 ElementId, FIntRect& OutBox) const;
	void ToggleMainChatSizeBox();
	/**
	 * Whether the window ElementId shows as retail's saved layout has it, once per PlayerDescription: true, with
	 * bOutShown, when one was read since InOutSeenLoads (which it then advances), as retail's windows read their saved
	 * visibility then. Only the windows that keep their visibility read a saved one; any other shows by its default.
	 */
	bool ConsumeSavedVisibility(uint32 ElementId, uint32& InOutSeenLoads, bool& bOutShown) const;
	/**
	 * The player showed or hid a floating chat window on the host (its button, its close button). With the retail
	 * client the client's own window follows, through its SetVisible, so the client's logoff stores it; the native
	 * session stores what the host shows at its logoff instead (re/wire/ui-layout-state.md).
	 */
	void ForwardWindowVisibility(uint32 ElementId, bool bShown);
	/**
	 * A chat window's resting and active opacities (ChatInterface's): the retail client's own values when it publishes
	 * them. Else retail's built-in values (a floating chat 0.5 and 1.0, the main chat 1.0 and 1.0), with the native
	 * session's global chat opacities applied as this login's PlayerDescription held them; a change within the session
	 * shows at the next login, as in retail. The per-window opacity fields are never read.
	 */
	void FindChatOpacity(uint32 ElementId, float& OutRest, float& OutActive) const;
	/**
	 * #5954, the retail Chat options page on the native session: a chat window's whole text-type filter (window id 0x08
	 * or 0x02-0x05), and the two global opacities, each stored in the player module at once as the page stores them.
	 * They stay the page's previews until SaveChatOptions: a module save sends the values from before the page's first
	 * edit, and ResetChatOptions or the logoff restores those. False when the session is not the native one in world, or
	 * refused the edit.
	 */
	bool SetChatWindowFilter(uint32 WindowId, uint64 Mask);
	bool SetChatWindowTitle(uint32 WindowId, const FString& Title);
	bool SetChatOpacity(float Resting, float Active);
	/** The Chat page's Apply: its edits become the saved values, and the player module goes to the server now (0x01A1). */
	bool SaveChatOptions();
	/** The Chat page's Reset: its values from before its first edit since the last Apply come back. */
	bool ResetChatOptions();
	/**
	 * The native session's player module options as the host last copied them (the page's current values, read with the
	 * AcCore finders); null without the native session's player state.
	 */
	const AcCore::FPlayerDescriptionGameplayOptions* FindNativeGameplayOptions() const;
	/**
	 * The world's and the character's names retail's per-character files are named for (its layout files, its journal):
	 * the client's own world name and the player's name as the world names it, as this frame read them for PlayerId.
	 * False until both are known while the host shows retail's UI.
	 */
	bool FindPlayerFileNames(uint32 PlayerId, FString& OutWorld, FString& OutCharacter) const;
	/** Retail's UI lock, the player option the server keeps (re/wire/ui-layout-state.md). */
	bool IsUiLocked() const;
	/**
	 * Player option 19, SideBySideVitals, read as the UI lock is: whether retail shows its side-by-side vitals window in
	 * place of the stacked one (re/wire/ui-vitals.md).
	 */
	bool IsSideBySideVitals() const;
	/**
	 * The radar's lock button: the UI lock the other way, as retail's SetLockUI and its @lockui command change it (player
	 * option 51, sent to the server at once), through the native session or the retail client.
	 */
	void ToggleUiLock();
	/** The screen the windows stand on, in pixels (their parent's room). */
	FIntPoint GetScreenSize() const { return DefaultsScreen; }
	/**
	 * A window moved by its own drag bar to Pixel (its box's corner, in screen pixels): placed there, and stored as the
	 * window's MoveTo stores it, in the native session's player module or through the retail client's own window.
	 */
	void MoveWindow(uint32 ElementId, const FIntPoint& Pixel);
	/**
	 * A window resized by one of its own resize bars to Box (screen pixels): placed there, and stored as the window's
	 * ResizeTo and then MoveTo store it.
	 */
	void ResizeWindow(uint32 ElementId, const FIntRect& Box);
	/** Where a drag being made puts the window now (its corner, or its whole box), until it ends. */
	void PreviewWindowMove(uint32 ElementId, const FIntPoint& Pixel);
	void PreviewWindowBox(uint32 ElementId, const FIntRect& Box);
	void CancelWindowMove(uint32 ElementId) { PreviewBoxes.Remove(ElementId); }
	/**
	 * Retail's local UI commands (@saveui, @loadui, @saveautoui, @loadautoui, @lockui) typed while retail's UI is hosted:
	 * true when Text was one of them (it then goes no further). One with arguments it does not take shows retail's usage
	 * line instead.
	 */
	bool HandleLayoutCommand(const FString& Text);
	/** Whether Widget stands on the host's canvas now (a hosted window, or inside one). */
	bool IsOnHost(const UWidget& Widget) const;
	/** The viewport's transient game text, centred behind the hosted windows. Null takes it away. */
	void SetScreenNotices(const FSlateBrush* Brush);
	/**
	 * #5403: the tooltip Owner shows (re/wire/ui-tooltips.md), drawn over every hosted window: Brush placed for the
	 * pointer at PointerScreen. One shows at a time, the last one shown; HideTooltip takes away only Owner's.
	 */
	void ShowTooltip(const UObject& Owner, const FSlateBrush& Brush, const FVector2D& PointerScreen);
	void HideTooltip(const UObject& Owner);
	/** Whether a tooltip shows over the windows now, and whose. */
	const UObject* GetTooltipOwner() const { return TooltipOwner.Get(); }

private:
	friend struct FAcRetailUiDomainTestAccess;

	void PlaceWindows(const FAcFrameContextV2* Ctx);
	/** Hides the tooltip when its owner is Window or inside it (the window hides or leaves the host). */
	void HideTooltipWithin(const UWidget& Window);
	/** The window ElementId's own bars over it, and its locked or unlocked frame. */
	void SyncControls(uint32 ElementId, UWidget& Window, IAcOriginalViewRetailWindow& Framed, bool bShown);
	/**
	 * The frame a window's owner does not draw (the panels window's, around its page): the gameplay layout's window, drawn
	 * under the owner's surface, which stands in the frame's page container. Null for a window whose owner draws it all.
	 */
	TSharedPtr<IAcOriginalViewRetailWindow> FindShell(uint32 ElementId);
	/** Shows the shell under Window in its host frame, the surface at the shell's page container. */
	void SyncShell(uint32 ElementId, UWidget& Window, IAcOriginalViewRetailWindow& Shell, IAcOriginalViewRetailWindow* Page,
		const FIntPoint& Size);
	/** Lets go of the window ElementId's bars (it left the host). */
	void ReleaseControls(uint32 ElementId);
	void ShowHost(bool bShown);
	void SyncSmartBoxFrame(bool bInWorld, const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance);
	void SyncWorldTooltip();
	void ReadLayoutSource(const FAcFrameContextV2& Ctx, const FIntPoint& Screen);
	void SendPendingRetailRequests();
	void StoreLoadedWindowBoxes();
	void StoreWindowBox(uint32 ElementId, uint32 WindowId, const FIntRect& Box, bool bResized);
	/**
	 * The windows that keep their visibility (AcCore::IsUiWindowVisibilityKept), by window id bit: which the host knows
	 * this frame, and which of those it shows. A floating chat shows while its owner hosts it (known while the main chat
	 * is hosted), the power bar while it is hosted, and the main chat, the toolbar and the indicators as they are placed.
	 */
	void FindKeptWindowVisibility(uint32& OutKnown, uint32& OutShown) const;
	/** The native session keeps the latest kept-window visibility, stored in its module at logoff. */
	void SyncKeptWindowVisibility();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailUiHostWidget> Host = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UImage> SmartBoxFrameImage = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> SmartBoxFrame;
	TWeakPtr<const IAcOriginalViewUiAppearance> SmartBoxFrameAppearance;
	FIntPoint SmartBoxFrameSize = FIntPoint::ZeroValue;
	FIntRect SmartBoxFrameCrop{0, 0, 0, 0};
	/** The SmartBox frame's resize bars. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowControls> SmartBoxControls = nullptr;
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UWidget>> Windows;
	/** The retail window each hosted surface presents, by element id, for its saved size. */
	TMap<uint32, TWeakPtr<IAcOriginalViewRetailWindow>> RetailWindows;
	/** Each hosted window's own bars, by element id. */
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UAcRetailWindowControls>> Controls;
	/** The frame shells (FindShell) and the images they show, by element id. */
	TMap<uint32, TSharedPtr<IAcOriginalViewRetailWindow>> Shells;
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UImage>> ShellImages;
	/** Windows a drag or resize bar is moving: where each stands now. */
	TMap<uint32, FIntRect> PreviewBoxes;
	/** The panels window's page showing, and how to tell its owner to close it when another page takes the window. */
	UPROPERTY(Transient)
	TObjectPtr<UWidget> PanelPage = nullptr;
	FAcRetailPanelPageActions PanelPageActions;
	TWeakObjectPtr<UWidget> RememberedPanelPage;
	TFunction<void()> ReopenRememberedPanelPage;
	/** Pages another page replaced, held off until their owners release them (a close that did not close). */
	TArray<TWeakObjectPtr<UWidget>> DisplacedPanelPages;
	/** The dialogs shown, with their placement in screen pixels. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<UWidget>, FAcRetailDialogPlacement> Dialogs;
	/** The gameplay layout's boxes for DefaultsScreen, before any saved state, in retail's drawing order (bottom first). */
	FIntPoint DefaultsScreen{0, 0};
	TWeakPtr<const IAcOriginalViewUiAppearance> DefaultsAppearance;
	TArray<FAcOriginalViewWindowPlacement> Defaults;
	bool bDefaultsDirty = false;
	/** The object whose tooltip the host shows, if any. */
	TWeakObjectPtr<const UObject> TooltipOwner;
	/** Retail's layout state and the session state it is read from (AcRetailUiDomain.cpp). */
	TPimplPtr<struct FAcRetailUiLayoutState> Layout;
	TPimplPtr<struct FAcRetailWorldTooltipState> WorldTooltip;
};
