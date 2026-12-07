#pragma once

#include "AcBridgeInputWriter.h"
#include "AcBridgeReaderTypes.h"
#include "AcDomain.h"
#include "AcPreWorldCreationField.h"
#include "Kit/AcUiKitTypes.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "AcBarberDomain.generated.h"

class FAcPreWorldArtAppearance;
class UAcBarberWidget;
class UAcBridgeSubsystem;
class UAcCharacterPreviewStage;
class UAcPreWorldArtSubsystem;
class UAcRetailBarberSurface;
class UAcUiWindowManager;
class UMaterialInterface;

/**
 * #2903 (protocol v139): the barber. The server opens retail's own barber page (gmBarberUI) when the player hands a
 * barber a Trade Note; the hidden client stays authoritative and the bridge drives that page, publishing the session
 * (AcBarberSession) and, through the creation channels flagged BARBER, the page's choices and its preview figure.
 * This domain shows the Barber window (UAcBarberWidget) while the session is open in world, and sends the player's
 * edits, Apply and Cancel back through the barber request (FAcBridgeInputWriter::SubmitBarberRequest).
 *
 * The window shows the bridge's echo with the player's pending edits laid over it, so a choice shows at once (the
 * creator's optimistic idea, ADR 0020 amendment #2154). One request is in flight at a time; edits made meanwhile
 * coalesce per target (the newest wins) and go once the bridge has answered the last. A refused edit or a new session
 * drops the pending edits back to the echo. Apply waits for the edits ahead of it and the window stays until the
 * session closes; Cancel (the window's close, Escape, ac_ui: the window hook) sends retail's Cancel and closes the
 * window at once, with no question (the player was warned when giving the note).
 *
 * Registered after the window manager, the character presentation (the preview stage dresses through it) and the
 * server dialogs.
 */
UCLASS()
class ACBRIDGE_API UAcBarberDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** The window's close, Escape and ac_ui all Cancel through here (the registry's Barber row is close-only). */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);

	/** The Barber window shows: a session is open in world and the player has not cancelled it. */
	bool IsWindowShown() const;
	/** The barber's choices and look for this session have arrived: the window can edit and Apply. */
	bool IsReady() const;
	/** Apply was asked and the session has not closed since (no edit is taken meanwhile). */
	bool IsApplying() const;
	/** The barber's catalog (valid while IsReady). */
	const FAcPreWorldCreationCatalogState& GetCatalog() const { return Catalog; }
	/** What the window shows: the bridge's echo with the pending edits laid over it. */
	AcPreWorldCreationProposal GetPresentedLook() const;
	uint32 GetHeritageKey() const { return Session.HeritageKey; }
	/** Bit i: retail offers body option i for this character. */
	uint32 GetOptionMask() const { return Session.OptionMask; }
	/** Body option Option as shown (a pending edit over the session's state). */
	bool IsOptionOn(int32 Option) const;
	/** One arrow of Field in Direction would change the look (and an edit is taken now). */
	bool CanStep(EAcPreWorldCreationField Field, int32 Direction) const;
	/** The window's own line: a refusal, or that Apply is under way; empty for none. */
	FText GetStatus() const;
	EAcUiTone GetStatusTone() const { return StatusTone; }
	/** The art's appearance colours (the swatches), or null without the art. */
	const FAcPreWorldArtAppearance* GetAppearance() const;
	/** What the window shows: the face set onto the window (the stage's figure material), or null while it is not standing. */
	UMaterialInterface* GetPreviewFigure() const;

	/** An arrow of Field's row: step it in Direction (AcPreWorldCreationStep::Step). */
	void Step(EAcPreWorldCreationField Field, int32 Direction);
	/** A swatch: pick Value for Field. */
	void Choose(EAcPreWorldCreationField Field, int32 Value);
	/** A shade stop: set Field's shade. */
	void ChooseShade(EAcPreWorldCreationField Field, float Shade);
	/** A body option's check box. */
	void SetOption(int32 Option, bool bOn);
	/** Retail's Apply, once the edits ahead of it have gone. */
	void Apply();
	/** Retail's Cancel: the window closes at once and the edits go. False when no window shows. */
	bool Cancel();

	void RotatePreview(float DeltaDegrees);
	/** Moves the view by these world units (right and up on screen), as the creator's right drag does. */
	void PanPreview(float DeltaHorizontal, float DeltaVertical);
	void ZoomPreview(float Notches);
	/** The face is presented at this size in screen pixels (the capture follows it, a tall one included). */
	void SetPreviewPresentedSize(const FVector2D& Pixels);
	/** The preview camera's distance from what it looks at (a pan's units per pointer unit follow it). */
	float GetPreviewDistance() const;

