#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcOverlayComposite.generated.h"

class FAcOverlayInputPreprocessor; // B1c/B1d: forwards overlay-owned mouse + keyboard input
class SImage;
class UAcBridgeSubsystem;
class UAcHudPanel;
class UAcRetailUiDomain;
class UTexture2D;
struct FKey;

/**
 * The Decal overlay-composite domain (ADR 0010; ADR 0008 B1): composites the captured
 * Decal/Virindi 2D overlay onto the UE viewport as a full-screen Slate widget (B1a/B1b),
 * and round-trips overlay-owned mouse and keyboard input back to the hidden client as
 * window messages (B1c/B1d). Independent of the world double-buffer -- it reads its own
 * seqlock overlay channel through the owner subsystem's shared-memory Reader. Does NOT
 * override OnBridgeLost: the overlay belongs to the Decal client, not the mirrored world,
 * and the teardown funnel (DestroyAllMirrored) never touched overlay state -- the
 * composite hides itself via the channel's own not-present signal instead.
 */
UCLASS()
class ACBRIDGE_API UAcOverlayComposite : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	uint32 GetOverlayWidth() const;
	uint32 GetOverlayHeight() const;
	bool IsOverlayPresent() const;
#if WITH_DEV_AUTOMATION_TESTS
	bool OwnsDecalSurface(const class SWidget& Widget) const;
#endif
	bool HasKeyboardCapture() const;
#if PLATFORM_WINDOWS && !UE_BUILD_SHIPPING
	/** Development (ac.DecalOverlay.Click): a left click at client pixel X,Y as a physical press delivers it,
	 *  raising the overlay over the Mattekar HUD first, so a window it opens is seen where a player sees it. */
	void ClickOverlayAt(int32 ClientX, int32 ClientY);
#endif
	/** Whether an opaque Decal pixel takes this button's press under the current viewport order.
	 *  World input must leave that press alone whichever preprocessor Slate runs first. */
	bool TakesPointerPressAt(const FVector2D& ScreenPosition, const FKey& Button, int32 UserIndex = 0) const;
	bool IsRaisedOverMattekar() const { return bNativeSource && !bLegacyViewActive && bRaisedOverMattekar; }
	/** Give a higher-priority Mattekar modal exclusive pointer/keyboard ownership. */
	void SetShellModalActive(bool bActive);
	bool IsShellModalActive() const { return bShellModalActive; }
	/** ADR 0022 presentation ownership: retire the separate composite and yield
	 * its preprocessor while the complete client frame is visible. */
	void SetLegacyViewActive(bool bActive);
	bool IsLegacyViewActive() const { return bLegacyViewActive; }
	/** Release the overlay texture and hide the composite while world presentation is hibernated.
	 *  Decal/VTank key and plugin input draining stays active; resuming world presentation re-uploads on demand. */
	void SuspendOverlayTexture();
	/** Takes the keys a native Decal plugin posted since the last frame. The subsystem calls it before the input tick
	 *  publishes movement, so a plugin's key reaches the session this frame, as retail's message pump hands it to the
	 *  physics update that follows (#9102). */
	void ReadNativeDecalInput();

	//~ Called by FAcOverlayMousePreprocessor (game thread). All overlay-input plumbing.
	/** Map a screen-space point to a client overlay pixel via the inner SImage geometry. Returns
	 *  true when the point is on the overlay geometry at all; bInside says whether it is within the
	 *  client rect (a drag can leave it). OutX/OutY are client pixels (may be outside when !bInside). */
	bool OverlayScreenToClient(FVector2D ScreenPos, int32& OutX, int32& OutY, bool& bInside) const;
	/** True if the composited overlay pixel at (client) X,Y is opaque enough to be a window (uses
	 *  the SAME coverage rule as the composite -- AcOverlayCoverageAlpha). */
	bool IsOverlayOpaqueAt(int32 ClientX, int32 ClientY) const;
	/** PostMessage a mouse window message to the hidden client at client coords (cross-arch x64->x86).
	 *  Msg is a WM_* mouse message; MkButtons is the MK_* wParam word; Wheel is the WM_MOUSEWHEEL delta. */
	void ForwardMouseToClient(uint32 Msg, uint32 MkButtons, int32 ClientX, int32 ClientY, int16 Wheel = 0);
	/** Tells the native session the player clicked or typed in a Decal plugin's window, or pressed a key its hotkeys see:
	 *  a command the plugin sends next may be theirs. */
	void NotePluginWindowInput();
	/** Forward one physical key transition to Decal's subclassed client window. VirtualKey is the
	 *  native Windows key code carried by Slate's FKeyEvent; bExtendedTwin marks Num Enter (#3728).
	 *  A nonzero VerdictSequence asks the native sidecar to return the key if no Decal sink eats it (#6686). */
	void ForwardKeyToClient(uint32 VirtualKey, bool bDown, bool bRepeat, bool bAltDown, bool bExtendedTwin = false,
		uint32 VerdictSequence = 0);
	/** The native sidecar's Decal is attached, so a copy of every key UE handles may go to it, as retail
	 *  Decal sees the game window's keys (#5589). Never for the retail backend, whose input window is the
	 *  client itself and would act on the key a second time. */
	bool CanMirrorKeysToDecal() const;
	/** #6686: the sidecar returned a key forwarded while Decal held the keyboard that no Decal sink ate; the game
	 *  gets it, as retail Decal passes such keys on to the game window. The posted-key ring's fields. */
	void ReplayDeclinedKey(uint32 Message, uint32 VirtualKey, uint32 LParam);
	/** Replay Original View clicks and text for a focused in-game edit. Returns whether Slate owns this key. */
	bool ReplayPluginInput(uint32 Message, uint32 WParam, uint32 LParam, bool bRetailUi, bool bTyping,
		class UAcBridgeInput& Input);
	/** Release replayed pointer buttons and, on session loss, the plugin's text keys and modifiers. */
	void ReleasePluginInput(bool bReleaseKeyboard = true);

