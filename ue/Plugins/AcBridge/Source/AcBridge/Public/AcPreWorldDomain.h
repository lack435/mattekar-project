#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcCharacterPreviewFraming.h"
#include "AcCoveredWorldRendering.h"
#include "AcCharacterDomain.h"
#include "AcInputActionCatalog.h"
#include "AcPreWorldCreationDraft.h"
#include "AcPreWorldModel.h"
#include "Async/Future.h"
#include "Engine/EngineTypes.h"
#include "Util/AcPresentationAssetLoad.h"
THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END
#include "AcPreWorldDomain.generated.h"

class UAcCharacterSceneDomain;
class UAcBridgeSubsystem;
class UAcCharacterPreviewStage;
class UAcLobbyDomain;
class UAcPreWorldScreen;
class UAcRetailRosterScreen;
class UAcRetailCreationScreen;
class FAcPreWorldNativeCreation;
namespace AcCore
{
	struct FStartingArms;
}
struct FKeyEvent;

struct FAcPreWorldPendingOperation
{
	bool bActive = false;
	uint64 RequestId = 0;
	uint32 RequestSeq = 0;
	uint32 BridgeEpoch = 0;
	uint64 SubmittedGeneration = 0;
	uint32 Operation = AC_PREWORLD_OPERATION_NONE;
	uint32 TargetGid = 0;
	double DeadlineSeconds = 0.0;
	/** When it was submitted (seconds, frame), for the Verbose round-trip timing. */
	double SubmittedSeconds = 0.0;
	uint64 SubmittedFrame = 0;
};

/**
 * #2248: a creator action asked for while the draft was still settling (ADR 0020: Randomize and Create act only
 * on a settled draft). It goes, once, when the draft has settled and the mailbox is free.
 */
enum class EAcPreWorldQueuedCreationAction : uint8
{
	None,
	Randomize,
	Submit,
	ConfirmUnusedAttributes,
};