#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: no bridge; Window shows the barber, requests go to RequestSink (false: the bridge is busy). */
	void ConnectForTesting(UAcBarberWidget& InWindow,
		TFunction<bool(uint32 BridgeEpoch, uint32 SessionGeneration, const FAcBarberRequest& Request,
			uint32& OutPublishSeq)> RequestSink,
		TSharedPtr<const FAcPreWorldArtAppearance> InAppearance);
	/** Tests: one tick as the bridge's publications would drive it (null: unchanged since the last read). */
	void ApplyForTesting(const FAcBarberSessionState* InSession, const FAcPreWorldCreationCatalogState* InCatalog,
		const FAcPreWorldCreationStateState* InState, bool bInWorldNow, float Dt = 0.0f);
#endif

private:
	struct FBarberEdit
	{
		uint32 Operation = AC_BARBER_OP_NONE;
		uint32 Target = 0;
		int32 Value = 0;
		float Shade = 0.0f;
		/** The request's publish_seq once sent. */
		uint32 Seq = 0;
		/** Seconds since the bridge took it (a confirmation's age), or since it was sent (in flight). */
		float Seconds = 0.0f;
	};

	/** Take this tick's publications, move the requests on and show the outcome. */
	void Advance(const FAcBarberSessionState* InSession, const FAcPreWorldCreationCatalogState* InCatalog,
		const FAcPreWorldCreationStateState* InState, float Dt);
	void ApplySession(const FAcBarberSessionState& InSession);
	bool IsSessionOpen() const;
	/** Forget every edit, Apply and Cancel (a new session, a refusal of Apply's look, leaving the world). */
	void ResetEdits();
	/** Queue an edit for each barber field Next changes from the look shown. */
	void QueueChanges(const AcPreWorldCreationProposal& Next);
	void QueueEdit(const FBarberEdit& Edit);
	/** The edit changes nothing the bridge shows, and nothing for its target is on the way. */
	bool IsNoOp(const FBarberEdit& Edit) const;
	/** The echo (or the session, for a body option) shows the edit's value. */
	bool EchoShows(const FBarberEdit& Edit) const;
	/** Resolve the request in flight, send what is due. */
	void Pump(float Dt);
	void Resolve(const FBarberEdit& Edit, uint32 Result);
	bool Send(FBarberEdit& Edit);
	void SetStatus(const FText& Text, EAcUiTone Tone);
	/** What the window shows, as one number: the window is refreshed only when it changes. */
	uint32 ComputeViewKey() const;
	void RefreshWindow();
	void EnsureWindow();
	void TeardownWindow();
	void RefreshRetailSurface();
	void UpdatePreview(float Dt);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcPreWorldArtSubsystem> PreWorldArt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcBarberWidget> Window = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailBarberSurface> RetailSurface = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterPreviewStage> PreviewStage = nullptr;

	FAcBarberSessionState Session;
	FAcPreWorldCreationCatalogState Catalog;
	FAcPreWorldCreationStateState State;
	bool bHaveSession = false;
	bool bHaveCatalog = false;
	bool bHaveState = false;
	bool bInWorld = false;
	uint32 LastSessionSeq = 0u;
	uint32 LastCatalogSeq = 0u;
	uint32 LastStateSeq = 0u;

	/** Edits not yet sent, oldest first, one per target. */
	TArray<FBarberEdit> Pending;
	/** The request the bridge has not answered yet. */
	TOptional<FBarberEdit> InFlight;
	/** Edits the bridge took whose look has not reached the echo yet. */
	TArray<FBarberEdit> Confirming;
	bool bApplyQueued = false;
	/** The bridge took Apply: the window waits for the session to close. */
	bool bApplyTaken = false;
	bool bCancelQueued = false;
	/** The session the player cancelled: its window stays closed. */
	uint32 ClosedBridgeEpoch = 0u;
	uint32 ClosedGeneration = 0u;
	FText Status;
	EAcUiTone StatusTone = EAcUiTone::Normal;
	/** The view the window last showed (ComputeViewKey), while bViewKeyValid. */
	uint32 ViewKey = 0u;
	bool bViewKeyValid = false;

	/** Tests own the window: the domain neither creates nor removes it. */
	bool bWindowInjected = false;
	TSharedPtr<const FAcPreWorldArtAppearance> AppearanceOverride;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<bool(uint32, uint32, const FAcBarberRequest&, uint32&)> RequestSinkForTesting;
#endif
};
