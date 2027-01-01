#pragma once

#include "AcDomain.h"
#include "AcNativeRynthUi.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Styling/SlateBrush.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include <vector>

#include "AcRynthPanelsDomain.generated.h"

class FAcRynthPanelsInput;
class FWidgetPath;
class SAcRynthTextSink;
class SWidget;
class UAcLobbyDomain;
class UGameViewportClient;
class UTexture2D;
struct FCharacterEvent;
struct FKey;
struct FKeyEvent;
struct FPointerEvent;

/**
 * Rynth's panels on the native backend (RynthLink's "ui"; re/wire/native-rynthlink.md "Panels"). Rynth runs its
 * plugins' ImGui itself and sends the draw data; this domain keeps its textures, draws its latest frame over the
 * viewport, sends Rynth the area (UI_VIEW) and routes the player's input to it (UI_INPUT) as the frame's capture
 * flags say: a click or wheel over a Rynth window, and the keys while a Rynth window has the keyboard, are Rynth's
 * and never reach the game. ac.Rynth.Panels (or /rui in chat) turns the panels off and on.
 */
UCLASS()
class ACBRIDGE_API UAcRynthPanelsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void OnBridgeLost() override;
	void TickDomain(const FAcFrameContextV2& Context, float DeltaSeconds) override;

	/** The frame to draw, null while there is none or the panels are off. */
	const FAcRynthUiFrameRef& GetFrame() const { return Frame; }
	/** The brush for one of Rynth's textures; null for an id Rynth has not set. */
	const FSlateBrush* FindBrush(uint64 TextureId) const { return Brushes.Find(TextureId); }
	bool IsShowing() const { return bShowing; }
	bool IsRaisedOverMattekar() const { return bRaisedOverMattekar; }
	/** Give a higher-priority Mattekar shell modal (e.g. System Menu / Settings) exclusive input ownership. */
	void SetShellModalActive(bool bActive);
	bool IsShellModalActive() const { return bShellModalActive; }
	/** Whether a Rynth panel takes this button's press under the current viewport window order. */
	bool TakesPointerPressAt(const FVector2D& ScreenPosition, const FKey& Button, int32 UserIndex = 0) const;
	/** A pixel of Rynth's area to a screen position; false while the panels are not showing. */
	bool AreaToScreen(FVector2D& InOutPosition) const;

	/** Called by the input preprocessor (game thread). True when Rynth takes the event from the game. */
	bool HandlePointerMove(const FPointerEvent& Event);
	bool HandleMouseButton(const FPointerEvent& Event, bool bDown);
	bool HandleWheel(const FPointerEvent& Event);
	bool HandleKey(const FKeyEvent& Event, bool bDown);
	/** Called by the text sink while a Rynth text box wants typed characters. */
	void HandleCharacter(const FCharacterEvent& Event);

	/** Toggles the panels for the session (ac.Rynth.Panels); /rui in chat comes here. */
	static void TogglePanels();
	/**
	 * #10611: target Rynth panel scale for a viewport of AreaPixels: the DPI curve's own scale (UI Scale 100%
	 * on this screen, independent of Mattekar's UI Scale) times RynthWindowSize.
	 */
	static float ComputeUiScale(const FIntPoint& AreaPixels, float RynthWindowSize);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcRynthPanelsWindowOrderTest;
	friend class FAcRynthPanelsStalledHostTest;
	friend class FAcRynthPanelsDragAt200PercentTest;
