#pragma once

#include "AcNativeRynthUi.h"
#include "AcNativeSessionTypes.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

#include <optional>

namespace AcCore
{
	struct FCreatureSeparationTuning;
	struct FClientRuleProfile;
	struct FSpellBase;
	struct FWorldDropDecision;
}

/** One login attempt. The game thread submits commands and polls snapshots. */
class ACCLIENTNATIVE_API FAcNativeSession final
{
public:
	/**
	 * Takes the password for this one attempt and clears the caller's string. bDecalEndpoint opens the
	 * local endpoint a Decal plugin host attaches to (where Decal is installed, so a Load Decal ticked at
	 * character select can still start one; -MattekarNativeDecal forces it). Plugins see chat and prompts
	 * first only while SetDecalHostActive says a host runs. bRynthLinkEndpoint opens the RynthLink the same way
	 * (where RynthHost is installed, so a Load RynthCore ticked at character select can still connect it);
	 * ac.Native.RynthLink decides whether it connects at login, and SetRynthLinkConnect changes that later.
	 * bGdleServer sends the account and password as GDLE servers of every age take them. bKnownClassicGdl says the
	 * server was seen to be a classic GDL one, so it gets longer to answer before the login
	 * request is sent again, and its rules hold if the check gets no answer.
	 */
	static TUniquePtr<FAcNativeSession> Start(const FString& Host, uint16 Port, const FString& Account,
		FString& Password, const FString& DatDirectory, bool bDecalEndpoint, const FString& OverlaySourceKey = {},
		bool bRynthLinkEndpoint = false, bool bGdleServer = false, bool bKnownClassicGdl = false);
	~FAcNativeSession();

