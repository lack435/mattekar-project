#pragma once

#include "UObject/Object.h"
#include "AcCoveredWorldRendering.h"
#include "AcRetailUserPreferences.h"
#include "AcLegacyViewSurface.generated.h"

class UAcLegacyViewDomain;
class UGameViewportClient;
class UTexture2D;
class STextBlock;
class SWidget;
class SAcOriginalViewBrightness;
struct FSlateBrush;
struct FGeometry;
struct FAcLegacyFrame;

// Original View on-screen surface (extracted from the UAcLegacyViewDomain god-class). Owns the visual
// presentation layer: the transient BGRA frame texture, the Slate overlay/border/scale-box/image that
// draws it above the Mattekar composite, the status-text overlay, and the entry-hint timing. It knows
// how to put a decoded legacy frame + status message on screen; it does NOT own the frame descriptor,
// the accept/mode state machine, or the input bridge -- those stay on the domain, which decodes each
// frame and drives this surface through the calls below. The domain owns one instance and reads the
// source dimensions / status inputs it needs back through the friend Owner.
UCLASS()
class UAcLegacyViewSurface : public UObject
{
	GENERATED_BODY()

public:
	// Bind the owning domain (called from UAcLegacyViewDomain::Initialize). The frame descriptor,
	// mode, certification-frozen flag, last-accepted clock and subsystem stay owned by the domain and
	// are read live via Owner.
	void Initialize(UAcLegacyViewDomain& InOwner);

	// Lazily build the viewport widget (SOverlay: scaled frame image + bottom status text) at the
	// domain's source resolution, adding it above the ADR 0012 portal composite. Returns whether the
	// widget is now valid (false when there is no game viewport yet). Idempotent.
	bool EnsureWidget();

	// Tear down the widget + drop the frame texture, draining any queued texture upload first (called
	// from RequestExit / Deinitialize). Resumes the world render before the world is exposed.
	// Idempotent.
	void RemoveWidget();

	// #4248: the opaque surface hides the whole game viewport, so while it is up the viewport skips
	// its 3D world render (the shared FAcCoveredWorldRendering claim; sim, streaming and domain ticks
	// keep running). ac.LegacyView.RenderCoveredWorld 1 keeps rendering it, for A/B comparison.
	// Re-evaluated every Original View tick so the cvar applies live. Idempotent.
	void UpdateWorldRenderingCover();

	// Apply the display ramp above the composed Original View. A null viewport removes it.
	void UpdateBrightness(UGameViewportClient* Viewport);

	bool IsWidgetValid() const;
#if WITH_DEV_AUTOMATION_TESTS
	bool OwnsFrameBackdrop(const SWidget& Widget) const;
	bool OwnsBrightnessLayer(const SWidget& Widget) const;
#endif

	// The frame image's live geometry, for the domain's screen<->client coordinate mapping. Returns a
	// default geometry when the widget is absent; pair with HasFrameImage().
	bool HasFrameImage() const { return FrameImage.IsValid(); }
	FGeometry GetFrameImageGeometry() const;

	// Make the root widget hit-test invisible (the entry cut, once Original View is presenting).
	void SetRootHitTestInvisible();

	// Upload a decoded BGRA frame into the transient texture (recreating it on a resolution change),
	// forcing opaque alpha for the Slate composite. Returns false if the texture could not be made.
	bool UpdateTexture(const FAcLegacyFrame& Frame);

	// Refresh the bottom status overlay for this tick (recovering / preparing / return-hint / hidden),
	// reading the frame-age, teleport, frozen, clean-feed and input-binding inputs through Owner.
	// The cinematic clean feed hides every line and leaves an unseen hint pending.
	void UpdateStatusSurface(double NowSeconds);

	// Certification freeze hides the status overlay and marks the entry hint as already shown.
	void NotifyCertificationFrozen();

	// Arm the "press <toggle> to return" hint for a few seconds after entry, unless it has shown.
	void ArmEntryHint(double CutSeconds);

	// #7437: the emulated Original View (every player's since #5749) draws no client frame, so this
	// surface's own widget never goes up for it. Its entry hint is a line of its own over retail's UI:
	// armed at each entry, it names the toggle's bound key, fades out, and is hidden while the
	// cinematic clean feed or a certification freeze is on. Remove takes it down (the return).
	void ArmEmulationHint(double CutSeconds);
	void UpdateEmulationHint(double NowSeconds);
	void RemoveEmulationHint();
#if WITH_DEV_AUTOMATION_TESTS
	bool IsEmulationHintShown() const;
	FString GetEmulationHintText() const;
	float GetEmulationHintOpacity() const;
#endif

private:
	FString MakeEntryHintText() const;

	// The owning domain, read live for the source dimensions, the certification-frozen flag, the
	// last-accepted clock, and the subsystem (teleport + input binding). A raw back-pointer is safe:
	// the domain owns this surface by UPROPERTY, so the two are collected together and the domain
	// always outlives the surface.
	UAcLegacyViewDomain* Owner = nullptr;

	/** The transient BGRA frame texture the Slate image samples (kept a UPROPERTY so the runtime
	 *  texture is GC-rooted exactly as it was on the owning domain). */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> FrameTexture;
	TSharedPtr<SWidget> RootWidget;
	TSharedPtr<SWidget> FrameBackdrop;
	// The game viewport RootWidget was added to: the world-render cover applies to that one only,
	// and RemoveWidget removes the widget from it.
	TWeakObjectPtr<UGameViewportClient> CoveredViewport;
	FAcCoveredWorldRendering CoveredWorldRendering;
	FAcRetailPreferenceReader BrightnessPreferences;
	TWeakObjectPtr<UGameViewportClient> BrightnessViewport;
	TSharedPtr<SAcOriginalViewBrightness> BrightnessLayer;
	float ScreenBrightness = 0.0f;
	TSharedPtr<FSlateBrush> FrameBrush;
	// The opaque frame image (a file-local leaf widget in the .cpp); only its geometry is read here.
	TSharedPtr<SWidget> FrameImage;
	TSharedPtr<STextBlock> StatusText;
	bool bHintHasShown = false;
	// The armed hint reached the screen during this entry's window (not hidden by the clean feed
	// or covered by another status line); only then does its expiry set bHintHasShown.
	bool bHintDisplayed = false;
	double HintUntilSeconds = 0.0;
	// #7437: the emulated Original View's entry hint, on the viewport it was added to.
	TSharedPtr<SWidget> EmulationHintRoot;
	TSharedPtr<STextBlock> EmulationHintText;
	TWeakObjectPtr<UGameViewportClient> EmulationHintViewport;
	double EmulationHintUntilSeconds = 0.0;
};