#endif
	void TakeUpdates(class FAcNativeSession& Session);
	void ApplyTexture(const AcCore::RynthLink::FUiTexture& Texture);
	void ClearTextures();
	void EnsureOverlay(UGameViewportClient& Viewport);
	void PlaceOverlayWidget();
	void RemoveOverlay();
	void Hide();
	void NotePointerPress(bool bRynthTarget);
	bool IsHitAboveOverlay(const FWidgetPath& Path) const;
	bool IsHigherViewportLayerAt(const FVector2D& ScreenPosition, int32 UserIndex) const;
	bool IsCoveredAt(const FVector2D& ScreenPosition, int32 UserIndex) const;
	/** Tell Rynth the pointer left its area while covered by a Mattekar window; a no-op mid-drag. */
	void EndPointerHover();
	/** The pixel in Rynth's area under a screen point; false outside it. */
	bool ToAreaPixel(const FVector2D& ScreenPosition, FVector2f& OutPixel) const;
	/** What Rynth's last frame wants of the input; nothing while Rynth is stalled, and no keys after a press outside it. */
	uint8 GetCaptureFlags() const;
	/** Whether Rynth's last frame drew something at a pixel of its area. */
	bool DrawsAt(const FVector2f& Pixel) const;
	/** Whether a press or wheel here is Rynth's: exposed, drawn on, and wanted. */
	bool WantsPointerAt(const FVector2D& ScreenPosition, int32 UserIndex) const;
	/** Rynth's newest frame (null when the connection has none): it answers all input before it. */
	void TakeFrame(const FAcRynthUiFrameRef& NewFrame);
	/** Notices a Rynth that stopped answering input; true when it should be asked for a frame. */
	bool UpdateStall(double Now);
	/** A press outside Rynth ends its keyboard and text capture, and closes its popups. */
	void EndCaptureOutside();
	/** Lets go of every button and key Rynth holds (UI_INPUT's focus lost). */
	void ReleaseInput();
	void UpdateTextFocus(bool bWanted);

	UPROPERTY(Transient)
	TObjectPtr<UAcLobbyDomain> Lobby = nullptr;
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<UTexture2D>> Textures;
	TMap<uint64, FSlateBrush> Brushes;

	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SWidget> Overlay;
	TSharedPtr<SWidget> Canvas;
	TSharedPtr<SAcRynthTextSink> TextSink;
	TSharedPtr<FAcRynthPanelsInput> Input;

	FAcRynthUiFrameRef Frame;
	uint32 SessionEpoch = 0;
	uint32 Revision = 0;
	uint32 Generation = 0;
	int32 OverlayZOrder = 0;
	bool bShowing = false;
	bool bRaisedOverMattekar = false;
	bool bShellModalActive = false;
	bool bApplicationActive = true;
	/** Rynth wanted text at the last tick; the sink took the keyboard from FocusBeforeText then. */
	bool bTextWanted = false;
	TWeakPtr<SWidget> FocusBeforeText;
	/** Input for Rynth since the last tick, sent with the next one. */
	std::vector<uint8> PendingInput;
	TOptional<FVector2f> LastPointer;
	/** The mouse buttons (bit per ImGui button) and keys whose press went to Rynth: their release goes there too. */
	uint8 OwnedButtons = 0;
	TSet<uint32> OwnedKeys;
	/** A press, wheel or key went to Rynth and not the game since the last tick. */
	bool bInputTaken = false;
	/** The player pressed a button or key in Rynth's windows since the last tick. */
	bool bPlayerInput = false;
	/** When Rynth got the oldest such input that no frame has followed, and when it was asked for a frame since. */
	TOptional<double> UnansweredSince;
	TOptional<double> FrameRequestTime;
	/** Rynth stopped answering: the game has the input until the next frame. */
	bool bStalled = false;
	/** The player pressed outside Rynth: its frames' keyboard and text flags do not count until one drops them or the player presses in Rynth. */
	bool bKeyboardReleased = false;
	/** Rynth heard of a press outside it since its last frame. */
	bool bOutsidePressSent = false;
	/** A typed character's high surrogate, waiting for its low one. */
	TCHAR PendingHighSurrogate = 0;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<FWidgetPath(const FVector2D&, int32)> TestLocatePath;
	TOptional<FVector2D> TestAreaOrigin;
	TOptional<FVector2D> TestAreaSize;
#endif
};
