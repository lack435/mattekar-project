#pragma once

#include "AcDomain.h"
#include "AcNativeRynthUi.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Styling/SlateBrush.h"
#include "Templates/SharedPointer.h"

#include <vector>

#include "AcRynthPanelsDomain.generated.h"

class FAcRynthPanelsInput;
class SAcRynthTextSink;
class SWidget;
class UAcLobbyDomain;
class UGameViewportClient;
class UTexture2D;
struct FCharacterEvent;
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

private:
	void TakeUpdates(class FAcNativeSession& Session);
	void ApplyTexture(const AcCore::RynthLink::FUiTexture& Texture);
	void ClearTextures();
	void EnsureOverlay(UGameViewportClient& Viewport);
	void RemoveOverlay();
	void Hide();
	/** The pixel in Rynth's area under a screen point; false outside it. */
	bool ToAreaPixel(const FVector2D& ScreenPosition, FVector2f& OutPixel) const;
	uint8 GetCaptureFlags() const;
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
	bool bShowing = false;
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
	/** A typed character's high surrogate, waiting for its low one. */
	TCHAR PendingHighSurrogate = 0;
};