	bool Poll(FAcNativeSessionUpdate& InOutUpdate) const;
	const FString& GetDatDirectory() const;
	const AcCore::FClientRuleProfile& GetClientRules() const;
	bool IsCurrentWorldEntry(uint64 WorldEntrySequence) const;
	void SetViewer(uint64 WorldEntrySequence, uint16 TeleportStamp, uint32 ViewGeneration,
		const FAcNativeViewerControls* Controls, uint64 RequestFrame);
	/** Copy the placed-object view and paired presentation data for the observed world entry. */
	bool CopyWorldFrame(uint64 WorldEntrySequence, AcBridgeFrame& Out, uint16& OutTeleportStamp,
		AcNameplateFrame* OutNameplates = nullptr, FAcNativeOriginalViewFrame* OutOriginalView = nullptr,
		AcTranslucencyFrame* OutTranslucency = nullptr,
		struct AcAttachmentFrame* OutAttachments = nullptr, AcAnimationPartFrame* OutParts = nullptr,
		uint32* OutSoundSequence = nullptr) const;
	void ObservePublishedFrame(uint32 Epoch);
	bool CopyTeleport(uint64 WorldEntrySequence, FAcNativeTeleportState& Out) const;
	bool RequestTeleportReady(uint64 WorldEntrySequence, uint32 Sequence, uint32 DestinationCell);
	bool RequestLogoffCovered(uint64 WorldEntrySequence);
	bool CopyVitals(AcVitals& Out) const;
	bool CopyCharacter(uint32& InOutRevision, FAcNativeCharacterData& Out) const;
	/** #5403: the player's contract trackers, each row's receipt on the synchronised game clock; false when unchanged. */
	bool CopyContracts(uint32& InOutRevision, FAcNativeContracts& Out) const;
	/** #5403: retail's Contracts tab Abandon (CM_Social::Event_AbandonContract, 0x0316), with no confirmation. */
	EAcNativeGameplayResult RequestAbandonContract(uint32 ContractId);
	bool CopyTitles(uint32& InOutRevision, FAcNativeTitleSnapshot& Out) const;
	bool RequestTitle(uint32 PlayerId, uint32 Revision, uint32 TitleId);
	bool RequestCharacterAdvance(const FAcNativeCharacterAdvanceRequest& Request, uint32& OutSequence);
	bool CopyCharacterAdvanceResult(uint32& InOutSequence, FAcNativeCharacterAdvanceResult& Out) const;
	bool CopyInventory(uint32& InOutRevision, AcInventorySnapshot& Out) const;
	bool CopyCombatBar(uint32& InOutRevision, uint32& OutMode, AcCombatBar& Out, FAcNativeSpellFavorites& OutFavorites) const;
	bool CopyCombatSnapshot(uint32 PlayerId, FAcNativeCombatSnapshot& Out) const;
	/** The character's casts under way, and how the latest ones ended. */
	bool CopyCasts(FAcNativeCastSnapshot& Out) const;
	bool CopyComponents(TArray<FAcNativeComponentDefinition>& Out) const;
	bool CopyPlayerState(uint32& InOutRevision, FAcNativePlayerState& Out) const;
	EAcNativeGameplayResult RequestPlayerState(const FAcNativePlayerStateCommand& Command);
	bool CopySpellbook(uint32& InOutRevision, FAcNativeSpellbook& Out) const;
	/** SpellId's entry in the DAT's spell table, learned or not; false outside the world or for an id it lacks. */
	bool FindSpellDefinition(uint32 SpellId, AcCore::FSpellBase& Out) const;
	bool CopyBook(uint32& InOutRevision, FAcNativeBookSnapshot& Out) const;
	bool RequestBook(FAcNativeBookCommand Command, uint32& OutRequest);
	bool CopyAppraisals(uint32& InOutRevision, TArray<FAcNativeAppraisalRef>& Out) const;
	bool RequestInscription(FAcNativeInscriptionCommand Command, uint32& OutSequence);
	bool CopyInscriptionResult(FAcNativeInscriptionResult& Out) const;
	bool CopyHousingProfile(uint32& InOutRevision, FAcNativeHousingProfile& Out) const;
	bool CopyHousingState(uint32& InOutRevision, FAcNativeHousingState& Out) const;
	bool CopyHousingAccess(uint32& InOutRevision, FAcNativeHousingAccess& Out) const;
	void DismissHousing(uint32 MarkerId);
	bool RequestHousingPayment(const FAcNativeHousingPayment& Payment);
	bool RequestHousingManagement(const FAcNativeHousingManagement& Request);
	bool TakeHousingResult(uint64 RequestId, FAcNativeHousingResult& Out);
	bool CopyVendor(uint32& InOutRevision, AcVendorSnapshot& Out) const;
	bool CopyVendorStage(FAcNativeVendorStageView& InOut) const;
	// The revision at acceptance, or zero when refused.
	uint64 EditVendorStage(const FAcNativeVendorStageEdit& Edit);
	bool CopyExternalContainer(uint32& InOutRevision, AcExternalContainerSnapshot& Out) const;
	bool CopyTrade(uint32& InOutRevision, AcTradeSession& Out, TArray<AcInventoryNode>& OutSelfItems,
		TArray<AcInventoryNode>& OutPartnerItems, uint32& OutCompletionCount) const;
	bool CopyChess(uint32& InOutRevision, AcMiniGameSession& Out) const;
	bool CopyBarber(uint32& InOutRevision, FAcNativeBarberState& Out) const;
	bool RequestBarber(const AcBarberRequest& Request, uint32& OutSequence);
	EAcNativeGameplayResult RequestChess(AcMiniGameRequest Request);
	bool CopyServerDialogs(uint32& InOutRevision, FAcNativeServerDialogSnapshot& Out) const;
	bool AnswerServerDialog(uint32 Serial, bool bAccepted);
	FAcNativeSalvagePanel CopySalvagePanel() const;
	bool EditSalvage(uint32 Generation, uint32 ItemId, bool bStage, bool bPreview, FString& OutReason);
	void CloseSalvage(uint32 Generation);
	EAcNativeGameplayResult RequestSalvage(const FAcNativeSalvageCommand& Command);
	bool TakeSalvageResult(AcCraftingOperationResult& Out);
	bool CopyCraftingPrompt(uint32& InOutRevision, FAcNativeCraftingPrompt& Out) const;
	/** #7113: whether the source in target mode takes TargetId, by retail's quiet check; unset when it cannot be asked. */
	std::optional<bool> IsUseTargetCompatible(uint32 SourceId, uint32 TargetId) const;
	/** #9506: AcCore::IsAimTarget for the player, something that stands in the world, or (when bAllowCarried) a carried item. */
	bool IsAimTarget(uint32 SourceId, uint32 TargetId, bool bAllowCarried = false) const;
	/** #9506: AcCore::IsGiveTarget for someone who stands in the world. */
	bool IsGiveTarget(uint32 TargetId) const;
	/** #10470: AcCore::CanBeOfferedItems. */
	bool CanBeOfferedItems(uint32 TargetId) const;
	/** Whether the object stands or lies in the world, with nobody carrying or wearing it. */
	bool IsPlaced(uint32 ObjectId) const;
	uint32 GetPlayerObjectId() const;
	EAcNativeGameplayResult AnswerConfirmation(const FAcNativeConfirmationAnswer& Answer);
	bool CopySocial(uint32& InOutRevision, FAcNativeSocialSnapshot& Out) const;
	EAcNativeGameplayResult RequestSocial(const FAcNativeSocialCommand& Command);
	bool IsOtherPlayer(uint32 ObjectId) const;
	/** Where Quantity of ItemId goes when it is released over TargetId (0: the bare ground); false out of the world. */
	bool PlanWorldDrop(uint32 ItemId, uint32 TargetId, uint32 Quantity, AcCore::FWorldDropDecision& Out) const;
	EAcNativeGameplayResult RequestVendor(const FAcNativeVendorCommand& Command);
	EAcNativeGameplayResult RequestTrade(const FAcNativeTradeCommand& Command);
	/** Cast on TargetId, else on the selection. */
	EAcNativeGameplayResult RequestSpellCast(uint32 SpellId, uint32 TargetId = 0);
	/** #10024: who a gamepad gives a helpful item spell now (AcCore::FindHelpfulSpellTarget), and what the player may choose for it (the player, then
	 *  what is worn, wielded and a shield carried). False for any other spell. */
	bool FindHelpfulSpellAim(uint32 SpellId, uint32& OutTarget, TArray<uint32>& OutChoices) const;
	EAcNativeGameplayResult RequestCombat(const FAcNativeCombatInput& Input);
	uint32 ReadPhysicalAttackBindingMode() const;
	/** #7432: the stance a change is on its way to (retail's combat-mode value), 0 while none is pending. */
	uint32 ReadRequestedCombatMode() const;
	EAcNativeGameplayResult RequestMovementAction(EAcNativeMovementAction Action);
	EAcNativeGameplayResult RequestAnimationEmote(uint32 Command);
	EAcNativeGameplayResult RequestInventory(const AcCore::FInventoryIntent& Intent, uint64 RequestId = 0);
	bool TakeInventoryResult(FAcNativeInventoryResult& Out);
	/** #10610: whether ObjectId is a known, openable world container (not owned, not locked) for mod OpenContainer. */
	EAcNativeOpenContainerCheck CheckOpenContainer(uint32 ObjectId, FString& OutReason) const;
	EAcNativeGameplayResult RequestAppraise(uint32 ObjectId, bool bBackground = false, bool bHoldAdminTarget = false,
		bool bHover = false);
	/** #10582: background appraisal for UI mods; uses Plugin priority in the pacer and never selects or holds admin target. */
	EAcNativeGameplayResult RequestModAppraise(uint32 ObjectId);
	/** Whether the session currently knows ObjectId (in world, owned, open container, or active vendor stock). */
	bool IsObjectKnown(uint32 ObjectId) const;
	/** The latest retained native appraisal for ObjectId, or null when none is retained. */
	TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe> FindAppraisal(uint32 ObjectId) const;
	/** Whether an appraisal for ObjectId (requested at or after AfterSeconds) is still waiting, has gone out, or neither. */
	EAcNativeAppraisalDispatch GetAppraisalDispatch(uint32 ObjectId, double AfterSeconds, double& OutSentAtSeconds) const;
	double GetLastPlayerCommandSeconds() const;
	/** When a target-using admin command or explicit admin appraise last used the server's last-appraised object. */
	double GetLastAdminTargetSeconds() const;
	void SetSelection(uint32 ObjectId);
	void ObserveSelectionView(uint64 WorldEntrySequence, EAcNativeSelectionViewEvent Event,
		TFunctionRef<bool(uint32)> WasDrawn);
	/** #5765: retail's keyboard selection keys (Closest, Next and Previous Monster, ...), by retail input action. */
	EAcNativeGameplayResult RequestSelectionKey(uint32 RetailAction);
	/** #9506: a gamepad's use and target buttons. With AimSourceId, the target ones step among what that item can be used on.
	 *  BehindWall: objects near the player whose corpses the use one leaves alone. InSight: all the player
	 *  sees, which the target ones take first; unset when nobody looked. bTakesCaster: a helpful spell that goes on the
	 *  player too. ShownUseId: what the player was shown the use one uses, which it takes while it still can. */
	EAcNativeGameplayResult RequestFocusAction(EAcNativeFocusAction Action, uint32 AimSourceId = 0, bool bHelpsOthers = false,
		bool bToGive = false, TArray<uint32> BehindWall = {}, TOptional<TArray<uint32>> InSight = {},
		bool bTakesCaster = false, uint32 ShownUseId = 0);
	/** #10023: asks what the use button would use, with the corpses in BehindWall left alone. ShownId is what the player
	 *  is shown now. The answer comes with CopyUseHint: it selects and sends nothing. */
	void AskUseHint(TArray<uint32> BehindWall, uint32 ShownId);
	bool CopyUseHint(uint32& InOutRevision, FAcNativeUseHint& Out) const;
	bool ReadSelection(uint32& InOutRevision, uint32& OutObjectId, FString& OutName, AcSelectionUse& OutUse,
		bool& bOutHealthValid, float& OutHealthFraction, AcSelectionMana& OutMana, uint32& OutCastFlags) const;
	/** The object's name and weenie facts as retail's world-name query returns them; false when unknown. */
	bool QueryWorldName(uint32 ObjectId, FAcNativeWorldName& Out) const;
	/**
	 * #8701: the object's model and dress as its CreateObject gives them, for any object the session knows in world (an
	 * item in a pack included, which the world frame never carries); false when unknown or modelless.
	 */
	bool CopyObjectAppearance(uint32 ObjectId, struct FAcNativeObjectAppearance& Out) const;
	/** #9476: what the character in world looks like now, as ids (AcNativeCharacterLook.h); false until it is known. */
	bool CopyCharacterLook(struct FAcNativeCharacterLook& Out) const;
	/**
	 * Look composed through this login's DATs, at the character list too; false when they lack its body. A held item
	 * they lack is left out. Reads the DATs, so call it when the look changes, not every frame.
	 */
	bool ComposeCharacterLook(const struct FAcNativeCharacterLook& Look, struct FAcNativeCharacterAppearance& Out) const;
	/** The Vivid Targeting Indicator's inputs, as the bridge's AcSelectionIndicator (#5672). */
	bool CopySelectionIndicator(uint32& InOutRevision, AcSelectionIndicator& Out) const;
	/** The ADR 0039 link sample from the native transport while in world, as the bridge's AcLinkStatusSnapshot (#5677). */
	bool CopyLinkStatus(uint32& InOutRevision, AcLinkStatusSnapshot& Out) const;
	/** Rynth's panels (RynthLink's "ui"): whether a Rynth that accepted the hello is connected. */
	bool IsRynthUiReady() const;
	/** What changed in Rynth's panels since InOutRevision: the textures since the last take, and the latest frame. */
	bool TakeRynthUi(uint32& InOutRevision, FAcNativeRynthUi& Out);
	/** UI_VIEW: sent when it changes, and again to a Rynth that connects. */
	void SetRynthUiView(const FAcNativeRynthUiView& View);
	/** Hides and shows the view again: Rynth always answers that with a frame, where it sends none for a picture that has not changed. */
	void RequestRynthUiFrame();
	/** UI_INPUT events (AcCore::RynthLink::AppendUi*), sent in order with the next pump; dropped while not ready. */
	void SendRynthUiInput(const std::vector<uint8_t>& Events);
	/** The player clicked or typed in a RynthCore plugin's window, or in a Decal plugin's (or pressed a key its hotkeys
	 *  see): a command the plugin sends next may be theirs. */
	void NotePluginWindowInput(bool bRynth);
	/** Rynth's shapes in the world (RynthLink's "draw3d"): the last DRAW3D when it changed since InOutRevision (null
	 *  while there is none). */
	bool TakeRynthShapes(uint32& InOutRevision, FAcRynthShapesRef& Out);
	/** CAMERA: sent when it changes (at most 30 times a second), and again to a Rynth that connects. */
	void SetRynthCamera(const FAcNativeRynthCamera& Camera);
	/** The local Decal endpoint while a session started with bDecalEndpoint runs, else empty. */
	FString GetDecalEndpoint() const;
	/**
	 * #5934: whether a plugin host runs for the endpoint. While none does, typed lines and server prompts go
	 * straight on rather than wait for plugins to see them first. -MattekarNativeDecal keeps it on.
	 */
	void SetDecalHostActive(bool bActive);
	/** Whether the RynthLink the session opened may connect to RynthHost (-MattekarRynthLink keeps it on). */
	void SetRynthLinkConnect(bool bConnect);
	/**
	 * #7283: how remote creatures treat each other (AcCore::ERemoteCreatureSeparation as a byte; 0 is retail), and the
	 * soft variants' ease (ac.Crowd.Separation.*).
	 */
	void SetCreatureSeparation(uint8 Mode, const AcCore::FCreatureSeparationTuning& Tuning);
	/**
	 * ADR 0060 Firm Melee Stops (#7283): the share of its ground motion the local player keeps for a moment after a
	 * server move-to stops it on arrival (1 keeps retail's slide past the target and back, 0 stops it dead).
	 * ac.Crowd.Melee.ArrivalSlide, when set to 0..1, overrides it.
	 */
	void SetArrivalSlideScale(float Scale);
	/** #8743: a zoomed-out Compass's radius in meters; the radar frame then carries contacts out to it (0: none). */
	void SetCompassRadarRange(float Meters);
	/** #9654: the server's fog mode as its fog colour (ARGB), or 0 while none is set. */
	uint32 GetAdminFogColor() const;
	/**
	 * #8743: ask for the named objects near the player (FAcNativeNearbyObject, nearest first), built with the next world
	 * frame; CopyNearby returns them once a list newer than InOutSerial is ready (an empty one out of world), never
	 * before the session's first build.
	 */
	void RequestNearby();
	bool CopyNearby(uint32& InOutSerial, TArray<FAcNativeNearbyObject>& Out) const;
	void SetAutoTargetOptions(bool bEarly, bool bNearestMelee, bool bClosestMissile);
	/** Every frame, for a gamepad: a cast pressed during another waits for it (#10116), and Auto Target works in the magic
	 *  stance as with a weapon (#10117). */
	void SetGamepadMagic(bool bKeepsNextCast, bool bAutoTargets);
	EAcNativeGameplayResult RequestChatCommand(const FString& Command, uint32 RecipientId = 0);
	bool CanSendRoomChat(EAcNativeChatRoom Room) const;
	/** A click on a chat link a Decal plugin wrote, for the plugins; false without a Decal sidecar. */
	bool RequestChatLinkClick(uint32 Id, const FString& Text);
	/** A click on a chat coordinate (NS then EW, S and W negative), for RynthLink plugins; false without a ready link. */
	bool RequestChatCoordinateClick(double NorthSouth, double EastWest);
	void SetMovementInput(const FAcNativeMovementInput& Input);
	/** The player's own Autorun is on. */
	bool IsAutorunning() const;
	FAcNativeGameplayStatus GetGameplayStatus() const;
	/** Copy new session text using the same cursor convention as the retail UI event reader. */
	void ReadUiEvents(uint32& InOutLastSeq, TArray<FAcNativeUiEvent>& Out, uint32& OutDropped) const;
	/** #5818: the server's PlayScriptId / PlayScriptType events as the bridge's script rings carry them. */
	bool CopyScriptEvents(AcScriptEvents& Out) const;
	TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> GetPresentationAudit() const;
	bool ReadParticleEvents(uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out, uint32& OutDropped) const;
	bool CopyScriptTypeEvents(AcScriptTypeEvents& Out) const;
	/** #5819: the server's SoundEvents, as the bridge's sound ring carries each play the client admitted. */
	bool CopySoundEvents(AcSoundEvents& Out) const;
	/** Supplies the current camera for retail-style placement. A zero cell clears it. */
	void SetOriginalViewSoundListener(const AcCore::FObjectPosition& Listener);
	bool RequestEnter(uint32 CharacterId);
	bool RequestCreateCharacter(const AcCore::FCharacterCreation& Choice, uint32& OutRequestId);
	bool RequestDeleteCharacter(uint32 CharacterId, const FString& ConfirmedName, uint64 ExpectedRevision, uint32& OutRequestId);
	bool RequestRestoreCharacter(uint32 CharacterId, uint64 ExpectedRevision, uint32& OutRequestId);
	bool RequestCharacterLogoff();
	void RequestClose();
	/**
	 * Closes for the application's exit (#8338): sends the logoff and the transport close, each more than once, over a
	 * short bounded flush, and never waits for the server's answer. RequestClose waits for it.
	 */
	void RequestQuitClose();
	/** True once the worker thread's Run() loop has finished (joining the thread will not block). */
	bool IsFinished() const;

private:
	FAcNativeSession();
	TUniquePtr<FAcNativeSessionWorker> Worker;
};

/**
 * The folder of the DAT overlay a session on this server lays over these DATs (AcCore/AcDatOverlay.h), whether or not
 * it exists yet; empty without an install or user folder.
 */
ACCLIENTNATIVE_API FString AcFindNativeDatOverlayDirectory(const FString& Host, uint16 Port, const FString& OverlaySourceKey);

/** True when Verb (without leading '/' or '@') is a built-in retail or native client chat command. */
ACCLIENTNATIVE_API bool AcIsNativeBuiltInCommandVerb(FStringView Verb);