/** ADR 0020 authoritative roster, retained operations, and pre-world UI owner. */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcPreWorldDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	UAcPreWorldDomain();
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	UAcPreWorldModel* GetModel() const { return Model; }
	bool IsRetailScreenPresented() const { return RetailRosterScreen || RetailCreationScreen; }
	bool RequestSelect(uint32 Gid);
	bool RequestEnter();
	/** On the way into the world, over character select or over the creator whose character the server just made. */
	bool IsEntering() const;
	bool CanRestoreSelectedCharacter() const;
	bool RequestRestoreSelectedCharacter();
	bool RequestDelete(
		uint32 Gid, const FString& ConfirmedName,
		uint32 ExpectedBridgeEpoch,
		uint64 ExpectedGeneration);
	bool RequestShutdown();
	/** ADR 0054: in lobby mode, character select offers the server list (the host closes the client). */
	bool IsServerListOffered() const;
	/** The server the character list is from, as it names itself; empty on the retail backend. */
	const FString& GetServerName() const { return ServerName; }
	bool RequestServerList();
	/**
	 * #5934: on the native backend, where Decal and the plugin host are installed, character select offers the
	 * lobby's saved Load Decal choice (lobby.json); it applies from this login's next world entry.
	 */
	bool IsLoadDecalOffered() const;
	bool IsLoadDecalChosen() const;
	/** Save the choice; false (nothing changed) when it could not be saved. */
	bool SetLoadDecal(bool bLoad);
	/**
	 * The lobby's saved Load RynthCore choice, offered on the native backend where RynthHost is installed (a launcher
	 * login never shows the lobby). Ticking it starts RynthHost and connects this login's link at once.
	 */
	bool IsLoadRynthCoreOffered() const;
	bool IsLoadRynthCoreChosen() const;
	/** Save the choice; false (nothing changed) when it could not be saved. */
	bool SetLoadRynthCore(bool bLoad);
	bool RequestBeginCreation();
	/** During OnPreWorldChanged: only the draft's attributes, and the credits they leave, have changed. */
	bool IsChangingAttributesOnly() const { return bChangingAttributesOnly; }
	/** Take a whole proposal as the creator's next draft (ADR 0020 optimistic draft): shown at once, sent when free. */
	bool RequestApplyCreation(
		const AcPreWorldCreationProposal& Proposal);
	/** Step a creation choice in the draft (AcPreWorldCreationStep); false when the step does nothing. */
	bool StepCreation(EAcPreWorldCreationField Field, int32 Index, int32 Direction);
	/**
	 * Pick Value for an appearance choice in the draft (#2156: a swatch), or set a shade field (a shade stop);
	 * false when it does nothing (the value already chosen, one the catalog does not offer). While a heritage,
	 * gender or profession edit settles, the value is kept and picked against the refit (true).
	 */
	bool ChooseCreation(EAcPreWorldCreationField Field, int32 Value);
	bool ChooseCreationShade(EAcPreWorldCreationField Field, float Shade);
	/** Whether a step of Field would change the draft now (an arrow is enabled). */
	bool CanStepCreation(EAcPreWorldCreationField Field, int32 Index, int32 Direction) const;
	/** The creator's choices as shown: the optimistic draft while one is pending, else the client's echo. */
	const AcPreWorldCreationProposal& GetPresentedCreation() const;
	/** True when the draft equals the echo and nothing is in flight: Create, Randomize act on the echo. */
	bool IsCreationSettled() const { return CreationDraft.IsSettled(); }
	/** True while a heritage, gender or profession edit is settling (its dependents show as updating). */
	bool IsCreationIdentityPending() const;
	/** The remaining credits the presented choices would leave (AcPreWorldCreationCredits). */
	int32 GetPresentedRemainingAttributeCredits() const;
	int32 GetPresentedRemainingSkillCredits() const;
	/**
	 * A skill's catalog definition (the Character domain's, ADR 0018), or null without one. The skills page
	 * asks as it draws: the Character domain registers after this one.
	 */
	const FAcCharacterCatalogEntry* FindSkillDefinition(uint32 SkillId) const;
	/** An attribute's name and description, the Character window's own (#10473), by its id (1 Strength .. 6 Self); null when unknown. */
	const FAcCharacterCatalogEntry* FindAttributeDefinition(uint32 AttributeId) const;
	/**
	 * Randomize, Create and Create with unused attributes act on the settled echo (ADR 0020). Asked while the
	 * draft settles (#2248), Randomize discards the unsent draft (it replaces every choice) and Create keeps it;
	 * either is queued and goes once the draft has settled. A later click replaces a queued one, and the draft
	 * takes no edit meanwhile. True when it was sent or queued. Scope is the native creator's (#6456: the
	 * hosted creator's per-page Random); the client's own creator randomizes the whole character.
	 */
	bool RequestRandomizeCreation(EAcPreWorldCreationRandomScope Scope = EAcPreWorldCreationRandomScope::Face);
	bool RequestSubmitCreation(const FString& RequestedName);
	bool RequestConfirmUnusedAttributes(
		const FString& RequestedName);
	/** The creator action waiting for the draft to settle (None without one). */
	EAcPreWorldQueuedCreationAction GetQueuedCreationAction() const { return QueuedCreationAction; }
	/** bKeepDraft: the native creator opens on this character again, while the session lasts. */
	bool RequestCancelCreation(bool bKeepDraft = false);
	/** The native creator's character is no longer the one it opened on. */
	bool HasCreationChanged() const;
	void RotatePreview(float DeltaDegrees);
	/** Moves the view by these world units (right and up on screen), within the pan limit at its distance. */
	void PanPreview(float DeltaHorizontal, float DeltaVertical);
	/** Zooms by Notches (positive in): each notch is a tenth closer (AcPreWorldZoomPreviewDistance). */
	void ZoomPreview(float Notches);
	/** Back to the current framing's view: its distance and focus, the default turn, no pan. */
	void ResetPreviewView();
	/**
	 * Frames the body or the face, from that framing's default view; the same framing again does nothing, except
	 * that the face is framed again for a new heritage (HeritageKey: the presented draft's), whose head sits
	 * elsewhere (#2198: the Gear Knight and the Olthoi).
	 */
	void SetPreviewFraming(EAcCharacterPreviewFraming Framing, uint32 HeritageKey);
	/** The step the creator shows now, for its view over the scene. */
	void ShowCreationStep(int32 Page, bool bClothing);
	EAcCharacterPreviewFraming GetPreviewFraming() const;
	float GetPreviewDistance() const;
	float GetPreviewYawDegrees() const;
	/** The preview's presented edge in screen pixels: its render target is sized to it (AcPreWorldPreviewTargetEdge). */
	void SetPreviewPresentedPixels(float Pixels);
	bool IsSelectionPending() const
	{
		return PendingOperation.bActive &&
			PendingOperation.Operation == AC_PREWORLD_OPERATION_SELECT;
	}
	uint32 GetPresentedSelectedGid() const
	{
		if (IsSelectionPending())
		{
			return PendingOperation.TargetGid;
		}
		const int64 SelectedGid =
			Model != nullptr ? Model->GetSelectedGid() : 0;
		return SelectedGid > 0 && SelectedGid <= MAX_uint32
			? static_cast<uint32>(SelectedGid) : 0u;
	}
	bool IsScreenPresent() const { return Screen || RetailRosterScreen || RetailCreationScreen; }
	bool HandleNativeRosterViewKey(const FKeyEvent& Event);
	bool IsPreviewPresent() const { return GetPreviewActor() != nullptr; }
	AActor* GetPreviewActor() const;
	uint64 GetScreenResponsiveUpdateCount() const;
	FVector2D GetScreenResponsiveFrameSize() const;
	uint64 GetScreenNarrationCount() const;
	int32 GetScreenCreationPage() const;
	FString GetScreenFocusedControlName() const;
	void RestoreScreenFocusAfterModal();
	/** #1961 part 2: the screen's brightness calibration, for tooling (false or empty with no screen). */
	bool OpenScreenBrightnessCalibration();
	bool SetScreenBrightnessCalibrationValue(float BrightnessEV);
	bool AnswerScreenBrightnessCalibration(bool bContinue);
	FString DescribeScreenBrightnessCalibration() const;
	/** #3699 tooling: the first-run keybind prompt. An unset Preset is Keep current. */
	bool OpenScreenKeybindPreset();
	bool AnswerScreenKeybindPreset(TOptional<EAcInputPreset> Preset);
	/** #3700 tooling: the prompt's Import (false when it is not offered). */
	bool ImportScreenKeybindPreset();
	FString DescribeScreenKeybindPreset() const;
	/** Tooling: show a creation page, and drive the preview's gestures (false with no screen or no input). */
	bool ShowScreenCreationPage(int32 Page);
	bool DragScreenPreview(const FVector2D& LocalDelta, bool bPan);
	bool WheelScreenPreview(float Notches);
	/** Tooling: step a creation field as its choice stepper does, or pick a start town as its marker does. */
	bool StepScreenCreationField(int32 Field, int32 Direction);
	bool ActivateScreenStartArea(int32 StartArea);
	/** Tooling: click a creator control by its widget name, as the pointer does (false when absent or disabled). */
	bool ClickScreenCreationControl(const FString& WidgetName);
	/** Tooling: the skills page as it reads now (UAcPreWorldScreen::DescribeCreationSkills). */
	FString DescribeScreenCreationSkills() const;
	/** The preview camera for tooling: "yaw,distance,pan_horizontal,pan_vertical,target_edge". */
	FString DescribePreviewCamera() const;
	uint64 GetAppliedPreviewGeneration() const;