private:
	friend class FAcOverlayInputPreprocessor;
	friend class UAcRetailUiDomain;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcNativeDecalWindowOrderTest;
#endif

	/** Owner subsystem, cached at Initialize (ADR 0010): the overlay channel + writer pid are
	 *  read through its shared-memory Reader. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	// --- Decal overlay composite (ADR 0008 B1a step 4) ---
	/** Reused copy target for the shmem overlay channel (heap; forward-declared so the
	 *  protocol header stays out of this UHT-parsed header). Allocated in Initialize. */
	struct FAcOverlayFrame* OverlayScratch = nullptr;
	/** Last overlay seq we consumed (dirty check). */
	uint32 OverlayLastSeq = 0;
	/** The writer OverlayLastSeq belongs to. The bridge keeps the seq while the overlay is
	 *  unchanged, so a new writer's first frame can carry the old writer's last seq; a changed
	 *  reader mapping or bridge epoch resets the dirty check (#2836). */
	uint32 OverlayMappingGeneration = 0;
	uint32 OverlayBridgeEpoch = 0;
	/** Dynamic BGRA texture holding the captured overlay; rebuilt on size change. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> OverlayTex;
	/** Full-screen Slate composite (SImage in a fill ScaleBox) + its brush. */
	TSharedPtr<class SWidget> OverlayWidget;
	TSharedPtr<struct FSlateBrush> OverlayBrush;
	/** The inner SImage; its cached geometry's local space IS client-overlay space (the ScaleBox
	 *  layout scale is divided out by AbsoluteToLocal), so it maps a screen point -> client pixel
	 *  for B1c input forwarding with no manual scale math. */
	TSharedPtr<class SImage> OverlayImage;
	/** #10104: hidden windows keep neither a drag nor the keyboard. */
	void ReleaseWindowInput();
	/** Update the overlay texture + composite from the latest shmem read. */
	void UpdateOverlay();

	// --- Native backend (ADR 0059 section 5): the sidecar's overlay section ---
	/** Reader for the native session's overlay section (heap, like OverlayScratch); null until
	 *  a native session with a Decal endpoint is in world. */
	class FAcDecalOverlayReader* DecalOverlay = nullptr;
	/** The posted-key ring's messages UE has not acted on yet, in order (#7090; heap, like DecalOverlay). */
	class FAcPluginInputQueue* PluginInputQueue = nullptr;
	/** The frame comes from the native sidecar, not the retail bridge. */
	bool bNativeSource = false;
	/** Remastered z-order for the whole native plugin layer, independent of its current pixels. */
	bool bRaisedOverMattekar = false;
	/** The z-band the composite widget was added at (0 = not added). */
	int32 OverlayZOrder = 0;
	void UpdateNativeOverlay(class UAcLobbyDomain& Lobby);
	/** Opens or closes the sidecar's overlay section with the session and acts on its posted keys. Returns whether the
	 *  section is open. */
	bool ReadNativeDecalKeys(class UAcLobbyDomain& Lobby);
	/** Publish after the retail host has positioned its windows for this tick. */
	void PublishNativeUiGeometry(UAcRetailUiDomain& RetailUi, bool bInWorld);
	TArray<TWeakObjectPtr<UAcHudPanel>> GeometryPanels;
	double NextGeometryPanelSearch = 0.0;
	/** Convert Region of OverlayScratch to straight alpha, upload it and show the composite. */
	void UploadOverlay(const FIntRect& Region);
	/** Reposition the composite in the current view's viewport band. */
	void PlaceOverlayWidget();
	void NotePointerPress(bool bDecalTarget);
	bool IsHigherViewportLayerAt(const FVector2D& ScreenPosition, int32 UserIndex) const;
	bool IsHitAboveOverlay(const class FWidgetPath& Path) const;
	void HideOverlay();
	/** Tell Decal the pointer left it (#6997); a no-op while it holds a button. */
	void EndDecalHover();

	// --- Decal overlay INPUT round-trip (ADR 0008 B1c) ---
	/** Slate input preprocessor (registered at index 0, ahead of the mouse-look one): mouse over
	 *  an OPAQUE overlay pixel is consumed and forwarded to the hidden client; a left press gives
	 *  Decal keyboard ownership until an explicit release condition. */
	TSharedPtr<FAcOverlayInputPreprocessor> OverlayInputPre;
	bool bShellModalActive = false;
	bool bLegacyViewActive = false;
	/** Cached client HWND (as void*, so windows.h stays out of this header); re-resolved if stale. */
	void* CachedClientHwnd = nullptr;
	void* ResolveClientHwnd();
	void RegisterOverlayInput();
	void UnregisterOverlayInput();
};