private:
	friend class UAcBridgeSubsystem;
	/** Automation tests give the domain a model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	friend class UAcPreWorldScreen;
	/** Whether a press is the player's Original View toggle (their bound keys; F7 on retail's screens without one). */
	bool IsRosterViewTogglePress(const FKeyEvent& Event) const;
	friend class UAcRetailCreationScreen;
	friend class FAcRetailCreationHostTest;
	friend class FAcRetailCreationSliderDragTest;
	friend class FAcRetailCreationSkillThumbTest;
	friend class FAcRetailCreationSkillResortScrollTest;
	friend class FAcRetailCreationSummaryHowToTest;
	friend class FAcRetailCreationScrollbarsTest;
	friend class FAcRetailCreationSkillsHelpTest;
	friend class FAcPreWorldCoveredWorldTest;
	friend class FAcPreWorldNativeTemplateRefreshTest;
	friend class FAcPreWorldEnterCreatedTest;
	friend class FAcPreWorldNativeCustomDatTest;
	friend class FAcPreWorldCreationLockLifetimeTest;
	friend class FAcPreWorldKitIgnoresLocksTest;
	friend class FAcLoginLobbyOptionsScenarioTest;
	friend class FAcCharacterLeaveQuestionTest;
	friend class FAcPreWorldAttributeDragTest;
	void TickNative(const struct FAcNativeSessionUpdate* Update, float Dt);
	uint32 ResolveInitialNativeSelection(const struct FAcNativeSessionUpdate& Update);
	void ApplyNativeRoster(const struct FAcNativeSessionUpdate& Update, uint32 DesiredId, bool bCreating = false);
	bool SubmitNativeCreationOperation(uint32 Operation, const AcPreWorldCreationProposal* Proposal);
	void PublishNativeCreation(bool bAcknowledgeProposal = false);
	/**
	 * #6456: the hosted creator's attribute locks over the presented draft. A lock holds an attribute while
	 * another is dragged; the locks and the balancing's round-robin position clear when the heritage or
	 * profession changes, and on a new creator.
	 */
	bool IsCreationAttributeLocked(int32 Attribute) const;
	void ToggleCreationAttributeLock(int32 Attribute);
	void ClearCreationAttributeLocks();
	/** Clear the locks and the balancing position once the presented heritage or profession changes (each tick). */
	void ForgetStaleCreationAttributeLocks();
	/**
	 * Drag one attribute toward Wanted, balancing the others (AcPreWorldCreationCredits::DragAttribute): the unlocked
	 * ones with bHonorLocks (Original View, which shows its locks), else all of them (the kit creator, which shows
	 * none: a lock set in Original View must not hold an attribute there unseen).
	 */
	bool DragCreationAttribute(int32 Attribute, int32 Wanted, bool bHonorLocks);
	/** How high the kit creator's DragCreationAttribute can take Attribute, locks aside (AttributeCeiling). */
	int32 GetCreationAttributeCeiling(int32 Attribute) const;
	/** The presented attributes plus the attribute credits left: the pool a drag balances within. */
	int32 GetPresentedTotalAttributeCredits() const;
	/** Take Proposal as the draft; bAttributesOnly: it moves attributes and nothing else (IsChangingAttributesOnly). */
	bool ApplyCreationDraft(const AcPreWorldCreationProposal& Proposal, bool bAttributesOnly);
	bool bChangingAttributesOnly = false;
	/** The locks as of the presented heritage and profession (none once either changed). */
	uint8 GetCreationAttributeLocks() const;
	uint8 CreationAttributeLocks = 0;
	int32 CreationBalanceNext = 0;
	uint32 CreationLockHeritage = 0;
	int32 CreationLockTemplate = 0;
	TSharedPtr<FAcPreWorldNativeCreation> NativeCreation;
	/** Unsent presentation state survives switching between the two native creators. */
	int32 NativeCreationPage = 0;
	TOptional<FString> NativeCreationName;
	/** What the native creator opened on (HasCreationChanged), and whether that was a character left there before. */
	struct FNativeCreationOpening
	{
		AcPreWorldCreationProposal Choices{};
		FString Name;
		bool bKept = false;
	};
	FNativeCreationOpening NativeCreationOpening;
	/** A character left in the native creator (RequestCancelCreation), for it to open on again. */
	struct FKeptNativeCreation
	{
		TSharedPtr<FAcPreWorldNativeCreation> Creation;
		FString Name;
		int32 Page = 0;
		/** It was left there; false for a character the creator made to open on. */
		bool bKept = false;
	};
	FKeptNativeCreation KeptNativeCreation;
	bool bKeepNativeCreation = false;
	void OpenNativeCreation(const FAcNativeSessionUpdate& Update, FKeptNativeCreation&& Opening);
	void LeaveNativeCreation(const FAcNativeSessionUpdate& Update);
	/** The creator is done with: its character was made, or the session has gone on without it. */
	void EndNativeCreation();
	/** The server made the draft's character: it enters the world at once, as retail has it (#10181). */
	void EnterCreated(const FAcNativeSessionUpdate& Update);
	/** Character select with the created character chosen, for one that could not enter. */
	void ShowCreatedInRoster(const FAcNativeSessionUpdate& Update, uint32 CharacterId);
	/** The character just made, while it enters the world; the creator stays up until the world covers it. */
	uint32 EnteringCreatedId = 0;
	uint32 NativeCreationRequestId = 0;
	uint32 NativeDeletionRequestId = 0;
	uint32 NativeRestoreRequestId = 0;
	bool SubmitNativeDeletion(uint32 CharacterId, const FString& ConfirmedName);
	uint64 NativeRevision = 0;
	/** Waiting for UAcCharacterLookDomain to finish its initial load so character select can pick the last played character (#9909). */
	bool bAwaitingInitialLookSelection = false;
	FString ServerName;
	void ApplySnapshot(const struct FAcPreWorldSnapshotState& Snapshot);
	void ProcessOperationResult(
		const struct FAcPreWorldOperationResultState& Result);
	bool SubmitOperation(
		uint32 Operation, uint32 TargetGid,
		const AcPreWorldCreationProposal* Proposal = nullptr,
		const FString* DeletionConfirmedName = nullptr);
	/** True unless an operation other than the draft's own proposal is pending (the draft must not queue behind it). */
	bool CanEditCreationDraft() const;
	/** Send the draft's due proposal if the mailbox is free; a refused submission snaps back when asked to. */
	void PumpCreationDraft(bool bSnapBackOnFailure);
	/** True while the creator's draft takes an edit: creating, with a fresh catalog and state, nothing else pending. */
	bool CanEditCreationNow() const;
	/** What a draft edit's verdict does: report a refusal for credits, show and send an applied edit. */
	bool FinishCreationEdit(EAcPreWorldDraftEdit Edit);
	/** Creating, connected and fresh, with a catalog and a state: what Randomize and Create need besides a settled draft. */
	bool CanActOnCreation() const;
	/**
	 * Queue Action behind the settling draft when only the draft is pending (its proposal in flight, an unsent
	 * edit, or the last terminal unacknowledged); false when it can go now or cannot go at all.
	 */
	bool QueueCreationActionIfSettling(EAcPreWorldQueuedCreationAction Action, const FString& RequestedName);
	/** Send the queued action once the draft has settled and the mailbox is free. */
	void PumpQueuedCreationAction();
	/** A refused draft drops a queued Create (the choices it was asked on are gone); a queued Randomize stays. */
	void DropQueuedCreateOnRefusal();
	void EnsureScreen();
	void TeardownScreen();
	bool EnsureRetailRosterScreen();
	bool EnsureRetailCreationScreen();
	void TeardownRetailRosterScreen();
	FAcCoveredWorldRendering CoveredWorldRendering;
	void UpdatePreview(float Dt);
	/** Stands the draft's figure in its heritage's scene (#9476) and moves its view; false with no scene to stand in. */
	bool UpdateCreationScene(float Dt);
	/** Has the scene make the places near Place in the list of heritages ready, the towns' first once one is to be chosen. */
	void WantCreationPlaces(UAcCharacterSceneDomain& Scene, uint32 Place);
	/** Has the place of the heritage or town the player is about to choose made ready first. */
	void PointAtCreationPlace(UAcCharacterSceneDomain& Scene, bool bTowns);
	/** Over the scene, show the draft's figure without its headgear while the player chooses its hair. The draft keeps it. */
	void SetCreationBareHeaded(bool bBareHeaded) { bCreationBareHeaded = bBareHeaded; }
	/** The server made the draft's character: character select is told how they look. */
	void RememberCreatedLook(const FAcNativeSessionUpdate& Update);
	/** The creator has closed: the scene's camera steps back for the character list. */
	void LeaveCreationScene();
	/** The arms the draft's figure holds where its page is about them, by the gear a new character gets. */
	AcCore::FStartingArms FindCreationArms() const;
	/** Puts Arms in Look's hands. Without them, or where the player's DATs lack one, Stance becomes the relaxed one. */
	void ArmCreationFigure(const AcCore::FStartingArms& Arms, struct FAcComposedLook& Look,
		struct FAcCharacterSceneStance& Stance) const;
	/** The server is listed as one whose starting gear is known: ACE, with ACE's skills. Else nothing is said of it. */
	bool KnowsStartingGear() const;
	TArray<struct FAcCharacterCreateGearItem> ListCreationGear() const;
	/** What one skill gives when it is trained, "a Training Shortbow and 250 Arrows"; empty as above. */
	FText DescribeSkillGear(int32 SkillId) const;
	/** Turns the scene's figure back to face the camera. */
	void FaceCreationCamera();
	/** The scene the creator's figure stands in; null while there is none. */
	class UAcCharacterSceneDomain* FindCreationScene() const;
	void TeardownPreview();
	/** True when tearing down a world of this type at the roster should close the hidden client. */
	bool ShouldCloseClientOnTeardown(EWorldType::Type WorldType) const;
	FString ResultMessage(
		uint32 TerminalState, uint32 ErrorCode,
		uint32 Operation) const;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcPreWorldModel> Model;
	/** The lobby (registered before this domain); in lobby mode a lost client returns there, never quits. */
	UPROPERTY(Transient) TObjectPtr<UAcLobbyDomain> Lobby = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcPreWorldScreen> Screen;
	UPROPERTY(Transient) TObjectPtr<UAcRetailRosterScreen> RetailRosterScreen = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailCreationScreen> RetailCreationScreen = nullptr;
	bool bPreferRetailRoster = false;
	/** The world-entry assets (AcWorldEntryAssets), loaded asynchronously from the first roster tick. */
	FAcPresentationAssetLoad WorldEntryAssets;
	/** Entry data parsed on workers from the first roster tick (#8357: the portal contract table, the star
	 *  catalogue); waited out at teardown. */
	TArray<TFuture<void>> EntryDataPrewarms;
	/**
	 * The creation preview: the dressed figure on its stage, its camera and its capture (#2903: the stage a barber
	 * reuses in world). A default subobject, so a domain exercised without Initialize (tests) frames it too.
	 */
	UPROPERTY(Transient) TObjectPtr<UAcCharacterPreviewStage> PreviewStage = nullptr;
	/** The look the scene was last given (UpdateCreationScene); 0 while the creator is closed. */
	uint32 CreationSceneSignature = 0;
	/** The heritage whose scene it was last shown in. */
	uint32 CreationScenePlace = 0;
	/** What the scene was last told to make ready ahead for the creator (WantCreationPlaces); 0 while it is closed. */
	uint32 CreationPlacesWanted = 0;
	/** The place PointAtCreationPlace last told of; 0 for none. */
	uint32 CreationPlacePointed = 0;
	/** The creator's view over the scene: how near the camera is asked to stand, and the turn still to make. */
	TPimplPtr<class FAcCreationZoom> CreationZoom;
	float CreationTurn = 0.0f;
	bool bCreationBareHeaded = false;
	/** The draft's preview without headgear, as last built (UpdateCreationScene). */
	FAcPreWorldCreationStateState CreationBareHead;
	uint32 PreviewBarberHeritage = 0;
	uint32 PreviewBarberGender = 0;
	uint32 PreviewBarberEnvironment = 0;
	uint32 LastSnapshotSeq = 0u;
	uint32 LastCreationCatalogSeq = 0u;
	uint32 LastCreationStateSeq = 0u;
	uint32 LastResultSeq = 0u;
	uint32 PendingAckPublishedSeq = 0u;
	uint32 PendingAckRequestSeq = 0u;
	uint64 PendingAckRequestId = 0u;
	uint32 PendingAckTerminalState = 0u;
	uint32 PresentedBridgeEpoch = 0u;
	/** The last creation terminal's submit time, until its echo is read (Verbose timing only). */
	double TimedEchoSubmittedSeconds = 0.0;
	uint64 TimedEchoSubmittedFrame = 0u;
	bool bShutdownAwaitingDisconnect = false;
	FAcPreWorldPendingOperation PendingOperation;
	/** The creator's optimistic draft (ADR 0020): edits show at once and coalesce, one proposal in flight. */
	FAcPreWorldCreationDraft CreationDraft;
	/** The draft's in-flight proposal succeeded this tick: rebase it once the tick's echo is read. */
	bool bCreationDraftAppliedThisTick = false;
	/** Cancel was asked for while a draft proposal was in flight: it goes when that one answers. */
	bool bCancelCreationQueued = false;
	/** Consecutive ticks the writer refused the draft's due proposal; at the limit the draft snaps back. */
	int32 CreationDraftSubmitFailures = 0;
	/** Consecutive ticks the writer refused the queued Cancel; at the limit it is dropped (its reason shows). */
	int32 QueuedCancelSubmitFailures = 0;
	/** #2248: the Randomize or Create waiting for the draft to settle, and the name a Create was asked with. */
	EAcPreWorldQueuedCreationAction QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	/** The scope of the Randomize being sent or queued. */
	EAcPreWorldCreationRandomScope RandomizeScope = EAcPreWorldCreationRandomScope::Face;
	FString QueuedCreationName;
	/** Consecutive ticks the writer refused the queued action; at the limit it is dropped (its reason shows). */
	int32 QueuedCreationSubmitFailures = 0;
	/** Tests only: where SubmitOperation sends (no bridge); true when the operation was accepted. */
	TFunction<bool(uint32 Operation)> TestOperationSender;
	static constexpr int32 MaxCreationDraftSubmitFailures = 10;
	/** Tests only (no subsystem there): the skill definitions FindSkillDefinition answers with. */
	TMap<uint32, FAcCharacterCatalogEntry> SkillDefinitionsForTests;
	/** Tests only: what FindAttributeDefinition answers with. */
	TMap<uint32, FAcCharacterCatalogEntry> AttributeDefinitionsForTests;
};
